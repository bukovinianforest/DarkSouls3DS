// A boss that its data describe: a BOSS row of the map's encounters.dse gives the character, its Lua goal decides, its
// TAE attacks, and the event script (scripted_map.h) runs the fight: fog wall, health bar, phases, cut parts, reward.
// Nothing here names a boss, so one more is data alone. The hand-written maps keep their own bosses (Asylum Demon,
// Taurus, Bell Gargoyles, Hellkite), which this follows. Allocated when the map loads; a map without bosses has none.
#pragma once
#include "engine/combat/boss_actor.h"
#include "engine/nav/nav_query.h"
#include "gameplay/ai/original_ai_world.h"
#include "gameplay/ai/original_boss.h"
#include "gameplay/combat/part_damage.h"
#include "gameplay/progression/enemy_ailments.h"
#include "gameplay/progression/map_encounters.h"
#include "runtime/animation_sets.h"
#include "runtime/helpers.h"
#include "ui/hud_view.h"
namespace ds::gameplay { struct Body;class CharacterController;class MapFallTriggers;class ProgressionState; }
namespace ds::runtime {
struct Actors;
struct SourceBoss : AnimationSets {
    // CreateNPCPart: the body volumes of one group take damage of their own.
    struct Part {
        int32_t id=0;
        uint8_t group=0;
        gameplay::PartDamage damage;
        bool broken() const { return damage.health()<=0; }
    };
    static constexpr int kMaxParts=10;                   // the Centipede Demon: five arms and five tails, one after another
    static constexpr int kMaxEffects=8;
    // Made again, a part is whole again.
    bool createPart(int32_t id,uint8_t group,const gameplay::PartDamageProfile&);
    const Part* part(int32_t id) const;
    // `bodies`: RagdollParam.partsHitMaskNo of the volumes that can or cannot be hit from now on.
    void setBodies(uint8_t mask,bool on);
    // Damage after defence, on a source body volume (-1: none known). True when it kills. `wearing`: of a status effect.
    bool hurt(float damage,int volume,bool wearing=false);
    void addEffect(uint32_t effect);
    void removeEffect(uint32_t effect);
    bool hasEffect(uint32_t effect) const;
    // The controller, the goals and the event script name a clip by its plain id; the present animation set's own is played.
    uint32_t ownClip(uint32_t clip) const;
    bool play(uint32_t clip,bool loop,float fade);
    uint32_t plainClip(uint32_t anim_id) const { return anim_id==played?asked:anim_id; }
    bool placed() const { return actor.active() && present; }
    bool startled=false;                 // struck while unseen: it shows itself
    bool noticed=false;                  // while it waits: it saw, heard or felt its foe (notices in source_boss.cpp)
    uint32_t sight_wall=UINT32_MAX;      // the wall that hid the foe last
    bool unseen() const;                 // its clip forbids the lock-on (TAE0 flag 49): Priscilla once she has vanished
    bool fighting() const { return placed() && !dead && ai_on && controller.hp()>0; }

