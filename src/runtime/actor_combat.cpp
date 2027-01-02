#include "actor_integration.h"
#include "people_actions.h"
#include "source_boss.h"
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
#include <new>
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
        if (!A->actors[i].aliveForGameplay() || A->actors[i].ally()) continue;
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
    if (!a.aliveForGameplay() || a.shut || a.combat < 0) return false;
    if (A->use_view_groups && !a.roams && a.instance >= 0) {  // the groups turn most away
        const uint32_t* g = A->models[a.model].data.instances[a.instance].draw_groups;
        if ((g[0] | g[1] | g[2] | g[3]) && !((g[0] & A->view_groups[0]) | (g[1] & A->view_groups[1]) |
                                             (g[2] & A->view_groups[2]) | (g[3] & A->view_groups[3])))
            return false;
    }
    return A->world.visible(a.ch) && A->combat.enabled(a.combat);
}

Vec3 actorFeet(const Actors* A, int i) {
    if (i >= 0 && i < A->actor_count) {  // the lock ids below start at kMaxActors
        const CharTransform* t = A->world.transform(A->actors[i].ch);
        return t ? t->position : Vec3();
    }
    if(i==kHellkiteLockId && A->hellkite_boss.active())return A->hellkite_boss.feet();
    if(i==kTaurusLockId && A->taurus_boss.active())return A->taurus_boss.feet();
    if(const int g=gargoyleOfLock(i);g>=0 && A->gargoyles[g].boss.active())return A->gargoyles[g].boss.feet();
    if(const SourceBoss* b=sourceBossOfLock(A,i))return b->actor.feet();
    if (i == kAsylumBossLockId && A->asylum_boss_spawned) return A->asylum_boss.feet();
    return Vec3();
}

Vec3 actorGround(const Actors* A, int i) {
    return actorFeet(A,i)+Vec3(0,i>=0 && i<A->actor_count?A->actors[i].sunk:0.f,0);
}

static uint8_t natureOfCombatant(const Actors* A,int combatant) {
    if(const int i=actorOfCombatant(A,combatant);i>=0)return A->actors[i].nature;
    if(const auto* b=sourceBossOfCombatant(A,combatant))return weapon_versus::natureOf(b->npc->key);
    if(const int g=gargoyleOfCombatant(A,combatant);g>=0)return weapon_versus::natureOf(g?bell_gargoyle_source::kSecond:bell_gargoyle_source::kFirst);
    if(A->taurus_boss.active() && combatant==A->taurus_boss.combatant())return weapon_versus::natureOf(taurus_source::kEntity);
    if(A->asylum_boss_spawned && combatant==A->asylum_boss.combatant())return weapon_versus::natureOf(1810800);
    if(A->hellkite_boss.active() && combatant==A->hellkite_boss.combatant())return weapon_versus::natureOf(hellkite_source::kEntity);
    return 0;
}
static bool amongGhosts(const PlayerEffects* effects,const ProgressionState& progression) {
    return (effects && effects->has(effect_source::State(weapon_versus::kStateAmongGhosts))) || progression.flag(bonfire_source::kCurseFlag);
}

uint32_t lockCandidates(const Actors* A, LockCandidate* out, uint32_t max) {
    uint32_t n = 0;
    for (int i = 0; i < A->actor_count && n < max; i++)
        if (actorActive(A, i) && !A->actors[i].ally() && !stanceFlag(A, A->actors[i], 49)) out[n++] = LockCandidate{i, actorGround(A, i),lockIdentity(A,i)};
    if (n < max && A->asylum_boss_spawned && A->asylum_boss_controller.healthBarVisible() &&
        A->world.visible(A->asylum_boss.handle()) && A->asylum_boss_controller.hp() > 0.0f)
        out[n++] = LockCandidate{kAsylumBossLockId, A->asylum_boss.feet(),lockIdentity(A,kAsylumBossLockId)};
    if(n<max && A->taurus_hud && A->taurus_controller.hp()>0)out[n++]={kTaurusLockId,A->taurus_boss.feet(),lockIdentity(A,kTaurusLockId)};
    for(int g=0;g<2;++g)if(n<max && lockState(A,kGargoyleLockId+g)==LockTargetState::Active)
        out[n++]={kGargoyleLockId+g,A->gargoyles[g].boss.feet(),lockIdentity(A,kGargoyleLockId+g)};
    for(int k=0;k<A->boss_count && n<max;++k)if(lockState(A,kSourceBossLockId+k)==LockTargetState::Active)
        out[n++]={kSourceBossLockId+k,A->bosses[k].actor.feet(),lockIdentity(A,kSourceBossLockId+k)};
    if(n<max && A->hellkite_boss.active() && A->hellkite_battle.alive() && A->world.visible(A->hellkite_actor))
        out[n++]={kHellkiteLockId,A->hellkite_boss.feet(),lockIdentity(A,kHellkiteLockId)};
    return n;
}

uint32_t lockIdentity(const Actors* A,int i) {
    const int gargoyle=gargoyleOfLock(i);
    const SourceBoss* boss=sourceBossOfLock(A,i);
    const CharHandle handle=boss?boss->actor.handle():gargoyle>=0?A->gargoyles[gargoyle].boss.handle():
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
    if(const SourceBoss* b=sourceBossOfLock(A,i))
        return !b->placed() || b->prop || (b->bar<0 && !b->dead) || b->unseen()?LockTargetState::Inactive:
            b->dead || b->controller.hp()<=0?LockTargetState::Dead:LockTargetState::Active;
    if (i == kAsylumBossLockId)
        return !A->asylum_boss_spawned || !A->asylum_boss_controller.healthBarVisible()
                   ? LockTargetState::Inactive
                   : A->asylum_boss_controller.hp() <= 0.0f ? LockTargetState::Dead : LockTargetState::Active;
    if (i < 0 || i >= A->actor_count) return LockTargetState::Inactive;
    if (A->actors[i].dead) return LockTargetState::Dead;
    return actorActive(A, i) && !stanceFlag(A, A->actors[i], 49) ? LockTargetState::Active : LockTargetState::Inactive;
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
    // A catalyst has no row: its mesh and the cast clips are in the catalyst pack.
    if(magic_source::catalyst(item))return magic_source::kCatalystPackGroup;
    const auto* e=supportedEquipment(item);
    return e?e->pack_group:0;
}

void requestPlayerWeaponPacks(Actors* A,const ProgressionState& progression) {
    if(A->weapon_packs_active)A->weapon_packs.want(weaponPackGroup(progression.weapon()),weaponPackGroup(progression.shield()));
}

void requestPlayerCastPack(Actors* A,const ProgressionState& progression) {
    if(!A->weapon_packs_active)return;
    uint8_t pack=0;
    const auto* spell=magic_source::spell(progression.selectedSpell());
    if(spell && (catalystCasts(progression.weapon(),spell->school) || catalystCasts(progression.shield(),spell->school)))
        for(const auto& c:magic_source::kCastClips)if(c.motion==spell->motion)pack=c.pack;
    if(pack==A->cast_pack)return;
    if(A->cast_pack)A->weapon_packs.unpin(A->cast_pack);
    if(pack)A->weapon_packs.pin(pack);
    A->cast_pack=pack;
}

void requestPlayerRollPack(Actors* A,const ProgressionState& progression) {
    const bool wanted=A->weapon_packs_active && equippedRollClass(progression)==kNimbleRollClass;
    if(wanted==A->roll_pack)return;
    if(wanted)A->weapon_packs.pin(loadout_source::kNimblePack);
    else A->weapon_packs.unpin(loadout_source::kNimblePack);
    A->roll_pack=wanted;
}

uint32_t requestPlayerGuardPack(Actors* A,uint32_t weapon) {
    const uint8_t stance=A->weapon_packs_active && weapon?twoHandGuardStance(supportedEquipment(weapon)):uint8_t(0);
    const uint8_t pack=stance?uint8_t(kTwoHandGuardPack+stance):uint8_t(0);
    if(pack!=A->guard_pack) {
        if(A->guard_pack)A->weapon_packs.unpin(A->guard_pack);
        if(pack)A->weapon_packs.pin(pack);
        A->guard_pack=pack;
    }
    return pack && A->weapon_packs.ready(pack)?stance*10000u:0;
}

namespace {
void holdPack(Actors* A,uint8_t pack,bool wanted,bool* held) {
    wanted=wanted && A->weapon_packs_active;
    if(wanted==*held)return;
    if(wanted)A->weapon_packs.pin(pack);else A->weapon_packs.unpin(pack);
    *held=wanted;
}
}
void requestPlayerSparePack(Actors* A,bool wanted,bool stone,bool lens) {
    holdPack(A,warp_source::kPack,wanted || lens,&A->spare_pack);   // the Binoculars go up by the powder's clip
    holdPack(A,guide_items::kStonePack,stone,&A->stone_pack);
    holdPack(A,guide_items::kLensPack,lens,&A->lens_pack);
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
    // Either hand holds a catalyst (ProgressionState::equip); it is usable once wp_a41 is in the view.
    if(magic_source::catalyst(item)) {
        const uint8_t group=magic_source::kCatalystPackGroup;
        return A->weapon_packs_active && !(A->weapon_packs.failed(group) && !A->weapon_packs.outOfMemory(group));
    }
    const auto* e=supportedEquipment(item);
    if(!e || (left?!leftHandItem(e):e->left))return false;   // left: shields and leftHandEquipable weapons
    const uint8_t group=e->pack_group;
    // An animated weapon has no mesh in c0000 or in the pack, only its clips there: the model is its rig.
    const bool rigged=weaponRigModel(item)!=0;
    if(e->pack_bit==combat_source::kNoPackBit && !rigged)return playerEquipmentPresent(playerView(A),item,left);
    if(!group || !A->weapon_packs_active || (A->weapon_packs.failed(group) && !A->weapon_packs.outOfMemory(group)))return false;
    const CharacterData* pack=A->weapon_packs.pack(group);
    return !pack || rigged || packWeaponPresent(*pack,playerView(A),item);  // not in the view yet: it loads after equip
}

int bindPlayerEvades(Actors* A,CharacterController& player,const SourceActionInputs& inputs,unsigned weight_class) {
    const CharacterData& c=playerView(A);
    CharacterController::EvadeClip evade[CharacterController::kMaxEvadeClips];
    int count=0;
    // The nimble rolls are a clip pack's. Until it is in the view, and without it, the player rolls as class 1.
    constexpr combat_source::RollClass nimble{kNimbleRollClass,loadout_source::kNimbleMove,{loadout_source::kNimbleRolls[0],
        loadout_source::kNimbleRolls[1],loadout_source::kNimbleRolls[2],loadout_source::kNimbleRolls[3]}};
    if(weight_class==kNimbleRollClass)for(uint32_t id:nimble.clips)if(animationIndex(c,id)<0)weight_class=1;
    const combat_source::RollClass* source_class=weight_class==kNimbleRollClass?&nimble:nullptr;
    for(const auto& r:combat_source::kRollClasses)if(r.weight_class==weight_class)source_class=&r;
    if(!source_class){logf("player roll class unavailable class=%u",weight_class);return player.setEvadeClips(nullptr,0);}
    // A clip that moves the player by its own recorded path: a roll, or the running jump.
    const auto read=[&](uint32_t id,CharacterController::EvadeClip& e) {
        const int ai=animationIndex(c,id);Vec3 total;
        if(ai<0 || !rootMotionDelta(c,uint32_t(ai),0,c.anims[ai].duration,&total))return false;
        const float len=std::sqrt(total.x*total.x+total.z*total.z);
        if(len<.05f)return false;
        e.clip_id=id;e.duration=c.anims[ai].duration;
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
        return true;
    };
    for(uint32_t id:source_class->clips)if(read(id,evade[count]))++count;
    // MoveParam.dashEscapeF is 900 in every weight class (rows 0/5/10/15/16); ESD machine 1 state 36 takes the roll's 30
    // stamina and asks for more than 10, and what may follow it is what may follow a roll.
    constexpr uint32_t kRunningJump=900;
    CharacterController::EvadeClip leap;
    if(!player.setLeapClip(read(kRunningJump,leap)?leap:CharacterController::EvadeClip{}))logf("player running jump clip %lu unavailable",(unsigned long)kRunningJump);
    const int bound=player.setEvadeClips(evade,count);
    logf("player roll source class=%u MoveParam=%lu clips=%u/%u/%u/%u bound=%d",weight_class,
         (unsigned long)source_class->move_param,(unsigned)source_class->clips[0],(unsigned)source_class->clips[1],
         (unsigned)source_class->clips[2],(unsigned)source_class->clips[3],bound);
    return bound;
}

void bindPlayerReaction(Actors* A,CharacterController& player,const SourceActionInputs& inputs,bool petrified) {
    if(player.state()!=CharacterState::Dead && A->death_pack){A->weapon_packs.unpin(A->death_pack);A->death_pack=0;}
    if(!player.reactionClipId() || player.reactionBound())return;
    if(player.state()==CharacterState::Dead) {
        if(petrified)player.chooseDeath(kPetrifiedClip);
        const uint8_t pack=A->weapon_packs_active?deathPack(player.reactionClipId()):0;
        if(pack!=A->death_pack) {
            if(A->death_pack)A->weapon_packs.unpin(A->death_pack);
            if(pack)A->weapon_packs.pin(pack);
            A->death_pack=pack;
        }
        if(!pack || A->weapon_packs.failed(pack)){player.refuseReaction();return;}
        if(!A->weapon_packs.ready(pack))return;
    }
    const CharacterData& c=playerView(A);
    const uint32_t id=player.reactionClipId();const int index=animationIndex(c,id);
    CharacterController::ActionClip clip;
    const bool bound=index>=0 && actionClip(c,id,&clip) &&
        (player.state()==CharacterState::Dead || sourceActionWindows(c,unsigned(index),&clip,inputs,true)) && player.bindReaction(clip);
    if(!bound)player.refuseReaction();
    if(A->combat_log || !bound)logf("player reaction clip=%lu bound=%u length=%.2f travel=%.2f",(unsigned long)id,unsigned(bound),
                                    clip.duration,clip.count?clip.distance[clip.count-1]:0.f);
}

