#pragma once

#include "../../engine/math3d.h"
#include "../ai/original_ai_effects.h"

#include <cstdint>

namespace ds::gameplay {

// Source decisions from 223200_battle.lua, with recovered CommonAttack combo gates.
// Other native GOAL/cancel semantics remain partial. Runtime edges adapt interrupts.
enum class AsylumDemonState : uint8_t {
    Inactive, Standby, Entrance, Idle, Turning, Approaching, Attacking, Recovery, Dying, Defeated,
    SideStepping, BackStepping, SourceAction
};

enum class AsylumBossInterrupt : uint8_t { None, FindAttack, Damaged, UseItem, Source };
enum AsylumBossRegion : uint8_t { Balcony=1, IndoorLeft=2, IndoorRight=4, Arena=8, Ground=16 };
uint8_t asylumBossRegions(Vec3 position);

struct AsylumDemonInput {
    float dt = 0.0f;
    Vec3 boss_feet;
    float boss_yaw = 0.0f;
    Vec3 player_feet;
    bool player_alive = true;
    bool player_in_arena = true;
    uint32_t clip_id = 0;
    float clip_time = 0.0f;
    bool clip_finished = false;
    float target_distance = -1.0f; // native GetDist when known; otherwise nonnegative override or centre distance
    bool target_distance_known=false; // native GetDist may be negative for overlapping bodies
    float target_distance_xz=0; // preserved horizontal port query, bound alongside the native XYZ distance
    bool source_combo=false, attack_hit=false; // TAE23 and a confirmed contact of the current clip
    bool observe_dummy3 = false, observe_dummy4 = false; // source sphere tests (r2/r3)
    bool player_attacking = false, player_using_item = false, target_visible = false;
    int player_attack_serial = -1; // existing CombatWorld swing id; one decision per attack, not frame
    bool backstep_available = false;
    // Source SpinStep clips besides the 701 backstep: bit0 702, bit1 703, bit2 711, bit3 712, bit4 713.
    uint16_t step_clips = 0;
    bool movement_blocked = false;
    bool source_regions_valid = false;
    bool balcony_clips_available = false;
    uint8_t regions = 0;
    float health_ratio=1;
    bool run_available=false;
    bool sides_available=false;          // it has the walks backwards and to both sides (201-203)
    bool observe_dummy_extra=false,source_home_known=false;
    Vec3 source_home;
    AiRequests source_event_request{};
    uint8_t known_parts=0,broken_parts=0;
    uint32_t observe_mask=0; // OriginalAiInput::observe_mask
    bool friend_known=false; // OriginalAiInput::friend_*
    Vec3 friend_feet;
    float friend_distance=0;
    // Its animation sets and effects, and the effects of the one it fights (OriginalAiInput).
    const dsf::EncounterStance* stances=nullptr;
    uint32_t stance_count=0,stance=0;
    OriginalAiEffects effects,target_effects;
};

enum class AsylumSourceAction:uint8_t {Attack,Move,Wait,Turn,Step,Side,Leave};
// Shared source-GOAL execution profile; defaults preserve the accepted Asylum encounter.
struct SourceBossProfile {
    float hp=813,turn_rate=1.5707963267948966f;
    // Native GetDist(POINT_EVENT) subtracts the actor's source hit radius.
    // Zero retains the accepted legacy encounter until explicitly source-bound.
    float point_body_radius=0;
    uint32_t standby=9000,entrance=9060,death=2200,dead_pose=2250;
    bool source_only=false;
};
struct AsylumAttackPlan {
    uint16_t clips[3] = {};
    uint8_t count = 0;
    float approach = 0;
    bool turn = true;
    bool adjust_space = false;
    uint8_t act = 0;
    bool original=false;
    int8_t source_side=0;
    float source_side_seconds=0;
    AsylumSourceAction kind=AsylumSourceAction::Attack;
    Vec3 destination;
    float seconds=0;
    bool run=false;
    bool point_target=false;
    // Original child GOALs retain separate clocks. Source Attack never synthesizes
    // an ApproachTarget; the preceding explicit Move owns that distance/deadline.
    uint32_t source_goals[3] = {};
    float attack_lifetime[3] = {};
    bool track_target=false;
    bool face_target=false;     // a Move to a point that keeps its face to the enemy (ApproachTarget's turn target)
    bool source_life_success=false;
    float turn_tolerance=0.05f; // legacy fallback; original Turn decodes degrees
    float attack_turn_seconds[3] = {};
    float attack_turn_radians[3] = {};
    float attack_distance[3] = {};
    uint8_t attack_distance_known=0;
};
// Explicit rolls 1..100 make the source table independently testable and replayable.
AsylumAttackPlan asylumAttackPlan(float distance, bool dummy3, bool dummy4, uint32_t act_roll, uint32_t combo_roll);
AsylumAttackPlan asylumInterruptPlan(float distance, AsylumBossInterrupt interrupt, uint32_t roll, uint32_t choice);
bool asylumSideStep(uint32_t roll);

enum class AsylumGoalEvent : uint8_t { None, Completed, Expired, Blocked, Cancelled, Failed };
struct AsylumDemonCommand {
    bool play_clip = false;
    uint32_t clip_id = 0;
    bool loop = false;
    float fade = 0.15f;
    float turn = 0.0f;
    bool enable_attacks = false;
    bool enable_hittable = false;
    bool victory = false; // one-frame pulse when the source defeat flag may be set
    uint8_t source_act = 0;
    AsylumBossInterrupt interrupt = AsylumBossInterrupt::None;
    uint32_t interrupt_mask=0;
    bool source_combo=false, source_combo_hit=false;
    bool stop_attacks=false;
    uint32_t source_goal=0;
    AsylumGoalEvent source_event=AsylumGoalEvent::None;
};

class AsylumDemonController {
public:
    static constexpr float kMaxHp = 813.0f; // NpcParam 223200
    AsylumDemonState state() const { return state_; }
    float hp() const { return hp_; }
    float maxHp() const { return profile_.hp; }
    // SpEffect maxHpRate: the share of its health stays.
    void scaleHealth(float rate) { if(rate>0){profile_.hp*=rate;hp_*=rate;} }
    // An effect that mends it (SpEffectParam.changeHpRate below 0). Never wakes the dead.
    void heal(float hp) { if(active() && hp_>0 && hp>0)hp_=hp_+hp<profile_.hp?hp_+hp:profile_.hp; }
    bool configureSource(const SourceBossProfile& p) {
        if(active() || !(p.hp>0) || !(p.turn_rate>0) ||
           !(p.point_body_radius>=0) || !std::isfinite(p.point_body_radius))return false;
        profile_=p;hp_=p.hp;return true;
    }
    bool sourceMovementTarget(const Vec3& player,Vec3* target) const {
        if(state_!=AsylumDemonState::SourceAction || !plan_.original || plan_.kind!=AsylumSourceAction::Move || plan_.face_target || !target)return false;
        *target=plan_.track_target?player:plan_.destination;return true;
    }
    uint32_t sourceGoal()const{return plan_.original?plan_.source_goals[combo_index_]:0;}
    AsylumSourceAction sourceAction()const{return plan_.kind;}
    float sourceRemaining()const{return !plan_.original?-1.0f:
        plan_.kind==AsylumSourceAction::Attack?plan_.attack_lifetime[combo_index_]-source_goal_time_:plan_.seconds-timer_;}
    bool active() const { return state_ != AsylumDemonState::Inactive && state_ != AsylumDemonState::Defeated; }
    bool healthBarVisible() const { return active() && state_ != AsylumDemonState::Standby && state_ != AsylumDemonState::Entrance; }

