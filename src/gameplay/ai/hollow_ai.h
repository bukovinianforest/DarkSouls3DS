#pragma once

#include <cstdint>
#include <cmath>

#include "engine/math3d.h"
#include "hollow_bow_policy.h"
#include "hollow_melee_policy.h"
#include "humanoid_motion.h"
#include "original_ai_effects.h"

namespace ds::gameplay {
struct HollowAiInput;
struct OriginalAiCall;
// Original ai_define.lua INTERUPT IDs. Only confirmed gameplay events are supplied.
enum HollowCombatEvent : uint32_t {
    HollowDamaged=1u<<2, HollowSuccessGuard=1u<<5, HollowPlayerMiss=1u<<6,
    HollowGuardBegin=1u<<7, HollowGuardFinish=1u<<8, HollowTargetGuardBreak=1u<<9,
    HollowTargetShot=1u<<10, HollowTargetIsGuard=1u<<20
};
// Actual HP loss is independent of stagger. A full block emits only SuccessGuard;
// chip damage emits both. This does not roll a response or fabricate damage.
inline uint32_t hollowHitEvents(float before,float after,bool guarded=false) {
    if(!std::isfinite(before)||!std::isfinite(after)||before<=0||after<0||after>before)return 0;
    return (after<before?uint32_t(HollowDamaged):0u)|(guarded?uint32_t(HollowSuccessGuard):0u);
}

enum class HollowAiState : uint8_t {
    Idle,
    Alert,
    Chase,
    Approach,
    Attack,
    Recover,
    Stagger,
    ReturnHome,
    Dead,
    AimWait,
    Retreat,
    Tactic,
    Evade,
    Action,
};

const char* hollowAiStateName(HollowAiState state);

// These are tunable first-slice values, not claimed original DS1 AI parameters.
struct HollowAiSettings {
    float detection_range = 9.0f;
    float vertical_range = 4.0f;
    float field_of_view_degrees = 110.0f;
    float reaction_delay = 0.25f;
    float lose_target_seconds = 3.0f;
    // An enemy of a data-driven map: a target out of sight keeps its place known until it is forgotten, and an attack of the
    // script asks for no height; nor does its sight (its cone does). The hand-written maps keep the port's older rules.
    bool as_original = false;
    float attack_range = 2.0f;
    float approach_range = 3.8f;
    float home_radius = 0.6f;
    // Opt-in source battle-target retention, separate from initial FOV acquisition.
    // Zero leaves existing enemy perception unchanged.
    float retained_target_range = 0.0f;
    float retained_home_range = 0.0f;
    bool ranged = false;
    uint32_t seed = 1; // source entity ID in the caller; independent deterministic action sequences
    HollowMeleePolicy melee=HollowMeleePolicy::Legacy;
    uint32_t animation_offset=0; // original NpcParam; common reaction clips resolved by the caller
    uint32_t roll_clip=0;       // GOAL_COMMON_ApproachStep, logical 700: the roll that strikes
    uint32_t melee_clips[15]{}; // bound logical3000..3014, including PARAMDEF base fallback
    float source_body_radius=-1; // source NPC binding; negative means unavailable
    // Optional original Lua decision provider. Navigation/combat ownership remains in this FSM.
    void* source_context=nullptr;
    bool require_source_plan=false; // audited optional actors never acquire a synthetic fallback attack
    bool (*source_plan)(void*,const HollowAiInput&,HollowMeleePlan&)=nullptr;
    // Returns false only if the provider failed. `handled` distinguishes a source false return
    // from an actual replacement queue; the C++ chance adapter must not roll a second time.
    bool (*source_interrupt)(void*,const HollowAiInput&,uint32_t mask,HollowMeleePlan&,bool& handled)=nullptr;
    void (*source_reset)(void*,bool full)=nullptr;
    // Source GOAL_RESULT_Failed=-1 / Success=1. Invoked once at the existing FSM boundary.
    void (*source_complete)(void*,int result)=nullptr;
};

// Where the living stand this frame. Only those who fight ask how many are near them, so each counts when it asks.
struct HollowNeighbours {
    const float *x=nullptr,*y=nullptr,*z=nullptr;
    const int16_t* who=nullptr;
    int count=0;
    // Those within two metres and 1.5 m of height of `feet`, `self` excepted.
    uint8_t beside(const Vec3& feet,int self) const {
        uint8_t n=0;
        for(int k=0;k<count;++k) {
            const float gx=x[k]-feet.x;
            if(!(gx<2 && gx>-2))continue; // its square is 4 or more
            const float gz=z[k]-feet.z;
            if(gx*gx+gz*gz<4 && std::fabs(y[k]-feet.y)<1.5f && who[k]!=self)++n;
        }
        return n;
    }
};

// How far an enemy sees a target whose effects leave it `rate` of the eye distance (SpEffectParam.sightSearchEnemyCut).
// The bodies' radii count (native 0x615D80), and within the reach of its nose (nose_dist) nothing hides the target.
inline float sightRange(float eye,float nose,float rate,float radii) {
    return rate<1.f?std::fmin(eye,std::fmax(eye*rate,nose)+radii):eye;
}
constexpr float kIdleFromNest=5; // metres an idle enemy may stand from its nest (aiCommon, GOAL_COMMON_NonBattleAct)
constexpr float kForgetHidden=5; // such a target is forgotten this many times sooner (native 0x61E3F0, 0x323760)

struct HollowAiInput {
    Vec3 feet;
    float yaw = 0.0f;
    Vec3 player;
    Vec3 home;
    float dt = 0.0f;
    bool line_of_sight = false;  // caller schedules the expensive collision raycast
    bool player_alive = true;
    bool smelled=false; // within its nose's reach: found through walls and behind its back (native 0x615D80)
    float sight_range=0; // > 0: sightRange of a target that hides; the settings' detection_range otherwise
    // A sound this enemy remembers while it sees nobody: 1 turns to it, 2 walks and 3 runs to it (hearing_source::Listener).
    uint8_t heard=0;
    Vec3 heard_point;
    bool staggered = false;
    bool attack_active = false;
    bool recovering = false;
    bool dead = false;
    bool attack_finished=false; // current clip ends on this scheduler tick, before starting a continuation
    bool blocked_attack=false, evasion_finished=false, evasion_failed=false, player_guarding=false;
    bool navigation_failed=false; // one-shot failure of the current requested movement
    uint32_t combat_events=0; // one-shot actual HP loss / block / opponent miss observations
    bool damage_events_valid=false; // caller supplies actual HP-loss events; no stagger -> damage inference
    bool source_combo=false,source_move_cancel=false,attack_hit=false;
    float player_radius=-1; // actual player body; required only for the unhit native distance query
    float self_radius=-1; // explicit humanoid collider when c0000 NpcParam's radius is zero
    bool action_available=false,action_finished=false,action_failed=false;
    bool variant_action_available=false;
    uint32_t variant_effect=0;
    HumanoidWeaponMode humanoid_weapon_mode=HumanoidWeaponMode::Unbound;
    uint8_t weapon_slot=0; // right-hand weapon of an assembled human: 0 first, 1 second
    float health_ratio=1;
    uint8_t nearby_friends=0;
    // The runtime gives this instead of the number: everybody alive, and which of them it is.
    const HollowNeighbours* neighbours=nullptr;
    int self=-1;
    uint8_t friends()const {return neighbours?neighbours->beside(feet,self):nearby_friends;}
    int attack_role=0;
    AiRequests event_request{};
    // The enemy's animation sets (map_encounter::stances) and the effect of the one it is in.
    const dsf::EncounterStance* stances=nullptr;
    uint32_t stance_count=0,stance=0;
    OriginalAiEffects target_effects;
    bool player_attacking=false,player_using_item=false;
    int player_attack_serial=-1;
    uint32_t animation=0;
    uint16_t nav_flags[2]{};
    bool nav_valid[2]{};
    float player_yaw=0;
    float player_health_ratio=1;
    bool on_route=false;      // it walks a route while nobody is there: `home` is the point it leads to now
    // A helper of the player (runtime/helpers.h). The player's fields above are those of the enemy it fights; with none
    // (no_target) they are the host's. TARGET_LOCALPLAYER of its script is `host`.
    bool escort=false,no_target=false;
    Vec3 host;
    float host_radius=-1,host_health_ratio=1;
    void* source_world=nullptr;
    bool (*source_query)(void*,OriginalAiCall&)=nullptr;
};

struct HollowAiOutput {
    HollowAiState state = HollowAiState::Idle;
    Vec3 destination;
    bool move = false;
    bool run = false;
    bool may_attack = false;
    bool target_visible = false;
    bool state_changed = false;
    bool face_target = false;
    uint32_t attack_clip=0;
    float preferred_range=0;
    bool combo_continue=false;
    bool source_combo_window=false; // source TAE23 + hit or distance/angle success, with queued successor
    bool source_combo_hit=false; // diagnostic reason: false + source_combo_window means unhit distance/angle
    bool guard=false;
    uint32_t evade_clip=0, unsupported_action=0;
    bool cancel_attack=false;
    uint32_t start_action=0;
    float action_lifetime=0;
    bool source_approach=false; // use the existing validated combat-ring navigation
    bool around_host=false;     // ... around a helper's host instead of the target
    bool face_point=false;      // turns to `destination` instead of the target
    bool fixed_point=false;     // destination is a point of the script, which can lie beside the walkable floor
    bool source_retreat=false; // LeaveTarget selects a valid outward goal on the same floor
    uint32_t completed_goal=0;
    int8_t goal_result=0;
    // Source attacks own pre-turn timing. During admission NpcAttackGroup writes yaw;
    // outside LOS/FOV only the bounded last-observed facing path may turn the actor.
    bool source_attack_facing=false;
    float attack_turn_remaining=0, attack_turn_tolerance=0;
};

// Small deterministic FSM for the initial c2500 gameplay slice. Navigation and collision stay in
// the caller, which feeds sampled perception and follows the returned destination.
class HollowAiController {
public:
    bool init(const HollowAiSettings& settings = HollowAiSettings());
    const HollowAiSettings& settings()const{return settings_;}
    // Runtime commits the reviewed model's source animation family after TAE,
    // preserving the current GOAL queue and controller clock.
    void setSourceAnimationFamily(uint32_t offset,bool ranged);
    // Another animation set (actor_helpers.cpp setStance): the clip of each logical attack 3000..3014, 0: none.
    void setSourceClips(uint32_t offset,const uint32_t (&clips)[15]);
    // EMEVD 2004[20]: the queued goals are dropped and the source script decides anew on the next update. A started
    // attack, step or reaction plays out first.
    void replan();
    void reset(const Vec3& home);
    HollowAiOutput update(const HollowAiInput& input);
    void markDead();
    // An admitted source paired reaction interrupts the current ordinary action,
    // retaining perception/awareness and the same Original Lua provider.
    void beginPairedReaction(const Vec3& attacker);

