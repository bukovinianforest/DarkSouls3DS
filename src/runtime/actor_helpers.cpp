#include "actor_integration.h"
#include "source_boss.h"
#include "app/app_platform.h"
#include "gameplay/events/boss_requests.h"
#include "gameplay/core/player_collision_layers.h"
namespace ds::runtime {
using namespace ds::app;

void logBurgActorMemory(const Actors& actors,const char* stage) {
    bool burg=false,firelink=false,oscar=false,asylum_return=false;
    for(int i=0;i<actors.actor_count;++i) {
        burg|=burg_encounter::byKey(actors.actors[i].progression_key)!=nullptr;
        firelink|=firelink_encounter::byKey(actors.actors[i].progression_key)!=nullptr;
        oscar|=sourceHumanoid(actors.actors[i].progression_key);
        asylum_return|=asylum_return_source::byKey(actors.actors[i].progression_key)!=nullptr;
    }
    if(!burg && !firelink && !oscar && !asylum_return)return;
    const char* map=burg?"Burg":firelink?"Firelink":asylum_return?"Asylum-return":"Asylum-Oscar";
    uint32_t data=0,gpu=0;for(int i=0;i<actors.model_count;++i){data+=actors.models[i].data.size;gpu+=actors.models[i].gpu.gpu_bytes;}
    logf("%s resource stage=%s models=%d actors=%d data=%lu gpu=%lu lua=%lu heap=%lu linear_free=%lu vram_free=%lu lua_gc_threshold=%lu",
        map,stage,actors.model_count,actors.actor_count,(unsigned long)data,(unsigned long)gpu,
        (unsigned long)actors.original_ai.memoryBytes(),(unsigned long)mallinfo().uordblks,
        (unsigned long)linearSpaceFree(),(unsigned long)vramSpaceFree(),(unsigned long)actors.original_ai.collectionThresholdBytes());
    const auto animation=actors.anim.memory();
    logf("%s AI roster storage stage=%s bytes=%lu capacity=%d",map,stage,
         (unsigned long)actors.original_ai.actorStorageBytes(),burg?kResidentEnemyAi+1:24);
    logf("%s ownership stage=%s actors_fixed=%lu char_registry=%lu anim_registry=%lu anim_events=%lu skeleton=%lu boundaries=%lu poses=%lu scratch=%lu anim_models=%lu anim_instances=%lu",
        map,stage,(unsigned long)sizeof(Actors),(unsigned long)actors.world.memoryBytes(),
        (unsigned long)animation.registry_bytes,(unsigned long)animation.event_bytes,(unsigned long)animation.skeleton_bytes,
        (unsigned long)animation.boundary_bytes,(unsigned long)animation.pose_bytes,(unsigned long)animation.scratch_bytes,
        (unsigned long)animation.models,(unsigned long)animation.instances);
}

float asylumHollowHp(uint32_t entity_id) {
    if(const auto* v=sourceNpcVariant(entity_id))return v->hp;
    if (const auto* profile = asylum_source::firstVisitHollow(entity_id)) return profile->hp;
    switch (entity_id) {
        case 1810201: case 1810202: case 1810203: case 1810204: return 53.0f;
        default: return 100.0f;
    }
}

HollowAiSettings asylumHollowAiSettings(uint32_t entity_id) {
    HollowAiSettings settings; // reaction / loss policy remains a documented gameplay approximation
    settings.seed=entity_id;
    if(const auto* v=sourceNpcVariant(entity_id)) {
        if(v->goal==250000 || v->goal==254000 || v->goal==254001 || v->goal==254002)settings.melee=HollowMeleePolicy::Sword;
        else if(v->goal==250004)settings.melee=HollowMeleePolicy::Passive;
        else if(v->goal==250001)settings.melee=HollowMeleePolicy::Torch;
        else if(v->goal==255001)settings.melee=HollowMeleePolicy::Heavy;
        settings.animation_offset=v->offset;
        settings.detection_range=v->eye;settings.field_of_view_degrees=v->fov;
        // The controller needs a positive cone; a blind enemy (NpcThinkParam eye_dist 0) sees nothing beyond 1 cm.
        if(map_encounter::byKey(entity_id)) {
            settings.detection_range=std::fmax(v->eye,.01f);settings.field_of_view_degrees=std::fmax(v->fov,.01f);
        }
        if(v->goal==255002 || v->goal==255006 || v->goal==254002 || map_encounter::byKey(entity_id)) {
            // Source projectile families use their recorded eye distance and
            // vertical cone, including the Burg firebomb roofs. So does every enemy of a
            // converted map (NpcThinkParam eye_angX): one of Capra's dogs waits 5.5 m above the yard.
            settings.vertical_range=settings.detection_range;
        }
        if(v->goal==255002 || v->goal==255006) {
            settings.ranged=true;
            // Source tower crossbowmen must perceive the walkway below. The
            // source vertical eye cone is checked in updateHollowAi as well.
            settings.attack_range=settings.approach_range=v->eye;
        }
    }
    if (const auto* profile = asylum_source::firstVisitHollow(entity_id)) {
        settings.detection_range = profile->eye_distance;
        settings.field_of_view_degrees = profile->fov;
        if (profile->npc == 250021) {
            settings.ranged=true;
            settings.attack_range=profile->eye_distance;settings.approach_range=profile->eye_distance;
            settings.vertical_range=8; // existing port vertical sight policy, not native GetDist
        }
    }
    return settings;
}

bool arrowWindow(const CharacterData& c,int anim,float* time,int* dummy) {
    if(anim<0 || uint32_t(anim)>=c.anim_count)return false;
    const auto* behavior=findAttack(c,300);
    if(!behavior||behavior->ref_type!=dsf::kAttackRefBullet||behavior->ref_id!=25000)return false;
    const auto& a=c.anims[anim];const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(anim));
    for(uint32_t i=0;events && i<a.event_count;++i) {
        const auto& e=events[i];if(e.type!=2||e.param_size<12)continue;
        int32_t ref,judge;memcpy(&ref,e.params,4);memcpy(&judge,e.params+8,4);
        if(judge!=300)continue;
        for(uint32_t d=0;d<c.dummy_count;++d)if(c.dummies[d].ref_id==ref){*time=e.start;*dummy=int(d);return true;}
    }
    return false;
}

