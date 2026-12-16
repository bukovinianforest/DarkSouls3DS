#include "actor_integration.h"
#include "hellkite_integration.h"
#include "gargoyle_integration.h"
#include "gameplay/combat/player_bombs.h"
#include "gameplay/combat/weapon_coating.h"
#include "gameplay/combat/context_source_tables.h"
#include "gameplay/props/breakable_source_tables.h"
#include "gameplay/progression/neutral_npc_state.h"
#include "gameplay/progression/solaire_state.h"
#include "gameplay/progression/player_status.h"
#include "app/app_platform.h"
#include "engine/collision/collision_geometry.h"
namespace ds::runtime {
using namespace ds::app;

// Read-only diagnosis of an observed source interval. Use the same segment
// kernel as CombatWorld; never extend the attack or move a receiving volume.
static void logBossContactGeometry(const Actors& a,const BossActor& boss,const char* kind,
                                  int swing,float time,const Vec3& low,const Vec3& high,float radius) {
    const BodyPart* bodies=nullptr;const auto count=boss.bodyParts(&bodies);
    float gap=1e9f;int nearest=-1;
    for(uint32_t i=0;i<count;++i) {
        Vec3 blade_point,body_point;
        const float d=std::sqrt(geom::closestSegSeg(low,high,bodies[i].a,bodies[i].b,&blade_point,&body_point))-radius-bodies[i].radius;
        if(d<gap){gap=d;nearest=int(i);}
    }
    const auto clip=boss.clipState();
    logf("player contact trace kind=%s swing=%d time=%.6f target=%d enabled=%u bodies=%lu/%lu nearest=%d gap=%.6f boss_clip=%lu boss_time=%.6f",
         kind,swing,time,boss.combatant(),unsigned(a.combat.enabled(boss.combatant())),(unsigned long)count,
         (unsigned long)a.combat.bodyPartCount(boss.combatant()),boss.bodyPartSource(nearest),gap,
         (unsigned long)clip.anim_id,clip.time);
    if(nearest>=0)logf("player contact geometry swing=%d blade=(%.5f %.5f %.5f)-(%.5f %.5f %.5f) radius=%.5f body=(%.5f %.5f %.5f)-(%.5f %.5f %.5f) radius=%.5f",
         swing,low.x,low.y,low.z,high.x,high.y,high.z,radius,bodies[nearest].a.x,bodies[nearest].a.y,bodies[nearest].a.z,
         bodies[nearest].b.x,bodies[nearest].b.y,bodies[nearest].b.z,bodies[nearest].radius);
}

bool attackWindow(const CharacterData& c, int anim, float* w0, float* w1) {
    const dsf::CharAnim& a = c.anims[anim];
    const dsf::TaeEvent* events = characterClipEvents(c, uint32_t(anim));
    bool found = false;
    for (uint32_t k = 0; events && k < a.event_count; k++) {
        const dsf::TaeEvent& e = events[k];
        if (e.type != 1) continue;
        *w0 = found && *w0 < e.start ? *w0 : e.start;
        *w1 = found && *w1 > e.end ? *w1 : e.end;
        found = true;
    }
    return found;
}

bool hasMappedAttackWindow(const CharacterData& c, int anim) {
    const dsf::CharAnim& a = c.anims[anim];
    const dsf::TaeEvent* events = characterClipEvents(c, uint32_t(anim));
    for (uint32_t k = 0; events && k < a.event_count; k++) {
        const dsf::TaeEvent& e = events[k];
        if (e.type != 1) continue;
        int32_t judge = -1;
        memcpy(&judge, e.params + 8, sizeof(judge));
        if (judge >= 0 && findAttack(c, uint32_t(judge))) return true;
    }
    return false;
}

int nearestTarget(const Actors* A, const Vec3& p, float* dist) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < A->actor_count; i++) {
        if (!A->actors[i].aliveForGameplay()) continue;
        CharTransform t;
        A->world.getTransform(A->actors[i].ch, &t);
        const float d = std::sqrt((t.position.x - p.x) * (t.position.x - p.x) + (t.position.z - p.z) * (t.position.z - p.z));
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    *dist = bd;
    return best;
}

bool actorActive(const Actors* A, int i) {
    const Actor& a = A->actors[i];
    if (!a.aliveForGameplay() || !A->world.valid(a.ch) || a.combat < 0 || !A->combat.enabled(a.combat) || !A->world.visible(a.ch)) return false;
    const uint32_t* g = A->models[a.model].data.instances[a.instance].draw_groups;
    return !A->use_view_groups || !(g[0] | g[1] | g[2] | g[3]) ||
           ((g[0] & A->view_groups[0]) | (g[1] & A->view_groups[1]) | (g[2] & A->view_groups[2]) |
            (g[3] & A->view_groups[3]));
}

Vec3 actorFeet(const Actors* A, int i) {
    if(i==kHellkiteLockId && A->hellkite_boss.active())return A->hellkite_boss.feet();
    if(i==kTaurusLockId && A->taurus_boss.active())return A->taurus_boss.feet();
    if(const int g=gargoyleOfLock(i);g>=0 && A->gargoyles[g].boss.active())return A->gargoyles[g].boss.feet();
    if (i == kAsylumBossLockId && A->asylum_boss_spawned) return A->asylum_boss.feet();
    if (i < 0 || i >= A->actor_count) return Vec3();
    CharTransform t;
    A->world.getTransform(A->actors[i].ch, &t);
    return t.position;
}

uint32_t lockCandidates(const Actors* A, LockCandidate* out, uint32_t max) {
    uint32_t n = 0;
    for (int i = 0; i < A->actor_count && n < max; i++)
        if (actorActive(A, i)) out[n++] = LockCandidate{i, actorFeet(A, i),lockIdentity(A,i)};
    if (n < max && A->asylum_boss_spawned && A->asylum_boss_controller.healthBarVisible() &&
        A->world.visible(A->asylum_boss.handle()) && A->asylum_boss_controller.hp() > 0.0f)
        out[n++] = LockCandidate{kAsylumBossLockId, A->asylum_boss.feet(),lockIdentity(A,kAsylumBossLockId)};
    if(n<max && A->taurus_hud && A->taurus_controller.hp()>0)out[n++]={kTaurusLockId,A->taurus_boss.feet(),lockIdentity(A,kTaurusLockId)};
    for(int g=0;g<2;++g)if(n<max && lockState(A,kGargoyleLockId+g)==LockTargetState::Active)
        out[n++]={kGargoyleLockId+g,A->gargoyles[g].boss.feet(),lockIdentity(A,kGargoyleLockId+g)};
    if(n<max && A->hellkite_boss.active() && A->hellkite_battle.alive() && A->world.visible(A->hellkite_actor))
        out[n++]={kHellkiteLockId,A->hellkite_boss.feet(),lockIdentity(A,kHellkiteLockId)};
    return n;
}

uint32_t lockIdentity(const Actors* A,int i) {
    const int gargoyle=gargoyleOfLock(i);
    const CharHandle handle=gargoyle>=0?A->gargoyles[gargoyle].boss.handle():
        i==kHellkiteLockId?A->hellkite_actor:i==kTaurusLockId?A->taurus_boss.handle():
        i==kAsylumBossLockId?A->asylum_boss.handle():
        i>=0 && i<A->actor_count?A->actors[i].ch:CharHandle{};
    return A->world.valid(handle)?handle.id:0;
}

LockTargetState lockState(const Actors* A, int i) {
    if(i==kHellkiteLockId)return !A->hellkite_boss.active() || !A->world.visible(A->hellkite_actor)?LockTargetState::Inactive:
        A->hellkite_battle.alive()?LockTargetState::Active:LockTargetState::Dead;
    if(i==kTaurusLockId)return !A->taurus_hud?LockTargetState::Inactive:A->taurus_controller.hp()<=0?LockTargetState::Dead:LockTargetState::Active;
    if(const int g=gargoyleOfLock(i);g>=0) {
        // Lockable while its boss bar is up (EnableBossHealthBar), like Taurus.
        const auto& b=A->gargoyles[g];
        if(!b.boss.active() || !A->world.visible(b.boss.handle()) || !A->gargoyle_encounter.bar(unsigned(g)))
            return LockTargetState::Inactive;
        return b.controller.hp()<=0?LockTargetState::Dead:LockTargetState::Active;
    }
    if (i == kAsylumBossLockId)
        return !A->asylum_boss_spawned || !A->asylum_boss_controller.healthBarVisible()
                   ? LockTargetState::Inactive
                   : A->asylum_boss_controller.hp() <= 0.0f ? LockTargetState::Dead : LockTargetState::Active;
    if (i < 0 || i >= A->actor_count) return LockTargetState::Inactive;
    if (A->actors[i].dead) return LockTargetState::Dead;
    return actorActive(A, i) ? LockTargetState::Active : LockTargetState::Inactive;
}

int playerWeaponBlade(const CharacterData& c,uint32_t weapon) {
    const auto* e=supportedEquipment(weapon);
    if(!supportedMelee(e))return -1;
    char name[16];snprintf(name,sizeof(name),"WP_A_%04u",unsigned(e->model));
    for(uint32_t i=0;i<c.hit_volume_count;++i)
        if(!strcmp(c.hit_volumes[i].name,name) && c.hit_volumes[i].bone<c.bone_count)return int(i);
    return -1;
}

uint8_t weaponPackGroup(uint32_t item) {
    // The generated row names the class pack that holds the item's clips (0: c0000, e.g. shields, bow).
    const auto* e=supportedEquipment(item);
    return e?e->pack_group:0;
}

void requestPlayerWeaponPacks(Actors* A,const ProgressionState& progression) {
    if(A->weapon_packs_active)A->weapon_packs.want(weaponPackGroup(progression.weapon()),weaponPackGroup(progression.shield()));
}

const char* playerWeaponRefusal(const Actors* A,uint32_t weapon) {
    const uint8_t group=weaponPackGroup(weapon);
    if(!group || !A->weapon_packs_active)return nullptr;
    if(!A->weapon_packs.ready(group))return A->weapon_packs.outOfMemory(group)?"weapon-pack-memory":"weapon-pack-loading";
    if(A->weapon_class_missing[group>>3]>>(group&7)&1u)return "weapon-pack-clips";
    const auto* e=supportedEquipment(weapon);const CharacterData* pack=A->weapon_packs.pack(group);
    if(e && e->pack_bit!=combat_source::kNoPackBit && (!pack || !packWeaponPresent(*pack,playerView(A),weapon)))
        return "weapon-pack-item";
    return nullptr;
}

bool playerEquipmentPresent(const CharacterData& c,uint32_t item,bool left) {
    if(!item)return true;
    const auto* e=supportedEquipment(item);
    // A pack item's display_bit is kNoDisplayBit: never compared with a c0000 material selector.
    if(!e || (left?!leftHandItem(e):e->left) || e->display_bit>=64 || e->pack_bit!=combat_source::kNoPackBit)return false;
    bool material=false;
    for(uint32_t i=0;i<c.material_count;++i)material|=c.materials[i].reserved==e->display_bit+1;
    return material && (!supportedMelee(e) || playerWeaponBlade(c,item)>=0);
}

bool playerEquipmentPresent(const Actors* A,uint32_t item,bool left) {
    if(!item)return true;
    const auto* e=supportedEquipment(item);
    if(!e || (left?!leftHandItem(e):e->left))return false;   // left: shields and leftHandEquipable weapons
    if(e->pack_bit==combat_source::kNoPackBit)return playerEquipmentPresent(playerView(A),item,left);
    const uint8_t group=e->pack_group;
    if(!group || !A->weapon_packs_active || (A->weapon_packs.failed(group) && !A->weapon_packs.outOfMemory(group)))return false;
    const CharacterData* pack=A->weapon_packs.pack(group);
    return !pack || packWeaponPresent(*pack,playerView(A),item);  // not in the view yet: it loads after equip
}

int bindPlayerEvades(Actors* A,CharacterController& player,const SourceActionInputs& inputs,unsigned weight_class) {
    const CharacterData& c=playerView(A);
    CharacterController::EvadeClip evade[CharacterController::kMaxEvadeClips];
    int count=0;
    const combat_source::RollClass* source_class=nullptr;
    for(const auto& r:combat_source::kRollClasses)if(r.weight_class==weight_class)source_class=&r;
    if(!source_class){logf("player roll class unavailable class=%u",weight_class);return player.setEvadeClips(nullptr,0);}
    for(uint32_t id:source_class->clips) {
        const int ai=animationIndex(c,id);Vec3 total;
        if(ai<0 || !rootMotionDelta(c,uint32_t(ai),0,c.anims[ai].duration,&total))continue;
        const float len=std::sqrt(total.x*total.x+total.z*total.z);
        if(len<.05f)continue;
        auto& e=evade[count++];e.clip_id=id;e.duration=c.anims[ai].duration;
        if(!strcmp(A->models[A->player_model].name,"c0000")) {
            e.source_stamina=true;e.stamina_cost=player_source::kRollStaminaCost;
            e.minimum_stamina=player_source::kRollMinimumStamina;
        }
        CharacterController::ActionClip gates;gates.duration=e.duration;
        if(sourceActionWindows(c,unsigned(ai),&gates,inputs)) {
            e.source_windows=true;e.window_count=gates.window_count;
            for(unsigned k=0;k<gates.window_count;++k)e.windows[k]=gates.windows[k];
            e.stamina=gates.stamina;
        }
        e.direction=std::atan2(total.x,total.z);e.count=e.kMaxSamples;
        for(int k=0;k<e.count;++k) {
            Vec3 d;rootMotionDelta(c,uint32_t(ai),0,e.duration*float(k)/float(e.count-1),&d);
            e.distance[k]=(d.x*total.x+d.z*total.z)/len;
        }
    }
    const int bound=player.setEvadeClips(evade,count);
    logf("player roll source class=%u MoveParam=%lu clips=%u/%u/%u/%u bound=%d",weight_class,
         (unsigned long)source_class->move_param,(unsigned)source_class->clips[0],(unsigned)source_class->clips[1],
         (unsigned)source_class->clips[2],(unsigned)source_class->clips[3],bound);
    return bound;
}

void bindPlayerReactionWindows(Actors* A,CharacterController& player,const SourceActionInputs& inputs,uint32_t shield) {
    const CharacterData& c=playerView(A);
    for(uint32_t id:{110u,2000u}) {
        const int ai=animationIndex(c,id);CharacterController::ActionClip reaction;
        const bool bound=ai>=0 && actionClip(c,id,&reaction) &&
            sourceActionWindows(c,unsigned(ai),&reaction,inputs,true) &&
            player.setReactionClip(id==110?HitResult::GuardBroken:HitResult::Staggered,reaction);
        logf("player reaction source clip=%lu gates_bound=%u",(unsigned long)id,unsigned(bound));
    }
    const auto* equipment=supportedEquipment(shield);
    const unsigned motion=equipment ? equipment->guard_motion : 0;
    for(unsigned level:{1u,3u,4u}) {
        const uint32_t id=(level==1?140u:level==3?141u:142u)+motion*5;
        const int ai=animationIndex(c,id);CharacterController::ActionClip reaction;
        const bool bound=ai>=0 && actionClip(c,id,&reaction) &&
            sourceActionWindows(c,unsigned(ai),&reaction,inputs,true) && player.setGuardReactionClip(level,reaction);
        logf("player guard source action=%u clip=%lu bound=%u",level,(unsigned long)id,unsigned(bound));
    }
    CharacterController::ActionClip raise,loop;
    const uint32_t raise_id=100+motion*2,loop_id=1+motion*2;
    const int ri=animationIndex(c,raise_id),li=animationIndex(c,loop_id);
    const bool stamina_bound=ri>=0 && li>=0 && actionClip(c,raise_id,&raise) && actionClip(c,loop_id,&loop) &&
        sourceActionWindows(c,unsigned(ri),&raise,inputs,true) && sourceActionWindows(c,unsigned(li),&loop,inputs,true) &&
        player.setGuardStaminaClips(raise,loop);
    logf("player guard TAE0/3+TAE225 raise=%lu loop=%lu bound=%u",(unsigned long)raise_id,(unsigned long)loop_id,unsigned(stamina_bound));
}