    BossActor actor;
    gameplay::AsylumDemonController controller;
    gameplay::OriginalBoss ai;
    AiWorld world;                                       // what the goals ask about the floor and those around them
    gameplay::AsylumDemonCommand command;
    ds::ui::HealthFeedback health;
    gameplay::EnemyAilments ailments;
    const gameplay::map_encounter::Npc* npc=nullptr;
    const dsf::EncounterBoss* row=nullptr;
    bool prop=false;                                     // no AI: the script alone moves it
    bool thinks=false;                                   // its goal runs here
    bool gone=false;                                     // the save says it is dead: no model, and scripts find nothing to do
    bool present=true,ai_on=false,dead=false,invincible=false;
    bool immortal=false;                                 // SetImmortalityState: struck, but its last point of health stays
    SourceBoss* bearer=nullptr;                          // ReferDamageToEntity: it takes the same blows (the Four Kings' one health)
    bool faded=false;                                    // the clip of its script has it at opacity 0 (TAE 193)
    bool forced=false,looping=false,drops=false;         // a clip of the script; `drops`: its motion leaves the floor
    bool hit=false,blocked=false,error=false;
    bool flies=false;                                    // kEncounterFlies
    uint32_t own_offset=0;                               // NpcParam.animIdOffset
    float top=0;                                         // the highest of its body volumes over its feet, as it is built
    uint32_t asked=0,played=0;                           // the last clip: its plain id, and the one that stands for it
    uint32_t dying=0;                                    // the clip it dies in, 0: the common one (BossPose)
    uint16_t message=0;bool told=false;                  // what its pose tells the event scripts: `told`, for a frame
    const dsf::EncounterHeal* mending=nullptr;           // the effect of its clip that mends it now
    float mend_left=0,mend_due=0;                        // seconds it lasts, and until it mends again
    bool parked=false;                                   // quiet and far from the player, as Actor::ai_parked
    int model=-1;                                        // Actors::models, once placed
    bool asleep=false;                                   // its model's keys and mesh are away (actor_residency.h): clocks and scripts go on
    bool walled=false;                                   // none of its body volumes can be seen: not drawn
    uint8_t look=0,blind=0;                              // the volume looked for next, and how many in a row were not seen
    uint32_t standby=0;
    gameplay::AiRequests event_request{};
    int32_t bar=-1;                                      // health bar slot; -1: hidden
    const char* title="";
    Part parts[kMaxParts];
    uint8_t part_count=0;
    // It fights where it stands, without a wall, a health bar or a boss's reward: its death gives what an enemy's gives.
    bool wild=false,paid=false;
    uint32_t effects[kMaxEffects]{};                       // SpEffectParam rows the script gave it
    uint8_t effect_count=0;
    uint32_t player_hits=0;                              // blows of the player, for its talk script
    bool nest_set=false;Vec3 nest;                       // SetNest: the place its AI goes back to
    Quarrel quarrel;                                     // whom it fights
    float health_rate=1;                                 // of its own maximum: more white phantoms, more health
    Vec3 home,wall_normal;
    // The way round the wall that stopped it, over the floor's navigation mesh; held_up < 0: none is asked for that long.
    static constexpr int kMaxRoute=24;
    Vec3 route[kMaxRoute],route_to;uint8_t route_count=0,route_at=0;bool route_asked=false;float held_up=0,rested=0,pace=0;Vec3 was;
    float home_yaw=0,dt=0;
    int shot_clip=-1;float shot_time=0;                  // bullets of the clip up to here are out
};

// The rows of the active roster; false without memory. Before the models load.
bool createSourceBosses(Actors*,const gameplay::ProgressionState*);
bool sourceBossModel(const Actors*,const char* model);   // a boss still to be fought uses it
int sourceBossMinds(const Actors*);                      // how many need a place in the AI virtual machine
void spawnSourceBosses(Actors*,int model);
void resetSourceBosses(Actors*);                         // rest and death: back to their places, whole
// A spawner brings a dead one back, whole. What the script said of it stays: its AI, whom its damage refers to.
void reviveSourceBoss(Actors*,SourceBoss&,const Vec3& feet,float yaw);
void releaseSourceBosses(Actors*);
// Before the characters' animation, and after it.
void updateSourceBossesBefore(Actors*,const gameplay::CharacterController&,const NavMesh&,NavQuery&,bool using_item,float dt);
void updateSourceBossesAfter(Actors*,const gameplay::CharacterController&,const CollisionQuery&,const gameplay::MapFallTriggers&);

SourceBoss* sourceBossOfEntity(Actors*,int32_t entity);
SourceBoss* sourceBossOfCombatant(const Actors*,int combatant);
SourceBoss* sourceBossOfLock(const Actors*,int lock_id);
void showSourceBoss(Actors*,SourceBoss&,bool on);
// Plays a clip of the script and holds the AI until it ends; its seconds, 0 without the clip. A clip of kBossPoses goes
// on to the poses after it.
float forceSourceBoss(Actors*,SourceBoss&,uint32_t clip,bool loop);
void placeSourceBoss(SourceBoss&,const Vec3& feet,float yaw);
void enableSourceBoss(SourceBoss&,bool on);              // AI
// Its maximum health with this many white phantoms on the player's side (ActivateMultiplayerBuffs 2009[4], 0x4B0D10):
// maxHpRate of SpEffectParam 7500, 7501 and 7502.
constexpr float kPhantomHealthRate[]={1.f,1.5f,2.f,2.6f};
void scaleSourceBoss(SourceBoss&,int phantoms);
// Its model left memory, or is back: not drawn and not posed meanwhile, but its clip's clock runs and scripts reach it.
void sleepSourceBoss(Actors*,SourceBoss&,bool asleep);
// It needs its model wherever the player is: its fight is on, or a script moves it.
bool sourceBossCalled(const SourceBoss&);
void haltSourceBoss(SourceBoss&);                         // the script's ResetAnimation
void killSourceBoss(Actors*,SourceBoss&);                // the script's Kill: no death fight, no boss's reward
// Position of a dummy of its model in this frame's pose.
bool sourceBossPoint(const Actors*,const SourceBoss&,int32_t dummy,Vec3*);
// What the player walks into. A boss far larger than the player is not one round body: the player stands between its
// limbs, so its low body volumes block instead. Returns the count written.
uint32_t sourceBossBodies(const SourceBoss&,const Vec3& player,gameplay::Body* out,uint32_t most);
// A TAE event of `type` with this first parameter is under way in its clip, or its pose has just sent that number.
bool sourceBossEvent(const SourceBoss&,uint32_t type,int32_t id);
// The same of any clip: whether an event of this type and first number holds at `time`, `dt` after the frame before.
bool clipEventNow(const CharacterData&,int clip,float time,float dt,uint32_t type,int32_t id);
} // namespace ds::runtime