void bindSourceRows(const Actor& a) {
    SourceRows r;
    const uint32_t key=r.key=a.progression_key;
    r.revision=map_encounter::g_revision;
    r.encounter=sourceEncounter(key);r.poise=sourcePoiseEncounter(key);r.variant=sourceNpcVariant(key);
    r.ear=r.variant?listener(r.variant->think):nullptr;
    r.nose=r.variant?noseReach(r.variant->think):0.f;
    r.hp=asylumHollowHp(key);
    r.roster=map_encounter::byKey(key)!=nullptr;r.humanoid=sourceHumanoid(key);
    a.rows=r;
}

uint32_t actorAnimationId(const Actor& actor,const CharacterData& data,uint32_t base) {
    if(actor.kneels) {
        namespace ev=gameplay::events;
        if(base==kTargetLightFlinch)return ~0u;              // taken without a flinch
        base=base==kTargetIdleClip?ev::kKneel:base==kTargetHeavyFlinch?ev::kKneelStruck:base==kTargetDeathClip?ev::kKneelDeath:base;
    }
    const SourceRows& rows=sourceRows(actor);
    if(rows.humanoid && base==kTargetDeathClip)return 6065;
    const auto* v=rows.variant;
    return setClip(data,actor.variant_offset!=~0u?actor.variant_offset:v?v->offset:0,base);
}

void EnemyAiRuntime::routeNext(uint32_t roll) {
    const int count=route->count;
    if(count<2)return;
    if(route->order==2) {route_at=uint8_t((route_at+1+roll%uint32_t(count-1))%count);return;}
    if(route->order==1) {
        if(route_at+1>=count)route_back=true;else if(!route_at)route_back=false;
        route_at=uint8_t(route_back?route_at-1:route_at+1);return;
    }
    route_at=uint8_t((route_at+1)%count);
}
bool syncNpcVariant(Actors* actors,EnemyAiRuntime& ai) {
    const auto* mode=ai.variant_action.mode();
    if(!mode || ai.actor<0 || ai.actor>=actors->actor_count)return false;
    auto& actor=actors->actors[ai.actor];const auto& data=actors->models[actor.model].data;
    const uint32_t mask=(data.instances[actor.instance].reserved&~255u)|mode->draw_mask;
    if(!actors->world.setDisplayMask(actor.ch,mask))return false;
    actor.variant_offset=mode->animation_offset;actor.ranged=mode->ranged;
    actor.blade=mode->ranged?-1:npcBlade(data,mask);
    ai.use_tae_attack_driver=!mode->ranged && actor.can_attack;
    ai.controller.setSourceAnimationFamily(mode->animation_offset,mode->ranged);
    return true;
}