// Task 10b: a clip whose TAE1 events carry more than one BehaviorJudgeID is swept one hit at a time
// (PlayerHitSequence): hit 0's judge first, and hit 1's when kPlayerMotions has a hit-1 row whose
// events all start after hit 0's end (else hit 1 is an unshipped area hit and is never swept). w0/w1
// become the swept hits' window. A single-judge clip returns the default (judge -1) and leaves w0/w1.
static PlayerHitSequence playerHits(const CharacterData& c,int anim,uint32_t weapon,uint32_t id,const CharacterStats& stats,
                                    bool two,float* w0,float* w1,EquippedAttack* second) {
    PlayerHitSequence hits;*second=EquippedAttack();
    const auto* first=playerMotionRow(weapon,id,0);
    float a0=0,a1=0;bool other=false;
    if(!first || !judgeAttackWindow(c,anim,int32_t(first->judge),&a0,&a1,&other) || !other)return hits;
    hits.judge=int32_t(first->judge);*w0=a0;*w1=a1;
    const auto* row=playerMotionRow(weapon,id,1);
    float b0=0,b1=0;
    if(!row || !judgeAttackWindow(c,anim,int32_t(row->judge),&b0,&b1) || b0<a1)return hits;
    const auto attack=equippedKnightAttack(weapon,id,stats,two,1);
    if(!attack.supported)return hits;
    hits.second_judge=int32_t(row->judge);hits.second_start=b0;*w1=b1;*second=attack;
    return hits;
}

bool startPlayerAttack(Actors* A, CharacterController* player, uint32_t weapon, bool heavy, float yaw,uint32_t shield,const CharacterStats& stats,uint32_t context) {
    A->player_admission=nullptr;
    const bool switch_tail=A->player_hands && A->player_hands->running() &&
        (A->player_hands->activeClip()==30 || A->player_hands->activeClip()==86) &&
        player->canTransition(CharacterController::ActionClip::Attack);
    if(A->player_hands && A->player_hands->running() && !switch_tail)return false;
    const uint32_t switch_clip=switch_tail?A->player_hands->activeClip():0;
    const bool two=switch_tail?switch_clip==30:A->player_hands && A->player_hands->mode()==HumanoidWeaponMode::RightTwoHand;
    if(context && context!=3100 && context!=3600)return false;
    if(context && !player->grounded())return false;
    const bool falling=!player->grounded() && !heavy && !context;
    auto admission=[&](const char* reason,bool accepted=false){
        // Repeated waiting on the same closed cancel window must not consume
        // the bounded admission budget before the exhausted-SP negative case.
        if(context && A->combat_log && (accepted || std::strcmp(reason,"source-action-state-or-window")) && A->moveset_admission_records++<96)
            logf("moveset admission context=%lu accepted=%u reason=%s state=%u clip=%lu t=%.6f grounded=%u HP=%.6f SP=%.6f hand=%u",
                (unsigned long)context,unsigned(accepted),reason,unsigned(player->state()),(unsigned long)player->actionClipId(),
                player->actionClipTime(),unsigned(player->grounded()),player->health(),player->stamina(),unsigned(two));
        if(falling && A->combat_log && A->falling_admission_records<32){++A->falling_admission_records;const auto p=player->position();
            logf("falling R1 admission sequence=%lu accepted=%u reason=%s state=%u clip=%lu t=%.6f grounded=%u vy=%.6f HP=%.6f SP=%.6f player=(%.7f %.7f %.7f)",
                (unsigned long)A->falling_admission_records,unsigned(accepted),reason,unsigned(player->state()),
                (unsigned long)player->actionClipId(),player->actionClipTime(),unsigned(player->grounded()),player->verticalVelocity(),
                player->health(),player->stamina(),p.x,p.y,p.z);}
        A->player_admission=accepted?nullptr:reason;
        return accepted;
    };
    if (A->player_model < 0 || A->player_combat < 0) return admission("actor-binding");
    // A class change refuses attacks until the new class's pack is in the view (owner decision).
    if(const char* refusal=playerWeaponRefusal(A,weapon))return admission(refusal);
    const CharacterData& c = playerView(A);
    const int blade=playerWeaponBlade(c,weapon);
    if(blade<0)return admission("weapon-dummy");
    const uint32_t cur = player->actionClipId();
    const bool continuation=cur!=0 && player->canChain() && equippedKnightAttack(weapon,cur,stats,two).supported;
    bool backstep=false;for(uint32_t step:context_source::kBacksteps)backstep|=cur==step;
    const bool contextual=!heavy && !falling && ((backstep && cur!=696 && player->canChain()) ||
        (player->state()==CharacterState::Rolling && (A->player_loadout?equippedWeightClass(*A->player_loadout):equippedWeightClass(weapon,shield,stats))!=4 &&
         player->canTransition(CharacterController::ActionClip::Attack)) || player->running());
    const auto* source_weapon=supportedEquipment(weapon);
    if(!supportedMelee(source_weapon))return admission("weapon-family");
    const uint32_t family=source_weapon->motion*10000u+(two?4000u:3000u);
    const uint32_t id = context ? family+(context-3000) : falling ? family+800 : contextual ? family+(player->state()==CharacterState::Rolling?900:500) :
        equippedKnightAttackClip(weapon,heavy,cur,player->canChain(),two);
    const auto* kick=moveset_source::kick(id);
    const int ai = animationIndex(c, id);
    CharacterController::ActionClip clip;
    float w0 = 0, w1 = 0;
    if (ai < 0 || (!kick && !attackWindow(c, ai, &w0, &w1)) || !actionClip(c, id, &clip)) return admission("startup-animation-or-TAE");
    int body_dummy=-1;
    if(kick){
        for(uint32_t i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==int(kick->dummy))body_dummy=int(i);
        if(body_dummy<0)return admission("source-body-dummy");
        w0=kick->start;w1=kick->end;
        bool binding=false;const auto& motion=c.anims[ai];const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(ai));
        for(uint32_t i=0;events && i<motion.event_count;++i){const auto& e=events[i];int32_t q[3]{};
            if(e.type!=307 || e.param_size<12)continue;std::memcpy(q,e.params,sizeof(q));
            binding|=q[0]==0 && q[1]==8 && q[2]==(two?420:410) && e.start==w0 && e.end==w1;}
        if(!binding)return admission("kick-TAE307-binding");
    }
    // Separate source flags govern RH chaining, movement, LH guard and dodge.
    // Do not derive any of them from the end of the damaging volume.
    if(!sourceActionWindows(c,unsigned(ai),&clip,(A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(weapon,shield,stats)),falling))return admission("startup-action-windows");
    const EquippedAttack equipment=equippedKnightAttack(weapon,id,stats,two);
    if(!equipment.supported)return admission("equipment-source-binding");
    EquippedAttack second;
    const PlayerHitSequence hits=kick?PlayerHitSequence():playerHits(c,ai,weapon,id,stats,two,&w0,&w1,&second);
    // One stamina charge per swing: a two-hit clip pays both behaviours at admission (port policy;
    // every shipped hit 1 costs 0 SP, BehaviorParam_PC stamina).
    clip.stamina_cost=hits.multi()?equipment.stamina+second.stamina:equipment.stamina;
    clip.source_stamina=true;
    if(falling) {
        CharacterController::ActionClip air,land;
        const uint32_t air_id=family+801,land_id=family+810;
        const int air_index=animationIndex(c,air_id),land_index=animationIndex(c,land_id);
        if(air_index<0 || land_index<0 || !actionClip(c,air_id,&air) || !actionClip(c,land_id,&land) ||
           !sourceActionWindows(c,unsigned(air_index),&air,(A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(weapon,shield,stats)),true) ||
           !sourceActionWindows(c,unsigned(land_index),&land,(A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(weapon,shield,stats))))return admission("air-or-landing-source-binding");
        air.count=land.count=0;air.stamina_cost=0;
        const auto landing=equippedKnightAttack(weapon,land_id,stats,two);if(!landing.supported)return admission("landing-equipment");
        land.stamina_cost=landing.stamina;land.source_stamina=true;
        if(!player->startFallingAction(clip,air,land,yaw))return admission(player->verticalVelocity()>0?"ascending":
            player->state()==CharacterState::Climbing?"climbing":player->health()<=0?"dead":"controller-state-or-clip-contract");
        admission("source-descending-action",true);
    } else if (!player->startAction(clip, player->position(), yaw)) return admission(player->stamina()<=0?"source-SP-exhausted":"source-action-state-or-window");
    if(context)admission("source-action-admitted",true);
    if(switch_tail)A->player_hands->exitAfterSourceCancel(switch_clip);
    // A source cancel gate admitted this NEW action. Release only the attacker's
    // old pair reservation before allocating its normal swing; the victim keeps
    // its own source recovery/invulnerability timeline.
    if(A->critical.active() && !A->critical.attacker_released) {
        A->combat.releasePair(A->critical.swing,A->critical.victim_combat,true,false);
        A->critical.attacker_released=true;
    }
    PlayerAttack& at = A->attack;
    A->combat.endSwing(at.swing);
    at = PlayerAttack();
    at.clip = id;at.falling=falling;at.weapon=weapon;at.stats=stats;at.two_hand=two;at.kick=kick!=nullptr;at.body_dummy=body_dummy;
    at.previous={0,player->position(),player->yaw()};
    at.blade = blade;
    at.window0 = w0;
    at.window1 = w1;
    at.damage=equipment.damage;at.source_physical=equipment.source_physical;at.attribute=equipment.attribute;
    at.stamina_damage=equipment.stamina_damage;at.unblockable=equipment.unblockable;
    at.legacy_damage=equipment.damage*kPlayerPhysicalScale;
    at.atk_obj=breakable_source::atkObjPc(equipment.attack);
    at.heavy = heavy;
    at.bullet=playerBullet(weapon,id);
    at.hits=hits;at.second=second;at.second_atk_obj=hits.multi()?breakable_source::atkObjPc(second.attack):0;
    at.swing = A->combat.beginSwing(A->player_combat);
    if (A->combat_log) {
        logf("player equipment attack weapon=%lu clip=%lu behavior=%lu AtkParam_Pc=%lu stamina=%.1f source_rating=%.2f continuation=%u",
             (unsigned long)weapon,(unsigned long)id,(unsigned long)equipment.behavior,(unsigned long)equipment.attack,
             equipment.stamina,equipment.damage,unsigned(continuation));
        float d;
        const int n = nearestTarget(A, player->position(), &d);
        CharTransform t;
        if (n >= 0) A->world.getTransform(A->actors[n].ch, &t);
        logf("attack a%lu start: swing %d, window %.2f-%.2f, player %.2f %.2f %.2f yaw %.2f, nearest %s at %.2f m (%.2f %.2f %.2f)",
             (unsigned long)id, at.swing, w0, w1, player->position().x, player->position().y, player->position().z, yaw,
             n >= 0 ? A->world.name(A->actors[n].ch) : "-", d, n >= 0 ? t.position.x : 0.0f, n >= 0 ? t.position.y : 0.0f,
             n >= 0 ? t.position.z : 0.0f);
    }
    return true;
}

// The left weapon's attack (ESD 1:55, KB gameplay_semantics 65/66): clip 5000 + the right weapon's
// wepmotionOneHandId from the left weapon's rows; stamina, cancel windows and damage as a right-hand
// light attack with that row; the blade is the weapon's HITV placed on L_Weapon (leftHandFrame).
bool startPlayerLeftAttack(Actors* A,CharacterController* player,uint32_t left,uint32_t right,float yaw,const CharacterStats& stats) {
    A->player_admission=nullptr;
    auto refuse=[&](const char* reason){A->player_admission=reason;return false;};
    if(A->player_hands && A->player_hands->running())return false;
    if(A->player_hands && A->player_hands->mode()==HumanoidWeaponMode::RightTwoHand)return refuse("two-hand");
    if(A->player_model<0 || A->player_combat<0 || !A->player_skin)return refuse("actor-binding");
    if(!leftHandWeapon(supportedEquipment(left)))return refuse("left-item");
    const uint32_t id=leftAttackClip(left,right);
    if(!id || A->left_hand_bone<0) {
        // No source row for this left/right pair (or no L_Weapon frame): nothing ships, logged once per equip.
        if(A->left_unsupported_item!=left) {
            A->left_unsupported_item=left;
            logf("player left attack refused reason=left-hand-unsupported left=%lu right=%lu frame=%d",
                 (unsigned long)left,(unsigned long)right,A->left_hand_bone);
        }
        return refuse("left-hand-unsupported");
    }
    if(const char* refusal=playerWeaponRefusal(A,left))return refuse(refusal);
    const CharacterData& c=playerView(A);
    const int blade=playerWeaponBlade(c,left);
    if(blade<0 || c.hit_volumes[blade].bone!=uint32_t(A->right_hand_bone))return refuse("weapon-dummy");
    const int ai=animationIndex(c,id);
    CharacterController::ActionClip clip;float w0=0,w1=0;
    if(ai<0 || !leftAttackWindow(c,ai,&w0,&w1) || !actionClip(c,id,&clip))return refuse("startup-animation-or-TAE");
    const auto inputs=A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(right,left,stats);
    if(!sourceActionWindows(c,unsigned(ai),&clip,inputs))return refuse("startup-action-windows");
    const EquippedAttack equipment=equippedKnightAttack(left,id,stats);
    if(!equipment.supported)return refuse("equipment-source-binding");
    clip.stamina_cost=equipment.stamina;clip.source_stamina=true;
    if(!player->startAction(clip,player->position(),yaw))
        return refuse(player->stamina()<=0?"source-SP-exhausted":"source-action-state-or-window");
    if(A->critical.active() && !A->critical.attacker_released) {
        A->combat.releasePair(A->critical.swing,A->critical.victim_combat,true,false);
        A->critical.attacker_released=true;
    }
    PlayerAttack& at=A->attack;
    A->combat.endSwing(at.swing);
    at=PlayerAttack();
    at.clip=id;at.weapon=left;at.stats=stats;at.left_hand=true;
    at.previous={0,player->position(),player->yaw()};
    at.blade=blade;at.window0=w0;at.window1=w1;
    at.damage=equipment.damage;at.source_physical=equipment.source_physical;at.attribute=equipment.attribute;
    at.stamina_damage=equipment.stamina_damage;at.unblockable=equipment.unblockable;
    at.legacy_damage=equipment.damage*kPlayerPhysicalScale;
    at.atk_obj=breakable_source::atkObjPc(equipment.attack);
    at.swing=A->combat.beginSwing(A->player_combat);
    if(A->combat_log)
        logf("player left attack weapon=%lu right=%lu clip=%lu behavior=%lu AtkParam_Pc=%lu stamina=%.1f source_rating=%.2f window=%.2f-%.2f swing=%d",
             (unsigned long)left,(unsigned long)right,(unsigned long)id,(unsigned long)equipment.behavior,
             (unsigned long)equipment.attack,equipment.stamina,equipment.damage,w0,w1,at.swing);
    return true;
}