void bindPlayerReactionWindows(Actors* A,CharacterController& player,const SourceActionInputs& inputs,uint32_t shield,uint32_t two_hand_family) {
    const CharacterData& c=playerView(A);
    for(uint32_t id:{110u,2000u}) {
        const int ai=animationIndex(c,id);CharacterController::ActionClip reaction;
        const bool bound=ai>=0 && actionClip(c,id,&reaction) &&
            sourceActionWindows(c,unsigned(ai),&reaction,inputs,true) &&
            player.setReactionClip(id==110?HitResult::GuardBroken:HitResult::Staggered,reaction);
        logf("player reaction source clip=%lu gates_bound=%u",(unsigned long)id,unsigned(bound));
    }
    const auto* equipment=supportedEquipment(shield);
    const unsigned motion=equipment && !two_hand_family ? equipment->guard_motion : 0;
    for(unsigned level:{1u,3u,4u}) {
        const uint32_t id=two_hand_family+(level==1?140u:level==3?141u:142u)+motion*5;
        const int ai=animationIndex(c,id);CharacterController::ActionClip reaction;
        const bool bound=ai>=0 && actionClip(c,id,&reaction) &&
            sourceActionWindows(c,unsigned(ai),&reaction,inputs,true) && player.setGuardReactionClip(level,reaction);
        logf("player guard source action=%u clip=%lu bound=%u",level,(unsigned long)id,unsigned(bound));
    }
    CharacterController::ActionClip raise,loop;
    const uint32_t raise_id=two_hand_family+100+motion*2,loop_id=two_hand_family+1+motion*2;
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
                                    bool two,const AttackModifiers& modifiers,float* w0,float* w1,EquippedAttack* second) {
    PlayerHitSequence hits;*second=EquippedAttack();
    const auto* first=playerMotionRow(weapon,id,0);
    float a0=0,a1=0;bool other=false;
    if(!first || !judgeAttackWindow(c,anim,int32_t(first->judge),&a0,&a1,&other) || !other)return hits;
    hits.judge=int32_t(first->judge);*w0=a0;*w1=a1;
    const auto* row=playerMotionRow(weapon,id,1);
    float b0=0,b1=0;
    if(!row || !judgeAttackWindow(c,anim,int32_t(row->judge),&b0,&b1) || b0<a1)return hits;
    const auto attack=equippedKnightAttack(weapon,id,stats,two,1,modifiers);
    if(!attack.supported)return hits;
    hits.second_judge=int32_t(row->judge);hits.second_start=b0;*w1=b1;*second=attack;
    return hits;
}