uint32_t setClip(const CharacterData& data,uint32_t offset,uint32_t base) {
    return offset && animationIndex(data,offset+base)>=0?offset+base:base;
}
bool AnimationSets::wear(uint32_t effect,uint32_t own) {
    const auto* row=set(effect);
    if(effect && !row)return false;
    stance=effect;variant_offset=row?row->offset:own;
    return true;
}
void AnimationSets::reset(uint32_t key,uint32_t own) {
    stances=gameplay::map_encounter::stances(key,&stance_count);
    stance_clip=-1;
    uint32_t first=0;
    for(uint32_t i=0;i<stance_count;++i)if(stances[i].flags&dsf::kStanceInitial)first=stances[i].effect;
    if(stances)wear(first,own);
}
AnimationSets::Passed AnimationSets::read(const CharacterData& data,int clip,float time) {
    Passed out;
    if(clip<0 || uint32_t(clip)>=data.anim_count)return out;
    const float from=clip==stance_clip && time>=stance_time?stance_time:-1;
    stance_clip=clip;stance_time=time;
    const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(clip));
    for(uint32_t i=0;events && i<data.anims[clip].event_count;++i) {
        const auto& e=events[i];
        if(e.start<=from || e.start>time)continue;
        if((e.type==66 || e.type==67 || e.type==302 || e.type==401) && e.param_size>=4) {
            uint32_t effect;std::memcpy(&effect,e.params,4);
            if(set(effect))out.effect=effect;
        } else if(e.type==233 && e.param_size>=8) {
            out.parts=0;
            for(unsigned bit=0;bit<8;++bit)if(e.params[bit])out.parts|=1<<bit;
        }
    }
    return out;
}

bool setStance(Actors* A,Actor& a,uint32_t effect) {
    const auto* npc=sourceNpcVariant(a.progression_key);
    if(!npc || !a.wear(effect,npc->offset))return false;
    const uint32_t offset=a.variant_offset;
    if(const int ai=enemyAiForActor(A,int(&a-A->actors));ai>=0) {
        uint32_t clips[15]{};
        for(uint32_t k=0;k<15;++k) {
            const uint32_t clip=actorAnimationId(a,A->models[a.model].data,3000+k);
            for(int own=0;own<a.attack_count;++own)if(a.attack_clips[own]==clip)clips[k]=clip;
        }
        A->enemy_ai[ai].controller.setSourceClips(offset,clips);
    }
    return true;
}
void resetStance(Actors* A,Actor& a) {
    const auto* npc=sourceNpcVariant(a.progression_key);
    a.reset(a.progression_key,npc?npc->offset:0);
    if(a.stances)setStance(A,a,a.stance);
}
void updateStance(Actors* A,Actor& a) {
    if(!a.stances || a.dormant || !a.visit_enabled)return;
    const CharacterData& data=A->models[a.model].data;
    const AnimHandle h=A->world.animation(a.ch);
    const int clip=A->anim.clip(h);
    const auto passed=a.read(data,clip,A->anim.time(h));
    if(passed.effect && passed.effect!=a.stance && setStance(A,a,passed.effect))
        logf("enemy stance entity=%lu effect=%lu offset=%lu clip=%lu",(unsigned long)a.progression_key,
             (unsigned long)passed.effect,(unsigned long)a.variant_offset,(unsigned long)data.anims[clip].id);
    if(passed.parts>=0)A->world.setDisplayMask(a.ch,(data.instances[a.instance].reserved&~255u)|uint32_t(passed.parts));
}
void updateWetStance(Actors* A,Actor& a,const Vec3& feet,const CollisionQuery& collision) {
    const dsf::EncounterStance* row=nullptr;
    for(uint32_t i=0;i<a.stance_count;++i)if(a.stances[i].flags&dsf::kStanceWet)row=&a.stances[i];
    if(!row || !collision.world())return;
    CollisionFilter solid;solid.user=const_cast<CollisionData*>(collision.world()->data()); // a floor somebody can stand on
    solid.accept=[](uint32_t triangle,void* user) {
        const auto& c=*static_cast<const CollisionData*>(user);
        return PlayerCollisionLayers::solidForPlayer(dsf::collPartSourceFilter(c.parts[c.triangles[triangle].part].flags));
    };
    CollisionHit hit;
    const bool found=collision.raycast(feet+Vec3(0,.5f,0),Vec3(0,-1,0),1.3f,solid,&hit);
    const unsigned material=found?hit.surface.material%100u:0;
    const bool wet=material>=19 && material<=23;            // native 0x408430: water, slime and swamp
    if(wet==(a.stance==row->effect) || !setStance(A,a,wet?row->effect:0))return;
    logf("enemy stance entity=%lu floor=%u offset=%lu",(unsigned long)a.progression_key,material,(unsigned long)a.variant_offset);
}
bool stanceFlag(const Actors* A,const Actor& a,int32_t flag) {
    if(!a.stances)return false;
    const AnimHandle h=A->world.animation(a.ch);const int clip=A->anim.clip(h);
    return clip>=0 && gameplay::sourceActionFlag(A->models[a.model].data,unsigned(clip),A->anim.time(h),flag);
}