bool updatePlayerAttack(Actors* A, const CharacterController& player) {
    PlayerAttack& at = A->attack;
    if(at.critical || at.parry)return false; // source TAE304 is owned by the paired transaction
    if (at.swing < 0) return false;
    if(at.falling && player.fallingAction() && player.actionClipId()!=at.clip) {
        const uint32_t id=player.actionClipId();const auto e=equippedKnightAttack(at.weapon,id,at.stats,at.two_hand);
        const auto& data=playerView(A);const int index=animationIndex(data,id);
        if(e.supported && index>=0 && attackWindow(data,index,&at.window0,&at.window1)) {
            at.clip=id;at.previous={0,player.position(),player.yaw()};at.feedback.cancel();
            at.source_physical=e.source_physical;at.damage=e.damage;at.legacy_damage=e.damage*kPlayerPhysicalScale;
            at.attribute=e.attribute;at.stamina_damage=e.stamina_damage;at.unblockable=e.unblockable;
            at.atk_obj=breakable_source::atkObjPc(e.attack);
            at.hits=playerHits(data,index,at.weapon,id,at.stats,at.two_hand,&at.window0,&at.window1,&at.second);
            at.second_atk_obj=at.hits.multi()?breakable_source::atkObjPc(at.second.attack):0;
            if(A->combat_log)logf("player falling phase clip=%lu swing=%d source_physical=%.3f",(unsigned long)id,at.swing,e.source_physical);
        }
    }
    if (player.state() != CharacterState::Acting || player.actionClipId() != at.clip) {
        at.feedback.cancel();
        A->combat.endSwing(at.swing);
        at.swing = -1;
        return false;
    }
    const CharacterData& c = playerView(A);
    const float t = A->player_time;
    const bool blade_valid=at.blade>=0 && uint32_t(at.blade)<c.hit_volume_count;
    if(!blade_valid || !A->player_skin || !A->combat.swingActive(at.swing))at.feedback.cancel();
    // Sample all crossed source hit intervals, not only the current display pose.
    // <=100 ms is the existing bounded frame interval; no catch-up outside a
    // current action and no late damage from an interrupted clip.
    const PlayerMeleeFrame now{t,player.position(),player.yaw()};
    if(at.falling && t<at.previous.time) {
        const auto& animation=c.anims[A->player_anim];
        const float span=animation.duration-at.previous.time+t;
        if(span>0 && span<=.1f) {
            const float u=(animation.duration-at.previous.time)/span;
            const PlayerMeleeFrame boundary{animation.duration,at.previous.feet+(now.feet-at.previous.feet)*u,
                at.previous.yaw+std::remainder(now.yaw-at.previous.yaw,6.283185307f)*u};
            sweepPlayerMeleeFrame(A->combat,at.swing,c,A->player_anim,at.blade,at.previous,boundary,A->scratch_model,A->player_skin,
                                  A->breakables,at.atk_obj,nullptr,-1,at.hits.judge);
            at.previous={0,boundary.feet,boundary.yaw};
        }
    }
    const auto* kick=at.kick?moveset_source::kick(at.clip):nullptr;
    PlayerMeleeSamples first_hit;
    if(!kick && at.hits.secondDue(t)) {
        // Task 10b: hit 0's events up to now on its own swing, then hit 1 on a fresh channel-0 swing
        // (beginSwing ends hit 0's); each hit strikes a target once, hit 1 may strike hit 0's targets.
        first_hit=sweepPlayerMeleeFrame(A->combat,at.swing,c,A->player_anim,at.blade,at.previous,now,A->scratch_model,A->player_skin,
                                        A->breakables,at.atk_obj,nullptr,-1,at.hits.judge);
        at.hits.first_swing=at.swing;at.hits.hit=1;at.hits.judge=at.hits.second_judge;
        at.swing=A->combat.beginSwing(A->player_combat);
        if(A->combat_log)logf("player attack second hit clip=%lu judge=%ld behavior=%lu AtkParam_Pc=%lu swing=%d first_swing=%d time=%.4f",
            (unsigned long)at.clip,(long)at.hits.judge,(unsigned long)at.second.behavior,(unsigned long)at.second.attack,
            at.swing,at.hits.first_swing,t);
    }
    auto sampled=kick?sweepPlayerBodyFrame(A->combat,at.swing,c,A->player_anim,at.body_dummy,kick->radius,
                        kick->start,kick->end,at.previous,now,A->scratch_model,A->player_skin,A->breakables,at.atk_obj):
                        sweepPlayerMeleeFrame(A->combat,at.swing,c,A->player_anim,at.blade,at.previous,now,A->scratch_model,A->player_skin,
                                              A->breakables,at.hits.hit?at.second_atk_obj:at.atk_obj,
                                              at.left_hand?&A->left_hand_frame:nullptr,A->left_hand_bone,at.hits.judge);
    if(first_hit.poses) {
        if(!sampled.poses){sampled.last_time=first_hit.last_time;sampled.last_a=first_hit.last_a;sampled.last_b=first_hit.last_b;sampled.radius=first_hit.radius;}
        sampled.hits+=first_hit.hits;sampled.poses+=first_hit.poses;
    }
    if(A->combat_log && sampled.poses && A->hellkite_boss.active() && A->moveset_volume_records<128) {
        ++A->moveset_volume_records;
        logBossContactGeometry(*A,A->hellkite_boss,"melee",at.swing,sampled.last_time,
                               sampled.last_a,sampled.last_b,sampled.radius);
    }
    if(kick && sampled.poses && A->combat_log && A->moveset_volume_records++<128)
        logf("kick source volume clip=%lu TAE307=8/%u dummy=5 t=%.7f point=(%.6f %.6f %.6f) radius=%.6f contacts=%lu swing=%d SP=%.6f",
            (unsigned long)at.clip,at.two_hand?420u:410u,sampled.last_time,sampled.last_a.x,sampled.last_a.y,sampled.last_a.z,
            sampled.radius,(unsigned long)sampled.hits,at.swing,player.stamina());
    if(at.falling && sampled.poses && A->combat_log && A->falling_contact_records<32){++A->falling_contact_records;
        const auto b=A->taurus_boss.feet();const auto p=player.position();
        logf("falling volume sequence=%lu clip=%lu t=%.7f poses=%lu hits=%lu swing=%d a=(%.7f %.7f %.7f) b=(%.7f %.7f %.7f) radius=%.7f player=(%.7f %.7f %.7f) boss=(%.7f %.7f %.7f) HP=%.7f boss_HP=%.7f",
            (unsigned long)A->falling_contact_records,(unsigned long)at.clip,sampled.last_time,(unsigned long)sampled.poses,
            (unsigned long)sampled.hits,at.swing,sampled.last_a.x,sampled.last_a.y,sampled.last_a.z,
            sampled.last_b.x,sampled.last_b.y,sampled.last_b.z,sampled.radius,p.x,p.y,p.z,b.x,b.y,b.z,player.health(),A->taurus_controller.hp());}
    bool bullet_pose=false;
    if(at.bullet && !at.bullet_fired && !at.bullet_due && at.previous.time<at.bullet->time && at.bullet->time<=t) {
        // Source TAE2 at its own time, not the frame time: dummy 1 in the slam pose.
        int dummy=-1;
        for(uint32_t i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==int(at.bullet->dummy))dummy=int(i);
        at.bullet_fired=true;bullet_pose=dummy>=0 && A->player_skin;
        at.bullet_due=bullet_pose && playerDummyAt(c,A->player_anim,dummy,at.bullet->time,at.previous,now,
                                                   A->scratch_model,A->player_skin,&at.bullet_origin,&at.bullet_yaw);
        if(!at.bullet_due)logf("player bullet clip=%lu TAE2 dummy=%u rejected: source dummy pose unavailable",
                               (unsigned long)at.clip,unsigned(at.bullet->dummy));
    }
    at.previous=now;
    if(sampled.poses)at.feedback.sample(sampled.last_time,at.window0,at.window1,sampled.hits);
    if(at.feedback.resolveMiss(t,at.window1)) {
        for(int n=0;n<A->enemy_ai_count;++n) {
            auto& ai=A->enemy_ai[n];
            if(ai.actor>=0 && ai.actor<A->actor_count && A->actors[ai.actor].aliveForGameplay())
                ai.combat_events_pending|=HollowPlayerMiss;
        }
        if(A->combat_log)logf("player attack swing=%d clip=%lu event=miss-window-complete time=%.3f",at.swing,(unsigned long)at.clip,t);
    }
    if(A->combat_log && sampled.hits)logf("player melee swing=%d clip=%lu source_interval_end=%.4f poses=%lu contacts=%lu",
        at.swing,(unsigned long)at.clip,t,(unsigned long)sampled.poses,(unsigned long)sampled.hits);
    return sampled.poses!=0 || bullet_pose;
}

void emitPlayerBullet(Actors* A,const CharacterController& player,const CollisionQuery& collision) {
    PlayerAttack& at=A->attack;
    if(!at.bullet_due)return;
    at.bullet_due=false;
    const auto* b=at.bullet;
    const EquippedAttack attack=equippedKnightBullet(at.weapon,at.clip,at.stats,at.two_hand);
    if(!b || !attack.supported || !collision.valid() || b->link_first+b->link_count>sizeof(combat_source::kBulletLinks)/sizeof(combat_source::kBulletLinks[0]))return;
    Vec3 origin=at.bullet_origin;
    const Vec3 chest=player.position()+Vec3(0,1.1f,0);
    CollisionHit obstruction;
    const auto& root=combat_source::kBulletLinks[b->link_first];
    // Line of sight, not a root-radius sweep: the slam holds dummy 1 about 9 cm above the
    // floor, closer than the 0.1 m root radius. Walkable ground in between (slope, stairs)
    // starts the wave where the blade meets it; a wall cancels the bullet.
    if(collision.raycast(chest,origin-chest,1,{},&obstruction)) {
        if(!(obstruction.surface.flags&1)) {
            logf("player bullet clip=%lu bullet=%lu: launch blocked between player and dummy %u at fraction=%.4f normal=(%.3f %.3f %.3f)",
                 (unsigned long)at.clip,(unsigned long)b->bullet,unsigned(b->dummy),obstruction.fraction,
                 obstruction.normal.x,obstruction.normal.y,obstruction.normal.z);
            return;
        }
        origin=obstruction.point+obstruction.normal*root.radius;
    }
    ProjectileSpec spec;
    spec.speed=spec.max_speed=spec.minimum_speed=root.speed;spec.range=root.range;
    spec.gravity=root.gravity;spec.far_gravity=root.far_gravity;
    spec.lifetime=root.life;spec.radius=root.radius;spec.source_bullet=b->bullet;
    spec.source_physical=attack.source_physical;spec.damage=spec.source_physical;
    spec.legacy_damage=spec.source_physical*kPlayerPhysicalScale;
    spec.stamina_damage=attack.stamina_damage;spec.attribute=attack.attribute;spec.unblockable=attack.unblockable;
    spec.source_attack=attack.attack;spec.source_poise=attack.poise_damage;spec.damage_level=attack.damage_level;
    spec.penetrate=root.penetrate;
    spec.chain_count=uint8_t(b->link_count-1);spec.chain=spec.chain_count?&combat_source::kBulletLinks[b->link_first+1]:nullptr;
    const Vec3 aim=forwardFromAngles(at.bullet_yaw,root.elevation*float(M_PI)/180);
    const bool spawned=A->projectiles.spawn(A->combat,A->player_combat,origin,aim,spec);
    if(spawned)observePlayerCombat(A,HollowTargetShot);
    logf("player bullet clip=%lu TAE2=%.6f dummy=%u behavior=%lu bullet=%lu links=%u attack=%lu spawned=%u AR=%.2f origin=(%.3f %.3f %.3f)",
         (unsigned long)at.clip,b->time,unsigned(b->dummy),(unsigned long)b->behavior,(unsigned long)b->bullet,
         unsigned(b->link_count),(unsigned long)b->attack,unsigned(spawned),spec.source_physical,origin.x,origin.y,origin.z);
}

int actorOfCombatant(const Actors* A, int combatant) {
    for (int i = 0; i < A->actor_count; i++)
        if (A->actors[i].combat == combatant) return i;
    return -1;
}
int gargoyleOfCombatant(const Actors* A, int combatant) {
    for (int g = 0; g < 2; ++g)
        if (combatant >= 0 && A->gargoyles[g].boss.active() && A->gargoyles[g].boss.combatant() == combatant) return g;
    return -1;
}
// The Bell Gargoyle whose fire-breath owner made the contact, or -1.
static int gargoyleOfBreathOwner(const Actors* A, int combatant) {
    for (int g = 0; g < 2; ++g)
        if (combatant >= 0 && A->gargoyles[g].breath_owner == combatant) return g;
    return -1;
}

void playIdle(Actors* A, Actor& a, float fade) {
    const int ai=enemyAiForActor(A,int(&a-A->actors));
    const bool resting=ai>=0 && A->enemy_ai[ai].controller.state()==HollowAiState::Idle;
    const int idle = animationIndex(A->models[a.model].data, actorIdleAnimationId(a,A->models[a.model].data,resting));
    playActorLoop(A->anim,A->world.animation(a.ch),idle,fade);
}

void endNpcSwing(Actors* A, Actor& a) {
    if (a.swing >= 0) {
        A->combat.endSwing(a.swing);
        a.swing = -1;
    }
    a.has_prev = false;
    const int ai_index = enemyAiForActor(A, int(&a - A->actors));
    // A sleeping placement-group member's windows ended at its retire, with its awake state.
    if (ai_index >= 0 && A->enemy_ai[ai_index].awake) A->enemy_ai[ai_index].awake->tae_attack_driver.endAll(A->combat);
    A->anim.setForcedLod(A->world.animation(a.ch), -1);
}