static AttackModifiers playerAttackModifiers(const Actors* A,const CharacterController& player,uint32_t weapon) {
    AttackModifiers m=A->player_loadout?attackModifiers(*A->player_loadout,player.health()/player.maxHealth(),weapon):AttackModifiers();
    m.rate*=A->player_attack_rate;return m;
}
// The damage fields of the hit the player's swing carries now.
static void setAttackValues(PlayerAttack* at,const EquippedAttack& e) {
    at->damage=e.damage;at->source_physical=e.source_physical;at->attribute=e.attribute;
    for(unsigned i=0;i<3;++i)at->element[i]=e.element[i];
    at->stamina_damage=e.stamina_damage;at->unblockable=e.unblockable;
    at->legacy_damage=e.damage*kPlayerPhysicalScale;
    at->atk_obj=breakable_source::atkObjPc(e.attack);
    at->whip=combat_source::whipStrike(e.attack);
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
    const auto* source_weapon=supportedEquipment(weapon);
    if(!supportedMelee(source_weapon))return admission("weapon-family");
    const bool whip=source_weapon->motion==combat_source::kWhipMotion;
    const int blade=playerWeaponBlade(c,weapon);
    if(const char* refusal=whip?weaponRigRefusal(A,weapon,false):blade<0?"weapon-dummy":nullptr)return admission(refusal);
    const uint32_t cur = player->actionClipId();
    const bool continuation=cur!=0 && player->canChain() && equippedKnightAttack(weapon,cur,stats,two).supported;
    bool backstep=false;for(uint32_t step:context_source::kBacksteps)backstep|=cur==step;
    const bool contextual=!heavy && !falling && ((backstep && cur!=696 && player->canChain()) ||
        (player->state()==CharacterState::Rolling && (A->player_loadout?equippedWeightClass(*A->player_loadout):equippedWeightClass(weapon,shield,stats))!=4 &&
         player->canTransition(CharacterController::ActionClip::Attack)) || player->running());
    // The weapon's own row names the clip of a logical one (a special weapon plays its own group's).
    const uint32_t family=two?4000u:3000u;
    const uint32_t id = context ? equippedMotionClip(weapon,family+(context-3000)) : falling ? equippedMotionClip(weapon,family+800) :
        contextual ? equippedMotionClip(weapon,family+(player->state()==CharacterState::Rolling?900:500)) :
        equippedKnightAttackClip(weapon,heavy,cur,player->canChain(),two);
    const auto* kick=moveset_source::kick(id);
    const auto* bullet=playerBullet(weapon,id);
    const int ai = animationIndex(c, id);
    CharacterController::ActionClip clip;
    float w0 = 0, w1 = 0;
    // A heavy that only launches its weapon's bullet has no strike window of its own.
    if (ai < 0 || (!kick && !playerAttackWindow(c, ai, &w0, &w1) && !bullet) || !actionClip(c, id, &clip)) return admission("startup-animation-or-TAE");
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
    const AttackModifiers modifiers=playerAttackModifiers(A,*player,weapon);
    const EquippedAttack equipment=equippedKnightAttack(weapon,id,stats,two,0,modifiers);
    if(!equipment.supported)return admission("equipment-source-binding");
    EquippedAttack second;
    const PlayerHitSequence hits=kick?PlayerHitSequence():playerHits(c,ai,weapon,id,stats,two,modifiers,&w0,&w1,&second);
    // One stamina charge per swing: a two-hit clip pays both behaviours at admission (port policy;
    // every shipped hit 1 costs 0 SP, BehaviorParam_PC stamina).
    clip.stamina_cost=hits.multi()?equipment.stamina+second.stamina:equipment.stamina;
    clip.source_stamina=true;
    if(falling) {
        CharacterController::ActionClip air,land;
        const uint32_t air_id=equippedMotionClip(weapon,family+801),land_id=equippedMotionClip(weapon,family+810);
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
    at.clip = id;at.falling=falling;at.weapon=weapon;at.stats=stats;at.modifiers=modifiers;at.two_hand=two;at.kick=kick!=nullptr;at.body_dummy=body_dummy;
    at.previous={0,player->position(),player->yaw()};
    at.blade = blade;
    at.window0 = w0;
    at.window1 = w1;
    setAttackValues(&at,equipment);
    at.heavy = heavy;
    at.bullet=bullet;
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
    const bool whip=supportedEquipment(left)->motion==combat_source::kWhipMotion;
    if(const char* refusal=whip?weaponRigRefusal(A,left,true):
       blade<0 || c.hit_volumes[blade].bone!=uint32_t(A->right_hand_bone)?"weapon-dummy":nullptr)return refuse(refusal);
    const int ai=animationIndex(c,id);
    CharacterController::ActionClip clip;float w0=0,w1=0;
    if(ai<0 || !leftAttackWindow(c,ai,&w0,&w1) || !actionClip(c,id,&clip))return refuse("startup-animation-or-TAE");
    const auto inputs=A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(right,left,stats);
    if(!sourceActionWindows(c,unsigned(ai),&clip,inputs))return refuse("startup-action-windows");
    const AttackModifiers modifiers=playerAttackModifiers(A,*player,left);
    const EquippedAttack equipment=equippedKnightAttack(left,id,stats,false,0,modifiers);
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
    at.clip=id;at.weapon=left;at.stats=stats;at.modifiers=modifiers;at.left_hand=true;
    at.previous={0,player->position(),player->yaw()};
    at.blade=blade;at.window0=w0;at.window1=w1;
    setAttackValues(&at,equipment);
    at.swing=A->combat.beginSwing(A->player_combat);
    if(A->combat_log)
        logf("player left attack weapon=%lu right=%lu clip=%lu behavior=%lu AtkParam_Pc=%lu stamina=%.1f source_rating=%.2f window=%.2f-%.2f swing=%d",
             (unsigned long)left,(unsigned long)right,(unsigned long)id,(unsigned long)equipment.behavior,
             (unsigned long)equipment.attack,equipment.stamina,equipment.damage,w0,w1,at.swing);
    return true;
}

bool updatePlayerAttack(Actors* A, const CharacterController& player,const CollisionQuery* map,const CollisionFilter& walls) {
    PlayerAttack& at = A->attack;
    if(at.critical || at.parry)return false; // source TAE304 is owned by the paired transaction
    if (at.swing < 0) return false;
    if(at.falling && player.fallingAction() && player.actionClipId()!=at.clip) {
        const uint32_t id=player.actionClipId();const auto e=equippedKnightAttack(at.weapon,id,at.stats,at.two_hand,0,at.modifiers);
        const auto& data=playerView(A);const int index=animationIndex(data,id);
        if(e.supported && index>=0 && playerAttackWindow(data,index,&at.window0,&at.window1)) {
            at.clip=id;at.previous={0,player.position(),player.yaw()};at.feedback.cancel();
            setAttackValues(&at,e);
            at.hits=playerHits(data,index,at.weapon,id,at.stats,at.two_hand,at.modifiers,&at.window0,&at.window1,&at.second);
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
    const bool blade_valid=at.whip || at.kick || (at.blade>=0 && uint32_t(at.blade)<c.hit_volume_count);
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
            if(at.whip)sweepPlayerWhipFrame(A->combat,at.swing,c,A->player_anim,playerWhipPose(A,at.weapon,at.left_hand,at.clip),
                                            *at.whip,at.left_hand,at.previous,boundary,A->scratch_model,A->player_skin,A->breakables,at.atk_obj);
            else sweepPlayerMeleeFrame(A->combat,at.swing,c,A->player_anim,at.blade,at.previous,boundary,A->scratch_model,A->player_skin,
                                       A->breakables,at.atk_obj,nullptr,-1,at.hits.judge);
            at.previous={0,boundary.feet,boundary.yaw};
        }
    }
    const auto* kick=at.kick?moveset_source::kick(at.clip):nullptr;
    const auto* held=supportedEquipment(at.weapon);
    WallProbe* wall=map && held && !kick && !at.whip && !at.falling && blade_valid?&at.wall:nullptr;
    const auto aim=[&](uint32_t attack) {
        Mat34 bind;const auto& volume=c.hit_volumes[at.blade];
        if(wall->attack==attack || !bindWorld(c.bones[volume.bone],&bind))return;
        aimWallProbe(wall,attack,held->model,volume,bind);
        wall->map=map;wall->filter=walls;
    };
    if(wall)aim(at.hits.hit?at.second.attack:equippedKnightAttack(at.weapon,at.clip,at.stats,at.two_hand).attack);
    PlayerMeleeSamples first_hit;
    if(!kick && at.hits.secondDue(t)) {
        // Task 10b: hit 0's events up to now on its own swing, then hit 1 on a fresh channel-0 swing
        // (beginSwing ends hit 0's); each hit strikes a target once, hit 1 may strike hit 0's targets.
        first_hit=sweepPlayerMeleeFrame(A->combat,at.swing,c,A->player_anim,at.blade,at.previous,now,A->scratch_model,A->player_skin,
                                        A->breakables,at.atk_obj,nullptr,-1,at.hits.judge,wall);
        const bool met=wall && wall->touched;
        if(wall && !met)aim(at.second.attack);
        at.hits.first_swing=at.swing;at.hits.hit=1;at.hits.judge=at.hits.second_judge;
        at.swing=A->combat.beginSwing(A->player_combat);
        if(A->combat_log)logf("player attack second hit clip=%lu judge=%ld behavior=%lu AtkParam_Pc=%lu swing=%d first_swing=%d time=%.4f",
            (unsigned long)at.clip,(long)at.hits.judge,(unsigned long)at.second.behavior,(unsigned long)at.second.attack,
            at.swing,at.hits.first_swing,t);
    }
    auto sampled=kick?sweepPlayerBodyFrame(A->combat,at.swing,c,A->player_anim,at.body_dummy,kick->radius,
                        kick->start,kick->end,at.previous,now,A->scratch_model,A->player_skin,A->breakables,at.atk_obj):
                 at.whip?sweepPlayerWhipFrame(A->combat,at.swing,c,A->player_anim,playerWhipPose(A,at.weapon,at.left_hand,at.clip),*at.whip,
                        at.left_hand,at.previous,now,A->scratch_model,A->player_skin,A->breakables,at.atk_obj):
                        sweepPlayerMeleeFrame(A->combat,at.swing,c,A->player_anim,at.blade,at.previous,now,A->scratch_model,A->player_skin,
                                              A->breakables,at.hits.hit?at.second_atk_obj:at.atk_obj,
                                              at.left_hand?&A->left_hand_frame:nullptr,A->left_hand_bone,at.hits.judge,wall);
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
    const EquippedAttack attack=equippedKnightBullet(at.weapon,at.clip,at.stats,at.two_hand,at.modifiers);
    const bool sphere=b && b->kind==combat_source::BulletKind::Sphere;
    if(!b || !attack.supported || !collision.valid() || b->link_first+b->link_count>sizeof(combat_source::kBulletLinks)/sizeof(combat_source::kBulletLinks[0]))return;
    Vec3 origin=at.bullet_origin;
    const Vec3 chest=player.position()+Vec3(0,1.1f,0);
    CollisionHit obstruction;
    const auto& root=combat_source::kBulletLinks[b->link_first];
    // Line of sight, not a root-radius sweep: the slam holds dummy 1 about 9 cm above the
    // floor, closer than the 0.1 m root radius. Walkable ground in between (slope, stairs)
    // starts the wave where the blade meets it; a wall cancels the bullet.
    if(collision.raycast(chest,origin-chest,1,A->projectiles.mapFilter(),&obstruction)) {
        if(!(obstruction.surface.flags&1)) {
            logf("player bullet clip=%lu bullet=%lu: launch blocked between player and dummy %u at fraction=%.4f normal=(%.3f %.3f %.3f)",
                 (unsigned long)at.clip,(unsigned long)b->bullet,unsigned(b->dummy),obstruction.fraction,
                 obstruction.normal.x,obstruction.normal.y,obstruction.normal.z);
            return;
        }
        origin=obstruction.point+obstruction.normal*(sphere?.1f:root.radius);
    }
    ProjectileSpec spec;
    // A beam accelerates to its top speed and may burst where it ends; a sphere is a burst at the dummy.
    spec.speed=spec.max_speed=spec.minimum_speed=sphere?1.f:root.speed;spec.range=root.range;
    if(root.max_speed>root.speed){spec.max_speed=root.max_speed;spec.acceleration=spec.far_acceleration=root.acceleration;}
    if(root.blast_radius>0) {
        spec.hit_bullet=root.id;spec.blast_radius=root.blast_radius;spec.blast_max_radius=root.blast_max_radius;
        spec.blast_spread=root.blast_spread;spec.blast_lifetime=root.blast_life;
    }
    spec.blast_at_origin=sphere;
    spec.gravity=root.gravity;spec.far_gravity=root.far_gravity;
    spec.lifetime=root.life;spec.radius=sphere?.1f:root.radius;spec.source_bullet=b->bullet;
    spec.source_physical=attack.source_physical;spec.damage=spec.source_physical;
    for(unsigned i=0;i<3;++i)spec.element[i]=attack.element[i];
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
    // Those who stand call this every frame: the clip is looked for when something it depends on has changed.
    const CharacterData& data=A->models[a.model].data;IdleChoice& c=a.idle;
    if(c.anims!=data.anims || c.anim_count!=data.anim_count || c.key!=a.progression_key || c.revision!=map_encounter::g_revision ||
       c.offset!=a.variant_offset || c.standby!=a.standby || c.resting!=resting)
        c={data.anims,data.anim_count,a.progression_key,map_encounter::g_revision,a.variant_offset,a.standby,resting,
           animationIndex(data,actorIdleAnimationId(a,data,resting))};
    playActorLoop(A->anim,A->world.animation(a.ch),c.clip,fade);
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

namespace {
// Whether a hit may build a status up, read before it lands: the native hurt gate, and the guarded-hit bit that a guard
// break does not clear.
struct StatusGate {
    bool admitted,guarded;
    StatusGate(const CharacterController& player,const HitInfo& hit)
        :admitted(player.health()>0 && !player.invulnerable()),guarded(player.guardedStatusContact(hit)) {}
};
// The build-ups of an enemy's attack row and of its bullet. A curse that breaks out kills at once.
void playerStatusContact(const Actors* A,CharacterController& player,ProgressionState& progression,PlayerEffects& effects,
                         uint32_t bullet,uint32_t attack,const StatusGate& gate,DeferredLog* log,uint32_t frame) {
    const ailment_source::Effect* rows[]={ailment_source::ofBullet(bullet),ailment_source::ofAttack(attack)};
    const uint32_t guard_weapon=A->player_hands && A->player_hands->mode()==HumanoidWeaponMode::RightTwoHand
        ?progression.weapon():progression.shield();
    for(const auto* row:rows) {
        if(!row)continue;
        const auto status=effects.contact(row,gate.admitted && player.health()>0,1.f,
            gate.guarded?equippedStatusGuard(guard_weapon,row->kind):0.f);
        if(status==PlayerEffects::Contact::Rejected)continue;
        progression.markPlayerStateChanged();
        const auto& a=effects.ailment(row->kind);
        log->add("status contact kind=%u effect=%lu bullet=%lu attack=%lu guarded=%u result=%u tolerance=%u/%u HP=%.9f remaining=%.9f frame=%lu",
            unsigned(row->kind),(unsigned long)row->id,(unsigned long)bullet,(unsigned long)attack,unsigned(gate.guarded),unsigned(status),
            unsigned(a.tolerance),unsigned(a.capacity),player.health(),a.remaining,(unsigned long)frame);
        if(effects.petrified())player.kill();
    }
}
// What the player's weapon or arrow (`blow`, nullptr: nothing) does beside its damage: the build-up on the enemy with
// NpcParam row `npc`, and what it does to its wielder. Every accepted contact counts, a guarded one too.
// What a mist or a touch of the player's spell does to whom it reached: no damage, its SpEffect. Acid Surge (1220) wears
// down the arms of a human alone, which enemies here do not have.
void touchEnemy(Actors* A,const HitEvent& h,uint32_t effect,DeferredLog* log,uint32_t frame) {
    constexpr uint32_t kCharm=630;
    const auto* row=ailment_source::effect(effect);
    SourceBoss* const boss=sourceBossOfCombatant(A,h.target);
    const int id=boss?-1:actorOfCombatant(A,h.target);
    if(!boss && id<0)return;
    const uint32_t key=boss?boss->npc->key:A->actors[id].progression_key;
    if(effect==kCharm) {
        const bool taken=!boss && charm(A,id);
        log->add("charm entity=%lu taken=%u frame=%lu",(unsigned long)key,unsigned(taken),(unsigned long)frame);
        return;
    }
    if(effect==bomb_source::kTalismanDry) {              // both effects of the cloud last equally long
        if(boss || !A->actors[id].touchable() || A->actors[id].interaction_only)return;
        A->actors[id].talisman=bomb_source::kTalismanSeconds;
        log->add("talisman entity=%lu seconds=%.0f frame=%lu",(unsigned long)key,A->actors[id].talisman,(unsigned long)frame);
        return;
    }
    const auto* source=boss?&boss->npc->profile:sourceNpcVariant(key);
    if(!row || !source || (boss?boss->invincible || !boss->fighting():!A->actors[id].touchable() || A->actors[id].interaction_only))return;
    auto& ailments=boss?boss->ailments:A->actors[id].ailments;
    const auto status=ailments.contact(source->npc,row,0);
    const auto& a=ailments.ailment(row->kind);
    log->add("spell status contact entity=%lu effect=%lu result=%u tolerance=%u/%u frame=%lu",(unsigned long)key,(unsigned long)effect,
        unsigned(status),unsigned(a.tolerance),unsigned(a.capacity),(unsigned long)frame);
}
void blowStatus(const ailment_source::Blow* blow,EnemyAilments& target,uint32_t npc,float guard_percent,
                CharacterController* player,ProgressionState& progression,PlayerEffects* effects,DeferredLog* log,uint32_t frame) {
    if(!blow)return;
    if(blow->effect!=ailment_source::kNone) {
        const auto& row=ailment_source::kEffects[blow->effect];
        const auto status=target.contact(npc,&row,guard_percent);
        const auto& a=target.ailment(row.kind);
        log->add("enemy status contact npc=%lu kind=%u effect=%lu guard=%.0f result=%u tolerance=%u/%u frame=%lu",(unsigned long)npc,
            unsigned(row.kind),(unsigned long)row.id,guard_percent,unsigned(status),unsigned(a.tolerance),unsigned(a.capacity),(unsigned long)frame);
    }
    if(!player || player->health()<=0)return;
    if(blow->own!=ailment_source::kNone && effects &&
       effects->contact(&ailment_source::kEffects[blow->own],true,1,0)!=PlayerEffects::Contact::Rejected)progression.markPlayerStateChanged();
    const float change=float(blow->own_hp)*kNpcPhysicalScale;
    if(change>0)player->heal(change);
    else if(change<0)player->drainHealth(-change);
}
// Percent of a build-up that the guard of an enemy keeps off: the weapon or shield a human guards with, else its NpcParam row.
float enemyStatusGuard(const EnemyAiRuntime& ai,uint32_t key,uint32_t npc,ailment_source::Kind kind) {
    if(ai.guard.native())if(const auto* person=people::byKey(key)) {
        const uint32_t weapon=person->source->weapons[ai.guard.guardMotion()==2?ai.weapon_slot&1:2];
        return weapon?equippedStatusGuard(weapon,kind):0;
    }
    return EnemyAilments::guard(npc,kind);
}
} // namespace

uint32_t shotAttack(const ProjectilePool::Shot& shot,ProjectilePool::Phase by,uint32_t caster) {
    const uint32_t own=shot.attack(by);
    return !own || sourceNpcAttack(own,caster)?own:shot.spec.source_attack;
}

bool npcEvades(const Actors* A,int actor) {
    const Actor& a=A->actors[actor];
    const int ai=enemyAiForActor(A,actor);
    if(!sourceHumanoid(a.progression_key) || ai<0 || A->enemy_ai[ai].controller.state()!=HollowAiState::Evade)return false;
    const auto h=A->world.animation(a.ch);const int clip=A->anim.clip(h);
    return clip>=0 && sourceActionFlag(A->models[a.model].data,unsigned(clip),A->anim.time(h),8);
}

void npcGuardCuts(const EnemyAiRuntime& ai,uint32_t key,float cuts[3]) {
    cuts[0]=cuts[1]=cuts[2]=0;
    if(ai.guard.native()) {
        if(const auto* profile=humanoidProfile(key)) {
            const auto* native=ai.guard.guardMotion()==2?profile->sword_guard:profile->shield_guard;
            for(unsigned k=0;k<3;++k)cuts[k]=native[k+1];
        }
    } else if(const auto* source=sourceNpcVariant(key)) {
        if(const auto* npc=coating_source::guard(source->npc)){cuts[0]=npc->magic;cuts[1]=npc->fire;cuts[2]=npc->lightning;}
    }
}

void npcGuardReaction(Actors* A,int actor,uint8_t damage_level,bool broken) {
    Actor& a=A->actors[actor];
    EnemyAiRuntime& ai=A->enemy_ai[enemyAiForActor(A,actor)];
    const CharacterData& cd=A->models[a.model].data;
    if(broken) {endNpcSwing(A,a);A->npc_attacks.interrupt(actor);}
    uint32_t reaction_id=actorAnimationId(a,cd,kTargetHeavyFlinch);
    if(ai.equipment.ready()) {
        const auto action=sourceGuardAction(damage_level,ai.guard.guardLevel());
        reaction_id=broken?110u:(action==1?140u:action==3?141u:action==4?142u:0u)+ai.guard.guardMotion()*5;
        ai.guard_reacting=!broken && reaction_id!=0;
        if(broken)ai.equipment.cancel();
    }
    A->world.setExternalSkinMatrices(a.ch,nullptr,0);
    const int reaction=animationIndex(cd,reaction_id);
    if(reaction>=0) {AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=0.08f;
        A->anim.play(A->world.animation(a.ch),reaction,p);a.react=cd.anims[reaction].duration;}
}

// How strongly the guard of an enemy holds against a blow: its NpcParam's, or the shield or two-handed weapon of a person.
static int enemyGuardStrength(const Actors& A,const Actor& a) {
    if(const auto* p=people::byKey(a.progression_key)) {
        const auto& ai=A.enemy_ai[a.ai_slot];
        const auto* w=repelWeapon(p->source->weapons[ai.guard.guardMotion()==2?people::kRight:people::kLeft]);
        return w?w->guard:0;
    }
    const auto* variant=sourceNpcVariant(a.progression_key);
    return variant?npcSteadiness(variant->npc).guard:0;
}
// The player's weapon bounces off a guard or a body that is not weaker than the blow, and wears twice.
static bool bouncePlayer(Actors* A,CharacterController* player,ProgressionState& progression,uint32_t attack,int against) {
    if(against<=0 || A->attack.kick || A->attack.critical ||
       playerBlowStrength(A->attack.weapon,attack,progression.wearState(ItemKind::Weapon,A->attack.weapon))>against)return false;
    const uint32_t clip=bounceClip(A->attack.weapon,A->attack.two_hand,A->attack.left_hand);
    if(!clip || animationIndex(playerView(A),clip)<0 || !player->rebound(clip,kBounceStamina))return false;
    A->wear_changed|=uint8_t(progression.wearWeapon(A->attack.weapon,false));
    return true;
}
bool bouncePlayerOffWall(Actors* A,CharacterController* player,ProgressionState& progression) {
    PlayerAttack& at=A->attack;
    if(at.swing<0 || !at.wall.touched)return false;
    at.wall.touched=false;
    const uint32_t clip=bounceClip(at.weapon,at.two_hand,at.left_hand);
    // The stamina a guard takes (kBounceStamina) is not known for a wall: none.
    if(!clip || animationIndex(playerView(A),clip)<0 || !player->rebound(clip,0))return false;
    A->wear_changed|=uint8_t(progression.wearWeapon(at.weapon,true));
    logf("player bounce off a wall weapon=%lu attack=%lu point=(%.2f %.2f %.2f) normal=(%.2f %.2f %.2f)",(unsigned long)at.weapon,
         (unsigned long)at.wall.attack,at.wall.point.x,at.wall.point.y,at.wall.point.z,at.wall.normal.x,at.wall.normal.y,at.wall.normal.z);
    return true;
}
// An enemy's blow bounces off the player's guard: a00_3500, or 3501 of a model that has only that.
static bool bounceEnemy(Actors* A,int actor,uint32_t attack,const CharacterController& player,const ProgressionState& progression) {
    const uint32_t held=player.combatSettings().source_guard_two_handed?progression.weapon():progression.shield();
    const int strength=npcImpact(attack).strength;
    if(strength>playerGuardStrength(held,player.combatSettings().source_guard_requirements_met,progression.wearState(ItemKind::Weapon,held)))return false;
    Actor& a=A->actors[actor];const CharacterData& cd=A->models[a.model].data;
    int clip=animationIndex(cd,actorAnimationId(a,cd,3500));
    if(clip<0)clip=animationIndex(cd,actorAnimationId(a,cd,3501));
    if(clip<0)return false;
    A->npc_attacks.interrupt(actor);endNpcSwing(A,a);A->world.setExternalSkinMatrices(a.ch,nullptr,0);
    AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=.05f;
    if(A->anim.play(A->world.animation(a.ch),clip,p))a.react=cd.anims[clip].duration;
    return true;
}
// The blow that makes an enemy reel slides it as far as its weight lets it (NpcParam knockbackRate).
static void pushEnemy(Actor& a,Vec3 feet,const CharacterController& player,uint32_t attack,unsigned level) {
    const auto* variant=sourceNpcVariant(a.progression_key);
    Vec3 way=feet-player.position();way.y=0;
    const float far=length(way);
    a.push={};a.push_time=0;
    if(!variant || !(far>1e-3f))return;
    a.push_way=way*(1/far);
    a.push=slideMotion(damageReaction(level,BlowSide::Front,0).slide,float(playerImpact(attack).push_cm)*.01f*
                       (1-float(npcSteadiness(variant->npc).steady)*.01f)*pushFacing(player.yaw(),way));
}

NpcBlow receiveNpcBlow(Actors* A,int actor,float damage,NpcFlinch flinch,ProgressionState& progression,const WorldCollision& collision) {
    Actor& a=A->actors[actor];
    const int ai=enemyAiForActor(A,actor);
    const float before=a.health;
    a.health=a.left(damage);a.engaged=true;
    const auto& cd=A->models[a.model].data;
    NpcBlow out;
    out.receiving=actorAnimationId(a,cd,a.health<=0?kTargetDeathClip:flinch==NpcFlinch::Light?kTargetLightFlinch:kTargetHeavyFlinch);
    out.clip=animationIndex(cd,out.receiving);
    out.reacts=a.health<=0 || flinch==NpcFlinch::Heavy || (flinch==NpcFlinch::Light && out.clip>=0);
    if(out.reacts){A->npc_attacks.interrupt(actor);endNpcSwing(A,a);}
    if(out.reacts && out.clip>=0) {AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=.08f;A->anim.play(A->world.animation(a.ch),out.clip,motion);}
    if(a.health<=0) {
        a.dead=true;A->combat.setEnabled(a.combat,false);
        if(ai>=0)A->enemy_ai[ai].controller.markDead();
        if(a.helper)return out;
        ++A->kills;
        SurfaceHit ground;const auto feet=actorFeet(A,actor);
        const bool support=collision.raycast(feet+Vec3(0,.5f,0),Vec3(0,-1,0),2,&ground)&&ground.normal.y>=.6f;
        out.reward=progression.defeatEnemy(a.progression_key,support?&ground.point:nullptr);
    } else {
        if(out.reacts)a.react=out.clip>=0?cd.anims[out.clip].duration:.5f;
        if(ai>=0)A->enemy_ai[ai].combat_events_pending|=hollowHitEvents(before,a.health);
    }
    return out;
}

void advanceEnemyAilments(Actors* A,ProgressionState& progression,const WorldCollision& collision,float dt) {
    for(int i=0;i<A->actor_count;++i) {
        Actor& a=A->actors[i];
        if(a.talisman>0)a.talisman=a.dead?0:std::fmax(0.f,a.talisman-dt);
        if(!a.ailments.busy() || !a.aliveForGameplay() || a.critical_reserved)continue;
        const float loss=a.ailments.advance(dt,a.max_health),before=a.health;
        if(loss<=0)continue;
        if(a.left(loss)>0)a.health=a.left(loss);
        else receiveNpcBlow(A,i,loss,NpcFlinch::None,progression,collision);
        a.health_feedback.hit(before,a.health);
        logf("enemy status tick entity=%ld source_HP=%.2f HP=%.2f/%.2f dead=%u",long(a.progression_key),loss,a.health,a.max_health,unsigned(a.dead));
    }
    for(int i=0;i<A->boss_count;++i) {
        SourceBoss& b=A->bosses[i];
        if(!b.ailments.busy() || !b.fighting())continue;
        const float loss=b.ailments.advance(dt,b.controller.maxHp());
        if(loss<=0)continue;
        const bool killed=b.hurt(loss,-1,true);
        logf("boss %lu status tick source_HP=%.2f HP=%.2f dead=%u",(unsigned long)b.npc->key,loss,b.controller.hp(),unsigned(killed));
    }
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
            if(A->traps.strike(h.target))continue;     // an object whose script waits for a blow
            const bool trap=A->traps.owns(h.attacker);
            if(gate_crush || burg_fire || trap || breath>=0 || (h.attacker==A->hellkite_fire_owner && A->hellkite_fire_owner>=0) ||
               (A->hellkite_boss.active() && h.attacker==A->hellkite_boss.combatant())) {
                if(!gate_crush && !burg_fire && !trap && breath<0 && (A->hellkite_suspended || player->health()<=0))continue;
                if((burg_fire || trap || breath>=0) && h.target==A->player_combat && player->health()<=0)continue;
                // Bell Gargoyle breath: the swing of the live bullets and their window's AtkParam_Npc row
                // (53500/53501), one player hit per hit record (GargoyleBreath::hitAllowed on breath_clock).
                auto* gargoyle=breath>=0?&A->gargoyles[breath]:nullptr;
                if(gargoyle && h.target==A->player_combat && !gargoyle->breath.hitAllowed(gargoyle->breath_clock))continue;
                // Direct breath and propagation use distinct source attack IDs
                // through the existing player/NPC receiving kernel.
                // A trap: the row of the dangerous object, or of the shot nobody fired.
                const auto* bolt=trap?A->projectiles.shotOf(h):nullptr;
                const auto phase=ProjectilePool::phaseOf(h);
                const uint32_t trap_attack=bolt?shotAttack(*bolt,phase,0):trap?A->traps.attackOf(h.swing):0;
                const Vec3 trap_from=bolt?bolt->from(phase):h.point;
                const auto* direct=gargoyle||trap?nullptr:A->hellkite_boss.attackOfSwing(h.swing);
                const auto* profile=gargoyle ? (h.swing==gargoyle->breath_swing && A->combat.swingActive(h.swing) && gargoyle->breath_window ?
                        &gargoyle->breath_window->attack : nullptr) :
                    trap ? (trap_attack?sourceNpcAttack(trap_attack):nullptr) :
                    gate_crush ? (h.swing==A->parish_hazard_swing ? &parish_gate::kCrush : nullptr) :
                    burg_fire ? (A->combat.swingActive(h.swing) ? &burg_fire::kBurn : nullptr) : direct?hellkite_source::groundAttack(direct->ref_id):
                    h.swing==A->hellkite_fire_swing && A->combat.swingActive(h.swing)?&A->hellkite_fire.profile().attack:nullptr;
                if(!profile)continue; // cancelled or previous action contact
                const auto& fire=*profile;
                const char* hazard=gargoyle?"Bell Gargoyle breath":gate_crush?"Parish gate":trap?"Trap":burg_fire?"Burg fire":"Hellkite fire";
                if(h.target==A->player_combat) {
                    const float before=player->health();
                    // The breath rows are not indexed by sourceNpcAttack: the row itself, same kernel.
                    HitInfo hazard_hit=trap ? sourceNpcHit(fire,trap_from,kNpcPhysicalScale,&player->combatSettings()) :
                        gargoyle ? sourceNpcHit(ownedAttack(fire,bell_gargoyle_source::kFirst),h.point,kNpcPhysicalScale,&player->combatSettings()) :
                        sourceNpcHit(fire.id,h.point,kNpcPhysicalScale,&player->combatSettings());
                    hazard_hit.missile=bolt || gargoyle || (!trap && !gate_crush);
                    const StatusGate trap_gate(*player,hazard_hit);
                    const auto result=player->hit(hazard_hit);
                    A->last_hit=A->last_hit_shown=int(result);
                    if(result==HitResult::Ignored)++A->dodged;else if(result==HitResult::Blocked)++A->blocked;else ++A->hits_taken;
                    if(trap && effects)playerStatusContact(A,*player,progression,*effects,bolt?bolt->bullet(phase):0,fire.id,trap_gate,log,frame);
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
                    // Burg fire is AtkParam_Npc dmgLevel 1: the light receiver, as for light player hits
                    // (native receiver selection unrecovered). c3460 has no light receiver (2000): HP loss
                    // and the AI damage event only, its current action continues.
                    const bool light=burg_fire && fire.damage_level<=1;
                    const auto blow=receiveNpcBlow(A,index,damage,light?NpcFlinch::Light:NpcFlinch::Heavy,progression,collision);
                    log->add("%s source=%lu NPC=%lu source_entity=%ld HP=%.5f ->%.5f clip=%lu playback=%u death=%u souls=%lu frame=%lu",
                        hazard,(unsigned long)fire.id,(unsigned long)a.progression_key,(long)a.entity_id,before,a.health,(unsigned long)blow.receiving,unsigned(blow.clip>=0),unsigned(a.dead),(unsigned long)blow.reward,(unsigned long)frame);
                }
                continue;
            }
            if(!A->projectiles.liveOwner(A->combat,h)) {
                log->add("combat stale projectile attacker=%d swing=%d frame=%lu rejected=owner-inactive",
                         h.attacker,h.swing,(unsigned long)frame);
                continue;
            }
            const auto by=ProjectilePool::phaseOf(h);    // of a bullet
            if(!A->projectiles.shotOf(h)) {
                Vec3 anchor;
                int32_t source_entity=0;
                const SourceBoss* giant=nullptr;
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
                } else if(const SourceBoss* b=sourceBossOfCombatant(A,h.attacker)) {
                    anchor=b->actor.feet();giant=b;source_entity=b->npc->entity;
                    eligible=liveMeleeOwner(b->placed(),b->controller.hp(),!b->actor.attacksEnabled());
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
                const auto visibility=giant?bossContact(collision,anchor,giant->top,h.point,&wall):meleeContact(collision,anchor,h.point,&wall);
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
                    const auto result=player->hit(sourceNpcHit(attack->ref_id,b.boss.feet(),kNpcPhysicalScale,&player->combatSettings(),bell_gargoyle_source::kFirst));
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
                if(SourceBoss* b=sourceBossOfCombatant(A,h.attacker)) {
                    const auto* shot=A->projectiles.shotOf(h);
                    const auto* swing=shot?nullptr:b->actor.attackOfSwing(h.swing);
                    const uint32_t attack=shot?shotAttack(*shot,by,b->npc->key):swing?swing->ref_id:0;
                    const Vec3 from=shot?shot->from(by):b->actor.feet();
                    if(shot && !attack && effects) {
                        HitInfo mist;mist.damage=0;mist.from=from;
                        playerStatusContact(A,*player,progression,*effects,shot->bullet(by),0,StatusGate(*player,mist),log,frame);
                    }
                    if(!sourceNpcAttack(attack,b->npc->key))continue;
                    const float before=player->health();
                    auto info=sourceNpcHit(attack,from,kNpcPhysicalScale,&player->combatSettings(),b->npc->key);
                    info.missile=shot!=nullptr;
                    const StatusGate status_gate(*player,info);
                    const auto result=player->hit(info);
                    if(effects)playerStatusContact(A,*player,progression,*effects,shot?shot->bullet(by):0,attack,status_gate,log,frame);
                    b->hit|=!shot && result!=HitResult::Ignored;
                    A->last_hit=A->last_hit_shown=int(result);
                    if(result==HitResult::Ignored)++A->dodged;
                    else if(result==HitResult::Blocked)++A->blocked;
                    else ++A->hits_taken;
                    if(result==HitResult::GuardBroken)observePlayerCombat(A,HollowTargetGuardBreak);
                    log->add("boss %lu hit player clip=%lu attack=%lu bullet=%u result=%s applied=%.3f hp=%.3f stamina=%.3f frame=%lu",
                        (unsigned long)b->npc->key,(unsigned long)b->actor.clipState().anim_id,(unsigned long)attack,unsigned(shot!=nullptr),
                        hitResultName(result),before-player->health(),player->health(),player->stamina(),(unsigned long)frame);
                    continue;
                }
                if(A->taurus_boss.active() && h.attacker==A->taurus_boss.combatant()) {
                    const auto* attack=A->taurus_boss.attackOfSwing(h.swing);if(!attack)continue;
                    const float before=player->health();
                    const auto result=player->hit(sourceNpcHit(attack->ref_id,A->taurus_boss.feet(),kNpcPhysicalScale,&player->combatSettings(),taurus_source::kEntity));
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
                const auto* projectile=A->projectiles.shotOf(h);
                const int source_ai=enemyAiForActor(A,i);
                uint32_t status_attack=0;
                if(projectile) {
                    const uint32_t caster=bulletOwner(A->actors[i].progression_key);
                    status_attack=shotAttack(*projectile,by,caster);
                    if(!status_attack) {
                        // A cloud or a mist that harms nobody: only its status counts, no blow, no stagger.
                        info.damage=0;info.from=projectile->from(by);
                        if(effects)playerStatusContact(A,*player,progression,*effects,projectile->bullet(by),0,StatusGate(*player,info),log,frame);
                        continue;
                    }
                    if(!sourceNpcAttack(status_attack,caster)){log->add("projectile missing source attack=%lu",(unsigned long)status_attack);continue;}
                    info=sourceNpcHit(status_attack,projectile->from(by),kNpcPhysicalScale,&player->combatSettings(),caster);
                    info.missile=true;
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
                const StatusGate status_gate(*player,info);
                if(CharTransform t;!projectile && info.push>0 && A->world.getTransform(A->actors[i].ch,&t))
                    info.push*=pushFacing(2*std::atan2(t.rotation[1],t.rotation[3])+3.14159265f,player->position()-info.from);
                // A ghost's blow goes through a guard, unless the player is among the ghosts themselves.
                if(!projectile && weapon_versus::ghostAttack(status_attack) && !amongGhosts(effects,progression))info.unblockable=true;
                const HitResult r = player->hit(info);
                if(r==HitResult::Blocked && status_attack && !projectile && info.damage>0 && bounceEnemy(A,i,status_attack,*player,progression))
                    log->add("combat bounce entity=%ld attack=%lu off the player's guard frame=%lu",(long)A->actors[i].progression_key,
                             (unsigned long)status_attack,(unsigned long)frame);
                if(effects)
                    playerStatusContact(A,*player,progression,*effects,projectile?projectile->bullet(by):0,status_attack,status_gate,log,frame);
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
            if (h.attacker != A->player_combat) {
                if(A->helpers.any)applyQuarrelHit(A,h,progression,collision,frame,log);
                continue;
            }
            if(A->attack.parry && h.swing==A->attack.swing)continue;
            const auto* shot=A->projectiles.shotOf(h);
            const ProjectileSpec* spec=shot?&shot->spec:nullptr;
            ProjectileSpec strike;
            if(spec && spec->after && unsigned(ProjectilePool::phaseOf(h))>=spec->after){strike=spec->afterwards();spec=&strike;}
            if(spec && spec->effect){touchEnemy(A,h,spec->effect,log,frame);continue;}
            // Dung Pie: its flight only stops at the body; the blast's sphere builds the toxic up (SpEffect 3120), no damage.
            if(spec && spec->status){if(ProjectilePool::phaseOf(h)!=ProjectilePool::kFlight)touchEnemy(A,h,spec->status,log,frame);continue;}
            // The arrow carries its attack values for its whole lifetime. A later
            // equipment change or melee combo cannot redirect projectile damage.
            if(!shot && !A->attack.ownsSwing(h.swing))continue;
            // Ghosts: a plain weapon and any magic go through them.
            const auto* versus=shot?(spec->ammo?weapon_versus::weapon(spec->ammo):nullptr):A->attack.kick?nullptr:weapon_versus::weapon(A->attack.weapon);
            const uint8_t nature=natureOfCombatant(A,h.target);
            if(weapon_versus::passesThrough(versus,nature,amongGhosts(effects,progression))) {
                if(A->combat_log)log->add("ghost target=%d not reached by weapon=%lu frame=%lu",h.target,(unsigned long)A->attack.weapon,(unsigned long)frame);
                continue;
            }
            const float versus_rate=weapon_versus::rate(versus,nature);
            // Whoever the blade reaches costs it one use (durability.h); a kick and a thrown or shot thing cost none here.
            if(!shot && !A->attack.kick)A->wear_changed|=uint8_t(progression.wearWeapon(A->attack.weapon,false));
            // Hit 1 of a two-behaviour clip carries its own row (task 10b); every other contact hit 0's.
            const uint8_t melee_hit=!shot && A->attack.hitOf(h.swing)==1?1:0;
            const auto& second=A->attack.second;
            const float physical=versus_rate*(shot?spec->source_physical:melee_hit?second.source_physical:A->attack.source_physical);
            const float legacy=versus_rate*(shot?spec->legacy_damage:melee_hit?second.damage*kPlayerPhysicalScale:A->attack.legacy_damage);
            const uint8_t attribute=shot?spec->attribute:melee_hit?second.attribute:A->attack.attribute;
            const float stamina_damage=shot?spec->stamina_damage:melee_hit?second.stamina_damage:A->attack.stamina_damage;
            const bool unblockable=shot?spec->unblockable:melee_hit?second.unblockable:A->attack.unblockable;
            const float* source_element=shot?spec->element:melee_hit?second.element:A->attack.element;
            const float element[3]={source_element[0]*versus_rate,source_element[1]*versus_rate,source_element[2]*versus_rate};
            const bool heavy=!shot && A->attack.heavy;
            const auto* coating=!shot && !A->attack.kick && !A->attack.left_hand && effects && A->attack.weapon==progression.weapon()?
                effects->coatingFor(A->attack.weapon,progression.activeHand(false)):nullptr;
            const float power=versus_rate*(coating?effects->coating().power:1.f);
            const auto* blow=shot?(spec->ammo?ailment_source::blow(spec->ammo):nullptr):
                A->attack.kick?nullptr:ailment_source::blow(weaponBase(A->attack.weapon));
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
                const float damage=(shot && playerElementalShot(*spec)?playerShotDamage(*spec,hellkite_source::kEntity):
                    sourcePlayerDamage(physical,attribute,hellkite_source::kEntity,legacy))+sourceElementalDamage(element,coating,hellkite_source::kEntity,power).total();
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
                const float damage=(shot && playerElementalShot(*spec) ? playerShotDamage(*spec,entity) : sourcePlayerDamage(physical,attribute,entity,legacy))+
                    sourceElementalDamage(element,coating,entity,power).total();
                // 1010800's tail volumes route through its NPC part (EMEVD 11015397, GargoyleTail).
                const int volume=b.boss.bodyPartSource(h.part);
                const bool killed=receiveGargoyleHit(*A,unsigned(g),damage,volume);
                b.health.hit(before,b.controller.hp());++A->hits;
                log->add("player hit Bell Gargoyle %lu body=%d source_body=%d bone=%s source=%.3f applied=%.3f hp=%.3f tailHP=%.3f dead=%u frame=%lu swing=%d",
                    (unsigned long)entity,h.part,volume,b.boss.bodyPartName(h.part),physical,before-b.controller.hp(),b.controller.hp(),
                    g?0.f:b.tail.health(),unsigned(killed),(unsigned long)frame,h.swing);
                continue;
            }
            if(SourceBoss* b=sourceBossOfCombatant(A,h.target)) {
                const uint32_t key=b->npc->key;
                const float before=b->controller.hp();
                const float damage=(shot && playerElementalShot(*spec) ? playerShotDamage(*spec,key) : sourcePlayerDamage(physical,attribute,key,legacy))+
                    sourceElementalDamage(element,coating,key,power).total();
                const int volume=b->actor.bodyPartSource(h.part);
                const bool killed=b->hurt(damage,volume);
                ++A->hits;++b->player_hits;
                if(damage>0 && !b->invincible)blowStatus(blow,b->ailments,b->npc->profile.npc,0,player,progression,effects,log,frame);
                log->add("player hit boss %lu volume=%d bone=%s damage=%.3f applied=%.3f hp=%.3f dead=%u frame=%lu clip=%lu swing=%d",
                    (unsigned long)key,volume,b->actor.bodyPartName(h.part),damage,before-b->controller.hp(),b->controller.hp(),
                    unsigned(killed),(unsigned long)frame,(unsigned long)A->attack.clip,h.swing);
                continue;
            }
            if(A->taurus_boss.active() && h.target==A->taurus_boss.combatant()) {
                const float before=A->taurus_controller.hp();
                A->taurus_attacked=true;
                const float damage=(shot && playerElementalShot(*spec) ? playerShotDamage(*spec,taurus_source::kEntity) : sourcePlayerDamage(physical,attribute,taurus_source::kEntity,legacy))+
                    sourceElementalDamage(element,coating,taurus_source::kEntity,power).total();
                const bool killed=applyPlayerDamageToAsylumDemon(A->taurus_controller,A->taurus_boss,damage);
                A->taurus_health_feedback.hit(before,A->taurus_controller.hp());++A->hits;
                log->add("player hit Taurus body=%d bone=%s source=%.3f applied=%.3f hp=%.3f dead=%u frame=%lu player_clip=%lu swing=%d",
                    h.part,A->taurus_boss.bodyPartName(h.part),physical,std::fmin(before,damage),A->taurus_controller.hp(),unsigned(killed),(unsigned long)frame,(unsigned long)A->attack.clip,h.swing);
                continue;
            }
            if (A->asylum_boss_spawned && h.target == A->asylum_boss.combatant()) {
                const float before = A->asylum_boss_controller.hp();
                const BossClipState previous_clip = A->asylum_boss.clipState();
                const float actual_damage=(shot && playerElementalShot(*spec) ? playerShotDamage(*spec,1810800) : sourcePlayerDamage(physical,attribute,1810800,legacy))+
                    sourceElementalDamage(element,coating,1810800,power).total();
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
                const auto elemental=sourceElementalDamage(element,coating,a.progression_key,power);
                const float base_damage=(shot && playerElementalShot(*spec) ? playerShotDamage(*spec,a.progression_key) : sourcePlayerDamage(physical,attribute,a.progression_key,legacy));
                float actual_damage=base_damage+elemental.total();
                if(!std::isfinite(actual_damage)||actual_damage<0)continue;
                if(coating && A->combat_log)log->add("coating hit goods=%lu weapon=%lu entity=%ld clip=%lu critical=%u physical=%.9f magic=%.9f fire=%.9f lightning=%.9f HP_before=%.9f frame=%lu",
                    (unsigned long)coating->goods,(unsigned long)A->attack.weapon,(long)a.progression_key,
                    (unsigned long)A->attack.clip,unsigned(A->attack.critical),base_damage,elemental.channel[0],elemental.channel[1],elemental.channel[2],hp_before,(unsigned long)frame);
                if(!shot && A->combat_log && (A->attack.kick || A->attack.two_hand) && A->moveset_contact_records++<96){
                    const auto source=equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit);
                    log->add("moveset source contact frame=%lu direction=player-to-NPC entity=%ld swing=%d clip=%lu weapon=%lu two_hand=%u source_attack=%lu point=(%.7f %.7f %.7f) HP_before=%.6f incoming=%.6f defended=%.6f stamina_pressure=%.6f",
                        (unsigned long)frame,(long)a.progression_key,h.swing,(unsigned long)A->attack.clip,(unsigned long)A->attack.weapon,unsigned(A->attack.two_hand),(unsigned long)source.attack,h.point.x,h.point.y,h.point.z,hp_before,physical,actual_damage,stamina_damage);
                }
                CharTransform t;
                if(!A->world.getTransform(a.ch,&t))continue;
                a.attacked_by_player=true;++a.player_hits;
                // The two hand-written neutrals keep the transitions of their own hits: nothing builds up on them.
                const auto* variant=blow?sourceNpcVariant(a.progression_key):nullptr;
                const bool statused=variant && a.progression_key!=SolaireState::kEntity &&
                    !(a.progression_key==neutral_source::kEntity && !map_encounter::byKey(neutral_source::kEntity));
                const int guard_ai=enemyAiForActor(A,i);
                if(guard_ai>=0)A->enemy_ai[guard_ai].quarrel.hurt(kPlayerHome);
                const bool critical=!shot && A->attack.critical && A->critical.active() &&
                    A->critical.actor==i && A->critical.swing==h.swing;
                if(!critical && npcEvades(A,i)) {
                    const auto h=A->world.animation(a.ch);const int clip=A->anim.clip(h);
                    log->add("combat iframe avoided victim_entity=%ld clip=%lu time=%.4f",long(a.progression_key),(unsigned long)cd.anims[clip].id,A->anim.time(h));continue;
                }
                if(!critical && guard_ai>=0 && A->npc_attacks.phase(i)!=NpcAttackPhase::Attacking && a.react<=0) {
                    auto& ai=A->enemy_ai[guard_ai];
                    const Vec3 gap=attacker_pos-t.position;
                    const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);
                    bool broken=false;
                    float fire_cut=-1,guarded_total=-1;
                    if(shot && spec->source_fire>0) {
                        if(ai.guard.native()) {
                            const auto* profile=humanoidProfile(a.progression_key);
                            if(profile)fire_cut=ai.guard.guardMotion()==2?profile->sword_guard[2]:profile->shield_guard[2];
                        } else if(const auto* source=sourceNpcVariant(a.progression_key))fire_cut=bomb_source::fireGuard(source->npc);
                    }
                    if(coating || elemental.total()>0) {
                        float cuts[3];
                        npcGuardCuts(ai,a.progression_key,cuts);
                        guarded_total=base_damage*(1-ai.guard.physicalCut()/100)+elemental.guarded(cuts);
                    }
                    if(ai.guard.hit(std::sin(yaw)*gap.x+std::cos(yaw)*gap.z,unblockable,
                                    stamina_damage,&actual_damage,&broken,shot?spec->damage_level:equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).damage_level,fire_cut,guarded_total)) {
                        log->add("combat event attacker=player victim_entity=%ld result=%s chip=%.2f stamina=%.2f frame=%lu",
                                 (long)a.progression_key,broken ? "guard-broken" : "blocked",actual_damage,ai.guard.stamina(),(unsigned long)frame);
                        if(a.health>actual_damage) {
                            a.health=a.left(actual_damage);A->hits++;
                            a.health_feedback.hit(hp_before,a.health);
                            if(blow && statused)
                                blowStatus(blow,a.ailments,variant->npc,blow->effect==ailment_source::kNone?0:enemyStatusGuard(ai,a.progression_key,
                                    variant->npc,ailment_source::kEffects[blow->effect].kind),player,progression,effects,log,frame);
                            ai.combat_events_pending|=hollowHitEvents(hp_before,a.health,!broken);
                            if(!shot && !broken && base_damage>0 && bouncePlayer(A,player,progression,
                                equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).attack,enemyGuardStrength(*A,a)))
                                log->add("combat bounce weapon=%lu off the guard of entity=%ld frame=%lu",(unsigned long)A->attack.weapon,
                                         (long)a.progression_key,(unsigned long)frame);
                            if(broken || ai.equipment.ready())
                                npcGuardReaction(A,i,shot?spec->damage_level:equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).damage_level,broken);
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
                // Force: a source attack with no damage and a poise-breaking damage level. enemyCommon answers
                // level 7 with clip 2020 (thrown back), which the converted models do not hold: a broken poise
                // plays the heavy flinch instead, and the attack in progress stops.
                if(actual_damage<=0 && shot && spec->source_attack && spec->damage_level && !a.interaction_only) {
                    const auto* source=sourceNpcVariant(a.progression_key);
                    uint32_t receiving=actorAnimationId(a,cd,kTargetHeavyFlinch);
                    if(animationIndex(cd,receiving)<0)receiving=actorAnimationId(a,cd,kTargetLightFlinch);
                    const int reaction=animationIndex(cd,receiving);
                    const bool broken=source && a.poise.hit(spec->source_poise,source->poise,
                        combat_source::kPoiseRecoverySeconds*(1+source->poise_recovery));
                    if(guard_ai>=0)A->enemy_ai[guard_ai].combat_events_pending|=HollowDamaged;
                    log->add("force contact entity=%ld source_attack=%lu poise_broken=%u receiving=%lu frame=%lu",(long)a.progression_key,
                        (unsigned long)spec->source_attack,unsigned(broken),(unsigned long)receiving,(unsigned long)frame);
                    a.engaged=true;
                    if(broken && reaction>=0 && !stanceFlag(A,a,24)) {
                        A->world.setYaw(a.ch,std::atan2(attacker_pos.x-t.position.x,attacker_pos.z-t.position.z));
                        endNpcSwing(A,a);A->npc_attacks.interrupt(i);A->world.setExternalSkinMatrices(a.ch,nullptr,0);
                        AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=.05f;
                        if(A->anim.play(A->world.animation(a.ch),reaction,p))a.react=cd.anims[reaction].duration;
                        if(guard_ai>=0)A->enemy_ai[guard_ai].guard_reacting=false;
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
                if(a.progression_key==neutral_source::kEntity && !map_encounter::byKey(neutral_source::kEntity)) {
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
                a.health = a.left(actual_damage,weapon_versus::divine(versus));
                a.health_feedback.hit(hp_before,a.health);
                A->hits++;
                if(!shot)A->evil_eye.hit(A->attack.weapon); // state 199 of the drain weapons 6720/6730/6990; their HP: blowStatus
                if(blow && statused)blowStatus(blow,a.ailments,variant->npc,0,player,progression,effects,log,frame);
                if(coating && coating->poison && !shot)  // Rotten Pine Resin: SpEffect 3191 builds poison up on every blow it coats
                    if(const auto* npc_row=sourceNpcVariant(a.progression_key);npc_row && a.progression_key!=SolaireState::kEntity &&
                       !(a.progression_key==neutral_source::kEntity && !map_encounter::byKey(neutral_source::kEntity)))
                        if(const auto* row=ailment_source::effect(coating->poison)) {
                            const auto status=a.ailments.contact(npc_row->npc,row,0);
                            log->add("coating status contact entity=%ld effect=%lu result=%u frame=%lu",long(a.progression_key),
                                (unsigned long)row->id,unsigned(status),(unsigned long)frame);
                        }
                if(const auto* body=shot?nullptr:sourceNpcVariant(a.progression_key);body && !critical)
                    if(const int hard=npcSteadiness(body->npc).body)
                        bouncePlayer(A,player,progression,equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit).attack,hard);
                if(critical) {
                    log->add("critical CombatWorld entity=%ld swing=%d clip=%lu source_attack=%lu incoming=%.4f applied=%.4f HP=%.4f frame=%lu",
                        long(a.progression_key),h.swing,(unsigned long)A->attack.clip,(unsigned long)(A->critical.clock.second_hit && A->critical.second?A->critical.second:A->critical.motion)->attack,
                        physical,std::fmin(hp_before,actual_damage),std::fmax(0.0f,a.health),(unsigned long)frame);
                    if(a.health>0)continue; // receiving clip/recovery retains ownership, no ordinary flinch
                }
                if(shot && spec->source_poise>0 && a.health>0)if(const auto* source=sourceNpcVariant(a.progression_key)) {
                    if(!a.poise.hit(spec->source_poise,source->poise,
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
                // c3460 has no light receiver (2000), nor do several roster models. HP loss and the AI damage event
                // still apply; there is no source playback to cancel its current action.
                if(!dies && clip<0 && (a.progression_key==1010310 || map_encounter::byKey(a.progression_key)))continue;
                if(!dies && !critical && stanceFlag(A,a,24))continue; // a closed or opening mimic does not flinch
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
                    const uint32_t reward = ((a.progression_key==neutral_source::kEntity && !map_encounter::byKey(neutral_source::kEntity)) || a.progression_key==SolaireState::kEntity) ? neutral_reward : progression.defeatEnemy(a.progression_key, grounded_loot ? &floor.point : nullptr);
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
                    if(!shot && !critical) {
                        const auto blade=equippedKnightAttack(A->attack.weapon,A->attack.clip,A->attack.stats,A->attack.two_hand,melee_hit);
                        pushEnemy(a,t.position,*player,blade.attack,blade.damage_level);
                    }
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
    // Most of a map only stands there: an Idle NPC whose AI grants no attack needs nothing but its place. The others go
    // into these, in rising order. Made when used: a whole map of empty ones is the size of the console's data cache.
    int16_t who[kMaxActors];int listed=0,grouped=0; // grouped: those the group knows; an actor placed after it was made is not
    alignas(NpcState) unsigned char states[sizeof(NpcState)*kMaxActors];
    alignas(NpcCommand) unsigned char orders[sizeof(NpcCommand)*kMaxActors];
    NpcState* const st=reinterpret_cast<NpcState*>(states);
    NpcCommand* const cmd=reinterpret_cast<NpcCommand*>(orders);
    NpcAdmission busy_reason[kMaxActors];
    const Vec3 player_feet = player.position();
    const bool all = A->combat_pressure || !std::isfinite(dot(player_feet, player_feet)); // the diagnostics want everybody
    for (int i = 0; i < A->actor_count; i++) {
        const Actor& a = A->actors[i];
        Vec3 pp = player_feet;
        const CharTransform* stands = A->world.transform(a.ch);
        const Vec3 feet = stands ? stands->position : a.dormant ? a.home : Vec3(); // no instance while its residency unit sleeps
        A->combat.setPosition(a.combat, feet);
        const int ai_index = enemyAiForActor(A, i);
        EnemyAiRuntime* const ai = ai_index>=0 ? &A->enemy_ai[ai_index] : nullptr;
        const NpcAttackPhase phase = A->npc_attacks.phase(i);
        const bool source_recovery = ai && ai->controller.settings().source_plan && !ai->source_ai.error();
        if(ai && phase==NpcAttackPhase::Idle && a.swing<0 && !ai->output.may_attack && !ai->output.attack_clip && !all) {
            A->npc_attacks.rest(i,source_recovery,dt);
            continue;
        }
        const bool in_group = i < A->npc_attacks.count();
        NpcState& s = *new (&st[listed]) NpcState();
        new (&cmd[listed]) NpcCommand();
        NpcAdmission& reason = busy_reason[listed] = NpcAdmission::None;
        who[listed++] = int16_t(i);
        if (in_group) grouped = listed;
        s.feet = feet;
        s.busy = a.react > 0;
        bool opponent = player.health()>0;
        if(ai && ai->quarrel.foe!=kPlayerHome) {
            const int id=ai->quarrel.foe;
            const Foe foe=foeOf(A,id,player,false);
            s.own_target=true;s.target=pp=foe.feet;
            s.target_alive=opponent=id!=kNoFoe && foe.alive;
        }
        s.source_recovery=source_recovery;
        s.alive = !a.interaction_only && !a.critical_reserved && a.can_attack && a.aliveForGameplay() &&
                  (ai ? opponent : actorActive(A,i));
        // Eligibility is not life state: an alive recovering NPC must retain its cooldown.
        if(ai && !ai->output.may_attack && phase!=NpcAttackPhase::Attacking) {
            s.busy=true;reason=NpcAdmission::Ineligible;
        }
        if(ai && ai->output.attack_clip) {
            const auto& decision=ai->output;
            s.source_attack_facing=decision.source_attack_facing;
            s.attack_turn_remaining=decision.attack_turn_remaining;
            s.attack_turn_tolerance=decision.attack_turn_tolerance;
            for(int k=0;k<a.attack_count;++k)if(a.attack_clips[k]==decision.attack_clip)s.requested_attack=k;
            s.combo_continue=decision.combo_continue && s.requested_attack>=0;
            s.source_combo_window=decision.source_combo_window;
            if(s.requested_attack<0){s.busy=true;reason=NpcAdmission::Unavailable;} // no substituted clip for unsupported source actions
            if(sourceRows(a).humanoid &&
               (!ai->guard.canAct() || sourceHumanoidAttackCost(decision.attack_clip,a.progression_key)<0)) {
                s.busy=true;reason=NpcAdmission::Unavailable;
            }
            if(decision.preferred_range>0) {
                const auto& data=A->models[a.model].data;NpcProjectileEvent projectile;
                const bool source_projectile=npcProjectileWindow(data,animationIndex(data,decision.attack_clip),&projectile);
                // A source projectile already passed perception/LOS. The melee
                // one-metre band stranded tower crossbows8m above their target.
                const auto& own=ai->controller.settings();
                const float height=source_projectile || (own.as_original && decision.source_attack_facing)?own.vertical_range:1.f;
                A->npc_attacks.setAttackRange(i,decision.preferred_range,decision.preferred_range+1,height);
            }
        }
        const float dx = pp.x - feet.x, dz = pp.z - feet.z;
        const float leave_reach=A->npc_attacks.leaveReach(i);
        // One that is busy already and does not swing loses nothing by a wall; the diagnostics want to know it all the same.
        // A ghost comes through walls and strikes through them.
        if (s.alive && !(a.nature & weapon_versus::Ghost) &&
            (!ai || !s.busy || phase == NpcAttackPhase::Attacking || A->combat_pressure) &&
            (s.source_attack_facing || dx * dx + dz * dz <= leave_reach * leave_reach)) {
            // a wall between them: it does not see the player (chest to chest)
            const Vec3 from = feet + Vec3(0, 1.2f + a.sunk, 0), to = pp + Vec3(0, 1.2f, 0);
            const Vec3 d = to - from;
            const float len = length(d);
            uint32_t wall = ~0u;
            if (len > 0.05f && world.blocked(from, d * (1.0f / len), len, ai ? &ai->sight_wall : &wall)) {
                if(ai){s.busy=true;reason=NpcAdmission::Occluded;}
                else s.alive=false;
                if (ai && phase == NpcAttackPhase::Attacking) {
                    A->npc_attacks.interrupt(i);
                    endNpcSwing(A, A->actors[i]);
                    if (!A->actors[i].dead && A->actors[i].react <= 0.0f) playIdle(A, A->actors[i], 0.12f);
                    logf("AI attack entity=%ld interrupted: LOS blocked", (long)a.progression_key);
                }
            }
        }
        // Only one that may turn is asked for its facing (rotations about +y only).
        if (stands && ((s.alive && !s.busy) || !in_group)) s.yaw = 2.0f * std::atan2(stands->rotation[1], stands->rotation[3]);
    }
    A->npc_attacks.update(who, grouped, st, player_feet, player.health() > 0, dt, cmd);
    if(A->combat_pressure) {
        const auto active=uint32_t(A->npc_attacks.attackers());
        if(active>A->pressure_group_peak)A->pressure_group_peak=active;
        if(active>uint32_t(A->npc_attacks.settings().max_attackers))++A->pressure_group_over_limit;
    }
    if(A->combat_pressure && A->npc_attacks.attackers()>=0 && A->npc_attacks.attackers()<=3)
        A->pressure_slot_seconds[A->npc_attacks.attackers()]+=dt;
    for (int k = 0; k < listed; k++) {
        const int i = who[k];
        Actor& a = A->actors[i];
        const NpcState& s = st[k];
        NpcCommand& order = cmd[k];
        const int ai_index = enemyAiForActor(A, i);
        if (ai_index >= 0 && order.start >= 0 && !A->enemy_ai[ai_index].output.may_attack) {
            // Defense in depth: the legacy proximity group may schedule this Hollow only while
            // the FSM explicitly grants an in-range attack opportunity.
            logf("AI attack invariant entity=%ld rejected proximity command=%d state=%s",
                 (long)a.progression_key, order.start, hollowAiStateName(A->enemy_ai[ai_index].output.state));
            A->npc_attacks.interrupt(i);
            order.start = -1;
        }
        if(A->combat_pressure && ai_index>=0) {
            auto& ai=A->enemy_ai[ai_index];const auto& o=ai.output;
            if(order.admission==NpcAdmission::Busy && busy_reason[k]!=NpcAdmission::None)
                order.admission=busy_reason[k]; // diagnostic reason only; command ownership unchanged
            ai.pressure.sample(unsigned(o.state),dt,o.target_visible,
                o.move || o.state==HollowAiState::Tactic || o.state==HollowAiState::Evade ||
                o.state==HollowAiState::Action || A->npc_attacks.phase(i)==NpcAttackPhase::Attacking ||
                A->npc_attacks.phase(i)==NpcAttackPhase::Cooldown,
                o.may_attack,order.admission,ai.pressure_nav_failed,ai.source_ai.decisions());
            if(A->world.onScreen(a.ch))ai.pressure.draw_visible_seconds+=dt;
            if(order.start>=0)++ai.pressure.admissions;
        }
        const NpcAttackPhase phase = A->npc_attacks.phase(i);
        if(a.critical_reserved)continue;
        if (order.yaw != s.yaw && !stanceFlag(A, a, 7)) A->world.setYaw(a.ch, order.yaw);
        if (phase != NpcAttackPhase::Idle && !a.engaged && s.alive) {  // turned to the player: demo cycle ends
            a.engaged = true;
            if (a.react <= 0) playIdle(A, a, 0.25f);
        }
        if (order.start >= 0) {
            const CharacterData& cd = A->models[a.model].data;
            const uint32_t clip_id = a.attack_clips[order.start];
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
            s.remaining=ai.controller.sourceRemaining();s.admission=order.admission;
            s.decisions=ai.source_ai.decisions();s.responses=ai.source_ai.interruptResponses();
            s.windows=ai.pressure.hit_windows;s.completed_goal=ai.output.completed_goal;s.result=ai.output.goal_result;
            const auto& cd=A->models[a.model].data;const int clip=A->anim.clip(A->world.animation(a.ch));
            s.animation=clip>=0&&unsigned(clip)<cd.anim_count?cd.anims[clip].id:0;
            s.delay=CombatDelay::Perception;
            if(!a.aliveForGameplay() || !player.health())s.delay=CombatDelay::Inactive;
            else if(a.react>0)s.delay=CombatDelay::Stagger;
            else if(ai.output.unsupported_action || ai.source_ai.error())s.delay=CombatDelay::Unsupported;
            else if(order.admission==NpcAdmission::Slots)s.delay=CombatDelay::Slot;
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
                    const CollisionQuery& collision,bool locked,Vec3 target,int lock_id,PlayerEffects* effects) {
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
    if(collision.sweepSphere(chest,b->radius,origin-chest,A->projectiles.mapFilter(),&wall))origin=chest;
    const Vec3 delta=locked?target-origin:Vec3(-std::sin(player.yaw()),0,-std::cos(player.yaw()));
    ProjectileSpec spec=playerBombSpec(*b);
    if(locked && lock_id>=0)spec.home=lock_id;else spec.homing=0;
    const bool spawned=A->projectiles.spawn(A->combat,A->player_combat,origin,playerBombAim(delta,b->pitch),spec);
    if(spawned){inventory.consume(goods);observePlayerCombat(A,HollowTargetShot);}
    if(spawned && b->goods==bomb_source::kDungPie && effects) // Bullet 150 spEffectIDForShooter: the thrower gets toxic too
        if(const auto* row=ailment_source::effect(bomb_source::kDungPieShooter);row && effects->contact(row,true,1,0)!=PlayerEffects::Contact::Rejected)
            inventory.markPlayerStateChanged();
    logf("%s TAE65 goods=%lu clip=%lu dummy=%lu bullet=%lu child=%lu attack=%lu spawned=%u remaining=%lu origin=(%.4f %.4f %.4f); %s",
         b->lure>0?"Alluring Skull":goods==bomb_source::kTalisman?"Lloyd's Talisman":b->physical>0?"Throwing knife":"Firebomb",(unsigned long)goods,(unsigned long)style.clip,(unsigned long)style.dummy,
         (unsigned long)b->bullet,(unsigned long)b->child,(unsigned long)b->attack,unsigned(spawned),
         (unsigned long)inventory.quantity(goods),origin.x,origin.y,origin.z,spawned?"consumed once":"pool rejection; item retained");
}

namespace {
// Where the shots of a spell leave its hand and which way that hand points. The converted c0000 keeps only the dummies the
// recipe lists; without the cast dummy the shot leaves from in front of the chest (logged), never from an invented place.
struct Muzzle { Vec3 at,axis; bool hand=false; };
bool spellMuzzle(Actors* A,int32_t dummy_id,const CharacterController& player,const CollisionQuery& collision,float radius,bool burst,Muzzle* out) {
    if(A->player_model<0 || !A->scratch_model || !collision.valid())return false;
    const auto& cd=A->models[A->player_model].data;uint32_t dummy=cd.dummy_count;
    for(uint32_t i=0;i<cd.dummy_count;++i)if(cd.dummies[i].ref_id==dummy_id)dummy=i;
    CharTransform transform;transform.position=player.position();quatFromYaw(player.yaw()+float(M_PI),transform.rotation);
    const PoseSource pose{nullptr,{},A->scratch_model};const Mat34 world=transformMatrix(transform);
    const Vec3 forward(-std::sin(player.yaw()),0,-std::cos(player.yaw())),chest=player.position()+Vec3(0,1.1f,0);
    out->at=burst?chest:chest+forward*.4f;out->axis=forward;
    out->hand=dummy<cd.dummy_count && dummyWorldPosition(cd,dummy,pose,world,&out->at);
    if(out->hand)for(const auto& m:magic_source::kMuzzles)if(m.dummy==dummy_id) {
        Vec3 ahead;
        if(!bindPointWorld(cd,pose,world,cd.dummies[dummy].bone,m.ahead,&ahead))break;
        const Vec3 way=ahead-out->at;const float len=length(way);
        if(len>1e-3f)out->axis=way*(1/len);
    }
    CollisionHit wall;
    if(collision.sweepSphere(chest,std::fmax(radius,.05f),out->at-chest,A->projectiles.mapFilter(),&wall))out->at=chest;
    return true;
}
// The way of a shot: to the locked target, else straight ahead; what does not aim follows the hand.
Vec3 spellWay(const Muzzle& m,const magic_source::Flow* flow,bool locked,const Vec3& target,float yaw) {
    if(flow && !flow->aimed)return m.axis;
    const Vec3 way=target-m.at;const float len=length(way);
    return locked && len>1e-4f?way*(1/len):Vec3(-std::sin(yaw),0,-std::cos(yaw));
}
}

uint32_t emitPlayerSpell(Actors* A,SpellUse& use,CharacterController& player,ProgressionState& progression,PlayerEffects& effects,
                         const CollisionQuery& collision,bool locked,Vec3 target,int lock_id) {
    if(const uint32_t flowing=use.streaming()) {
        // The volleys of the cast leave the moving hand, each after the first for one more use (native 0x421E90).
        const auto* spell=magic_source::spell(flowing);const auto* flow=magic_source::flow(flowing);
        Muzzle m;unsigned volleys=0;
        const bool runs=flow && player.health()>0 && progression.selectedSpell()==flowing &&
            spellMuzzle(A,use.dummy(),player,collision,spell->radius,false,&m) &&
            A->projectiles.feed(A->player_combat,spell->bullet,flow->placed?player.position():m.at,spellWay(m,flow,locked,target,player.yaw()),&volleys);
        bool dry=!runs;
        for(unsigned owed=use.owed(volleys);owed && !dry;--owed)dry=!progression.selectedSpellUses() || !progression.consumeSpellUse();
        if(dry || !progression.selectedSpellUses()) {
            use.runDry();
            logf("spell %lu runs dry uses=%u",(unsigned long)flowing,unsigned(progression.selectedSpellUses()));
        }
    }
    const uint32_t id=use.takeRelease();if(!id)return 0;
    const auto* spell=magic_source::spell(id);
    const uint32_t catalyst=use.hand()?progression.weapon():progression.shield();
    if(!spell || player.health()<=0 || progression.selectedSpell()!=id || !progression.selectedSpellUses() ||
       !catalystCasts(catalyst,spell->school))return 0;
    const float adjust=catalystAdjust(catalyst,progression.stats())*
        equippedSpellRate(progression,spell->school,player.health()/player.maxHealth());
    if(spell->kind==magic_source::kReturn)return id;
    if(spell->kind==magic_source::kSelf) {
        const auto* e=effect_source::effect(id);
        if(!e || !effects.canApply(id)){logf("spell %lu TAE64 rejected: an effect of its kind is active; use retained",(unsigned long)id);return 0;}
        const float healed=applySelfEffect(*e,adjust/100.f,player,effects,progression.shield());liftCurse(*e,progression);progression.consumeSpellUse();
        if(e->mend){progression.changeEquipmentWear(-int(e->mend),false);A->wear_changed|=3;}
        logf("spell %lu TAE64 effect=%lu adjust=%.1f heal=%.1f hp=%.1f duration=%.1f uses=%u",(unsigned long)id,(unsigned long)e->effect,
             adjust,healed,player.health(),e->duration,unsigned(progression.selectedSpellUses()));
        return 0;
    }
    if(spell->kind==magic_source::kWeaponBuff) {
        const bool coated=effects.coat(id,progression.weapon(),progression.activeHand(false),adjust/100.f);
        if(coated)progression.consumeSpellUse();
        logf("spell %lu TAE64 weapon=%lu adjust=%.1f coated=%u uses=%u",(unsigned long)id,(unsigned long)progression.weapon(),adjust,
             unsigned(coated),unsigned(progression.selectedSpellUses()));
        return 0;
    }
    if(spell->kind==magic_source::kOrbs) {
        const auto* orbs=magic_source::orbs(id);
        const unsigned count=orbs?SoulMasses::playerCount(*orbs,progression.stats().get(Attribute::Intelligence)):0;
        const bool up=adjust>0 && A->soul_masses.cast(kPlayerHome,id,adjust,count,player.position(),player.yaw()+float(M_PI));
        if(up)progression.consumeSpellUse();
        logf("spell %lu TAE64 soul masses=%u adjust=%.1f uses=%u",(unsigned long)id,up?count:0u,adjust,unsigned(progression.selectedSpellUses()));
        return 0;
    }
    const auto* flow=spell->kind==magic_source::kFlow?magic_source::flow(id):nullptr;
    Muzzle m;
    if(!spellMuzzle(A,use.dummy(),player,collision,spell->radius,spell->kind==magic_source::kBurst,&m))return 0;
    ProjectileSpec spec=playerSpellSpec(*spell,adjust);
    if(locked && lock_id>=0 && (!flow || flow->aimed))spec.home=lock_id;else spec.homing=0;
    const Vec3 origin=flow && flow->placed?player.position():m.at,way=spellWay(m,flow,locked,target,player.yaw());
    bool spawned=false;
    if(adjust>0 || spec.effect || spec.lure>0)  // a fan (Dark Bead) is one cast of `pellets` bullets, one use
        for(unsigned n=0;n<spell->pellets;++n)
            spawned|=A->projectiles.spawn(A->combat,A->player_combat,origin,pelletWay(way,n,spell->pellets,spell->fan),spec);
    if(spawned){progression.consumeSpellUse();observePlayerCombat(A,HollowTargetShot);}
    else use.runDry();
    logf("spell %lu TAE64 hand=%u dummy=%ld%s bullet=%lu adjust=%.1f spawned=%u uses=%u origin=(%.3f %.3f %.3f) way=(%.2f %.2f %.2f)",
         (unsigned long)id,unsigned(use.hand()),(long)use.dummy(),m.hand?"":"(absent: chest)",(unsigned long)spell->bullet,adjust,
         unsigned(spawned),unsigned(progression.selectedSpellUses()),origin.x,origin.y,origin.z,way.x,way.y,way.z);
    return 0;
}
void emitRetort(Actors* A,const CharacterController& player,float power) {
    const bool out=A->projectiles.spawn(A->combat,A->player_combat,player.position()+Vec3(0,1.1f,0),Vec3(0,0,1),playerSpellSpec(magic_source::kRetort,power*100));
    logf("Karmic Justice answers power=%.2f spawned=%u",power,unsigned(out));
}

// Ring of the Evil Eye (native 0x32D6F0, caller of the death handler): a death while the player lives and state 199 is
// on him gives +30 HP. Every character counts: enemies, NPCs, bosses and the ones a script kills. Edge-detected here,
// once per frame, so no death path needs its own hook.
float sweepDeathsForEvilEye(Actors* A,const ProgressionState& progression,bool player_alive,float dt) {
    A->evil_eye.update(dt);
    unsigned deaths=0;
    for(int i=0;i<A->actor_count;++i)
        deaths+=A->actors[i].death_watch.observe(A->actors[i].dead);
    if(A->bosses)for(int i=0;i<A->boss_count && i<16;++i)deaths+=A->boss_watch[i].observe(A->bosses[i].dead);
    for(int i=0;i<2;++i)deaths+=A->gargoyle_watch[i].observe(A->gargoyles[i].dead);
    const float hp=A->evil_eye.deaths(progression,deaths,player_alive);
    if(deaths)logf("evil eye: %u death(s), +%.0f HP (ring/drain state %u)",deaths,hp,unsigned(A->evil_eye.active(progression)));
    return hp;
}

static void launchPlayerShot(Actors* A,const BowUse& bow,const bow_source::Shot& shot,const CharacterController& player,
                             ProgressionState& inventory,const CollisionQuery& collision,bool aimed,Vec3 sight,const Vec3* precision_eye) {
    const auto* ammo=bow_source::ammo(bow.ammo());
    if(!ammo || A->player_model<0 || !A->scratch_model || !collision.valid())return;
    const auto& cd=A->models[A->player_model].data;
    uint32_t muzzle=cd.dummy_count;
    for(uint32_t i=0;i<cd.dummy_count;++i)if(cd.dummies[i].ref_id==shot.dummy)muzzle=i;
    CharTransform transform;transform.position=player.position();
    const float yaw=player.yaw()+float(M_PI);
    quatFromYaw(yaw,transform.rotation);
    // updatePlayerPose has just evaluated these model matrices. PoseSource expects
    // bone-model transforms, not the skin matrices which already include inverse bind.
    const PoseSource pose{nullptr,{},A->scratch_model};Vec3 origin;
    if(!dummyWorldPosition(cd,muzzle,pose,transformMatrix(transform),&origin)) {
        logf("player bow: launch rejected (source c0000 dummy %u unavailable)",unsigned(shot.dummy));return;
    }
    const Vec3 chest=player.position()+Vec3(0,1.1f,0);
    CollisionHit obstruction;
    if(collision.sweepSphere(chest,ammo->radius,origin-chest,A->projectiles.mapFilter(),&obstruction)) {
        logf("player bow: launch blocked between player and muzzle; arrow retained");return;
    }
    const bool two=bow.hand()==BowUse::Hand::Both;
    const uint32_t weapon=bow.hand()==BowUse::Hand::Left?inventory.shield():inventory.weapon();
    const auto attack=equippedKnightArrow(weapon,ammo->id,inventory.stats(),
                                          attackModifiers(inventory,player.health()/player.maxHealth(),weapon),two);
    if(!attack.supported)return;
    ProjectileSpec spec;
    spec.speed=ammo->speed;spec.acceleration=ammo->acceleration;
    spec.max_speed=ammo->max_speed;spec.gravity=ammo->gravity;spec.range=ammo->range*equippedBowRange(inventory,bow.launcher()->range);
    spec.far_acceleration=ammo->far_acceleration;spec.far_gravity=ammo->far_gravity;
    spec.lifetime=ammo->lifetime;spec.radius=ammo->radius;spec.source_bullet=ammo->bullet;
    spec.source_physical=attack.source_physical;
    spec.damage=spec.source_physical;spec.legacy_damage=spec.source_physical*kPlayerPhysicalScale;
    for(unsigned i=0;i<3;++i)spec.element[i]=attack.element[i];
    spec.stamina_damage=attack.stamina_damage;spec.attribute=attack.attribute;spec.unblockable=attack.unblockable;
    spec.source_poise=attack.poise_damage;spec.damage_level=attack.damage_level;spec.ammo=ammo->id;
    spec.impact_attack=ammo->attack; // AtkParam_Pc 2000..2054: what the arrow does to a breakable prop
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
        const Vec3 ray=aim*(spec.range/length(aim));CollisionHit wall;
        const bool blocked=collision.sweepSphere(origin,spec.radius,ray,A->projectiles.mapFilter(),&wall);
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
        A->wear_changed|=uint8_t(inventory.wearWeapon(weapon,false));
        observePlayerCombat(A,HollowTargetShot);
    }
    logf("player bow clip=%lu TAE2=%.3f dummy=%u ammo_id=%lu behavior=%lu bullet=%lu attack=%lu spawned=%u remaining=%lu AR=%.2f under_stats=%u aimed=%u muzzle=(%.3f %.3f %.3f)",
         (unsigned long)player.actionClipId(),shot.time,unsigned(shot.dummy),(unsigned long)ammo->id,(unsigned long)ammo->behavior,
         (unsigned long)ammo->bullet,(unsigned long)ammo->attack,unsigned(spawned),
         (unsigned long)inventory.quantity(ItemKind::Weapon,ammo->id),spec.source_physical,unsigned(bow.underStats()),unsigned(aimed),origin.x,origin.y,origin.z);
}
void emitPlayerArrow(Actors* A,BowUse& bow,const CharacterController& player,ProgressionState& inventory,
                     const CollisionQuery& collision,bool aimed,Vec3 sight,const Vec3* precision_eye) {
    // An Avelyn fires three bolts at the times of its clip: each due shot is its own projectile.
    while(const bow_source::Shot* shot=bow.takeShot(player,inventory))
        launchPlayerShot(A,bow,*shot,player,inventory,collision,aimed,sight,precision_eye);
}

void releaseProjectiles(Actors* A,int attacker,uint32_t key,const CharacterData& cd,AnimHandle h,float from,const Mat34& world,
                        const Vec3& target,int foe,uint16_t muted) {
    const int clip=A->anim.clip(h);const float now=A->anim.time(h);
    const PoseSource pose{&A->anim,h,nullptr};
    NpcProjectileEvent event;bool flows=false;
    for(uint32_t cursor=0;nextNpcProjectile(cd,clip,from,now,&cursor,&event,&flows);) {
        if(event.judge<1000 && muted>>(event.judge/100)&1)continue;
        Vec3 origin,ahead;
        if(!dummyWorldPosition(cd,uint32_t(event.dummy),pose,world,&origin)) {
            logf("projectile entity=%lu rejected: source dummy pose unavailable",(unsigned long)key);continue;
        }
        const bool known=event.ahead>=0 && dummyWorldPosition(cd,uint32_t(event.ahead),pose,world,&ahead);
        const Vec3 aim=npcProjectileAim(target-origin,event.bullet,known?ahead-origin:Vec3(world.m[0][2],world.m[1][2],world.m[2][2]));
        if(flows){A->projectiles.feed(attacker,event.bullet,origin,aim);continue;}
        ProjectileSpec spec=npcProjectileSpec(event.bullet);
        if(spec.homing>0)spec.home=foe;
        const unsigned spawned=A->projectiles.spawn(A->combat,attacker,origin,aim,spec);
        logf("projectile release entity=%lu clip=%lu TAE2=%.6f judge=%lu bullet=%lu child=%lu attack=%lu dummy=%ld spawned=%u/%u origin=(%.3f %.3f %.3f)",
             (unsigned long)key,(unsigned long)cd.anims[clip].id,event.time,(unsigned long)event.judge,
             (unsigned long)event.bullet,(unsigned long)spec.hit_bullet,(unsigned long)event.attack,
             (long)cd.dummies[event.dummy].ref_id,spawned,spec.interval>0?1u:unsigned(spec.count),origin.x,origin.y,origin.z);
    }
}

// The nearest one a group sees, or kNoFoe.
static int soulMassTarget(const Actors* A,const SoulMasses::Group& g,const CharacterController& player,const Vec3& feet,float yaw,
                          const CollisionQuery& collision,Vec3* at) {
    static LockCandidate seen[TargetLock::kMaxCandidates];
    uint32_t n=0;
    if(g.owner==kPlayerHome || A->actors[g.owner].ally())n=lockCandidates(A,seen,TargetLock::kMaxCandidates);
    else if(const int ai=enemyAiForActor(A,g.owner);ai>=0) {
        const Foe foe=foeOf(A,A->enemy_ai[ai].quarrel.foe,player,false);
        if(foe.id!=kNoFoe && foe.alive){seen[0].id=foe.id;seen[0].feet=foe.feet;n=1;}
    }
    const Vec3 eye=feet+Vec3(0,magic_source::kOrbHeight*magic_source::kOrbCaster,0);
    int best=kNoFoe;float reach=0;
    for(uint32_t i=0;i<n;++i) {
        const Vec3 body=seen[i].feet+Vec3(0,.9f,0),way=body-eye;
        const float d=dot(way,way);
        if((best!=kNoFoe && d>=reach) || !SoulMasses::sees(g,feet,yaw,body) || collision.blocked(eye,body,A->projectiles.mapFilter()))continue;
        best=seen[i].id;reach=d;*at=body;
    }
    return best;
}

void updateSoulMasses(Actors* A,const CharacterController& player,const CollisionQuery& collision,float dt) {
    if(!collision.valid())return;
    SoulMasses::Group* groups=A->soul_masses.groups();
    for(unsigned k=0;k<SoulMasses::kGroups;++k) {
        auto& g=groups[k];
        if(g.owner<0)continue;
        const bool own=g.owner==kPlayerHome;
        CharTransform t;t.position=player.position();float yaw=player.yaw()+float(M_PI);
        const bool alive=own?player.health()>0:g.owner<A->actor_count && A->actors[g.owner].aliveForGameplay() &&
                                               A->world.getTransform(A->actors[g.owner].ch,&t);
        if(!alive){A->soul_masses.clear(g.owner);continue;}
        if(!own)yaw=2.f*std::atan2(t.rotation[1],t.rotation[3]);
        if(!SoulMasses::follow(g,t.position,yaw,dt) || !SoulMasses::looking(g))continue;
        Vec3 body;const int target=soulMassTarget(A,g,player,t.position,yaw,collision,&body);
        if(target==kNoFoe)continue;
        ProjectileSpec spec=playerSpellSpec(*g.spell,g.power);spec.home=target;
        unsigned started=0;
        // What the pool has no room for waits for the next step.
        for(unsigned i=0;i<g.count;++i)if(g.waiting>>i&1) {
            const Vec3 way=body-g.at[i];const float len=length(way);
            if(!A->projectiles.spawn(A->combat,own?A->player_combat:A->actors[g.owner].combat,g.at[i],
                                     len>1e-4f?way*(1.f/len):Vec3(std::sin(yaw),0,std::cos(yaw)),spec))break;
            g.waiting&=uint8_t(~(1u<<i));++started;
        }
        if(!started)continue;
        if(own)observePlayerCombat(A,HollowTargetShot);
        logf("soul masses start owner=%d target=%d started=%u left=%02x",g.owner,target,started,unsigned(g.waiting));
        if(!g.waiting)A->soul_masses.clear(g.owner);
    }
}

void updateNpcProjectiles(Actors* A,const CharacterController& player,const CollisionQuery& collision,float dt) {
    for(int i=0;i<A->actor_count;++i) {
        Actor& a=A->actors[i];
        if(!a.ownsOutgoingCombat()||A->npc_attacks.phase(i)!=NpcAttackPhase::Attacking)continue;
        const AnimHandle h=A->world.animation(a.ch);
        const float from=a.arrow_emitted?a.shot_time:-1;
        a.arrow_emitted=true;a.shot_time=A->anim.time(h);
        CharTransform transform;
        if(!A->world.getTransform(a.ch,&transform))continue;
        const int shooter=enemyAiForActor(A,i),foe=shooter<0?kPlayerHome:int(A->enemy_ai[shooter].quarrel.foe);
        const Vec3 target=foe==kPlayerHome?player.position():foeOf(A,foe,player,false).feet;
        releaseProjectiles(A,a.combat,a.progression_key,A->models[a.model].data,h,from,transformMatrix(transform),target+Vec3(0,.9f,0),foe);
    }
    // A homing shot follows the target it was launched at while that one can be locked on. The original aims at dummy 220
    // of a character, 1.33 m above the feet of a human.
    constexpr float kHumanChest=1.33f;
    for(unsigned s=0;s<ProjectilePool::kCapacity;++s)if(const int id=A->projectiles.homingTarget(s);id>=0) {
        const bool at_player=id==kPlayerHome,human=at_player || (id<A->actor_count && A->actors[id].helper);
        const Vec3 point=(at_player?player.position():actorGround(A,id))+Vec3(0,human?kHumanChest:.9f,0);
        A->projectiles.homingPoint(s,(at_player?player.health()>0:lockState(A,id)==LockTargetState::Active)?&point:nullptr);
    }
    const uint32_t refused=A->projectiles.rejected();
    A->projectiles.update(A->combat,collision,dt);
    if(A->projectiles.rejected()!=refused)
        logf("projectiles: no room for %lu, %u fly",(unsigned long)(A->projectiles.rejected()-refused),A->projectiles.activeCount());
}

void updateNpcAttackMotion(Actors* A,const CharacterController& player,const NavMesh& navmesh,const CollisionQuery& collision,float dt) {
    if(!navmesh.valid() || !collision.valid())return;
    for(int n=0;n<A->enemy_ai_count;++n) {
        EnemyAiRuntime& ai=A->enemy_ai[n];Actor& actor=A->actors[ai.actor];
        if(!actor.aliveForGameplay())continue;
        Vec3 delta;CharTransform transform;
        if(actor.react>0) {
            if(!(actor.push.distance>0))continue;
            const float before=actor.push_time;actor.push_time+=dt;
            const float step=actor.push.at(actor.push_time)-actor.push.at(before);
            if(actor.push_time>=actor.push.hold+actor.push.fade)actor.push={};
            if(!(step>.00001f) || !A->world.getTransform(actor.ch,&transform))continue;
            delta=actor.push_way*step;
        } else {
            actor.push={};
            if((actor.ranged && !ai.variant_action.running()) ||
               (A->npc_attacks.phase(ai.actor)!=NpcAttackPhase::Attacking && ai.output.state!=HollowAiState::Evade &&
                ai.output.state!=HollowAiState::Action))continue;
            const auto handle=A->world.animation(actor.ch);const int clip=A->anim.clip(handle);
            const auto& data=A->models[actor.model].data;const float now=A->anim.time(handle);
            Vec3 local;const float before=ai.root_prev_time;ai.root_prev_time=now;
            if(clip<0 || now<=before || !rootMotionDelta(data,uint32_t(clip),before,now,&local))continue;
            local.y=0; // supported ground attacks: native aerial/unsupported drop goals are not enabled
            if(length(local)<0.00001f)continue;
            if(!A->world.getTransform(actor.ch,&transform))continue;
            const float yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]),c=std::cos(yaw),s=std::sin(yaw);
            delta=Vec3(c*local.x+s*local.z,0,-s*local.x+c*local.z);
        }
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

// The open attack windows' volumes, swept from where they were last frame, against breakable props, with the
// AtkParam_Npc row's atkObj.
static void sweepProps(Actors* A,const TaeAttackDriver::Window* windows,uint32_t count) {
    if(!A->breakables)return;
    for(uint32_t k=0;k<count;++k) {
        const auto& w=windows[k];
        if(w.swing<0 || !w.attack || w.attack->ref_type!=dsf::kAttackRefAtkParam)continue;
        const uint8_t obj=breakable_source::atkObjNpc(w.attack->ref_id);
        if(!obj)continue;
        for(uint32_t v=0;v<w.volume_count;++v)
            A->breakables->sweepCapsule(w.from[v].a,w.from[v].b,w.volumes[v].a,w.volumes[v].b,
                                        w.volumes[v].radius,obj,BreakSource::NpcAttack);
    }
}
static void sweepProps(Actors* A,const BossActor& boss) {
    const TaeAttackDriver::Window* windows=nullptr;
    const uint32_t open=boss.activeAttacks(&windows);
    sweepProps(A,windows,open);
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
            const AnimHandle handle = A->world.animation(a.ch);
            const float now = A->anim.time(handle);
            // A sampled attack clip alone is not permission to deal damage.
            // Source attack/action ownership admits TAE; neutral/event/reaction
            // cancellation above leaves the incoming hurtbox untouched.
            if(A->npc_attacks.phase(i)!=NpcAttackPhase::Attacking &&
               ai.output.state!=HollowAiState::Evade && ai.output.state!=HollowAiState::Action) {
                ai.awake->tae_attack_driver.endAll(A->combat);ai.attack_prev_time=now;
                continue;
            }
            const CharacterData& cd = A->models[a.model].data;
            const int clip = A->anim.clip(handle);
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
            const TaeAttackDriver::Window* windows=nullptr;
            const uint32_t open=ai.awake->tae_attack_driver.activeWindows(&windows);
            sweepProps(A,windows,open);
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
    // The bosses' own attacks: BossActor::update opened and moved them earlier in the frame.
    for(const BossActor* boss:{&A->asylum_boss,&A->taurus_boss,&A->hellkite_boss,&A->gargoyles[0].boss,&A->gargoyles[1].boss})
        sweepProps(A,*boss);
    for(int i=0;i<A->boss_count;++i)sweepProps(A,A->bosses[i].actor);
}

} // namespace ds::runtime