uint32_t actorIdleAnimationId(const Actor& actor,const CharacterData& data,bool resting) {
    const auto* source=sourceRows(actor).variant;
    if(resting && actor.standby>=0 && animationIndex(data,uint32_t(actor.standby))>=0)return uint32_t(actor.standby);
    if(resting && actor.standby==Actor::kSourceStandby && source && source->idle_clip && animationIndex(data,source->idle_clip)>=0)
        return source->idle_clip;
    return actorAnimationId(actor,data,kTargetIdleClip);
}

const char* hitResultName(HitResult r) {
    switch (r) {
        case HitResult::Ignored: return "dodged";
        case HitResult::Blocked: return "blocked";
        case HitResult::GuardBroken: return "guard broken";
        case HitResult::Staggered: return "hit";
        case HitResult::Damaged: return "poise-hit";
        case HitResult::Killed: return "killed";
    }
    return "?";
}

int npcBlade(const CharacterData& c, uint32_t mask) {
    for (uint32_t k = 0; k < c.hit_volume_count; k++) {
        const uint32_t f = c.hit_volumes[k].flags;
        if (f == 0 || mask == 0 || (f <= 32 && ((mask >> (f - 1)) & 1u))) return int(k);
    }
    return -1;
}

int findEnemyAi(const Actors* a, int actor) {
    for (int i = 0; i < a->enemy_ai_count; i++)
        if (a->enemy_ai[i].actor == actor) return i;
    return -1;
}

const char* targetName(const Actors* A, int target) {
    if(target==kHellkiteLockId)return "Hellkite Drake";
    if(target==kTaurusLockId)return "Taurus Demon";
    if(gargoyleOfLock(target)>=0)return "Bell Gargoyle";
    if(const SourceBoss* b=sourceBossOfLock(A,target))return b->title;
    if (target == kAsylumBossLockId) return "Asylum Demon";
    return target >= 0 && target < A->actor_count ? A->world.name(A->actors[target].ch) : "?";
}

void observePlayerCombat(Actors* actors,uint32_t source_mask) {
    // Actual target events are delivered once to each independent source adapter.
    // Perception in the FSM still rejects unseen events; Lua owns its own odds/action.
    for(int i=0;i<actors->enemy_ai_count;++i) {
        auto& ai=actors->enemy_ai[i];
        if(ai.actor>=0 && ai.quarrel.foe==kPlayerHome && actors->actors[ai.actor].aliveForGameplay())ai.combat_events_pending|=source_mask;
    }
    actors->asylum_boss_controller.observePlayerCombat(source_mask);
    actors->taurus_controller.observePlayerCombat(source_mask);
    for(auto& g:actors->gargoyles)g.controller.observePlayerCombat(source_mask);
    for(int i=0;i<actors->boss_count;++i)if(actors->bosses[i].quarrel.foe==kPlayerHome)actors->bosses[i].controller.observePlayerCombat(source_mask);
}

} // namespace ds::runtime