void applyHits(Actors* A, CharacterController* player, ProgressionState& progression, const WorldCollision& collision,
               uint32_t frame, DeferredLog* log, PlayerEffects* effects) {
    if(A->combat.dropped()!=A->combat_dropped_reported) {
        A->combat_dropped_reported=A->combat.dropped();
        log->add("combat diagnostics incomplete: CombatWorld events dropped=%lu frame=%lu",
                 (unsigned long)A->combat_dropped_reported,(unsigned long)frame);
    }
    HitEvent hits[ProjectilePool::kHitBatchCapacity];
    while (uint32_t n = A->combat.takeHits(hits, ProjectilePool::kHitBatchCapacity)) {
        n=A->projectiles.filterHits(hits,n);
        // Resolve source parry contacts before incoming contacts from the same
        // accepted interval. Ending the attack cannot leave queued HP damage.
        if(A->attack.parry)for(uint32_t k=0;k<n;++k)if(hits[k].attacker==A->player_combat && hits[k].swing==A->attack.swing)
            applyPlayerParry(A,*player,actorOfCombatant(A,hits[k].target),collision,frame);
        for (uint32_t k = 0; k < n; k++) {
            const HitEvent& h = hits[k];
            const bool gate_crush=A->parish_hazard_owner>=0 && h.attacker==A->parish_hazard_owner;
            const bool burg_fire=A->burg_fire_owner>=0 && h.attacker==A->burg_fire_owner;
            const int breath=gargoyleOfBreathOwner(A,h.attacker);
            if(gate_crush || burg_fire || breath>=0 || (h.attacker==A->hellkite_fire_owner && A->hellkite_fire_owner>=0) ||
               (A->hellkite_boss.active() && h.attacker==A->hellkite_boss.combatant())) {
                if(!gate_crush && !burg_fire && breath<0 && (A->hellkite_suspended || player->health()<=0))continue;
                if((burg_fire || breath>=0) && h.target==A->player_combat && player->health()<=0)continue;
                // Bell Gargoyle breath: the swing of the live bullets and their window's AtkParam_Npc row
                // (53500/53501), one player hit per hit record (GargoyleBreath::hitAllowed on breath_clock).
                auto* gargoyle=breath>=0?&A->gargoyles[breath]:nullptr;
                if(gargoyle && h.target==A->player_combat && !gargoyle->breath.hitAllowed(gargoyle->breath_clock))continue;
                // Direct breath and propagation use distinct source attack IDs
                // through the existing player/NPC receiving kernel.
                const auto* direct=gargoyle?nullptr:A->hellkite_boss.attackOfSwing(h.swing);
                const auto* profile=gargoyle ? (h.swing==gargoyle->breath_swing && A->combat.swingActive(h.swing) && gargoyle->breath_window ?
                        &gargoyle->breath_window->attack : nullptr) :
                    gate_crush ? (h.swing==A->parish_hazard_swing ? &parish_gate::kCrush : nullptr) :
                    burg_fire ? (A->combat.swingActive(h.swing) ? &burg_fire::kBurn : nullptr) : direct?hellkite_source::groundAttack(direct->ref_id):
                    h.swing==A->hellkite_fire_swing && A->combat.swingActive(h.swing)?&A->hellkite_fire.profile().attack:nullptr;
                if(!profile)continue; // cancelled or previous action contact
                const auto& fire=*profile;
                const char* hazard=gargoyle?"Bell Gargoyle breath":gate_crush?"Parish gate":burg_fire?"Burg fire":"Hellkite fire";
                if(h.target==A->player_combat) {
                    const float before=player->health();
                    // The breath rows are not indexed by sourceNpcAttack: the row itself, same kernel.
                    const auto result=player->hit(gargoyle ? sourceNpcHit(fire,h.point,kNpcPhysicalScale,&player->combatSettings()) :
                                                             sourceNpcHit(fire.id,h.point,kNpcPhysicalScale,&player->combatSettings()));
                    A->last_hit=A->last_hit_shown=int(result);
                    if(result==HitResult::Ignored)++A->dodged;else if(result==HitResult::Blocked)++A->blocked;else ++A->hits_taken;
                    // A dodged contact (i-frames) starts no hit record; the swing still admits it once.
                    if(gargoyle && result!=HitResult::Ignored) {
                        gargoyle->breath.noteHit(gargoyle->breath_clock);++gargoyle->breath_hits;gargoyle->breath_attack=fire.id;
                    }
                    log->add("%s source=%lu player result=%s applied=%.5f HP=%.5f SP=%.3f frame=%lu",
                        hazard,(unsigned long)fire.id,hitResultName(result),before-player->health(),player->health(),player->stamina(),(unsigned long)frame);
                } else {
                    const int index=actorOfCombatant(A,h.target);
                    if(index<0)continue;
                    auto& a=A->actors[index];
                    const auto* source=sourceNpcVariant(a.progression_key);
                    if(!a.aliveForGameplay()||!source)continue;
                    const float before=a.health;
                    const unsigned defense=physicalDefenseIndex(fire.attribute);
                    const float physical_hit=damageAfterDefense(fire.physical,source->defense[defense]);
                    const float fire_hit=damageAfterDefense(fire.fire,source->defense[5]);
                    float damage=physical_hit+fire_hit+damageAfterDefense(fire.magic,source->defense[4])+damageAfterDefense(fire.lightning,source->defense[6]);
                    if(!std::isfinite(damage)||damage<0)continue;
                    const int ai=enemyAiForActor(A,index);
                    if(ai>=0 && a.react<=0 && A->npc_attacks.phase(index)!=NpcAttackPhase::Attacking) {
                        CharTransform transform;A->world.getTransform(a.ch,&transform);
                        const float yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]);
                        const Vec3 gap=h.point-transform.position;float pressure=0;bool broken=false;
                        if(A->enemy_ai[ai].guard.hit(std::sin(yaw)*gap.x+std::cos(yaw)*gap.z,fire.unblockable,fire.stamina,&pressure,&broken,fire.damage_level))
                            damage=broken?0:physical_hit*(1-A->enemy_ai[ai].guard.physicalCut()*.01f)+fire_hit*(1-hellkite_source::fireGuard(source->npc)*.01f);
                    }
                    a.health=std::fmax(0.f,a.health-damage);a.engaged=true;
                    const auto& cd=A->models[a.model].data;
                    // Burg fire is AtkParam_Npc dmgLevel 1: the light receiver, as for light player hits
                    // (native receiver selection unrecovered). c3460 has no light receiver (2000): HP loss
                    // and the AI damage event only, its current action continues.
                    const bool light=burg_fire && fire.damage_level<=1;
                    const uint32_t receiving=actorAnimationId(a,cd,a.health<=0?kTargetDeathClip:light?kTargetLightFlinch:kTargetHeavyFlinch);
                    const int clip=animationIndex(cd,receiving);
                    const bool react=clip>=0 || a.health<=0 || !light;
                    if(react){A->npc_attacks.interrupt(index);endNpcSwing(A,a);}
                    if(clip>=0) {AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=.08f;A->anim.play(A->world.animation(a.ch),clip,motion);}
                    uint32_t reward=0;
                    if(a.health<=0) {
                        a.dead=true;A->combat.setEnabled(a.combat,false);++A->kills;
                        if(ai>=0)A->enemy_ai[ai].controller.markDead();
                        SurfaceHit ground;const auto feet=actorFeet(A,index);
                        const bool support=collision.raycast(feet+Vec3(0,.5f,0),Vec3(0,-1,0),2,&ground)&&ground.normal.y>=.6f;
                        reward=progression.defeatEnemy(a.progression_key,support?&ground.point:nullptr);
                    } else {
                        if(react)a.react=clip>=0?cd.anims[clip].duration:.5f;
                        if(ai>=0)A->enemy_ai[ai].combat_events_pending|=hollowHitEvents(before,a.health);
                    }
                    log->add("%s source=%lu NPC=%lu source_entity=%ld HP=%.5f ->%.5f clip=%lu playback=%u death=%u souls=%lu frame=%lu",
                        hazard,(unsigned long)fire.id,(unsigned long)a.progression_key,(long)a.entity_id,before,a.health,(unsigned long)receiving,unsigned(clip>=0),unsigned(a.dead),(unsigned long)reward,(unsigned long)frame);
                }
                continue;
            }
            if(!A->projectiles.liveOwner(A->combat,h)) {
                log->add("combat stale projectile attacker=%d swing=%d frame=%lu rejected=owner-inactive",
                         h.attacker,h.swing,(unsigned long)frame);
                continue;
            }
            if(!A->projectiles.shotForSwing(h.swing)) {
                Vec3 anchor;
                int32_t source_entity=0;
                bool eligible=false;
                if(h.attacker==A->player_combat) {
                    anchor=player->position()+Vec3(0,kHumanoidContactAnchor,0);
                    eligible=liveMeleeOwner(true,player->health(),player->state()!=CharacterState::Acting ||
                        player->actionClipId()!=A->attack.clip || !A->attack.ownsSwing(h.swing));
                }
                else if(A->taurus_boss.active() && h.attacker==A->taurus_boss.combatant()) {
                    anchor=A->taurus_boss.feet()+Vec3(0,kBossContactAnchor,0);source_entity=taurus_source::kEntity;
                    eligible=liveMeleeOwner(A->taurus_controller.active(),A->taurus_controller.hp(),!A->taurus_boss.attacksEnabled());
                }
                else if(A->asylum_boss_spawned && h.attacker==A->asylum_boss.combatant()) {
                    anchor=A->asylum_boss.feet()+Vec3(0,kBossContactAnchor,0);source_entity=1810800;
                    eligible=liveMeleeOwner(A->asylum_boss_controller.active(),A->asylum_boss_controller.hp(),false);
                } else if(const int g=gargoyleOfCombatant(A,h.attacker);g>=0) {
                    const auto& b=A->gargoyles[g];
                    anchor=b.boss.feet()+Vec3(0,kBossContactAnchor,0);source_entity=g?bell_gargoyle_source::kSecond:bell_gargoyle_source::kFirst;
                    eligible=liveMeleeOwner(b.controller.active(),b.controller.hp(),!b.boss.attacksEnabled());
                } else {
                    const int actor=actorOfCombatant(A,h.attacker);
                    if(actor<0)continue;
                    anchor=actorFeet(A,actor)+Vec3(0,kHumanoidContactAnchor,0);source_entity=A->actors[actor].entity_id;
                    const auto& a=A->actors[actor];
                    eligible=liveMeleeOwner(a.aliveForGameplay(),a.health,!a.ownsOutgoingCombat());
                }
                if(!eligible) {
                    log->add("combat stale melee attacker_entity=%ld swing=%d frame=%lu rejected=owner-interrupted-or-inactive",
                             (long)source_entity,h.swing,(unsigned long)frame);
                    continue;
                }
                SurfaceHit wall;
                const auto visibility=meleeContact(collision,anchor,h.point,&wall);
                if(visibility!=MeleeContactResult::Clear) {
                    if(visibility==MeleeContactResult::Occluded)++A->melee_occluded;else ++A->melee_invalid;
                    log->add("combat contact attacker_entity=%ld target=%d swing=%d result=%s point=%.3f %.3f %.3f part=%d normal=%.3f %.3f %.3f frame=%lu",
                             (long)source_entity,h.target,h.swing,visibility==MeleeContactResult::Occluded?"world-blocked":"invalid",
                             h.point.x,h.point.y,h.point.z,wall.part,wall.normal.x,wall.normal.y,wall.normal.z,(unsigned long)frame);
                    continue;
                }
            }
            if (h.target == A->player_combat) {
                if(const int g=gargoyleOfCombatant(A,h.attacker);g>=0) {
                    auto& b=A->gargoyles[g];
                    const auto* attack=b.boss.attackOfSwing(h.swing);if(!attack)continue;
                    const float before=player->health();
                    const auto result=player->hit(sourceNpcHit(attack->ref_id,b.boss.feet(),kNpcPhysicalScale,&player->combatSettings()));
                    b.hit|=result!=HitResult::Ignored;
                    A->last_hit=A->last_hit_shown=int(result);
                    if(result==HitResult::Ignored)++A->dodged;
                    else if(result==HitResult::Blocked)++A->blocked;
                    else ++A->hits_taken;
                    if(result==HitResult::GuardBroken)observePlayerCombat(A,HollowTargetGuardBreak);
                    log->add("Bell Gargoyle %d hit player clip=%lu attack=%lu result=%s applied=%.3f hp=%.3f stamina=%.3f frame=%lu",
                        g,(unsigned long)b.boss.clipState().anim_id,(unsigned long)attack->ref_id,hitResultName(result),before-player->health(),player->health(),player->stamina(),(unsigned long)frame);
                    continue;
                }
                if(A->taurus_boss.active() && h.attacker==A->taurus_boss.combatant()) {
                    const auto* attack=A->taurus_boss.attackOfSwing(h.swing);if(!attack)continue;
                    const float before=player->health();
                    const auto result=player->hit(sourceNpcHit(attack->ref_id,A->taurus_boss.feet(),kNpcPhysicalScale,&player->combatSettings()));
                    A->taurus_hit|=result!=HitResult::Ignored;
                    A->last_hit=A->last_hit_shown=int(result);
                    if(result==HitResult::Ignored)++A->dodged;
                    else if(result==HitResult::Blocked)++A->blocked;
                    else ++A->hits_taken;
                    if(result==HitResult::GuardBroken)observePlayerCombat(A,HollowTargetGuardBreak);
                    log->add("Taurus hit player clip=%lu attack=%lu result=%s applied=%.3f hp=%.3f stamina=%.3f frame=%lu",
                        (unsigned long)A->taurus_boss.clipState().anim_id,(unsigned long)attack->ref_id,hitResultName(result),before-player->health(),player->health(),player->stamina(),(unsigned long)frame);
                    continue;
                }
                if (A->asylum_boss_spawned && h.attacker == A->asylum_boss.combatant()) {
                    const dsf::CharAttack* source_attack = A->asylum_boss.attackOfSwing(h.swing);
                    if (!source_attack) {
                        log->add("Asylum Demon CombatWorld hit had no source AtkParam mapping (swing %d)", h.swing);
                        continue;
                    }
                    const bool punished_attack=A->attack.swing>=0;
                    const bool punished_item=player->state()==CharacterState::Acting && player->actionClipId()>=7585 && player->actionClipId()<=7587;
                    const AsylumDemonPlayerHit hit = applyAsylumDemonAttackToPlayer(
                        A->asylum_boss, *player, h.swing, A->asylum_boss_damage_scale);
                    if (!hit.mapped) continue;
                    const HitResult result = hit.result;
                    A->asylum_boss_hit_pending|=result!=HitResult::Ignored;
                    if(result==HitResult::GuardBroken)observePlayerCombat(A,HollowTargetGuardBreak);
                    const float applied = hit.applied;
                    if(A->combat_pressure)A->boss_pressure.contact(applied,result==HitResult::Blocked,result==HitResult::GuardBroken,punished_attack,punished_item);
                    A->last_hit = A->last_hit_shown = int(result);
                    if (result == HitResult::Ignored) A->dodged++;
                    else if (result == HitResult::Blocked) A->blocked++;
                    else A->hits_taken++;
                    if(result==HitResult::Ignored && player->invulnerable())
                        log->add("combat iframe avoided attacker_entity=1810800 clip=%lu time=%.4f frame=%lu",
                                 (unsigned long)player->evadeClipId(),player->stateTime(),(unsigned long)frame);
                    log->add("Asylum Demon hit: judge %lu AtkParam_Npc %lu atkPhys %u scale %.3f result=%s incoming=%.1f applied=%.1f HP=%.1f",
                             (unsigned long)source_attack->behavior_judge_id, (unsigned long)source_attack->ref_id,
                             source_attack->atk_phys, A->asylum_boss_damage_scale, hitResultName(result), hit.incoming,
                             applied, player->health());
                    if(const auto* source=sourceNpcAttack(source_attack->ref_id))
                        log->add("combat resource entity=1810800 guard_action=%u reaction_clip=%lu SP=%.0f poise_damage=%.1f poise=%.1f result=%s",
                            unsigned(sourceGuardAction(source->damage_level,player->combatSettings().source_guard_level)),
                            (unsigned long)player->guardHitClipId(),player->stamina(),source->poise,player->poise(),hitResultName(result));
                    continue;
                }
                const int i = actorOfCombatant(A, h.attacker);
                if (i < 0 || A->actors[i].parried_clip) continue;
                HitInfo info;
                info.damage = A->rules.npc_damage;
                info.from = actorFeet(A, i);
                const auto* projectile=A->projectiles.shotForSwing(h.swing);
                const int source_ai=enemyAiForActor(A,i);
                uint32_t status_attack=0;
                if(projectile) {
                    if(!sourceNpcAttack(projectile->spec.source_attack)){log->add("projectile missing source attack=%lu",(unsigned long)projectile->spec.source_attack);continue;}
                    info=sourceNpcHit(projectile->spec.source_attack,projectile->detonated?projectile->position:projectile->previous,kNpcPhysicalScale,&player->combatSettings());
                    status_attack=projectile->spec.source_attack;
                } else if(source_ai>=0 && A->enemy_ai[source_ai].use_tae_attack_driver) {
                    const auto* awake=A->enemy_ai[source_ai].awake;
                    const auto* source=awake?awake->tae_attack_driver.attackOfSwing(h.swing):nullptr;
                    if(!source || !sourceNpcAttack(source->ref_id,A->actors[i].progression_key)) {
                        log->add("NPC source hit missing entity=%ld swing=%d; no fabricated damage",(long)A->actors[i].progression_key,h.swing);
                        continue;
                    }
                    info=sourceNpcHit(source->ref_id,info.from,kNpcPhysicalScale,&player->combatSettings(),A->actors[i].progression_key);
                    status_attack=source->ref_id;
                }
                const bool punished_attack=A->attack.swing>=0;
                const bool punished_item=player->state()==CharacterState::Acting && player->actionClipId()>=7585 && player->actionClipId()<=7587;
                const float hp_before = player->health();
                const float contact_sp=player->stamina(),contact_time=player->stateTime();
                const auto contact_state=player->state();const bool contact_iframe=player->invulnerable();
                const uint32_t contact_clip=contact_state==CharacterState::Rolling?player->evadeClipId():player->actionClipId();
                const bool status_guarded=effects && player->guardedStatusContact(info);
                const HitResult r = player->hit(info);
                if(effects) {
                    const uint32_t guard_weapon=A->player_hands && A->player_hands->mode()==HumanoidWeaponMode::RightTwoHand
                        ?progression.weapon():progression.shield();
                    // Reviewed rat attacks have no hurt-gate bypass. Status is
                    // independent of physical HP damage; retain the source
                    // guarded-hit bit unless this guard break actually clears it.
                    const auto status=effects->poisonContact(status_attack,hp_before>0 && !contact_iframe && player->health()>0,
                        1.f,status_guarded?equippedPoisonGuard(guard_weapon):0.f);
                    if(status!=PlayerEffects::Contact::Rejected) {
                        progression.markPlayerStateChanged();
                        const auto& s=effects->snapshot();
                        log->add("poison contact source=%lu guarded=%u result=%u tolerance=%u/%u effect=%lu HP=%.9f remaining=%.9f frame=%lu",
                            (unsigned long)status_attack,unsigned(status_guarded),unsigned(status),unsigned(s.poison_tolerance),
                            unsigned(s.poison_capacity),(unsigned long)s.poison_effect,player->health(),s.poison_remaining,(unsigned long)frame);
                    }
                }
                if(A->combat_log && A->moveset_contact_records++<96)
                    log->add("combat source boundary frame=%lu attacker=%ld enemy_swing=%d player_state=%u player_clip=%lu time=%.7f iframe=%u HP=%.6f/%.6f SP=%.6f/%.6f poise=%.6f incoming=%.6f result=%s point=(%.6f %.6f %.6f)",
                        (unsigned long)frame,(long)A->actors[i].progression_key,h.swing,unsigned(contact_state),(unsigned long)contact_clip,contact_time,unsigned(contact_iframe),hp_before,player->health(),contact_sp,player->stamina(),player->poise(),info.damage,hitResultName(r),h.point.x,h.point.y,h.point.z);
                if(A->combat_log && A->moveset_contact_records<=96) {
                    const auto ah=A->world.animation(A->actors[i].ch);const int ac=A->anim.clip(ah);
                    const auto& data=A->models[A->actors[i].model].data;
                    log->add("combat hurt witness frame=%lu swing=%d target=%d attacker=%d source_clip=%lu source_time=%.9f player_clip=%lu roll_time=%.9f hurt_gate=%u HP=%.9f/%.9f result=%s feet=(%.9f %.9f %.9f) yaw=%.9f",
                        (unsigned long)frame,h.swing,h.target,h.attacker,(unsigned long)(ac>=0?data.anims[ac].id:0),A->anim.time(ah),
                        (unsigned long)contact_clip,contact_time,unsigned(contact_iframe),hp_before,player->health(),hitResultName(r),
                        player->position().x,player->position().y,player->position().z,player->yaw());
                }
                if(r==HitResult::Ignored && player->invulnerable())
                    log->add("combat iframe avoided attacker_entity=%ld clip=%lu time=%.4f frame=%lu",
                             (long)A->actors[i].progression_key,(unsigned long)player->evadeClipId(),
                             player->stateTime(),(unsigned long)frame);
                if(r==HitResult::GuardBroken)observePlayerCombat(A,HollowTargetGuardBreak);
                const float applied = std::fmax(0.0f, hp_before - player->health());
                if(projectile)log->add("projectile entity=%ld bullet=%lu hit=%s applied=%.2f hp=%.2f stamina=%.2f",
                    (long)A->actors[i].progression_key,(unsigned long)projectile->spec.source_bullet,hitResultName(r),applied,
                    player->health(),player->stamina());
                A->last_hit = A->last_hit_shown = int(r);
                if (r == HitResult::Ignored) A->dodged++;
                else if (r == HitResult::Blocked) A->blocked++;
                else A->hits_taken++;
                const int ai_index = enemyAiForActor(A, i);
                if (ai_index >= 0) {
                    EnemyAiRuntime& ai = A->enemy_ai[ai_index];
                    ai.attack_hit_pending|=r!=HitResult::Ignored;
                    ai.player_hits++;
                    ai.player_damage += applied;
                    if(A->combat_pressure)ai.pressure.contact(applied,r==HitResult::Blocked,r==HitResult::GuardBroken,punished_attack,punished_item);
                    if (r == HitResult::Blocked) {ai.player_blocks++;ai.blocked_attack_pending=true;}
                    if (r == HitResult::GuardBroken) ai.player_guard_breaks++;
                } else {
                    A->legacy_player_hits++;
                    A->legacy_player_damage += applied;
                    if (r == HitResult::Blocked) A->legacy_player_blocks++;
                    if (r == HitResult::GuardBroken) A->legacy_player_guard_breaks++;
                }
                log->add("hit by %s: %s (HP %.0f stamina %.0f, frame %lu)", A->world.name(A->actors[i].ch),
                         hitResultName(r), player->health(), player->stamina(), (unsigned long)frame);
                log->add("combat resource entity=%ld guard_action=%d reaction_clip=%lu SP=%.0f poise_damage=%.1f poise=%.1f result=%s",
                         (long)A->actors[i].progression_key,int(info.guard_action),(unsigned long)player->guardHitClipId(),
                         player->stamina(),info.poise_damage,player->poise(),hitResultName(r));
                log->add("combat event attacker_entity=%ld victim=player event=npc_attack result=%s incoming=%.1f applied=%.1f frame=%lu",
                         (long)A->actors[i].progression_key, hitResultName(r), info.damage, applied,
                         (unsigned long)frame);
                if (ai_index >= 0)
                    log->add("AI combat entity %ld: CombatWorld hit=%s incoming=%.1f applied=%.1f player_hp=%.1f stamina=%.1f frame=%lu",
                             (long)A->actors[i].progression_key, hitResultName(r), info.damage, applied,
                             player->health(), player->stamina(), (unsigned long)frame);
                continue;
            }
            if (h.attacker != A->player_combat) continue;
            if(A->attack.parry && h.swing==A->attack.swing)continue;
            const auto* shot=A->projectiles.shotForSwing(h.swing);
            if(shot && shot->attacker!=h.attacker)continue;
            // The arrow carries its attack values for its whole lifetime. A later
            // equipment change or melee combo cannot redirect projectile damage.
            if(!shot && !A->attack.ownsSwing(h.swing))continue;
            // Hit 1 of a two-behaviour clip carries its own row (task 10b); every other contact hit 0's.
            const uint8_t melee_hit=!shot && A->attack.hitOf(h.swing)==1?1:0;
            const auto& second=A->attack.second;
            const float physical=shot?shot->spec.source_physical:melee_hit?second.source_physical:A->attack.source_physical;
            const float legacy=shot?shot->spec.legacy_damage:melee_hit?second.damage*kPlayerPhysicalScale:A->attack.legacy_damage;
            const uint8_t attribute=shot?shot->spec.attribute:melee_hit?second.attribute:A->attack.attribute;
            const float stamina_damage=shot?shot->spec.stamina_damage:melee_hit?second.stamina_damage:A->attack.stamina_damage;
            const bool unblockable=shot?shot->spec.unblockable:melee_hit?second.unblockable:A->attack.unblockable;
            const bool heavy=!shot && A->attack.heavy;
            const auto* coating=!shot && !A->attack.kick && !A->attack.left_hand && effects && A->attack.weapon==progression.weapon()?
                effects->coatingFor(A->attack.weapon,progression.activeHand(false)):nullptr;
            if(A->hellkite_boss.active() && h.target==A->hellkite_boss.combatant()) {
                if(!A->hellkite_battle.alive() || !A->world.visible(A->hellkite_actor))continue;
                const auto clip=A->hellkite_boss.clipState();
                if(clip.clip>=0 && (sourceActionFlag(*A->hellkite_boss.data(),unsigned(clip.clip),clip.time,8) ||
                                   sourceActionFlag(*A->hellkite_boss.data(),unsigned(clip.clip),clip.time,94))) {
                    if(A->combat_log)log->add("Hellkite received rejected=source-invulnerability clip=%lu time=%.6f swing=%d part=%d frame=%lu",
                        (unsigned long)clip.anim_id,clip.time,h.swing,h.part,(unsigned long)frame);
                    continue;
                }
                const float before=A->hellkite_battle.hp();
                const float damage=(shot && shot->spec.source_fire>0?playerBombDamage(shot->spec.source_fire,hellkite_source::kEntity):
                    sourcePlayerDamage(physical,attribute,hellkite_source::kEntity,legacy))+sourceCoatingDamage(coating,hellkite_source::kEntity).total();
                const int part=A->hellkite_boss.bodyPartSource(h.part);
                const float applied=A->hellkite_battle.receive(damage,part);
                const auto reaction=resolveHellkiteDamage(*A,progression);++A->hits;
                log->add("Hellkite received part=%d bone=%s damage=%.4f HP=%.4f ->%.4f tailHP=%.4f reaction=%lu swing=%d frame=%lu",
                    part,A->hellkite_boss.bodyPartName(h.part),applied,before,A->hellkite_battle.hp(),A->hellkite_battle.tailHp(),
                    (unsigned long)reaction,h.swing,(unsigned long)frame);
                continue;
            }
            if(const int g=gargoyleOfCombatant(A,h.target);g>=0) {
                auto& b=A->gargoyles[g];
                const uint32_t entity=g?bell_gargoyle_source::kSecond:bell_gargoyle_source::kFirst;
                const float before=b.controller.hp();
                const float damage=(shot && shot->spec.source_fire>0 ? playerBombDamage(shot->spec.source_fire,entity) : sourcePlayerDamage(physical,attribute,entity,legacy))+
                    sourceCoatingDamage(coating,entity).total();
                // 1010800's tail volumes route through its NPC part (EMEVD 11015397, GargoyleTail).
                const int volume=b.boss.bodyPartSource(h.part);
                const bool killed=receiveGargoyleHit(*A,unsigned(g),damage,volume);
                b.health.hit(before,b.controller.hp());++A->hits;
                log->add("player hit Bell Gargoyle %lu body=%d source_body=%d bone=%s source=%.3f applied=%.3f hp=%.3f tailHP=%.3f dead=%u frame=%lu swing=%d",
                    (unsigned long)entity,h.part,volume,b.boss.bodyPartName(h.part),physical,before-b.controller.hp(),b.controller.hp(),
                    g?0.f:b.tail.health(),unsigned(killed),(unsigned long)frame,h.swing);
                continue;
            }
            if(A->taurus_boss.active() && h.target==A->taurus_boss.combatant()) {
                const float before=A->taurus_controller.hp();
                A->taurus_attacked=true;
                const float damage=(shot && shot->spec.source_fire>0 ? playerBombDamage(shot->spec.source_fire,taurus_source::kEntity) : sourcePlayerDamage(physical,attribute,taurus_source::kEntity,legacy))+
                    sourceCoatingDamage(coating,taurus_source::kEntity).total();
                const bool killed=applyPlayerDamageToAsylumDemon(A->taurus_controller,A->taurus_boss,damage);
                A->taurus_health_feedback.hit(before,A->taurus_controller.hp());++A->hits;
                log->add("player hit Taurus body=%d bone=%s source=%.3f applied=%.3f hp=%.3f dead=%u frame=%lu player_clip=%lu swing=%d",
                    h.part,A->taurus_boss.bodyPartName(h.part),physical,std::fmin(before,damage),A->taurus_controller.hp(),unsigned(killed),(unsigned long)frame,(unsigned long)A->attack.clip,h.swing);
                continue;
            }
            if (A->asylum_boss_spawned && h.target == A->asylum_boss.combatant()) {
                const float before = A->asylum_boss_controller.hp();
                const BossClipState previous_clip = A->asylum_boss.clipState();
                const float actual_damage=(shot && shot->spec.source_fire>0 ? playerBombDamage(shot->spec.source_fire,1810800) : sourcePlayerDamage(physical,attribute,1810800,legacy))+
                    sourceCoatingDamage(coating,1810800).total();
                const bool killed = applyPlayerDamageToAsylumDemon(A->asylum_boss_controller, A->asylum_boss,actual_damage);
                A->boss_health_feedback.hit(before,A->asylum_boss_controller.hp());
                A->hits++;
                log->add("player hit Asylum Demon: body %d (%s), incoming %.1f applied %.1f HP %.1f/813 point %.2f %.2f %.2f",
                         h.part, A->asylum_boss.bodyPartName(h.part), physical,
                         std::fmin(before, actual_damage), A->asylum_boss_controller.hp(), h.point.x, h.point.y, h.point.z);
                if (killed) {
                    log->add("Asylum Demon animation transition state=dying from=%lu to=2200 frame=%lu; source EMEVD 11810001 completion waits for clip end",
                             (unsigned long)previous_clip.anim_id, (unsigned long)frame);
                }
                continue;
            }
            const Vec3 attacker_pos = shot?shot->previous:player->position();
            for (int i = 0; i < A->actor_count; i++) {
                Actor& a = A->actors[i];
                if (a.combat != h.target || !a.aliveForGameplay()) continue;
                const CharacterData& cd = A->models[a.model].data;
                const float hp_before = a.health;
                const auto elemental=sourceCoatingDamage(coating,a.progression_key);
                const float base_damage=(shot && shot->spec.source_fire>0 ? playerBombDamage(shot->spec.source_fire,a.progression_key) : sourcePlayerDamage(physical,attribute,a.progression_key,legacy));
                float actual_damage=base_damage+elemental.total();
                if(!std::isfinite(actual_damage)||actual_damage<0)continue;
                if(coating && A->combat_log)log->add("coating hit goods=%lu weapon=%lu entity=%ld clip=%lu critical=%u physical=%.9f fire=%.9f lightning=%.9f HP_before=%.9f frame=%lu",
                    (unsigned long)coating->goods,(unsigned long)A->attack.weapon,(long)a.progression_key,
                    (unsigned long)A->attack.clip,unsigned(A->attack.critical),base_damage,elemental.fire,elemental.lightning,hp_before,(unsigned long)frame);
                if(!shot && A->combat_log && (A->attack.kick || A->attack.two_hand) && A->moveset_contact_records++<96){
                    const auto source=equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit);
                    log->add("moveset source contact frame=%lu direction=player-to-NPC entity=%ld swing=%d clip=%lu weapon=%lu two_hand=%u source_attack=%lu point=(%.7f %.7f %.7f) HP_before=%.6f incoming=%.6f defended=%.6f stamina_pressure=%.6f",
                        (unsigned long)frame,(long)a.progression_key,h.swing,(unsigned long)A->attack.clip,(unsigned long)A->attack.weapon,unsigned(A->attack.two_hand),(unsigned long)source.attack,h.point.x,h.point.y,h.point.z,hp_before,physical,actual_damage,stamina_damage);
                }
                CharTransform t;
                if(!A->world.getTransform(a.ch,&t))continue;
                a.attacked_by_player=true;
                const int guard_ai=enemyAiForActor(A,i);
                const bool critical=!shot && A->attack.critical && A->critical.active() &&
                    A->critical.actor==i && A->critical.swing==h.swing;
                if(!critical && sourceHumanoid(a.progression_key) && guard_ai>=0 && A->enemy_ai[guard_ai].controller.state()==HollowAiState::Evade) {
                    const auto h=A->world.animation(a.ch);const int clip=A->anim.clip(h);
                    if(clip>=0 && sourceActionFlag(cd,unsigned(clip),A->anim.time(h),8)) {
                        log->add("combat iframe avoided victim_entity=%ld clip=%lu time=%.4f",long(a.progression_key),(unsigned long)cd.anims[clip].id,A->anim.time(h));continue;
                    }
                }
                if(!critical && guard_ai>=0 && A->npc_attacks.phase(i)!=NpcAttackPhase::Attacking && a.react<=0) {
                    auto& ai=A->enemy_ai[guard_ai];
                    const Vec3 gap=attacker_pos-t.position;
                    const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);
                    bool broken=false;
                    float fire_cut=-1,guarded_total=-1;
                    if(shot && shot->spec.source_fire>0) {
                        if(ai.guard.native()) {
                            const auto* profile=humanoidProfile(a.progression_key);
                            if(profile)fire_cut=ai.guard.guardMotion()==2?profile->sword_guard[2]:profile->shield_guard[2];
                        } else if(const auto* source=sourceNpcVariant(a.progression_key))fire_cut=bomb_source::fireGuard(source->npc);
                    }
                    if(coating) {
                        float fire=0,lightning=0;
                        if(ai.guard.native()) {
                            if(const auto* profile=humanoidProfile(a.progression_key)) {
                                const auto* cuts=ai.guard.guardMotion()==2?profile->sword_guard:profile->shield_guard;
                                fire=cuts[2];lightning=cuts[3];
                            }
                        } else if(const auto* source=sourceNpcVariant(a.progression_key)) {
                            if(const auto* cuts=coating_source::guard(source->npc)){fire=cuts->fire;lightning=cuts->lightning;}
                        }
                        guarded_total=base_damage*(1-ai.guard.physicalCut()/100)+elemental.guarded(fire,lightning);
                    }
                    if(ai.guard.hit(std::sin(yaw)*gap.x+std::cos(yaw)*gap.z,unblockable,
                                    stamina_damage,&actual_damage,&broken,shot?shot->spec.damage_level:equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).damage_level,fire_cut,guarded_total)) {
                        log->add("combat event attacker=player victim_entity=%ld result=%s chip=%.2f stamina=%.2f frame=%lu",
                                 (long)a.progression_key,broken ? "guard-broken" : "blocked",actual_damage,ai.guard.stamina(),(unsigned long)frame);
                        if(a.health>actual_damage) {
                            a.health-=actual_damage;A->hits++;
                            a.health_feedback.hit(hp_before,a.health);
                            ai.combat_events_pending|=hollowHitEvents(hp_before,a.health,!broken);
                            if(broken || ai.equipment.ready()) {
                                if(broken) {endNpcSwing(A,a);A->npc_attacks.interrupt(i);}
                                uint32_t reaction_id=actorAnimationId(a,cd,kTargetHeavyFlinch);
                                if(ai.equipment.ready()) {
                                    const auto level=shot?shot->spec.damage_level:equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).damage_level;
                                    const auto action=sourceGuardAction(level,ai.guard.guardLevel());
                                    reaction_id=broken?110u:(action==1?140u:action==3?141u:action==4?142u:0u)+ai.guard.guardMotion()*5;
                                    ai.guard_reacting=!broken && reaction_id!=0;
                                    if(broken)ai.equipment.cancel();
                                }
                                A->world.setExternalSkinMatrices(a.ch,nullptr,0);
                                const int reaction=animationIndex(cd,reaction_id);
                                if(reaction>=0) {AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=0.08f;
                                    A->anim.play(A->world.animation(a.ch),reaction,p);a.react=cd.anims[reaction].duration;}
                            }
                            continue;
                        }
                    }
                }
                // Source Kick is a zero-HP body contact, not an ordinary blade
                // damage shortcut. enemyCommon machine0/state25 handles level5
                // with2050+received-direction. Only the reviewed frontal, zero-
                // poise receiving branch is bound; armored targets keep poise.
                if(!shot && A->attack.kick) {
                    const auto* source=sourceNpcVariant(a.progression_key);
                    const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 gap=attacker_pos-t.position;
                    const bool front=std::sin(yaw)*gap.x+std::cos(yaw)*gap.z>=0;
                    const uint32_t receiving=actorAnimationId(a,cd,2050);const int reaction=animationIndex(cd,receiving);
                    const bool allowed=source && source->poise==0 && front && reaction>=0;
                    log->add("kick CombatWorld entity=%ld clip=%lu source_attack=%lu HP=%.6f stamina_pressure=%.6f source_damage_level=5 receiving=%lu front=%u zero_poise=%u accepted=%u frame=%lu",
                        (long)a.progression_key,(unsigned long)A->attack.clip,(unsigned long)equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).attack,
                        a.health,stamina_damage,(unsigned long)receiving,unsigned(front),unsigned(source && source->poise==0),unsigned(allowed),(unsigned long)frame);
                    if(allowed) {
                        endNpcSwing(A,a);A->npc_attacks.interrupt(i);A->world.setExternalSkinMatrices(a.ch,nullptr,0);
                        AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=.05f;
                        if(A->anim.play(A->world.animation(a.ch),reaction,p))a.react=cd.anims[reaction].duration;
                        if(guard_ai>=0){auto& ai=A->enemy_ai[guard_ai];ai.guard_reacting=false;ai.combat_events_pending|=HollowDamaged;}
                    }
                    continue; // no HP subtraction, kill, reward or loot transaction
                }
                // Other unsupported zero-HP contacts cannot invent a flinch.
                if(actual_damage<=0)continue;
                uint32_t neutral_reward=0;
                const uint8_t source_loot_before=progression.enemyLootCount();
                if(a.progression_key==SolaireState::kEntity) {
                    const uint32_t before=progression.souls();
                    SurfaceHit floor;const bool supported=collision.raycast(t.position+Vec3(0,.5f,0),Vec3(0,-1,0),2,&floor) && floor.normal.y>=.6f;
                    const auto result=SolaireState::playerHit(std::fmax(0.f,a.health-actual_damage),a.max_health,progression,supported?&floor.point:nullptr);
                    if(result==SolaireState::Hit::Rejected) {
                        log->add("Solaire contact rejected: persistent source state/capacity");continue;
                    }
                    neutral_reward=progression.souls()-before;
                    if(result==SolaireState::Hit::Hostile){a.interaction_only=false;a.can_attack=true;}
                    log->add("Solaire contact entity=6001 hp=%.4f -> %.4f transition=%u hostile1004=%u dead1005=%u frame=%lu",
                        a.health,std::fmax(0.f,a.health-actual_damage),unsigned(result),unsigned(progression.flag(1004)),
                        unsigned(progression.flag(1005)),(unsigned long)frame);
                }
                if(a.progression_key==neutral_source::kEntity) {
                    const uint32_t souls_before=progression.souls();
                    const auto transition=NeutralNpcState::playerHit(std::fmax(0.f,a.health-actual_damage),a.max_health,progression);
                    if(transition==NeutralNpcState::Hit::Rejected) {
                        log->add("neutral NPC contact rejected entity=6270 reason=source-state-or-persistent-capacity");continue;
                    }
                    neutral_reward=progression.souls()-souls_before;
                    const bool was_neutral=a.interaction_only;
                    if(transition==NeutralNpcState::Hit::Hostile){a.interaction_only=false;a.can_attack=true;}
                    log->add("neutral NPC player contact entity=6270 swing=%d source_clip=%lu before=%.6f after=%.6f max=%.6f source_ratio=%.9f transition=%u hostile=%u dead=%u event_hostile=%u event_dead=%u souls_award=%lu AI=%d was_neutral=%u frame=%lu",
                        h.swing,(unsigned long)A->attack.clip,a.health,std::fmax(0.f,a.health-actual_damage),a.max_health,
                        neutral_source::kHostileRatio,unsigned(transition),unsigned(NeutralNpcState::hostile(progression)),
                        unsigned(NeutralNpcState::dead(progression)),unsigned(progression.flag(neutral_source::kHostileEvent)),
                        unsigned(progression.flag(neutral_source::kDeadEvent)),(unsigned long)neutral_reward,guard_ai,unsigned(was_neutral),(unsigned long)frame);
                }
                A->world.setExternalSkinMatrices(a.ch,nullptr,0);
                a.health -= actual_damage;
                a.health_feedback.hit(hp_before,a.health);
                A->hits++;
                if(critical) {
                    log->add("critical CombatWorld entity=%ld swing=%d clip=%lu source_attack=%lu incoming=%.4f applied=%.4f HP=%.4f frame=%lu",
                        long(a.progression_key),h.swing,(unsigned long)A->attack.clip,(unsigned long)(A->critical.clock.second_hit && A->critical.second?A->critical.second:A->critical.motion)->attack,
                        physical,std::fmin(hp_before,actual_damage),std::fmax(0.0f,a.health),(unsigned long)frame);
                    if(a.health>0)continue; // receiving clip/recovery retains ownership, no ordinary flinch
                }
                if(shot && shot->spec.source_fire>0 && a.health>0)if(const auto* source=sourceNpcVariant(a.progression_key)) {
                    if(!a.poise.hit(shot->spec.source_poise,source->poise,
                        combat_source::kPoiseRecoverySeconds*(1+source->poise_recovery))) {
                        if(guard_ai>=0)A->enemy_ai[guard_ai].combat_events_pending|=hollowHitEvents(hp_before,a.health);
                        continue;
                    }
                }
                if(!shot && a.health>0)if(const auto* source=sourcePoiseEncounter(a.progression_key)) {
                    const auto attack=equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit);
                    if(attack.supported && !a.poise.hit(attack.poise_damage,source->profile.poise,
                        combat_source::kPoiseRecoverySeconds*(1+source->profile.poise_recovery))) {
                        if(guard_ai>=0)A->enemy_ai[guard_ai].combat_events_pending|=hollowHitEvents(hp_before,a.health);
                        log->add("combat event attacker=player victim_entity=%ld result=poise-hit applied=%.2f HP=%.2f poise=%.2f frame=%lu",
                            (long)a.progression_key,actual_damage,a.health,a.poise.current(),(unsigned long)frame);
                        continue; // damage is real; an unbroken source poise meter does not cancel the attack
                    }
                }
                if(guard_ai>=0)A->enemy_ai[guard_ai].guard_reacting=false;
                const bool dies = a.health <= 0.0f;
                if(guard_ai>=0 && !dies)
                    A->enemy_ai[guard_ai].combat_events_pending|=hollowHitEvents(hp_before,a.health);
                uint32_t receiving=actorAnimationId(a,cd,dies ? kTargetDeathClip : (sourceHumanoid(a.progression_key)?kTargetLightFlinch:heavy ? kTargetHeavyFlinch : kTargetLightFlinch));
                if(dies && !critical && a.progression_key==SolaireState::kEntity) {
                    // Use the existing +Z actor-facing sector, as guard receiving does.
                    const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 gap=attacker_pos-t.position;
                    const bool rear=std::sin(yaw)*gap.x+std::cos(yaw)*gap.z<0;
                    const uint8_t level=shot?0:equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).damage_level;
                    receiving=SolaireState::deathClip(attribute,rear,level);
                    log->add("Solaire death binding attribute=%u rear=%u clip=%lu; c0000 machine0 ordinary physical branch",unsigned(attribute),unsigned(rear),(unsigned long)receiving);
                }
                const int clip = critical ? -1 : animationIndex(cd,receiving);
                a.engaged = true;
                // c3460 has no light receiver (2000). HP loss and the AI damage event
                // still apply; there is no source playback to cancel its current action.
                if(!dies && a.progression_key==1010310 && clip<0)continue;
                if(!critical && !(a.progression_key==SolaireState::kEntity && dies))
                    A->world.setYaw(a.ch, std::atan2(attacker_pos.x - t.position.x, attacker_pos.z - t.position.z));
                A->npc_attacks.interrupt(i);
                endNpcSwing(A, a);
                if (clip >= 0) {
                    AnimPlayParams p;
                    p.loop = AnimLoop::Once;
                    p.fade = 0.08f;
                    A->anim.play(A->world.animation(a.ch), clip, p);
                }
                if (dies) {
                    a.dead = true;
                    A->combat.setEnabled(a.combat, false);
                    const int ai_index = enemyAiForActor(A, i);
                    if (ai_index >= 0) A->enemy_ai[ai_index].controller.markDead();
                    A->kills++;
                    SurfaceHit floor;
                    const bool grounded_loot = collision.raycast(t.position + Vec3(0,0.5f,0), Vec3(0,-1,0), 2.0f, &floor) &&
                                               floor.normal.y >= 0.6f;
                    const uint8_t loot_before = a.progression_key==SolaireState::kEntity ? source_loot_before : progression.enemyLootCount();
                    const uint32_t reward = (a.progression_key==neutral_source::kEntity || a.progression_key==SolaireState::kEntity) ? neutral_reward : progression.defeatEnemy(a.progression_key, grounded_loot ? &floor.point : nullptr);
                    logBurgActorMemory(*A,"enemy-death");
                    log->add("souls entity=%ld reason=enemy_death award=%lu total=%lu frame=%lu",
                             (long)a.progression_key, (unsigned long)reward, (unsigned long)progression.souls(), (unsigned long)frame);
                    log->add("enemy loot entity=%ld grounded=%u pending_added=%u total=%u frame=%lu",
                             (long)a.progression_key, unsigned(grounded_loot), unsigned(progression.enemyLootCount()-loot_before),
                             unsigned(progression.enemyLootCount()), (unsigned long)frame);
                    for (uint8_t k = loot_before; k < progression.enemyLootCount(); ++k) {
                        const auto& drop = *progression.enemyLoot(k);
                        log->add("enemy loot pending entity=%lu lot=%lu key=%lu count=%lu point=%.3f %.3f %.3f",
                                 (unsigned long)drop.entity, (unsigned long)drop.lot, (unsigned long)drop.key,
                                 (unsigned long)drop.count, drop.position.x, drop.position.y, drop.position.z);
                    }
                } else {
                    a.react = clip >= 0 ? cd.anims[clip].duration : 0.5f;
                }
                if (enemyAiForActor(A, i) >= 0) {
                    log->add("AI combat entity %ld: CombatWorld hit=%s incoming=%.1f applied=%.1f hp=%.1f point=%.2f %.2f %.2f frame=%lu",
                             (long)a.progression_key, dies ? "killed" : "staggered", physical,
                             std::fmin(hp_before, actual_damage),
                             a.health > 0 ? a.health : 0.0f, h.point.x, h.point.y, h.point.z, (unsigned long)frame);
                    log->add("combat event attacker=player victim_entity=%ld event=player_attack result=%s incoming=%.1f applied=%.1f frame=%lu",
                             (long)a.progression_key, dies ? "killed" : "staggered", physical,
                             std::fmin(hp_before, actual_damage), (unsigned long)frame);
                    if (dies) {
                        log->add("AI entity %ld death at frame=%lu", (long)a.progression_key, (unsigned long)frame);
                        log->add("combat event attacker=player victim_entity=%ld event=death result=dead frame=%lu",
                                 (long)a.progression_key, (unsigned long)frame);
                    }
                } else {
                    logf("hit %s (%.0f left%s) at %.2f %.2f %.2f, frame %lu", A->world.name(a.ch),
                         a.health > 0 ? a.health : 0.0f, dies ? ", dead" : "", h.point.x, h.point.y, h.point.z,
                         (unsigned long)frame);
                    log->add("combat event attacker=player victim_entity=%ld event=player_attack result=%s incoming=%.1f applied=%.1f frame=%lu",
                             (long)a.progression_key, dies ? "killed" : "staggered", physical,
                             std::fmin(hp_before, actual_damage), (unsigned long)frame);
                }
            }
        }
    }
}