    void reset(bool defeated = false);
    void observePlayerCombat(uint32_t mask) { combat_pending_|=mask & ((1u<<9)|(1u<<10)); }
    bool enterEncounter();
    // EMEVD 11810310 keeps the boss in 9000 until the player enters region 1812996.
    bool beginEntrance();
    // A source SpEffect changeHpRate applied before the fight (Bell Gargoyle 1010801, SpEffect 5490):
    // current HP only, the bar keeps NpcParam maxHp. Standby only, never during combat.
    bool setSourceHp(float hp) {
        if(!profile_.source_only || state_!=AsylumDemonState::Standby || !(hp>0) || hp>profile_.hp)return false;
        hp_=hp;return true;
    }
    bool resumeSourceEncounter() {
        if(!profile_.source_only || state_!=AsylumDemonState::Standby)return false;
        enter(AsylumDemonState::Idle);return true;
    }
    void replanSource() {
        if(!profile_.source_only || !active() || hp_<=0)return;    // a script may ask it of a dying boss (c3320)
        plan_={};combo_index_=0;source_goal_time_=0;attack_hit_=false;
        enter(AsylumDemonState::Idle);
    }
    // Called before AnimationSystem::update/evaluate. The returned clip must be applied before the
    // shared animation clock advances; BossActor::update follows evaluate() in the caller.
    AsylumDemonCommand update(const AsylumDemonInput& in);
    // Incoming damage is existing player gameplay damage, not raw AtkParam. Returns true exactly once
    // when the death sequence starts.
    bool takeDamage(float damage, float least = 0); // `least`: the health it cannot lose
    // Source lethal-world contact, independent of combat guard/invulnerability.
    // Begins the existing death lifecycle once; does not award rewards directly.
    bool killByEnvironment();
    void resetAfterPlayerDeath();
    void setSourceDecision(void* context,bool (*select)(void*,const AsylumDemonInput&,AsylumAttackPlan&),
                           void (*reset)(void*)) {source_context_=context;source_select_=select;source_reset_=reset;}
    void setSourceInterrupt(bool (*callback)(void*,const AsylumDemonInput&,uint32_t,AsylumAttackPlan&,bool&)) {source_interrupt_=callback;}
    void setSourceCompletion(void (*callback)(void*,int)) {source_complete_=callback;}

private:
    void enter(AsylumDemonState s) { state_ = s; timer_ = 0.0f; }
    void clearTransient();
    void finishSourceGoal(AsylumDemonCommand&, AsylumGoalEvent);
    bool expireSourceAttack(const AsylumDemonInput&, AsylumDemonCommand&);
    SourceBossProfile profile_{};
    AsylumDemonState state_ = AsylumDemonState::Inactive;
    float hp_ = kMaxHp;
    float timer_ = 0.0f;
    float source_goal_time_ = 0.0f;
    bool victory_sent_ = false;
    AsylumAttackPlan plan_;
    uint8_t combo_index_ = 0;
    uint32_t rng_ = 1810800;
    bool damaged_ = false, previous_item_ = false;
    bool attack_hit_=false; // current expected child only; cleared on transition/interruption/reset
    uint32_t combat_pending_=0;
    int previous_attack_ = -1;
    uint8_t balcony_phase_ = 0, balcony_repeats_ = 0;
    uint32_t side_clip_ = 0;
    float side_seconds_=2.5f;
    void* source_context_=nullptr;
    bool (*source_select_)(void*,const AsylumDemonInput&,AsylumAttackPlan&)=nullptr;
    void (*source_reset_)(void*)=nullptr;
    bool (*source_interrupt_)(void*,const AsylumDemonInput&,uint32_t,AsylumAttackPlan&,bool&)=nullptr;
    void (*source_complete_)(void*,int)=nullptr;
    uint32_t roll();
};

const char* asylumDemonStateName(AsylumDemonState state);
const char* asylumGoalEventName(AsylumGoalEvent event);

} // namespace ds::gameplay
