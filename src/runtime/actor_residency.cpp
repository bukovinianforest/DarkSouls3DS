#include "actor_integration.h"
#include "gameplay/progression/actor_residency_tables.h"
#include <malloc.h>
namespace ds::runtime {
using namespace ds::app;
namespace {
float msSinceTicks(uint64_t start) { return float(svcGetSystemTick()-start)/float(SYSCLOCK_ARM11/1000); }
bool member(const Actors* A,const ResidencyUnitState& unit,int i) { return A->actors[i].model==unit.model; }
// An object unit's distance: to its world bounds over every pose (0 inside them).
float objectDistance(const ResidencyUnitState& unit,const Vec3& p) {
    auto gap=[](float v,float lo,float hi){return v<lo?lo-v:v>hi?v-hi:0.f;};
    return length(Vec3(gap(p.x,unit.object_min.x,unit.object_max.x),gap(p.y,unit.object_min.y,unit.object_max.y),
                       gap(p.z,unit.object_min.z,unit.object_max.z)));
}
const char* stageName(const ResidencyUnitState& unit) { return unit.source?unit.source->model:"?"; }
void logResidency(const Actors* A,const char* stage,const ResidencyUnitState& unit,int members,int alive,float ms) {
    const auto heap=mallinfo();const auto& R=A->residency;
    logf("Burg residency stage=%s unit=%s members=%d alive=%d resident=%u wakes=%lu sleeps=%lu failures=%lu ms=%.3f updates=%u max_step_ms=%.3f heap=%lu arena_free=%lu linear_free=%lu vram_free=%lu pending_gpu=%d keys_normal=%lu keys_linear=%lu mesh=%lu textures=%lu scratch=%lu core=%lu",
        stage,stageName(unit),members,alive,unsigned(unit.resident),(unsigned long)unit.wakes,(unsigned long)unit.sleeps,
        (unsigned long)unit.failures,ms,unsigned(R.wake_updates),R.last_wake_max_step_ms,(unsigned long)heap.uordblks,(unsigned long)heap.fordblks,
        (unsigned long)linearSpaceFree(),(unsigned long)vramSpaceFree(),R.pending_count,(unsigned long)unit.key_normal_bytes,
        (unsigned long)unit.key_linear_bytes,(unsigned long)unit.mesh_bytes,(unsigned long)unit.texture_bytes,
        (unsigned long)unit.scratch_bytes,(unsigned long)unit.core_bytes);
}
// Members leave every system that refers to them by index or handle; their state stays.
void retire(Actors* A,int i) {
    Actor& a=A->actors[i];
    endNpcSwing(A,a);
    A->world.destroy(a.ch);a.ch=CharHandle();
    A->combat.setEnabled(a.combat,false);
    a.dormant=true;
    if(A->focus==i)A->focus=-1;
    if(A->last_hit_shown==i)A->last_hit_shown=-1;
    const int ai=enemyAiForActor(A,i);
    if(ai>=0) {
        if(A->ai_nav_owner==ai)A->ai_nav_owner=-1;
        resetEnemyAiRuntime(A,A->enemy_ai[ai]);
    }
}
void sleepUnit(Actors* A,Renderer* r,ResidencyUnitState& unit,bool drawn) {
    Model& m=A->models[unit.model];
    for(int i=0;i<A->actor_count;++i)if(member(A,unit,i) && !A->actors[i].dormant)retire(A,i);
    if(unit.object){A->world.destroy(*unit.object);*unit.object=CharHandle();}
    releaseCharacterKeys(&m.data);
    if(drawn)A->residency.pending_gpu[A->residency.pending_count++]=m.gpu; // the GPU may still draw it
    else r->freeCharacter(&m.gpu);
    m.gpu=CharacterGpu();
    unit.resident=false;++unit.sleeps;
}
// The reader, the second load and the reserved blocks of the wake in progress, if any.
void releaseWake(ActorResidency& R) {
    R.stream.abort();freeCharacter(&R.fresh);R.fresh=CharacterData();
    releaseResidencyReservation(&R.key_owner);R.key_owner=ResidencyKeyOwner();
    R.waking=-1;R.wake_phase=0;
}
// Rolls a failed wake back to the state before it: no instance, no keys, no upload.
void abandonWake(Actors* A,Renderer* r,ResidencyUnitState& unit,const char* step) {
    Model& m=A->models[unit.model];
    bool drawn=false; // members placed in earlier updates: frames may have drawn the upload
    for(int i=0;i<A->actor_count;++i)if(member(A,unit,i)) {
        Actor& a=A->actors[i];
        if(!a.dormant){retire(A,i);drawn=true;continue;}
        A->world.destroy(a.ch);a.ch=CharHandle();A->combat.setEnabled(a.combat,false);
    }
    if(unit.object && A->world.valid(*unit.object)){A->world.destroy(*unit.object);drawn=true;}
    if(unit.object)*unit.object=CharHandle();
    releaseCharacterKeys(&m.data);
    if(drawn)A->residency.pending_gpu[A->residency.pending_count++]=m.gpu; // freed after the GPU's frame
    else r->freeCharacter(&m.gpu);
    m.gpu=CharacterGpu();
    releaseWake(A->residency);
    unit.resident=false;++unit.failures;unit.retry=ActorResidency::kRetryUpdates;
    int members=0,alive=0;
    for(int i=0;i<A->actor_count;++i)if(member(A,unit,i)) {
        ++members;const Actor& a=A->actors[i];
        if(!a.visit_enabled || a.dead)continue;
        ++alive;
        logf("Burg residency required actor unavailable unit=%s part=%s key=%lu step=%s; retry in %u updates",
            stageName(unit),m.data.instances[a.instance].name,(unsigned long)a.progression_key,step,unsigned(ActorResidency::kRetryUpdates));
    }
    if(unit.object) {
        members=alive=1;
        logf("Burg residency required object unavailable unit=%s part=%s step=%s; retry in %u updates",
            stageName(unit),m.data.instances[unit.object_instance].name,step,unsigned(ActorResidency::kRetryUpdates));
    }
    logResidency(A,"wake-failed",unit,members,alive,0);
}
// Update work of the wake in progress, counted into its totals; returns it.
float countStep(ActorResidency& R,uint64_t started) {
    const float ms=msSinceTicks(started);
    R.last_wake_ms+=ms;++R.wake_updates;
    if(ms>R.last_wake_max_step_ms)R.last_wake_max_step_ms=ms;
    if(ms>R.max_step_ms)R.max_step_ms=ms;
    return ms;
}
// The fault injected at `step` (HOST), consumed.
bool fault(ActorResidency& R,uint8_t step) {
    if(R.fail_next_wake_at!=step)return false;
    R.fail_next_wake_at=0;return true;
}
// Opens the unit's file and reads its core block into the blocks reserveResidentModelKeys took
// (this update's work, counted from `started`, before the reservation).
bool startWake(Actors* A,Renderer* r,int u,uint64_t started) {
    auto& R=A->residency;ResidencyUnitState& unit=R.units[u];
    R.waking=u;R.wake_phase=1;R.wake_updates=0;R.last_wake_ms=R.last_wake_max_step_ms=0;
    R.phase_begin_ms=R.phase_keys_ms=R.phase_gpu_ms=R.phase_adopt_ms=R.phase_place_ms=0;R.place_updates=0;
    if(fault(R,1)){abandonWake(A,r,unit,"data");return false;}
    if(beginResidentModelKeys(A,unit.model)!=LoadError::None){abandonWake(A,r,unit,"data");return false;}
    R.phase_begin_ms=countStep(R,started);
    return true;
}
// A sleeping object unit keeps its world instance slot: members (of units and groups) are placed
// only while those slots stay free, so the object's wake finds one as if it had never slept and the
// roster gets no slot it did not have with the object resident (the full Burg roster asks for more
// instances than kMaxWorldInstances: the last group members wait either way).
bool memberSlotFree(const Actors* A) {
    const auto& R=A->residency;uint32_t kept=0;
    for(int u=0;u<R.count;++u)kept+=R.units[u].object && !A->world.valid(*R.units[u].object);
    kept+=A->gargoyle_tail_reserve && A->gargoyle_tail_model<0; // the Bell Gargoyle's severed tail c5352
    return A->world.count()+kept<A->world.capacity();
}
// Places member `i` at its MSB home: instance, pose, combat volume, AI. False: no instance.
bool placeMember(Actors* A,const Model& m,int i,bool fail) {
    Actor& a=A->actors[i];
    CharTransform t;t.position=a.home;quatFromYaw(a.home_yaw,t.rotation);
    a.ch=fail || !memberSlotFree(A)?CharHandle():A->world.create(m.world_model,t);
    if(!a.ch)return false;
    const dsf::CharInstance& in=m.data.instances[a.instance];
    A->world.setDrawGroups(a.ch,in.draw_groups);
    A->world.setDisplayMask(a.ch,in.reserved);
    A->world.setName(a.ch,in.name);
    a.dormant=false;
    const bool alive=a.visit_enabled && !a.dead;
    A->world.setVisible(a.ch,alive);
    A->combat.setPosition(a.combat,a.home);
    A->combat.setEnabled(a.combat,alive);
    a.react=0;a.arrow_emitted=false;
    const int idle=animationIndex(m.data,actorIdleAnimationId(a,m.data,true));
    if(alive && idle>=0) {
        AnimPlayParams p;p.loop=AnimLoop::Loop;
        A->anim.play(A->world.animation(a.ch),idle,p);a.clip=idle;
    }
    const int ai=enemyAiForActor(A,i);
    if(ai>=0 && alive)A->enemy_ai[ai].controller.reset(a.home);
    return true;
}
// Places an object unit's one instance where its map load placed it (no pose: the caller's map
// module poses it before anything samples it). False: no instance.
bool placeObject(Actors* A,const Model& m,ResidencyUnitState& unit,bool fail) {
    const CharHandle ch=fail?CharHandle():A->world.create(m.world_model,unit.object_home);
    if(!ch)return false;
    const dsf::CharInstance& in=m.data.instances[unit.object_instance];
    A->world.setDrawGroups(ch,in.draw_groups);
    A->world.setName(ch,in.name);
    *unit.object=ch;
    A->residency.objects_placed=true;
    return true;
}
// One phase of the wake in progress: up to `budget` key bytes; once every key is read, the GPU
// upload; then the keys' adoption; then one member's placement per call, the nearest to `player`
// first (an AI reset costs tens of ms on the console: console run r637c282c, 258-1152 ms updates
// when every member was placed in one).
ResidencyWake advanceWake(Actors* A,Renderer* r,const Vec3& player,uint32_t budget) {
    auto& R=A->residency;ResidencyUnitState& unit=R.units[R.waking];Model& m=A->models[unit.model];
    const uint64_t started=svcGetSystemTick();
    if(R.wake_phase==1) {
        bool done=false;
        if(stepResidentModelKeys(A,budget,&done)!=LoadError::None){abandonWake(A,r,unit,"data");return ResidencyWake::Failed;}
        if(done)R.wake_phase=2;
        const float ms=countStep(R,started);R.phase_keys_ms=ms>R.phase_keys_ms?ms:R.phase_keys_ms;
        return ResidencyWake::None;
    }
    if(R.wake_phase==2) {
        char mdir[256];snprintf(mdir,sizeof(mdir),"%s/%s",residencyDir(R,unit),m.name);
        // Character textures import here, between frames: their copy waits for the GPU's previous
        // frame, as at map load. A failed upload has already released its partial allocations.
        if(!r->loadCharacter(R.fresh,mdir,&m.gpu)){abandonWake(A,r,unit,"gpu");return ResidencyWake::Failed;}
        m.gpu.data=&m.data; // the retained metadata holds the same batches, materials and textures
        if(fault(R,2)){abandonWake(A,r,unit,"gpu");return ResidencyWake::Failed;}
        R.wake_phase=3;R.phase_gpu_ms=countStep(R,started);
        return ResidencyWake::None;
    }
    if(R.wake_phase==3) {
        if(fault(R,3) || adoptCharacterKeys(&m.data,&R.fresh)!=LoadError::None){abandonWake(A,r,unit,"adopt");return ResidencyWake::Failed;}
        R.wake_phase=4;R.phase_adopt_ms=countStep(R,started);
        return ResidencyWake::None;
    }
    int members=0,left=0,next=-1;float best=0;
    if(unit.object) { // its one instance, in an update of its own like a member
        if(!placeObject(A,m,unit,fault(R,4))){abandonWake(A,r,unit,"instance");return ResidencyWake::Failed;}
        members=1;++R.place_updates;
        const float ms=countStep(R,started);R.phase_place_ms=ms>R.phase_place_ms?ms:R.phase_place_ms;
        next=0; // its update is counted
    } else for(int i=0;i<A->actor_count;++i)if(member(A,unit,i)) {
        ++members;if(!A->actors[i].dormant)continue;
        ++left;const float d=length(A->actors[i].home-player);
        if(next<0 || d<best){next=i;best=d;}
    }
    if(next>=0 && !unit.object) {
        if(!placeMember(A,m,next,left==1 && fault(R,4))){abandonWake(A,r,unit,"instance");return ResidencyWake::Failed;}
        ++R.place_updates;
        const float ms=countStep(R,started);R.phase_place_ms=ms>R.phase_place_ms?ms:R.phase_place_ms;
        if(left>1)return ResidencyWake::None;
    }
    unit.resident=true;unit.deferred=false;++unit.wakes;
    R.waking=-1;R.wake_phase=0;
    if(next<0)countStep(R,started);
    int alive=unit.object?1:0;for(int i=0;i<A->actor_count;++i)alive+=member(A,unit,i) && A->actors[i].visit_enabled && !A->actors[i].dead;
    logResidency(A,"wake",unit,members,alive,R.last_wake_ms);
    logf("Burg residency wake-phases unit=%s begin_ms=%.3f keys_max_ms=%.3f gpu_ms=%.3f adopt_ms=%.3f place_max_ms=%.3f place_updates=%u",
        stageName(unit),R.phase_begin_ms,R.phase_keys_ms,R.phase_gpu_ms,R.phase_adopt_ms,R.phase_place_ms,unsigned(R.place_updates));
    return ResidencyWake::Woken;
}
// What the unit's wake takes from the normal heap (keys, core and scratch blocks) and from linear
// memory (keys, mesh).
uint64_t wakeNormal(const ResidencyUnitState& u){return uint64_t(u.key_normal_bytes)+u.core_bytes+u.scratch_bytes;}
uint64_t wakeLinear(const ResidencyUnitState& u){return uint64_t(u.key_linear_bytes)+u.mesh_bytes;}
// Free memory for the unit's wake (with its textures in linear memory when VRAM is short), each
// above the reserve the game keeps.
// `linear_ok`, if given: the linear part alone suffices.
bool admits(const Actors* A,const ResidencyUnitState& unit,bool placement,uint64_t* room_normal,uint64_t* room_linear,
            bool* linear_ok=nullptr) {
    const auto& R=A->residency;
    uint64_t linear=wakeLinear(unit);
    if(R.room_override){*room_normal=R.room_normal;*room_linear=R.room_linear;}
    else {
        const uint64_t capacity=envGetHeapSize(),used=uint64_t(mallinfo().uordblks);
        if(!capacity){if(linear_ok)*linear_ok=true;return true;} // HOST platform without heap figures
        *room_normal=capacity>used?capacity-used:0;*room_linear=linearSpaceFree();
        if(vramSpaceFree()<unit.texture_bytes)linear+=unit.texture_bytes;
    }
    const bool linear_room=*room_linear>=linear+ActorResidency::kLinearReserve;
    if(linear_ok)*linear_ok=linear_room;
    return *room_normal>=residencyNormalNeed(unit,placement) && linear_room;
}
// A needed unit that cannot wake yet: logged once per wait, with the room it saw.
void deferWake(const Actors* A,ResidencyUnitState& unit,const char* reason,int members,int alive,uint64_t room_normal,uint64_t room_linear) {
    if(unit.deferred)return;
    unit.deferred=true;
    logf("Burg residency wake-deferred unit=%s reason=%s awake_limit=%d room_normal=%llu room_linear=%llu need_normal=%lu need_linear=%lu",
        stageName(unit),reason,gameplay::actor_residency::maxAwake(A->residency.map),(unsigned long long)room_normal,(unsigned long long)room_linear,
        (unsigned long)wakeNormal(unit),(unsigned long)wakeLinear(unit));
    logResidency(A,"wake-deferred",unit,members,alive,0);
}
// Placement groups: members of resident models, placed by placeMember and retired like a unit's.
void logGroup(const Actors* A,const char* stage,const ResidencyGroupState& group,int members,int alive,float ms) {
    const auto heap=mallinfo();
    logf("Burg residency stage=%s group=%s members=%d alive=%d resident=%u wakes=%lu sleeps=%lu ms=%.3f heap=%lu arena_free=%lu lua=%lu",
        stage,group.source->name,members,alive,unsigned(group.resident),(unsigned long)group.wakes,(unsigned long)group.sleeps,ms,
        (unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)A->original_ai.memoryBytes());
}
// Retires every placed member and drops every member's Lua environment and awake state, then one
// collection.
void sleepGroup(Actors* A,int g) {
    for(int i=0;i<A->actor_count;++i)if(A->actors[i].residency_group==g) {
        if(!A->actors[i].dormant)retire(A,i);
        const int ai=enemyAiForActor(A,i);
        if(ai<0)continue;
        A->original_ai.release(A->enemy_ai[ai].source_ai.vmActor());
        releaseEnemyAiAwake(A->enemy_ai[ai]);
    }
    A->original_ai.collect();
    auto& group=A->residency.groups[g];group.resident=false;++group.sleeps;
}
// Free normal heap for one member's wake, above the reserve the game keeps.
bool groupAdmits(const Actors* A,bool placement,uint64_t* room) {
    const auto& R=A->residency;
    if(R.room_override)*room=R.room_normal;
    else {
        const uint64_t capacity=envGetHeapSize(),used=uint64_t(mallinfo().uordblks);
        if(!capacity)return true; // HOST platform without heap figures
        *room=capacity>used?capacity-used:0;
    }
    return *room>=uint64_t(ActorResidency::kNormalReserve)+ActorResidency::kGroupMemberNormal+
                  (placement?ActorResidency::kPlacementMargin:0);
}
// A group seen from the player: the nearest living member (need), the nearest member, corpses too
// (present), whether an engaged member pins it, and its counts.
struct GroupScan { float need=1e30f,present=1e30f;bool pinned=false;int members=0,alive=0,dormant=0,placed_alive=0; };
GroupScan scanGroup(const Actors* A,int g,const Vec3& player) {
    GroupScan s;
    for(int i=0;i<A->actor_count;++i) {
        const Actor& a=A->actors[i];
        if(a.residency_group!=g)continue;
        ++s.members;if(!a.visit_enabled)continue;
        float d=length(a.home-player);CharTransform t;
        if(!a.dormant && A->world.getTransform(a.ch,&t)){const float now=length(t.position-player);d=now<d?now:d;}
        s.present=d<s.present?d:s.present; // a corpse holds its group like a living member
        s.dormant+=a.dormant;
        if(a.dead)continue;
        ++s.alive;s.need=d<s.need?d:s.need;s.placed_alive+=!a.dormant;
        s.pinned|=residencyPinned(A,i,false); // the waiting EMEVD11015112 ambusher re-arms on its wake
    }
    return s;
}
// The group's dormant member nearest to the player (absent members stay dormant), or -1.
int nearestDormant(const Actors* A,int g,const Vec3& player) {
    int next=-1;float best=0;
    for(int i=0;i<A->actor_count;++i) {
        const Actor& a=A->actors[i];
        if(a.residency_group!=g || !a.dormant || !a.visit_enabled)continue;
        const float d=length(a.home-player);
        if(next<0 || d<best){next=i;best=d;}
    }
    return next;
}
// A resident unit whose members are all dead sleeps for a group short of room, the farthest
// first (owner decision 2026-12-06): its corpses leave once none is still falling (death clip
// playing); their loot lies with the progression. It stays asleep while dead (only living
// members make a unit needed). False: there is none.
bool sleepDeadUnit(Actors* A,Renderer* r,const Vec3& player,const ResidencyGroupState& group) {
    auto& R=A->residency;
    if(R.pending_count>=ActorResidency::kMaxUnits)return false;
    int pick=-1,pick_members=0;float farthest=-1;
    for(int u=0;u<R.count;++u) {
        if(!R.units[u].resident || R.units[u].object)continue;
        int members=0;bool alive=false,falling=false;float present=1e30f;
        for(int i=0;i<A->actor_count;++i)if(member(A,R.units[u],i)) {
            const Actor& a=A->actors[i];++members;
            alive|=a.visit_enabled && !a.dead;
            falling|=a.dead && A->anim.state(A->world.animation(a.ch))==AnimState::Playing;
            const float d=length(a.home-player);present=d<present?d:present;
        }
        if(!members || alive || falling || present<=farthest)continue;
        pick=u;pick_members=members;farthest=present;
    }
    if(pick<0)return false;
    ResidencyUnitState& unit=R.units[pick];const uint64_t started=svcGetSystemTick();
    sleepUnit(A,r,unit,true);
    logf("Burg residency unit=%s sleep-for-group group=%s: every member dead; keys_normal=%lu freed",stageName(unit),
        group.source->name,(unsigned long)unit.key_normal_bytes);
    logResidency(A,"sleep-for-group",unit,pick_members,0,msSinceTicks(started));
    return true;
}
// Far, quiet groups sleep; a needed group places its nearest dormant member (all of them during
// placement) when no unit comes first (updateActorResidency) and the heap has room, which a dead
// unit gives up for it (sleepDeadUnit).
void updateGroups(Actors* A,Renderer* r,const Vec3& player,bool all,bool unit_first) {
    auto& R=A->residency;
    for(int g=0;g<R.group_count;++g) {
        ResidencyGroupState& group=R.groups[g];
        const GroupScan s=scanGroup(A,g,player);
        const bool held=R.whole_map && s.alive>0; // the original's roster: living groups never sleep
        const float need=held?0.f:s.need,present=held?0.f:s.present;const bool pinned=s.pinned;
        const int members=s.members,alive=s.alive;int dormant=s.dormant;
        if(dormant<members && !pinned && present>group.source->release_radius) {
            const uint64_t started=svcGetSystemTick();
            sleepGroup(A,g);
            logGroup(A,"sleep",group,members,alive,msSinceTicks(started));
            continue;
        }
        if(!dormant || !alive || need>=group.source->load_radius){group.deferred=false;continue;}
        if(unit_first || (!all && group.retry)){if(group.retry && !unit_first)--group.retry;continue;}
        for(int next=nearestDormant(A,g,player);next>=0;next=nearestDormant(A,g,player)) {
            uint64_t room=0;
            if(!groupAdmits(A,all,&room)) {
                if(sleepDeadUnit(A,r,player,group))continue; // its keys left at once: look again
                if(!group.deferred) {
                    group.deferred=true;
                    logf("Burg residency wake-deferred group=%s reason=memory room_normal=%llu need_normal=%lu",group.source->name,
                        (unsigned long long)room,(unsigned long)(ActorResidency::kNormalReserve+ActorResidency::kGroupMemberNormal+
                                                                 (all?ActorResidency::kPlacementMargin:0)));
                    logGroup(A,"wake-deferred",group,members,alive,0);
                }
                group.retry=ActorResidency::kRetryUpdates;break;
            }
            const uint64_t started=svcGetSystemTick();
            Actor& a=A->actors[next];
            const int ai=enemyAiForActor(A,next);
            if((ai>=0 && !acquireEnemyAiAwake(A->enemy_ai[ai])) || !placeMember(A,A->models[a.model],next,false)) {
                logf("Burg residency group=%s part=%s placement failed; retry in %u updates",group.source->name,
                    A->models[a.model].data.instances[a.instance].name,unsigned(ActorResidency::kRetryUpdates));
                group.retry=ActorResidency::kRetryUpdates;break;
            }
            // placeMember's controller reset rebuilt a living member's environment.
            if(ai>=0 && !a.dead && A->original_ai.released(A->enemy_ai[ai].source_ai.vmActor()))
                logf("Burg residency group=%s part=%s AI environment rebuild failed: %s",group.source->name,
                    A->models[a.model].data.instances[a.instance].name,A->original_ai.error());
            group.deferred=false;
            const float ms=msSinceTicks(started);
            if(ms>R.max_step_ms)R.max_step_ms=ms;
            if(--dormant==0) {
                group.resident=true;++group.wakes;
                logGroup(A,"wake",group,members,alive,ms);
            }
            if(!all)return; // one member per update
        }
    }
}
// Units come first (owner decision 2026-12-06), over memory the groups already hold too: awake
// groups no engaged member pins sleep for `unit`, the farthest first, when their placed living
// members surely free the normal heap `lack` it misses. Nothing sleeps when they cannot.
bool yieldGroups(Actors* A,const Vec3& player,const ResidencyUnitState& unit,uint64_t lack) {
    auto& R=A->residency;
    GroupScan scan[ActorResidency::kMaxGroups];int order[ActorResidency::kMaxGroups],count=0;uint64_t freed=0;
    for(int g=0;g<R.group_count;++g) {
        scan[g]=scanGroup(A,g,player);
        if(scan[g].pinned || !scan[g].placed_alive)continue;
        int at=count++;while(at>0 && scan[order[at-1]].present<scan[g].present){order[at]=order[at-1];--at;}
        order[at]=g;freed+=uint64_t(scan[g].placed_alive)*ActorResidency::kGroupMemberFreed;
    }
    if(freed<lack)return false;
    freed=0;
    for(int k=0;k<count && freed<lack;++k) {
        const int g=order[k];const uint64_t started=svcGetSystemTick();
        sleepGroup(A,g);R.groups[g].retry=ActorResidency::kRetryUpdates;
        freed+=uint64_t(scan[g].placed_alive)*ActorResidency::kGroupMemberFreed;
        logf("Burg residency group=%s sleep-for-unit unit=%s lack_normal=%llu freed_at_least=%llu",R.groups[g].source->name,
            stageName(unit),(unsigned long long)lack,(unsigned long long)freed);
        logGroup(A,"sleep-for-unit",R.groups[g],scan[g].members,scan[g].alive,msSinceTicks(started));
    }
    return true;
}
}

void ActorResidency::reset() {
    releaseWake(*this);
    for(auto& u:units)u=ResidencyUnitState();
    for(auto& g:groups)g=ResidencyGroupState();group_count=0;
    for(auto& g:pending_gpu)g=CharacterGpu();
    count=pending_count=0;map=0;whole_map=sealed=false;seal_sleeps=0;seal_linear=seal_normal=0;seal_held=0;chars_dir[0]=objs_dir[0]=0;objects_placed=false;
    key_owner=ResidencyKeyOwner();wake_updates=0;
    last_wake_ms=last_wake_max_step_ms=max_step_ms=0;fail_next_wake_at=0;
    phase_begin_ms=phase_keys_ms=phase_gpu_ms=phase_adopt_ms=phase_place_ms=0;place_updates=0;
    loading=ResidencyKeyBlocks();loading_model=-1;
}

bool residencyPinned(const Actors* A,int i,bool events) {
    const Actor& a=A->actors[i];
    if(a.dormant || !a.visit_enabled || a.dead)return false;
    if((events && a.event_controlled) || a.critical_reserved || a.swing>=0 || a.react>0 || a.parried_clip)return true;
    if(a.combat>=0)for(unsigned s=0;s<ProjectilePool::kCapacity;++s) {
        const auto& shot=A->projectiles.shots()[s];
        if(shot.active && shot.attacker==a.combat)return true;
    }
    const int ai=enemyAiForActor(A,i);
    if(ai>=0) {
        const HollowAiState state=A->enemy_ai[ai].controller.state();
        if(state!=HollowAiState::Idle && state!=HollowAiState::Dead)return true;
    }
    return false;
}

bool sleepUnitAtLoad(Actors* A,Renderer* r,uint16_t map,int model,const char* chars_dir) {
    auto& R=A->residency;Model& m=A->models[model];
    const auto* source=gameplay::actor_residency::unitFor(map,m.name);
    if(!source || source->object)return false;
    // A wake takes the blocks its map load recorded again; without them the model stays.
    const bool recorded=R.loading_model==model && R.loading.count && !R.loading.overflow;
    if(m.key_owner!=ModelKeyOwner::Context || !m.data.clip_keys || R.count>=ActorResidency::kMaxUnits || !recorded) {
        logf("Burg residency unit=%s stays resident: owner=%u segmented=%u units=%d recorded_blocks=%u overflow=%u",m.name,unsigned(m.key_owner),
             unsigned(m.data.clip_keys!=nullptr),R.count,unsigned(R.loading_model==model?R.loading.count:0),unsigned(R.loading.overflow));
        return false;
    }
    snprintf(R.chars_dir,sizeof(R.chars_dir),"%s",chars_dir);
    ResidencyUnitState& unit=R.units[R.count];
    unit=ResidencyUnitState();unit.source=source;unit.model=model;unit.keys=R.loading;
    boundResidentModel(A,model,&unit);
    m.residency_unit=R.count++;
    // Woken with the player's placement (updateActorResidency(all)); no frame has drawn it.
    sleepUnit(A,r,unit,false);
    int members=0;for(int i=0;i<A->actor_count;++i)members+=member(A,unit,i);
    logResidency(A,"sleep-at-load",unit,members,members,0);
    return true;
}

bool sleepObjectAtLoad(Actors* A,Renderer* r,uint16_t map,int model,uint32_t instance,CharHandle* slot,const char* objs_dir) {
    auto& R=A->residency;Model& m=A->models[model];
    const auto* source=gameplay::actor_residency::unitFor(map,m.name);
    if(!source || !source->object)return false;
    const bool recorded=R.loading_model==model && R.loading.count && !R.loading.overflow;
    CharTransform home;
    if(m.key_owner!=ModelKeyOwner::Context || !m.data.clip_keys || R.count>=ActorResidency::kMaxUnits || !recorded ||
       !slot || !A->world.getTransform(*slot,&home) || instance>=m.data.instance_count || !m.data.info) {
        logf("Burg residency unit=%s stays resident: owner=%u segmented=%u units=%d recorded_blocks=%u overflow=%u instance=%u",m.name,
             unsigned(m.key_owner),unsigned(m.data.clip_keys!=nullptr),R.count,unsigned(R.loading_model==model?R.loading.count:0),
             unsigned(R.loading.overflow),unsigned(slot && A->world.valid(*slot)));
        return false;
    }
    snprintf(R.objs_dir,sizeof(R.objs_dir),"%s",objs_dir);
    ResidencyUnitState& unit=R.units[R.count];
    unit=ResidencyUnitState();unit.source=source;unit.model=model;unit.keys=R.loading;
    unit.object=slot;unit.object_instance=instance;unit.object_home=home;
    // World bounds over every pose: the bind-pose box with the model origin (the o1460 platforms'
    // lowest key puts their floor at the origin), through the placement's transform.
    const auto& info=*m.data.info;const Mat34 world=transformMatrix(home);
    const float lo[3]={std::fmin(info.aabb_min[0],0.f),std::fmin(info.aabb_min[1],0.f),std::fmin(info.aabb_min[2],0.f)};
    const float hi[3]={std::fmax(info.aabb_max[0],0.f),std::fmax(info.aabb_max[1],0.f),std::fmax(info.aabb_max[2],0.f)};
    for(int c=0;c<8;++c) {
        const float p[3]={c&1?hi[0]:lo[0],c&2?hi[1]:lo[1],c&4?hi[2]:lo[2]};
        float w[3];
        for(int k=0;k<3;++k)w[k]=world.m[k][0]*p[0]+world.m[k][1]*p[1]+world.m[k][2]*p[2]+world.m[k][3];
        const Vec3 v(w[0],w[1],w[2]);
        if(!c){unit.object_min=unit.object_max=v;continue;}
        unit.object_min=Vec3(std::fmin(unit.object_min.x,v.x),std::fmin(unit.object_min.y,v.y),std::fmin(unit.object_min.z,v.z));
        unit.object_max=Vec3(std::fmax(unit.object_max.x,v.x),std::fmax(unit.object_max.y,v.y),std::fmax(unit.object_max.z,v.z));
    }
    boundResidentModel(A,model,&unit);
    m.residency_unit=R.count++;
    // Woken with the player's placement (updateActorResidency(all)) when near; no frame has drawn it.
    sleepUnit(A,r,unit,false);
    logResidency(A,"sleep-at-load",unit,1,1,0);
    logf("Burg residency object unit=%s part=%s bounds=(%.3f %.3f %.3f)..(%.3f %.3f %.3f) radii=%.1f/%.1f",m.name,
         m.data.instances[instance].name,unit.object_min.x,unit.object_min.y,unit.object_min.z,unit.object_max.x,unit.object_max.y,
         unit.object_max.z,source->load_radius,source->release_radius);
    return true;
}

ResidencyWake updateActorResidency(Actors* A,Renderer* r,const Vec3& player,bool all) {
    auto& R=A->residency;ResidencyWake result=ResidencyWake::None;
    // The sealed arena: no unit is needed and every one is far, the whole roster's too (pins still hold, and a
    // pinned unit is held awake until the seal ends: seal_held, ruling R13).
    const bool sealed=R.sealed;
    float need[ActorResidency::kMaxUnits],present[ActorResidency::kMaxUnits];
    bool pinned[ActorResidency::kMaxUnits];int alive[ActorResidency::kMaxUnits],members[ActorResidency::kMaxUnits];
    for(int u=0;u<R.count;++u) {
        need[u]=present[u]=1e30f;pinned[u]=false;alive[u]=members[u]=0;
        if(R.units[u].object) { // by distance only, whole roster or not; never pinned
            members[u]=alive[u]=1;need[u]=present[u]=sealed?1e30f:objectDistance(R.units[u],player);
            continue;
        }
        for(int i=0;i<A->actor_count;++i) {
            if(!member(A,R.units[u],i))continue;
            ++members[u];const Actor& a=A->actors[i];
            if(!a.visit_enabled)continue;
            float d=length(a.home-player);CharTransform t;
            if(A->world.getTransform(a.ch,&t)){const float now=length(t.position-player);d=now<d?now:d;}
            present[u]=d<present[u]?d:present[u]; // a corpse holds its unit like a living member
            if(a.dead)continue;
            ++alive[u];need[u]=d<need[u]?d:need[u];
            pinned[u]|=residencyPinned(A,i);
        }
        if(sealed){need[u]=1e30f;present[u]=1e30f;}
        else if(R.whole_map && alive[u]){need[u]=0.f;present[u]=0.f;} // a dead unit still leaves by distance
    }
    // Ruling R13: a unit pinned when the seal starts or while it holds stays awake until the seal ends, also once
    // its members are quiet (never put to sleep mid-fight in view); the seal's credit stays partial meanwhile.
    static_assert(ActorResidency::kMaxUnits<=8,"seal_held holds one bit per unit");
    if(sealed) {
        for(int u=0;u<R.count;++u) {
            if(pinned[u] && R.units[u].resident)R.seal_held|=uint8_t(1u<<u);
            if(R.seal_held>>u&1u)pinned[u]=true;
        }
    } else R.seal_held=0;
    // The wake in progress: cancelled when the player left while it read keys, else one phase
    // (all of them at placement). Sleeps still run; a new wake waits for the next update.
    bool worked=false;int touched=-1; // the unit whose wake ran or ended in this update
    bool yielded=false; // groups slept for a unit in this update
    if(R.waking>=0) {
        touched=R.waking;
        ResidencyUnitState& unit=R.units[R.waking];
        if(!all && R.wake_phase==1 && (!alive[R.waking] || need[R.waking]>=unit.source->release_radius)) {
            logResidency(A,"wake-cancelled",unit,members[R.waking],alive[R.waking],R.last_wake_ms);
            releaseWake(R);
        } else {
            do result=advanceWake(A,r,player,all?UINT32_MAX:ActorResidency::kWakeReadBudget);
            while(all && R.waking>=0);
            worked=!all;
        }
    }
    // Far, quiet units sleep first, so their keys are free before another unit reads its own.
    for(int u=0;u<R.count;++u) {
        ResidencyUnitState& unit=R.units[u];
        if(unit.resident && !pinned[u] && present[u]>unit.source->release_radius && R.pending_count<ActorResidency::kMaxUnits) {
            const uint64_t started=svcGetSystemTick();
            sleepUnit(A,r,unit,true);
            if(sealed) {
                ++R.seal_sleeps;R.seal_linear+=uint32_t(wakeLinear(unit));R.seal_normal+=unit.key_normal_bytes;
            }
            logResidency(A,sealed?"sleep-sealed":"sleep",unit,members[u],alive[u],msSinceTicks(started));
        }
    }
    // Then the nearest needed unit wakes (at placement, the nearest ones), within the map's limit
    // of awake units and while the heaps have room for it.
    const int limit=R.whole_map?R.count:gameplay::actor_residency::maxAwake(R.map);
    uint32_t tried=0; // units this update already started, deferred or failed
    for(;;) { // one candidate per update during play (a scan counts retries down once)
        int next=-1;
        for(int u=0;u<R.count;++u) {
            ResidencyUnitState& unit=R.units[u];
            if(unit.resident || u==R.waking || u==touched || (tried>>u&1u))continue;
            if(!alive[u] || need[u]>=unit.source->load_radius){unit.deferred=false;continue;}
            if(unit.retry && !all){--unit.retry;continue;}
            bool pending=false;
            for(int p=0;p<R.pending_count;++p)pending|=R.pending_gpu[p].data==&A->models[unit.model].data;
            if(pending)continue; // its previous upload is freed at the next beginFrame first
            if(next<0 || need[u]<need[next])next=u;
        }
        if(next<0 || R.waking>=0 || worked)break;
        ResidencyUnitState& unit=R.units[next];tried|=1u<<next;
        // Quiet units at least kSwitchMargin farther, by distance (corpses count by theirs), the
        // farthest first. Objects sleep by their own distance only, and an object's wake sends no
        // unit to sleep: it takes only free room (nor do groups yield to it, below).
        int far[ActorResidency::kMaxUnits],far_count=0;
        for(int u=0;u<R.count && !unit.object;++u)if(R.units[u].resident && !R.units[u].object && !pinned[u] && present[u]>need[next]+ActorResidency::kSwitchMargin) {
            int at=far_count++;while(at>0 && present[far[at-1]]<present[u]){far[at]=far[at-1];--at;}
            far[at]=u;
        }
        int awake=0;for(int u=0;u<R.count;++u)awake+=R.units[u].resident && !R.units[u].object;
        uint64_t room_normal=0,room_linear=0;bool linear_ok=false;
        int evict=0; // how many of `far` sleep for this unit
        const bool full=!unit.object && awake>=limit; // an object takes no slot
        if(full)evict=far_count?1:-1;
        else if(!admits(A,unit,all,&room_normal,&room_linear,&linear_ok)) {
            // Room the farthest quiet units free (keys at once, uploads at the next beginFrame).
            uint64_t normal=room_normal,linear=room_linear;evict=-1;
            for(int k=0;k<far_count && !all;++k) {
                const ResidencyUnitState& v=R.units[far[k]];
                normal+=v.key_normal_bytes;linear+=wakeLinear(v);
                if(normal>=residencyNormalNeed(unit,false) && linear>=wakeLinear(unit)+ActorResidency::kLinearReserve){evict=k+1;break;}
            }
        }
        if(evict<0 || R.pending_count+evict>ActorResidency::kMaxUnits) {
            const bool slot=full;
            // Short of normal heap only: the awake groups sleep for it when they surely free the lack
            // (their memory leaves at once), and it tries again at the next update.
            if(evict<0 && !slot && !all && linear_ok && !unit.object &&
               yieldGroups(A,player,unit,residencyNormalNeed(unit,false)-room_normal)){yielded=true;break;}
            deferWake(A,unit,slot?"limit":"memory",members[next],alive[next],room_normal,room_linear);
            if(!slot)unit.retry=ActorResidency::kRetryUpdates;
            if(!all)break;
            continue;
        }
        // An evicted unit waits kRetryUpdates before it may want its place back.
        auto evictFar=[&](int k) {
            ResidencyUnitState& v=R.units[far[k]];
            sleepUnit(A,r,v,true);v.retry=ActorResidency::kRetryUpdates;
            logResidency(A,"sleep-for-nearer",v,members[far[k]],alive[far[k]],0);
        };
        if(evict>0) {
            for(int k=0;k<evict;++k)evictFar(k);
            if(!all)break; // the uploads are freed at the next beginFrame; the wake starts after it
            if(!admits(A,unit,all,&room_normal,&room_linear)) {
                deferWake(A,unit,"memory",members[next],alive[next],room_normal,room_linear);
                unit.retry=ActorResidency::kRetryUpdates;
                continue;
            }
        }
        // Every block the wake will hold, taken before it reads: on a fragmented heap the bytes
        // `admits` counted can lie in holes too small for them (console run r637c282c: 1.5 MB
        // free, the largest hole 281 KB). Failing that, the farthest quiet unit frees its blocks
        // (they may join holes) and the wake is tried at the next update; else it waits.
        const uint64_t started=svcGetSystemTick();
        bool reserved=reserveResidentModelKeys(A,next);
        if(reserved && fault(R,5)){releaseResidencyReservation(&R.key_owner);R.key_owner=ResidencyKeyOwner();reserved=false;}
        if(!reserved) {
            if(!all && far_count && R.pending_count<ActorResidency::kMaxUnits){evictFar(0);break;}
            deferWake(A,unit,"fragmented",members[next],alive[next],room_normal,room_linear);
            unit.retry=ActorResidency::kRetryUpdates;
            if(!all)break;
            continue;
        }
        if(!startWake(A,r,next,started)) {
            result=ResidencyWake::Failed;
            if(!all)break;
            continue;
        }
        if(!all){worked=true;break;} // the core block read is this update's wake work
        do result=advanceWake(A,r,player,UINT32_MAX);
        while(R.waking>=0);
    }
    // Units come first: a unit wake in progress or begun in this update takes the update, and a
    // needed unit that could wake now (a free or evictable slot, room outside placement's margin)
    // keeps that room from the groups until its retry wakes it. A unit that has no slot or room
    // does not hold the groups back (one short of what the groups hold had them sleep above).
    // An object unit's wake in progress takes the update too, but a waiting object holds nothing.
    // The sealed arena keeps what the sleeping units freed (world instances, memory) for their return:
    // no group member is placed meanwhile (the whole roster's waiting members would take the instances).
    bool unit_first=R.waking>=0 || worked || yielded || sealed;
    int awake=0;for(int u=0;u<R.count;++u)awake+=R.units[u].resident && !R.units[u].object;
    for(int u=0;u<R.count && !unit_first;++u) {
        const ResidencyUnitState& unit=R.units[u];
        if(unit.object || unit.resident || !alive[u] || need[u]>=unit.source->load_radius)continue;
        bool slot=awake<limit;
        for(int o=0;o<R.count && !slot;++o)
            slot=R.units[o].resident && !R.units[o].object && !pinned[o] && present[o]>need[u]+ActorResidency::kSwitchMargin;
        uint64_t room_normal=0,room_linear=0;
        unit_first=slot && admits(A,unit,false,&room_normal,&room_linear);
    }
    updateGroups(A,r,player,all,unit_first);
    return result;
}

void sleepGroupsAtLoad(Actors* A) {
    namespace ar=gameplay::actor_residency;
    auto& R=A->residency;R.group_count=0;
    for(int i=0;i<A->actor_count;++i)A->actors[i].residency_group=-1;
    for(unsigned k=0;k<sizeof(ar::kGroups)/sizeof(ar::kGroups[0]) && R.group_count<ActorResidency::kMaxGroups;++k) {
        if(ar::kGroups[k].map!=R.map)continue;
        const int g=R.group_count++;
        R.groups[g]=ResidencyGroupState();R.groups[g].source=&ar::kGroups[k];
        int members=0;
        for(int i=0;i<A->actor_count;++i) {
            Actor& a=A->actors[i];
            if(ar::groupFor(R.map,A->models[a.model].data.instances[a.instance].name)!=int(k))continue;
            a.residency_group=int8_t(g);++members;
        }
        // Woken with the player's placement (updateActorResidency(all)); no frame has drawn it.
        sleepGroup(A,g);
        logGroup(A,"sleep-at-load",R.groups[g],members,members,0);
    }
}

uint64_t residencyNormalNeed(const ResidencyUnitState& unit,bool placement) {
    // The wake's peak keeps kWakeNormalReserve while it reads; its keys alone keep kNormalReserve.
    const uint64_t peak=wakeNormal(unit)+ActorResidency::kWakeNormalReserve,
                   held=uint64_t(unit.key_normal_bytes)+ActorResidency::kNormalReserve;
    return (peak>held?peak:held)+(placement?ActorResidency::kPlacementMargin:0);
}
namespace {
// The linear bytes (keys and mesh) of the largest maxAwake(map) character units (all of them with the
// whole roster), which Burg's geometry budget keeps for their wakes; object units are the geometry
// claim's (residencyGeometryClaim).
uint64_t largestUnitsLinear(const ActorResidency& R) {
    uint64_t largest[ActorResidency::kMaxUnits]{};int listed=0;
    for(int u=0;u<R.count;++u) {
        const ResidencyUnitState& unit=R.units[u];if(unit.object)continue;
        const uint64_t bytes=wakeLinear(unit);
        int at=listed++;while(at>0 && largest[at-1]<bytes){largest[at]=largest[at-1];--at;} // descending
        largest[at]=bytes;
    }
    uint64_t total=0;const int limit=R.whole_map?listed:gameplay::actor_residency::maxAwake(R.map);
    for(int u=0;u<listed && u<limit;++u)total+=largest[u];
    return total;
}
}
uint32_t residencyLinearReserve(const Actors* A) {
    const auto& R=A->residency;uint64_t held=0;
    for(int u=0;u<R.count;++u)if(!R.units[u].object && R.units[u].resident)held+=wakeLinear(R.units[u]);
    const uint64_t total=largestUnitsLinear(R);
    return uint32_t(total>held?total-held:0);
}
uint32_t residencyGeometryClaim(const Actors* A) {
    // From the state, not the distance: the load_radius/release_radius hysteresis of the state is the
    // claim's, so it cannot toggle at either radius. A sleeping unit's upload stays claimed until
    // releaseResidencyGpu frees it at the next beginFrame.
    const auto& R=A->residency;uint64_t bytes=0;
    for(int u=0;u<R.count;++u) {
        const ResidencyUnitState& unit=R.units[u];if(!unit.object)continue;
        bool held=unit.resident || u==R.waking;
        for(int p=0;p<R.pending_count && !held;++p)held=R.pending_gpu[p].data==&A->models[unit.model].data;
        if(held)bytes+=wakeLinear(unit);
    }
    return uint32_t(bytes);
}
uint32_t residencyObjectHeld(const Actors* A) {
    const auto& R=A->residency;uint64_t bytes=0;
    for(int u=0;u<R.count;++u)if(R.units[u].object && R.units[u].resident)bytes+=wakeLinear(R.units[u]);
    return uint32_t(bytes);
}

uint32_t residencySealedCredit(const Actors* A) {
    // What the reserve keeps less what character units hold: awake, waking (its blocks are taken), or
    // asleep with the upload the GPU may still draw (freed at the next beginFrame).
    const auto& R=A->residency;
    if(!R.sealed)return 0;
    uint64_t held=0;
    for(int u=0;u<R.count;++u) {
        const ResidencyUnitState& unit=R.units[u];if(unit.object)continue;
        bool holds=unit.resident || u==R.waking;
        for(int p=0;p<R.pending_count && !holds;++p)holds=R.pending_gpu[p].data==&A->models[unit.model].data;
        if(holds)held+=wakeLinear(unit);
    }
    const uint64_t total=largestUnitsLinear(R);
    return uint32_t(total>held?total-held:0);
}

void releaseResidencyGpu(Actors* A,Renderer* r) {
    auto& R=A->residency;
    for(int p=0;p<R.pending_count;++p){r->freeCharacter(&R.pending_gpu[p]);R.pending_gpu[p]=CharacterGpu();}
    R.pending_count=0;
}

void shutdownActorResidency(Actors* A,Renderer* r) {
    releaseResidencyGpu(A,r);
    A->residency.reset();
}
} // namespace ds::runtime