void updateNpcAttacks(Actors* A, const CharacterController& player, float dt, const WorldCollision& world) {
    if (!A->npc_attacks.count()) return;
    NpcState st[kMaxActors];
    NpcCommand cmd[kMaxActors];
    NpcAdmission busy_reason[kMaxActors]{};
    const Vec3 pp = player.position();
    for (int i = 0; i < A->actor_count; i++) {
        const Actor& a = A->actors[i];
        CharTransform t;
        if(a.dormant)t.position=a.home; // no instance while its residency unit sleeps
        A->world.getTransform(a.ch, &t);
        A->combat.setPosition(a.combat, t.position);
        st[i].feet = t.position;
        st[i].yaw = 2.0f * std::atan2(t.rotation[1], t.rotation[3]);  // rotations about +y only
        st[i].busy = a.react > 0;
        const int ai_index = enemyAiForActor(A, i);
        if(ai_index>=0)st[i].source_recovery=A->enemy_ai[ai_index].controller.settings().source_plan &&
                                           !A->enemy_ai[ai_index].source_ai.error();
        st[i].alive = !a.interaction_only && !a.critical_reserved && a.can_attack && a.aliveForGameplay() &&
                      (ai_index>=0 ? player.health()>0 : actorActive(A,i));
        // Eligibility is not life state: an alive recovering NPC must retain its cooldown.
        if(ai_index>=0 && !A->enemy_ai[ai_index].output.may_attack &&
           A->npc_attacks.phase(i)!=NpcAttackPhase::Attacking) {
            st[i].busy=true;busy_reason[i]=NpcAdmission::Ineligible;
        }
        if(ai_index>=0 && A->enemy_ai[ai_index].output.attack_clip) {
            const auto& decision=A->enemy_ai[ai_index].output;
            st[i].source_attack_facing=decision.source_attack_facing;
            st[i].attack_turn_remaining=decision.attack_turn_remaining;
            st[i].attack_turn_tolerance=decision.attack_turn_tolerance;
            for(int k=0;k<a.attack_count;++k)if(a.attack_clips[k]==decision.attack_clip)st[i].requested_attack=k;
            st[i].combo_continue=decision.combo_continue && st[i].requested_attack>=0;
            st[i].source_combo_window=decision.source_combo_window;
            if(st[i].requested_attack<0){st[i].busy=true;busy_reason[i]=NpcAdmission::Unavailable;} // no substituted clip for unsupported source actions
            if(sourceHumanoid(a.progression_key) &&
               (!A->enemy_ai[ai_index].guard.canAct() || sourceHumanoidAttackCost(decision.attack_clip,a.progression_key)<0)) {
                st[i].busy=true;busy_reason[i]=NpcAdmission::Unavailable;
            }
            if(decision.preferred_range>0) {
                const auto& data=A->models[a.model].data;NpcProjectileEvent projectile;
                const bool source_projectile=npcProjectileWindow(data,animationIndex(data,decision.attack_clip),&projectile);
                // A source projectile already passed perception/LOS. The melee
                // one-metre band stranded tower crossbows8m above their target.
                const float height=source_projectile?A->enemy_ai[ai_index].controller.settings().vertical_range:1.f;
                A->npc_attacks.setAttackRange(i,decision.preferred_range,decision.preferred_range+1,height);
            }
        }
        const float dx = pp.x - t.position.x, dz = pp.z - t.position.z;
        const float leave_reach=A->npc_attacks.leaveReach(i);
        if (st[i].alive && (st[i].source_attack_facing || dx * dx + dz * dz <= leave_reach * leave_reach)) {
            // a wall between them: it does not see the player (chest to chest)
            const Vec3 from = t.position + Vec3(0, 1.2f, 0), to = pp + Vec3(0, 1.2f, 0);
            const Vec3 d = to - from;
            const float len = length(d);
            SurfaceHit hit;
            if (len > 0.05f && world.raycast(from, d * (1.0f / len), len, &hit)) {
                if(ai_index>=0){st[i].busy=true;busy_reason[i]=NpcAdmission::Occluded;}
                else st[i].alive=false;
                if (ai_index >= 0 && A->npc_attacks.phase(i) == NpcAttackPhase::Attacking) {
                    A->npc_attacks.interrupt(i);
                    endNpcSwing(A, A->actors[i]);
                    if (!A->actors[i].dead && A->actors[i].react <= 0.0f) playIdle(A, A->actors[i], 0.12f);
                    logf("AI attack entity=%ld interrupted: LOS blocked", (long)a.progression_key);
                }
            }
        }
    }
    A->npc_attacks.update(st, pp, player.health() > 0, dt, cmd);
    if(A->combat_pressure) {
        const auto active=uint32_t(A->npc_attacks.attackers());
        if(active>A->pressure_group_peak)A->pressure_group_peak=active;
        if(active>uint32_t(A->npc_attacks.settings().max_attackers))++A->pressure_group_over_limit;
    }
    if(A->combat_pressure && A->npc_attacks.attackers()>=0 && A->npc_attacks.attackers()<=3)
        A->pressure_slot_seconds[A->npc_attacks.attackers()]+=dt;
    for (int i = 0; i < A->actor_count; i++) {
        Actor& a = A->actors[i];
        const int ai_index = enemyAiForActor(A, i);
        if (ai_index >= 0 && cmd[i].start >= 0 && !A->enemy_ai[ai_index].output.may_attack) {
            // Defense in depth: the legacy proximity group may schedule this Hollow only while
            // the FSM explicitly grants an in-range attack opportunity.
            logf("AI attack invariant entity=%ld rejected proximity command=%d state=%s",
                 (long)a.progression_key, cmd[i].start, hollowAiStateName(A->enemy_ai[ai_index].output.state));
            A->npc_attacks.interrupt(i);
            cmd[i].start = -1;
        }
        if(A->combat_pressure && ai_index>=0) {
            auto& ai=A->enemy_ai[ai_index];const auto& o=ai.output;
            if(cmd[i].admission==NpcAdmission::Busy && busy_reason[i]!=NpcAdmission::None)
                cmd[i].admission=busy_reason[i]; // diagnostic reason only; command ownership unchanged
            ai.pressure.sample(unsigned(o.state),dt,o.target_visible,
                o.move || o.state==HollowAiState::Tactic || o.state==HollowAiState::Evade ||
                o.state==HollowAiState::Action || A->npc_attacks.phase(i)==NpcAttackPhase::Attacking ||
                A->npc_attacks.phase(i)==NpcAttackPhase::Cooldown,
                o.may_attack,cmd[i].admission,ai.pressure_nav_failed,ai.source_ai.decisions());
            if(A->world.onScreen(a.ch))ai.pressure.draw_visible_seconds+=dt;
            if(cmd[i].start>=0)++ai.pressure.admissions;
        }
        const NpcAttackPhase phase = A->npc_attacks.phase(i);
        if(a.critical_reserved)continue;
        if (cmd[i].yaw != st[i].yaw) A->world.setYaw(a.ch, cmd[i].yaw);
        if (phase != NpcAttackPhase::Idle && !a.engaged && st[i].alive) {  // turned to the player: demo cycle ends
            a.engaged = true;
            if (a.react <= 0) playIdle(A, a, 0.25f);
        }
        if (cmd[i].start >= 0) {
            const CharacterData& cd = A->models[a.model].data;
            const uint32_t clip_id = a.attack_clips[cmd[i].start];
            const int clip = animationIndex(cd, clip_id);
            const AnimHandle h = A->world.animation(a.ch);
            AnimPlayParams p;
            p.loop = AnimLoop::Once;
            p.fade = 0.15f;
            const bool animation_started=A->anim.play(h, clip, p);
            if(A->combat_pressure && ai_index>=0) {
                if(animation_started) {
                    const auto* variant=sourceNpcVariant(a.progression_key);
                    A->enemy_ai[ai_index].pressure.started(clip_id,variant?variant->offset:0);
                }
                else ++A->enemy_ai[ai_index].pressure.animation_failures;
            }
            if(sourceHumanoid(a.progression_key) && ai_index>=0 && animation_started) {
                auto& guard=A->enemy_ai[ai_index].guard;const float before=guard.stamina();
                guard.spend(sourceHumanoidAttackCost(clip_id,a.progression_key));
                logf("humanoid stamina attack entity=%ld clip=%lu SP=%.0f->%.0f",long(a.progression_key),(unsigned long)clip_id,before,guard.stamina());
            }
            a.arrow_emitted=false;
            A->anim.setForcedLod(h, 0);  // active hit volumes need the pose every frame, on screen or not
            NpcProjectileEvent projectile;
            const bool projectile_clip=npcProjectileWindow(cd,clip,&projectile);
            if(projectile_clip) {a.window0=projectile.time;a.window1=a.window0;}
            else if(!attackWindow(cd, clip, &a.window0, &a.window1))a.window0=a.window1=0;
            A->combat.endSwing(a.swing);
            const bool tae_driver=ai_index>=0 && A->enemy_ai[ai_index].use_tae_attack_driver;
            a.swing = a.blade >= 0 && !tae_driver ? A->combat.beginSwing(a.combat) : -1;
            a.has_prev = false;
            if (ai_index >= 0) {
                if(A->enemy_ai[ai_index].awake)A->enemy_ai[ai_index].awake->tae_attack_driver.endAll(A->combat);
                A->enemy_ai[ai_index].attack_prev_time=A->enemy_ai[ai_index].root_prev_time=0;
            }
            if (ai_index >= 0) {
                A->enemy_ai[ai_index].attack_starts++;
                logf("AI attack entity=%ld animation=%lu window=%.3f..%.3f CombatWorld swing=%d hit_driver=%s",
                             (long)a.progression_key, (unsigned long)clip_id, a.window0, a.window1, a.swing,
                     projectile_clip ? "TAE-Bullet" : tae_driver ? "TAE-AtkParam" : "weapon-HITV");
            } else {
                A->legacy_attack_starts++;
            }
        } else if (a.swing >= 0 && phase != NpcAttackPhase::Attacking) {  // played out: stand again
            endNpcSwing(A, a);
            if (!a.dead && a.react <= 0) playIdle(A, a, 0.25f);
        } else if(phase==NpcAttackPhase::Cooldown && !a.dead && a.react<=0) {
            const auto& cd=A->models[a.model].data;
            NpcProjectileEvent projectile;
            if(a.ranged || npcProjectileWindow(cd,A->anim.clip(A->world.animation(a.ch)),&projectile)) {
                if(A->anim.clip(A->world.animation(a.ch))!=animationIndex(cd,kTargetIdleClip))playIdle(A,a,0.25f);
                A->anim.setForcedLod(A->world.animation(a.ch),-1);
            }
        }
        if(A->combat_pressure && ai_index>=0) {
            auto& ai=A->enemy_ai[ai_index];auto s=ai.pressure.decision_input;
            s.goal=ai.controller.sourceGoal();s.child=ai.output.attack_clip;s.state=unsigned(ai.output.state);
            s.remaining=ai.controller.sourceRemaining();s.admission=cmd[i].admission;
            s.decisions=ai.source_ai.decisions();s.responses=ai.source_ai.interruptResponses();
            s.windows=ai.pressure.hit_windows;s.completed_goal=ai.output.completed_goal;s.result=ai.output.goal_result;
            const auto& cd=A->models[a.model].data;const int clip=A->anim.clip(A->world.animation(a.ch));
            s.animation=clip>=0&&unsigned(clip)<cd.anim_count?cd.anims[clip].id:0;
            s.delay=CombatDelay::Perception;
            if(!a.aliveForGameplay() || !player.health())s.delay=CombatDelay::Inactive;
            else if(a.react>0)s.delay=CombatDelay::Stagger;
            else if(ai.output.unsupported_action || ai.source_ai.error())s.delay=CombatDelay::Unsupported;
            else if(cmd[i].admission==NpcAdmission::Slots)s.delay=CombatDelay::Slot;
            else if(phase==NpcAttackPhase::Attacking)s.delay=CombatDelay::Animation;
            else if(phase==NpcAttackPhase::Cooldown || ai.output.state==HollowAiState::Recover)s.delay=CombatDelay::Recovery;
            else if(ai.pressure_nav_failed || (ai.output.move && !ai.path_valid))s.delay=CombatDelay::Navigation;
            else if(ai.output.state==HollowAiState::Tactic) {
                switch(ai.controller.sourceTactic()) {
                    case HollowTactic::Wait:s.delay=CombatDelay::SourceWait;break;
                    case HollowTactic::Side:s.delay=CombatDelay::SourceSide;break;
                    case HollowTactic::Turn:s.delay=CombatDelay::SourceTurn;break;
                    default:s.delay=CombatDelay::SourceMove;break;
                }
            } else if(ai.output.state==HollowAiState::Evade)s.delay=CombatDelay::SourceStep;
            else if(ai.output.state==HollowAiState::Action)s.delay=CombatDelay::Animation;
            else if(s.goal)s.delay=CombatDelay::Preparation;
            else if(ai.output.target_visible && ai.output.state==HollowAiState::Chase)s.delay=CombatDelay::EmptyGoal;
            else if(ai.output.state==HollowAiState::Idle)s.delay=CombatDelay::Inactive;
            logCombatDecision(A->combat_pressure,a.progression_key,ai.pressure,s,dt,ai.source_ai.queuedGoals(),ai.source_ai.queuedCursor());
        }
    }
}