    HollowAiState state() const { return state_; }
    const Vec3& lastKnownPlayer() const { return last_known_player_; }
    bool targetVisible() const { return target_visible_; }
    const HollowBowPlan& bowPlan() const { return bow_plan_; }
    uint8_t bowShotsLeft() const { return bow_shots_; }
    // Read-only diagnostics for the existing executor; never drives scheduling.
    uint32_t sourceGoal() const { return melee_pending_ ?
        (melee_plan_.count?melee_plan_.attack_goals[melee_index_]:melee_plan_.source_goal):0; }
    HollowTactic sourceTactic() const { return melee_plan_.tactic; }
    float sourceRemaining() const { return !melee_pending_?-1.0f:
        melee_plan_.count?melee_plan_.attack_lifetime[melee_index_]-melee_goal_time_:melee_plan_.duration-state_time_; }

private:
    void enter(HollowAiState state);
    bool validSettings(const HollowAiSettings& settings) const;
    uint32_t roll();
    void clearBowPlan();
    void clearMeleePlan();
    void finishMeleePlan(int result);
    bool beginTactic(const HollowAiInput& in,const HollowMeleePlan& plan); // false: empty source queue, no fabricated action
    uint32_t meleeClip() const;

    HollowAiSettings settings_;
    HollowAiState state_ = HollowAiState::Idle;
    Vec3 home_, last_known_player_;
    float state_time_ = 0.0f;
    float melee_goal_time_ = 0.0f; // includes waiting for the attack group's turn/slot
    uint32_t completed_goal_=0;
    int8_t goal_result_=0;
    float lost_time_ = 0.0f;
    bool cautious_ = false, cautious_walk_ = false; // minds a sound this frame; on its way to it
    float reaction_time_ = 0.0f;
    bool initialized_ = false;
    bool target_visible_ = false;
    HollowBowPlan bow_plan_{};
    uint8_t bow_shots_=0;
    bool bow_pending_=false;
    uint32_t rng_=1;
    HollowMeleePlan melee_plan_{};
    uint8_t melee_index_=0;
    bool melee_pending_=false,attack_completed_=false,melee_hit_=false;
    int8_t melee_result_=0; // completion result latched at the animation boundary
    Vec3 melee_destination_{};
    int previous_player_attack_=-1;
    bool previous_item_=false,previous_guard_=false,damage_pending_=false;
    bool action_pending_=false;
};

}  // namespace ds::gameplay
