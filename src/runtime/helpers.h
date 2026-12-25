// White phantoms: people whose summon sign the player used (kEncounterHelper rows of encounters.dse). They fight the
// map's enemies and bosses and are fought by them, so while one is present every AI chooses whom it attacks. With none
// present everybody fights the player alone and nothing here costs more than a look at the roster.
//
// A target is named by its lock-on id: an actor's index, kSourceBossLockId + i for a boss, kPlayerHome for the player.
#pragma once
#include <cstdint>
#include "engine/math3d.h"
#include "gameplay/ai/original_ai_world.h"
namespace ds { struct HitEvent; namespace gameplay { class CharacterController;class ProgressionState;class WorldCollision; } }
namespace ds::app { class DeferredLog; }
namespace ds::runtime {
struct Actors;
constexpr int kPlayerHome=4096;                          // also ProjectileSpec::home of a shot that follows the player
constexpr int kNoFoe=-1;
constexpr int kMaxHelpers=3;
constexpr int kMostAllies=8;                             // white phantoms and those under Undead Rapport

// What one AI remembers of those it could fight: the native score of a target (knowledge base 167).
struct Quarrel {
    static constexpr float kAnger=10,kKeep=8;            // seconds a hit counts, and a new target is preferred
    int16_t foe=kPlayerHome;
    int16_t hurt_by[2]={kNoFoe,kNoFoe};
    float anger[2]={},kept=0,due=0,lost=0;
    void hurt(int id);
    float angerAt(int id) const { return hurt_by[0]==id?anger[0]:hurt_by[1]==id?anger[1]:0; }
    void clear() { *this=Quarrel(); }
};
// Distance share, recent damage from it, how many of the team fight it already, and the bonus of the present target.
float targetScore(float distance,float hit_weight,float anger,int rivals,float kept);

struct Foe {
    int id=kPlayerHome;
    Vec3 feet;
    float yaw=0,radius=.35f,health=1;                    // health: share of its full health
    bool alive=false,guarding=false,attacking=false,using_item=false;
    uint32_t serial=0;                                   // counts its attacks
    // SpEffectParam rows on a boss or an enemy: its animation set, what its script gave it and what mends it.
    static constexpr int kMostEffects=8;
    uint32_t effects[kMostEffects]={};
    uint8_t effect_count=0;
    void addEffect(uint32_t id) { if(id && effect_count<kMostEffects)effects[effect_count++]=id; }
};
Foe foeOf(const Actors*,int id,const gameplay::CharacterController& player,bool player_using_item);

// What the scripts of the original AI ask of the world: the floor around them (OriginalAiWorld), and through the runtime
// a hurt friend (ChkNearLowHpFriend, native 0x5B3CB0) and an event flag (SetEventFlag, 0x5B1380).
struct AiWorld : gameplay::OriginalAiWorld {
    Actors* actors=nullptr;
    int self=kNoFoe;
    static bool query(void*,gameplay::OriginalAiCall&);
};

struct Helpers {
    int16_t actor[kMostAllies]={};
    uint8_t count=0;                                     // present now
    bool any=false;
};
int helpersPresent(const Actors*);                       // white phantoms alone
// Undead Rapport (SpEffect 630) touched an enemy: it fights its own side for the time of the effect. False: not that one.
bool charm(Actors*,int actor);
void endCharm(Actors*,int actor);                        // before its time: a rest puts everybody back
// Whom everybody fights from now on. Before the AIs run.
void updateHelpers(Actors*,const gameplay::CharacterController&,const gameplay::WorldCollision&,float dt);
// A blow that somebody other than the player landed on somebody other than the player.
void applyQuarrelHit(Actors*,const HitEvent&,gameplay::ProgressionState&,const gameplay::WorldCollision&,uint32_t frame,app::DeferredLog*);
} // namespace ds::runtime