void emitPlayerBomb(Actors* A,BombUse& use,const CharacterController& player,ProgressionState& inventory,
                    const CollisionQuery& collision,bool locked,Vec3 target) {
    const uint32_t goods=use.takeRelease();if(!goods)return;
    const auto* b=bomb_source::item(goods);
    if(!b || !inventory.has(goods) || player.health()<=0 || A->player_model<0 || !A->scratch_model || !collision.valid())return;
    const auto& style=bomb_source::kStyles[b->style];
    const auto& cd=A->models[A->player_model].data;uint32_t dummy=cd.dummy_count;
    for(uint32_t i=0;i<cd.dummy_count;++i)if(cd.dummies[i].ref_id==style.dummy)dummy=i;
    CharTransform transform;transform.position=player.position();quatFromYaw(player.yaw()+float(M_PI),transform.rotation);
    const PoseSource pose{nullptr,{},A->scratch_model};Vec3 origin;
    if(!dummyWorldPosition(cd,dummy,pose,transformMatrix(transform),&origin)) {
        logf("Thrown goods %lu rejected: dummy%lu unavailable; item retained",(unsigned long)goods,(unsigned long)style.dummy);return;
    }
    // Prevent a hand penetrating a wall from placing its projectile on the far side.
    CollisionHit wall;const Vec3 chest=player.position()+Vec3(0,1.1f,0);
    if(collision.sweepSphere(chest,b->radius,origin-chest,{},&wall))origin=chest;
    const Vec3 delta=locked?target-origin:Vec3(-std::sin(player.yaw()),0,-std::cos(player.yaw()));
    const bool spawned=A->projectiles.spawn(A->combat,A->player_combat,origin,playerBombAim(delta,b->pitch),playerBombSpec(*b));
    if(spawned){inventory.consume(goods);observePlayerCombat(A,HollowTargetShot);}
    logf("%s TAE65 goods=%lu clip=%lu dummy=%lu bullet=%lu child=%lu attack=%lu spawned=%u remaining=%lu origin=(%.4f %.4f %.4f); %s",
         b->lure>0?"Alluring Skull":"Firebomb",(unsigned long)goods,(unsigned long)style.clip,(unsigned long)style.dummy,
         (unsigned long)b->bullet,(unsigned long)b->child,(unsigned long)b->attack,unsigned(spawned),
         (unsigned long)inventory.quantity(goods),origin.x,origin.y,origin.z,spawned?"consumed once":"pool rejection; item retained");
}

void emitPlayerArrow(Actors* A,BowUse& bow,const CharacterController& player,ProgressionState& inventory,
                     const CollisionQuery& collision,bool aimed,Vec3 sight,const Vec3* precision_eye) {
    if(!bow.takeShot(player,inventory))return;
    if(A->player_model<0 || !A->scratch_model || !collision.valid())return;
    const auto& cd=A->models[A->player_model].data;
    uint32_t muzzle=cd.dummy_count;
    for(uint32_t i=0;i<cd.dummy_count;++i)if(cd.dummies[i].ref_id==bow_source::kMuzzle)muzzle=i;
    CharTransform transform;transform.position=player.position();
    const float yaw=player.yaw()+float(M_PI);
    quatFromYaw(yaw,transform.rotation);
    // updatePlayerPose has just evaluated these model matrices. PoseSource expects
    // bone-model transforms, not the skin matrices which already include inverse bind.
    const PoseSource pose{nullptr,{},A->scratch_model};Vec3 origin;
    if(!dummyWorldPosition(cd,muzzle,pose,transformMatrix(transform),&origin)) {
        logf("player bow: launch rejected (source c0000 dummy 2 unavailable)");return;
    }
    const Vec3 chest=player.position()+Vec3(0,1.1f,0);
    CollisionHit obstruction;
    if(collision.sweepSphere(chest,bow_source::kRadius,origin-chest,{},&obstruction)) {
        logf("player bow: launch blocked between player and muzzle; arrow retained");return;
    }
    const auto* weapon=supportedEquipment(bow_source::kWeapon);
    if(!weapon)return;
    const bool stats=unsigned(inventory.stats().get(Attribute::Strength))*3/2>=weapon->required_strength &&
                     inventory.stats().get(Attribute::Dexterity)>=weapon->required_dexterity;
    const auto* ammo=bow_source::ammo(bow.ammo());
    if(!ammo)return;
    const auto attack=equippedKnightArrow(inventory.weapon(),ammo->id,inventory.stats());
    if(!attack.supported)return;
    ProjectileSpec spec;
    spec.speed=ammo->speed;spec.acceleration=ammo->acceleration;
    spec.max_speed=ammo->max_speed;spec.gravity=ammo->gravity;spec.range=ammo->range;
    spec.far_acceleration=ammo->far_acceleration;spec.far_gravity=ammo->far_gravity;
    spec.lifetime=ammo->lifetime;spec.radius=ammo->radius;spec.source_bullet=ammo->bullet;
    spec.source_physical=attack.source_physical;
    spec.damage=spec.source_physical;spec.legacy_damage=spec.source_physical*kPlayerPhysicalScale;
    spec.stamina_damage=attack.stamina_damage;spec.attribute=attack.attribute;spec.unblockable=attack.unblockable;
    spec.impact_attack=ammo->attack; // AtkParam_Pc 2000..2006: what the arrow does to a breakable prop
    // Precision sight already stops at the nearest map surface. Converge the
    // offset muzzle on a receiving body under that exact ray when it is nearer.
    // A distant world-only target otherwise puts close bodies under the crosshair
    // while the arrow passes beside them. ProjectilePool still tests muzzle/world
    // occlusion and moving body contacts during flight; this is not a damage hit.
    CombatRayHit aimed_body;
    if(aimed && precision_eye && A->combat.raycast(A->player_combat,*precision_eye,sight,&aimed_body) &&
       dot(aimed_body.point-origin,sight-origin)>0) {
        sight=aimed_body.point;
        if(A->combat_log)logf("player precision target=%d part=%d fraction=%.6f point=(%.6f %.6f %.6f)",
            aimed_body.target,aimed_body.part,aimed_body.fraction,sight.x,sight.y,sight.z);
    }
    const Vec3 aim=aimed?sight-origin:forwardFromAngles(player.yaw(),0);
    if(A->combat_log && A->hellkite_boss.active() && length(aim)>0) {
        const Vec3 ray=aim*(ammo->range/length(aim));CollisionHit wall;
        const bool blocked=collision.sweepSphere(origin,spec.radius,ray,{},&wall);
        const Vec3 end=origin+ray*(blocked?wall.fraction:1.f);
        logBossContactGeometry(*A,A->hellkite_boss,"arrow-launch-ray",-1,0,origin,end,spec.radius);
        logf("player arrow aim=(%.6f %.6f %.6f) world_blocked=%u fraction=%.6f part=%u",
             aim.x,aim.y,aim.z,unsigned(blocked),blocked?wall.fraction:1.f,blocked?wall.surface.part:0);
    }
    const bool spawned=A->projectiles.spawn(A->combat,A->player_combat,origin,aim,spec);
    // No code can mutate the inventory between the validated takeShot and this
    // synchronous consume. Pool exhaustion / missing assets consume no ammunition.
    if(spawned) {
        inventory.consume(inventoryKey(ItemKind::Weapon,ammo->id));
        observePlayerCombat(A,HollowTargetShot);
    }
    logf("player bow clip=%lu TAE2=0 dummy=2 ammo_id=%lu behavior=%lu bullet=%lu attack=%lu spawned=%u remaining=%lu AR=%.2f under_stats=%u aimed=%u muzzle=(%.3f %.3f %.3f)",
         (unsigned long)player.actionClipId(),(unsigned long)ammo->id,(unsigned long)ammo->behavior,
         (unsigned long)ammo->bullet,(unsigned long)ammo->attack,unsigned(spawned),
         (unsigned long)inventory.quantity(ItemKind::Weapon,ammo->id),spec.source_physical,unsigned(!stats),unsigned(aimed),origin.x,origin.y,origin.z);
}

void updateNpcProjectiles(Actors* A,const CharacterController& player,const CollisionQuery& collision,float dt) {
    for(int i=0;i<A->actor_count;++i) {
        Actor& a=A->actors[i];
        if(!a.ownsOutgoingCombat()||a.arrow_emitted||A->npc_attacks.phase(i)!=NpcAttackPhase::Attacking)continue;
        const CharacterData& cd=A->models[a.model].data;
        const AnimHandle h=A->world.animation(a.ch);
        NpcProjectileEvent event;
        if(!npcProjectileWindow(cd,A->anim.clip(h),&event)||A->anim.time(h)<event.time)continue;
        a.arrow_emitted=true;
        CharTransform transform;Vec3 origin;
        const PoseSource pose{&A->anim,h,nullptr};
        if(!A->world.getTransform(a.ch,&transform)||!dummyWorldPosition(cd,uint32_t(event.dummy),pose,transformMatrix(transform),&origin)) {
            logf("projectile entity=%ld rejected: source dummy pose unavailable",(long)a.progression_key);continue;
        }
        const ProjectileSpec spec=npcProjectileSpec(event.bullet);
        const Vec3 aim=npcProjectileAim(player.position()+Vec3(0,.9f,0)-origin,event.bullet);
        const bool spawned=A->projectiles.spawn(A->combat,a.combat,origin,aim,spec);
        logf("projectile release entity=%ld clip=%lu TAE2=%.6f judge=%lu bullet=%lu child=%lu attack=%lu dummy=%ld spawned=%u origin=(%.3f %.3f %.3f)",
             (long)a.progression_key,(unsigned long)cd.anims[A->anim.clip(h)].id,event.time,(unsigned long)event.judge,
             (unsigned long)event.bullet,(unsigned long)spec.hit_bullet,(unsigned long)event.attack,
             (long)cd.dummies[event.dummy].ref_id,unsigned(spawned),origin.x,origin.y,origin.z);
    }
    A->projectiles.update(A->combat,collision,dt);
}

void updateNpcAttackMotion(Actors* A,const CharacterController& player,const NavMesh& navmesh,const CollisionQuery& collision) {
    if(!navmesh.valid() || !collision.valid())return;
    for(int n=0;n<A->enemy_ai_count;++n) {
        EnemyAiRuntime& ai=A->enemy_ai[n];Actor& actor=A->actors[ai.actor];
        if(!actor.aliveForGameplay() || (actor.ranged && !ai.variant_action.running()) || actor.react>0 ||
           (A->npc_attacks.phase(ai.actor)!=NpcAttackPhase::Attacking && ai.output.state!=HollowAiState::Evade &&
            ai.output.state!=HollowAiState::Action))continue;
        const auto handle=A->world.animation(actor.ch);const int clip=A->anim.clip(handle);
        const auto& data=A->models[actor.model].data;const float now=A->anim.time(handle);
        Vec3 local;const float before=ai.root_prev_time;ai.root_prev_time=now;
        if(clip<0 || now<=before || !rootMotionDelta(data,uint32_t(clip),before,now,&local))continue;
        local.y=0; // supported ground attacks: native aerial/unsupported drop goals are not enabled
        if(length(local)<0.00001f)continue;
        CharTransform transform;if(!A->world.getTransform(actor.ch,&transform))continue;
        const float yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]),c=std::cos(yaw),s=std::sin(yaw);
        const Vec3 delta(c*local.x+s*local.z,0,-s*local.x+c*local.z);
        NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
        NavLocateResult start;
        if(locateOnNavmesh(navmesh,transform.position,1.5f,2,0.75f,filter,&start)==NavLocate::None ||
           start.distance>0.75f || std::fabs(start.point.pos.y-transform.position.y)>0.65f)continue;
        NavRaycastHit ray;
        if(!navmesh.raycast(start.point,transform.position+delta,filter,&ray,32) || ray.fraction<1.0f)continue;
        UprightBody bodies[kMaxActors+1];uint32_t count=0;
        if(player.health()>0)bodies[count++]={player.position(),player.settings().radius,player.settings().height};
        for(int other=0;other<A->actor_count && count<kMaxActors+1;++other)if(other!=ai.actor && A->actors[other].aliveForGameplay()) {
            const auto shape=optionalAttackMotionBody(A->actors[other].progression_key);
            bodies[count++]={actorFeet(A,other),shape.radius,shape.height};
        }
        const auto body=optionalAttackMotionBody(actor.progression_key);
        const auto moved=moveLargeBody(collision,CollisionFilter(),body,transform.position,delta,bodies,count,true);
        NavLocateResult end;
        if(!moved.on_ground || locateOnNavmesh(navmesh,moved.feet,1.5f,2,0.75f,filter,&end)==NavLocate::None ||
           end.distance>0.75f || std::fabs(end.point.pos.y-moved.feet.y)>0.65f)continue;
        A->world.setPosition(actor.ch,moved.feet);A->combat.setPosition(actor.combat,moved.feet);
    }
}

void updateNpcSwings(Actors* A) {
    for (int i = 0; i < A->actor_count; i++) {
        Actor& a = A->actors[i];
        const int ai_index = enemyAiForActor(A, i);
        if(!a.ownsOutgoingCombat()) {
            endNpcSwing(A,a);
            if(ai_index>=0)A->enemy_ai[ai_index].attack_prev_time=A->anim.time(A->world.animation(a.ch));
            continue;
        }
        if (ai_index >= 0 && A->enemy_ai[ai_index].use_tae_attack_driver) { // owning combat: not dormant, awake
            EnemyAiRuntime& ai = A->enemy_ai[ai_index];
            const CharacterData& cd = A->models[a.model].data;
            const AnimHandle handle = A->world.animation(a.ch);
            const int clip = A->anim.clip(handle);
            const float now = A->anim.time(handle);
            // A sampled attack clip alone is not permission to deal damage.
            // Source attack/action ownership admits TAE; neutral/event/reaction
            // cancellation above leaves the incoming hurtbox untouched.
            if(A->npc_attacks.phase(i)!=NpcAttackPhase::Attacking &&
               ai.output.state!=HollowAiState::Evade && ai.output.state!=HollowAiState::Action) {
                ai.awake->tae_attack_driver.endAll(A->combat);ai.attack_prev_time=now;
                continue;
            }
            const auto before=ai.awake->tae_attack_driver.stats();
            CharTransform transform;
            if (A->world.getTransform(a.ch, &transform)) {
                const PoseSource pose{&A->anim, handle, nullptr};
                ai.awake->tae_attack_driver.update(A->combat, a.combat, cd, clip, ai.attack_prev_time, now,
                                            pose, transformMatrix(transform));
            }
            const auto& after=ai.awake->tae_attack_driver.stats();
            if(A->combat_pressure)ai.pressure.hit_windows+=after.windows_opened-before.windows_opened;
            if(A->combat_log && (before.windows_opened!=after.windows_opened ||
               before.windows_closed!=after.windows_closed || before.hits!=after.hits))
                logf("combat TAE attacker_entity=%ld clip=%lu interval=%.6f..%.6f opened=%lu closed=%lu hits=%lu",
                    (long)a.progression_key,(unsigned long)(clip>=0?cd.anims[clip].id:0),ai.attack_prev_time,now,
                    (unsigned long)(after.windows_opened-before.windows_opened),
                    (unsigned long)(after.windows_closed-before.windows_closed),(unsigned long)(after.hits-before.hits));
            // The open attack windows' volumes against breakable props, with the AtkParam_Npc row's atkObj.
            // This frame's pose only: the driver keeps the previous volumes to itself.
            if(A->breakables) {
                const TaeAttackDriver::Window* windows=nullptr;
                const uint32_t open=ai.awake->tae_attack_driver.activeWindows(&windows);
                for(uint32_t k=0;k<open;++k) {
                    const auto& w=windows[k];
                    if(w.swing<0 || !w.attack || w.attack->ref_type!=dsf::kAttackRefAtkParam)continue;
                    const uint8_t obj=breakable_source::atkObjNpc(w.attack->ref_id);
                    if(!obj)continue;
                    for(uint32_t v=0;v<w.volume_count;++v)
                        A->breakables->sweepCapsule(w.volumes[v].a,w.volumes[v].b,w.volumes[v].a,w.volumes[v].b,
                                                    w.volumes[v].radius,obj,BreakSource::NpcAttack);
                }
            }
            ai.attack_prev_time = now;
            if (A->npc_attacks.phase(i) != NpcAttackPhase::Attacking && ai.output.state!=HollowAiState::Evade &&
                ai.output.state!=HollowAiState::Action)
                A->anim.setForcedLod(handle, -1);
            continue;
        }
        if (a.swing < 0 || a.blade < 0) continue;
        const float t = A->anim.time(A->world.animation(a.ch));
        const CharacterData& cd = A->models[a.model].data;
        const dsf::CharHitVolume& hv = cd.hit_volumes[a.blade];
        Mat34 bone;
        if (t < a.window0 || t >= a.window1 || !A->world.boneWorldTransform(a.ch, hv.bone, &bone)) {
            a.has_prev = false;
            continue;
        }
        Mat34 inv_bind;
        memcpy(inv_bind.m, cd.bones[hv.bone].inv_bind, sizeof(inv_bind.m));
        const Mat34 skin = mul34(bone, inv_bind);
        const Vec3 a1 = applyMat34(skin, Vec3(hv.a[0], hv.a[1], hv.a[2]));
        const Vec3 b1 = applyMat34(skin, Vec3(hv.b[0], hv.b[1], hv.b[2]));
        A->combat.sweep(a.swing, a.has_prev ? a.a0 : a1, a.has_prev ? a.b0 : b1, a1, b1, hv.radius);
        a.a0 = a1;
        a.b0 = b1;
        a.has_prev = true;
    }
}

} // namespace ds::runtime
