#include "asylum_demon_controller.h"
#include "boss_source_tables.h"
#include "../ai/common_goal_policy.h"

#include <algorithm>
#include <cmath>

namespace ds::gameplay {
namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kPi2 = 2.0f * kPi;

float wrapAngle(float a) {
    while (a > kPi) a -= kPi2;
    while (a < -kPi) a += kPi2;
    return a;
}
AsylumAttackPlan actionPlan(uint8_t act, uint32_t combo_roll) {
    AsylumAttackPlan plan;
    for (const auto& action : boss_source::kActions) {
        if (action.act != act) continue;
        plan.act = act;
        plan.count = action.count;
        plan.approach = action.approach;
        plan.turn = act != 4 && act != 8 && act != 9 && act < 12;
        plan.adjust_space = action.adjust_space;
        for (uint8_t i=0; i<plan.count; ++i) plan.clips[i] = action.clips[i];
        if (plan.count > 1 && combo_roll <= 10) plan.count = 1;
        else if (act == 2 && combo_roll <= 20) plan.count = 2;
        break;
    }
    return plan;
}
}

uint8_t asylumBossRegions(Vec3 p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return 0;
    uint8_t result = 0;
    for (const auto& r : boss_source::kRegions) {
        if (std::fabs(p.x-r.x)>r.hx || std::fabs(p.z-r.z)>r.hz || p.y<r.y || p.y>r.y+r.height) continue;
        switch (r.id) {
            case 1812350: result |= Balcony; break;
            case 1812351: result |= IndoorLeft; break;
            case 1812352: result |= IndoorRight; break;
            case 1812990: result |= Arena; break;
            case 1812996: result |= Ground; break;
        }
    }
    return result;
}

bool asylumSideStep(uint32_t value) { return value > boss_source::kAfterNoMovePercent && value <= 100; }

AsylumAttackPlan asylumInterruptPlan(float distance, AsylumBossInterrupt interrupt, uint32_t value, uint32_t choice) {
    if (!std::isfinite(distance) || distance < 0 || value<1 || value>100 || choice<1 || choice>100) return {};
    if ((interrupt==AsylumBossInterrupt::FindAttack || interrupt==AsylumBossInterrupt::Damaged) &&
        distance<=boss_source::kStepDistance && value<=boss_source::kStepPercent) {
        AsylumAttackPlan p;
        p.count=1; p.clips[0]=boss_source::kStepClip; p.turn=false;
        return p;
    }
    if (interrupt!=AsylumBossInterrupt::UseItem || distance>boss_source::kItemDistance || value>boss_source::kItemPercent)
        return {};
    const uint8_t act = distance>=boss_source::kItemFar ? 1 : distance>=boss_source::kItemMiddle ? (choice<=50 ? 5 : 2) : 3;
    auto p=actionPlan(act,1);
    p.count=1; p.adjust_space=false; // source interrupt queues one Attack, not the act's combo/after-goal
    return p;
}

AsylumAttackPlan asylumAttackPlan(float distance, bool dummy3, bool dummy4, uint32_t act_roll, uint32_t combo_roll) {
    AsylumAttackPlan plan;
    if (!std::isfinite(distance) || distance < 0 || act_roll < 1 || act_roll > 100 || combo_roll < 1 || combo_roll > 100)
        return plan;
    uint8_t act = 0;
    if (dummy3 || dummy4) act = act_roll <= 15 ? 4 : dummy3 ? 8 : 9;
    else {
        for (const auto& band : boss_source::kBands) {
            if (distance < band.minimum) continue;
            uint32_t cumulative = 0;
            for (int i = 0; i < 7; ++i) {
                cumulative += band.weights[i];
                if (act_roll <= cumulative) { act = boss_source::kActs[i]; break; }
            }
            break;
        }
    }
    return actionPlan(act,combo_roll);
}

uint32_t AsylumDemonController::roll() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return rng_ % 100 + 1;
}

void AsylumDemonController::finishSourceGoal(AsylumDemonCommand& out,AsylumGoalEvent event) {
    attack_hit_=false;
    if(!plan_.original || !plan_.source_goals[combo_index_])return;
    out.source_goal=plan_.source_goals[combo_index_];out.source_event=event;
    if(source_complete_)source_complete_(source_context_,event==AsylumGoalEvent::Completed?1:-1);
}

bool AsylumDemonController::expireSourceAttack(const AsylumDemonInput& in,AsylumDemonCommand& out) {
    if(!plan_.original || plan_.kind!=AsylumSourceAction::Attack || !plan_.count ||
       !plan_.source_goals[combo_index_] || plan_.attack_lifetime[combo_index_]<0 ||
       source_goal_time_<plan_.attack_lifetime[combo_index_] ||
       (state_==AsylumDemonState::Attacking&&in.clip_id==plan_.clips[combo_index_]&&in.clip_finished))return false;
    finishSourceGoal(out,AsylumGoalEvent::Expired);
    plan_={};combo_index_=0;enter(AsylumDemonState::Recovery);
    out.stop_attacks=true;out.play_clip=true;out.clip_id=0;out.loop=true;return true;
}

void AsylumDemonController::clearTransient() {
    if(source_reset_)source_reset_(source_context_);
    timer_ = source_goal_time_ = 0.0f;
    plan_ = {}; combo_index_ = 0; rng_ = 1810800;
    damaged_=previous_item_=false; previous_attack_=-1;combat_pending_=0;
    attack_hit_=false;
    balcony_phase_=balcony_repeats_=0; side_clip_=0;
}

void AsylumDemonController::reset(bool defeated) {
    clearTransient();
    state_ = defeated ? AsylumDemonState::Defeated : AsylumDemonState::Inactive;
    hp_ = defeated ? 0.0f : profile_.hp;
    victory_sent_ = defeated;
}

bool AsylumDemonController::enterEncounter() {
    if (state_ != AsylumDemonState::Inactive) return false;
    enter(AsylumDemonState::Standby);
    hp_ = profile_.hp;
    victory_sent_ = false;
    return true;
}

bool AsylumDemonController::beginEntrance() {
    if (state_ != AsylumDemonState::Standby) return false;
    enter(AsylumDemonState::Entrance);
    return true;
}

AsylumDemonCommand AsylumDemonController::update(const AsylumDemonInput& in) {
    AsylumDemonCommand out;
    const float dt = std::isfinite(in.dt) ? std::clamp(in.dt, 0.0f, 0.1f) : 0.0f;
    timer_ += dt;
    if(plan_.original)source_goal_time_+=dt;
    const bool attack_edge = in.player_attacking && in.player_attack_serial>=0 && in.player_attack_serial!=previous_attack_;
    const bool item_edge = in.player_using_item && !previous_item_;
    previous_attack_=in.player_attacking ? in.player_attack_serial : -1;
    previous_item_=in.player_using_item;
    const bool damaged=damaged_;
    damaged_=false;
    const uint32_t combat_events=combat_pending_;combat_pending_=0;

    switch (state_) {
        case AsylumDemonState::Inactive:
        case AsylumDemonState::Defeated:
            return out;
        case AsylumDemonState::Standby:
            out.enable_attacks = false;
            out.enable_hittable = false;
            if (in.clip_id != profile_.standby) out.play_clip = true, out.clip_id = profile_.standby, out.loop = true;
            return out;
        case AsylumDemonState::Entrance:
            out.enable_attacks = false;
            out.enable_hittable = false;
            if (in.clip_finished && in.clip_id == profile_.entrance) {
                enter(AsylumDemonState::Idle);
                out.play_clip = true;
                out.clip_id = 0;
                out.loop = true;
                out.enable_attacks = true;
                out.enable_hittable = true;
            }
            return out;
        case AsylumDemonState::Dying:
            out.enable_attacks = false;
            out.enable_hittable = false;
            if (in.clip_finished && in.clip_id == profile_.death) {
                state_ = AsylumDemonState::Defeated;
                out.play_clip = true;
                out.clip_id = profile_.dead_pose;
                out.loop = true;
                out.victory = !victory_sent_;
                victory_sent_ = true;
            }
            return out;
        case AsylumDemonState::Idle:
        case AsylumDemonState::Turning:
        case AsylumDemonState::Approaching:
        case AsylumDemonState::Attacking:
        case AsylumDemonState::Recovery:
        case AsylumDemonState::SideStepping:
        case AsylumDemonState::BackStepping:
        case AsylumDemonState::SourceAction:
            break;
    }

    out.enable_hittable = true;
    if (!std::isfinite(in.player_feet.x) || !std::isfinite(in.player_feet.z) ||
        !std::isfinite(in.boss_feet.x) || !std::isfinite(in.boss_feet.z) || !std::isfinite(in.boss_yaw) ||
        (in.target_distance_known&&!std::isfinite(in.target_distance))) return out;
    out.enable_attacks = in.player_alive && in.player_in_arena;
    if (!in.player_alive || !in.player_in_arena) {
        // Preserve the encounter but prevent the boss from pursuing the player through the exit.
        finishSourceGoal(out,AsylumGoalEvent::Cancelled);
        out.stop_attacks=true;
        if (in.clip_id != 0) {
            out.play_clip = true; out.clip_id = 0; out.loop = true;
        }
        state_ = AsylumDemonState::Idle;
        plan_ = {}; combo_index_ = 0;
        return out;
    }

    const float dx = in.player_feet.x - in.boss_feet.x;
    const float dz = in.player_feet.z - in.boss_feet.z;
    float dist = (in.target_distance_known || in.target_distance>=0) && std::isfinite(in.target_distance) ?
                       in.target_distance : std::sqrt(dx * dx + dz * dz);
    float desired = std::atan2(dx, dz);
    float error = wrapAngle(desired - in.boss_yaw);

    // Native GOAL event delivery is adapted to actual runtime edges, never a per-frame chance.
    // ClearSubGoal cancels existing swings through the existing BossActor animation adapter.
    AsylumAttackPlan response;
    AsylumBossInterrupt reason=AsylumBossInterrupt::None;
    uint32_t mask=0;
    if(in.target_visible&&attack_edge)mask|=1u<<1;
    if(damaged)mask|=1u<<2;
    if(in.target_visible&&item_edge)mask|=1u<<12;
    if(in.target_visible)mask|=combat_events;
    bool source_ok=false,handled=false;
    // A source actor also watches the regions and areas its goal named (AddObserveRegion, AddObserveArea).
    if((mask||profile_.source_only)&&source_interrupt_)source_ok=source_interrupt_(source_context_,in,mask,response,handled);
    if(source_ok&&handled){reason=AsylumBossInterrupt::Source;out.interrupt_mask=mask;}
    if (!profile_.source_only && !source_ok && in.backstep_available && in.target_visible && attack_edge) {
        response=asylumInterruptPlan(dist,AsylumBossInterrupt::FindAttack,roll(),100);
        if (response.count) reason=AsylumBossInterrupt::FindAttack;
    }
    if (!profile_.source_only && !source_ok && !response.count && in.backstep_available && damaged) {
        response=asylumInterruptPlan(dist,AsylumBossInterrupt::Damaged,roll(),100);
        if (response.count) reason=AsylumBossInterrupt::Damaged;
    }
    if (!profile_.source_only && !source_ok && !response.count && in.target_visible && item_edge) {
        const uint32_t value=roll(), choice=roll();
        response=asylumInterruptPlan(dist,AsylumBossInterrupt::UseItem,value,choice);
        if (response.count) reason=AsylumBossInterrupt::UseItem;
    }
    if (response.count || (source_ok&&handled)) {
        plan_=response; combo_index_=0;source_goal_time_=0;attack_hit_=false;
        out.interrupt=reason;
        out.source_act=plan_.act;
        if (plan_.clips[0]==boss_source::kStepClip || (plan_.original && plan_.kind==AsylumSourceAction::Step)) {
            enter(AsylumDemonState::BackStepping);
            out.source_goal=plan_.source_goals[0];
            out.play_clip=true; out.clip_id=plan_.clips[0];
            return out;
        }
        enter(AsylumDemonState::Idle);
    }
    // The native attack deadline includes any pre-attack turn, not just the clip.
    if(expireSourceAttack(in,out))return out;
    if (state_==AsylumDemonState::BackStepping) {
        const float deadline=plan_.original?plan_.seconds:boss_source::kStepTimeout;
        const bool finished=in.clip_id==(plan_.clips[0]?plan_.clips[0]:701u)&&in.clip_finished;
        if (!finished && (deadline<0 || timer_<deadline) && !in.movement_blocked) return out;
        const bool source=plan_.original;
        finishSourceGoal(out,finished?AsylumGoalEvent::Completed:
                         in.movement_blocked?AsylumGoalEvent::Blocked:AsylumGoalEvent::Expired);
        plan_={}; combo_index_=0; enter(AsylumDemonState::Idle);
        if(source){out.stop_attacks=true;out.play_clip=true;out.clip_id=0;out.loop=true;return out;}
    }
    if (state_==AsylumDemonState::SideStepping) {
        if ((side_seconds_<0 || timer_<side_seconds_) && !in.movement_blocked) {
            out.turn=std::clamp(error,-profile_.turn_rate*dt,profile_.turn_rate*dt);
            return out;
        }
        const bool source=plan_.original;
        finishSourceGoal(out,in.movement_blocked?AsylumGoalEvent::Blocked:
            (!source || plan_.source_life_success)?AsylumGoalEvent::Completed:AsylumGoalEvent::Expired);
        if(source)plan_={};
        enter(AsylumDemonState::Idle);
        if(source){out.play_clip=true;out.clip_id=0;out.loop=true;return out;}
    }

    if (state_ == AsylumDemonState::Attacking) {
        const bool current=plan_.count && in.clip_id==plan_.clips[combo_index_];
        if(current)attack_hit_|=in.attack_hit;
        const uint32_t goal=plan_.source_goals[combo_index_];
        const bool success=!plan_.original || sourceAttackSuccess(goal,attack_hit_,
            in.target_distance_known,dist,(plan_.attack_distance_known&(1u<<combo_index_))!=0,
            plan_.attack_distance[combo_index_],error);
        const bool successor=plan_.count && combo_index_+1<plan_.count;
        const bool combo=current && !in.clip_finished && plan_.original && successor &&
                         sourceComboAttack(goal) && in.source_combo && success;
        if (current && (in.clip_finished || combo)) {
            out.source_combo=combo;out.source_combo_hit=combo&&attack_hit_;
            finishSourceGoal(out,success?AsylumGoalEvent::Completed:AsylumGoalEvent::Failed);
            if(!success) {
                plan_={};combo_index_=0;enter(AsylumDemonState::Recovery);
                out.stop_attacks=true;out.play_clip=true;out.clip_id=0;out.loop=true;return out;
            }
            if (successor) {
                out.play_clip = true; out.clip_id = plan_.clips[++combo_index_]; out.loop = false;
                out.stop_attacks=true; // retire predecessor windows before sampling its successor
                timer_=source_goal_time_=0;
                out.fade = 0.12f;
                out.source_act=plan_.act;
                return out;
            }
            const bool adjust=plan_.adjust_space;
            const auto finished=plan_;
            plan_ = {}; combo_index_ = 0;
            if (finished.original ? finished.source_side!=0 : adjust && asylumSideStep(roll())) {
                // Source SidewayMove lasts 2.5 s. Walk clips 202/203 supply +/-X root motion;
                // angle 15..30/native steering semantics remain an explicit port approximation.
                side_clip_=finished.original ? (finished.source_side<0 ? 202 : 203) : (roll()<=50 ? 202 : 203);
                side_seconds_=finished.original ? finished.source_side_seconds : boss_source::kSideSeconds;
                enter(AsylumDemonState::SideStepping);
                out.play_clip=true;out.clip_id=side_clip_;out.loop=true;
                return out;
            }
            enter(AsylumDemonState::Recovery); // full clip already includes the supported recovery
            out.play_clip = true; out.clip_id = 0; out.loop = true;
        }
        return out;
    }
    if (state_ == AsylumDemonState::Turning) {
        if (in.clip_finished || (plan_.original &&
            (std::fabs(error)<=plan_.attack_turn_radians[combo_index_] ||
             source_goal_time_>=plan_.attack_turn_seconds[combo_index_]))) enter(AsylumDemonState::Idle);
        else return out;
    }
    if (state_ == AsylumDemonState::Recovery) {
        enter(AsylumDemonState::Idle);
    }

    if (!plan_.count && plan_.kind==AsylumSourceAction::Attack) {
        const bool from_source=source_select_ && source_select_(source_context_,in,plan_);
        source_goal_time_=0;attack_hit_=false;
        if(!from_source) {
        if(profile_.source_only)return out; // unavailable source decision never substitutes Asylum attacks
        uint8_t region_act=0;
        if (in.source_regions_valid && in.balcony_clips_available) {
            if ((in.regions&Balcony) && !balcony_phase_) {region_act=12;balcony_phase_=1;}
            else if ((in.regions&Balcony) && balcony_phase_ && balcony_repeats_<=2) {region_act=13;++balcony_repeats_;}
            else if ((in.regions&Ground) && balcony_phase_) {region_act=14;balcony_phase_=balcony_repeats_=0;}
            else if ((in.regions&Balcony) && balcony_phase_ && balcony_repeats_==3) {region_act=15;balcony_phase_=balcony_repeats_=0;}
            else if (in.regions&(IndoorLeft|IndoorRight)) region_act=6;
        }
        if (region_act) plan_=actionPlan(region_act,100);
        else {
            const uint32_t act_roll = roll();
            const uint32_t combo_roll = roll();
            plan_ = asylumAttackPlan(dist, in.observe_dummy3, in.observe_dummy4, act_roll, combo_roll);
        }
        }
        combo_index_ = 0;
    }
    if(plan_.point_target) {
        const Vec3 gap=plan_.destination-in.boss_feet;dist=length(gap)-profile_.point_body_radius;
        desired=std::atan2(gap.x,gap.z);error=wrapAngle(desired-in.boss_yaw);
    }
    if(expireSourceAttack(in,out))return out;
    if(plan_.original && plan_.kind!=AsylumSourceAction::Attack) {
        if(out.source_event==AsylumGoalEvent::None)out.source_goal=plan_.source_goals[0];
        if(plan_.kind==AsylumSourceAction::Side) {
            side_seconds_=plan_.seconds;side_clip_=plan_.source_side<0?202:203;
            enter(AsylumDemonState::SideStepping);out.play_clip=true;out.clip_id=side_clip_;out.loop=true;return out;
        }
        if(plan_.kind==AsylumSourceAction::Step) {
            enter(AsylumDemonState::BackStepping);out.play_clip=true;out.clip_id=plan_.clips[0];return out;
        }
        const bool continuing=state_==AsylumDemonState::SourceAction;
        if(!continuing)enter(AsylumDemonState::SourceAction);
        const Vec3 delta=(plan_.track_target?in.player_feet:plan_.destination)-in.boss_feet;
        const bool leave=plan_.kind==AsylumSourceAction::Leave;
        const bool move=plan_.kind==AsylumSourceAction::Move || leave;
        const bool turn=plan_.kind==AsylumSourceAction::Turn;
        const float angle=move?wrapAngle(std::atan2(delta.x,delta.z)-in.boss_yaw):error;
        const float distance=plan_.track_target?dist:length(delta)-profile_.point_body_radius;
        const bool reached=(move&&(leave?distance>=plan_.approach:distance<=plan_.approach))||(turn&&std::fabs(angle)<=plan_.turn_tolerance);
        // movement_blocked describes the previous root-motion step. Do not apply a
        // stale collision from the interrupted clip to a newly activated Move.
        const bool blocked=move&&continuing&&((in.clip_id>=200&&in.clip_id<=203)||in.clip_id==500)&&in.movement_blocked;
        const bool expired=plan_.seconds>=0&&timer_>=plan_.seconds;
        if(reached||blocked||expired) {
            finishSourceGoal(out,reached||(!move&&!turn)||(!blocked&&expired&&plan_.source_life_success)?AsylumGoalEvent::Completed:
                             blocked?AsylumGoalEvent::Blocked:AsylumGoalEvent::Expired);
            plan_={};enter(AsylumDemonState::Idle);
            if(in.clip_id!=0){out.play_clip=true;out.clip_id=0;out.loop=true;}return out;
        }
        const bool faces=move&&plan_.face_target&&in.sides_available;
        const float turned=faces?error:angle;
        if(move||turn)out.turn=std::clamp(turned,-profile_.turn_rate*dt,profile_.turn_rate*dt);
        uint32_t clip=move?(leave?201:plan_.run&&in.run_available?500:200):0;
        if(faces) {
            // One of the four walks takes it there. It keeps the one it plays until another is clearly better.
            const float quarter[]={0,3.14159265f,1.57079633f,-1.57079633f};
            unsigned best=0;
            for(unsigned k=1;k<4;++k)if(std::fabs(wrapAngle(angle-quarter[k]))<std::fabs(wrapAngle(angle-quarter[best])))best=k;
            const unsigned now=in.clip_id-200;
            if(in.clip_id>=200 && now<4 && std::fabs(wrapAngle(angle-quarter[now]))<1.05f)best=now;
            clip=200+best;
        }
        if(in.clip_id!=clip){out.play_clip=true;out.clip_id=clip;out.loop=true;}return out;
    }
    if (!plan_.count) return out;
    const bool need_turn=plan_.original ?
        source_goal_time_<plan_.attack_turn_seconds[combo_index_] &&
        std::fabs(error)>plan_.attack_turn_radians[combo_index_] : plan_.turn && std::fabs(error)>0.55f;
    if (need_turn) {
        const uint32_t desired_turn = error > 0.0f ? 602u : 603u;
        if (in.clip_id != desired_turn || in.clip_finished) {
            state_ = AsylumDemonState::Turning;
            out.play_clip = true;
            out.clip_id = desired_turn; // source turn clips; their yaw is root motion
            out.loop = false;
        }
        return out;
    }

    if (!plan_.original && plan_.turn && dist > plan_.approach) {
        state_ = AsylumDemonState::Approaching;
        out.turn = std::clamp(error, -profile_.turn_rate * dt, profile_.turn_rate * dt);
        if (in.clip_id != 200) { out.play_clip = true; out.clip_id = 200; out.loop = true; }
        // The original walk clip supplies movement root motion; the extra turn keeps its path
        // pointed toward the current player position.
        return out;
    }

    {
        enter(AsylumDemonState::Attacking);
        if(plan_.original)out.source_goal=plan_.source_goals[0];
        out.play_clip = true;
        out.clip_id = plan_.clips[0];
        out.loop = false;
        out.fade = 0.12f;
        out.source_act=plan_.act;
        return out;
    }
}

bool AsylumDemonController::takeDamage(float damage, float least) {
    if (state_ == AsylumDemonState::Inactive ||
        (!profile_.source_only && (state_ == AsylumDemonState::Standby || state_ == AsylumDemonState::Entrance)) ||
        state_ == AsylumDemonState::Dying ||
        state_ == AsylumDemonState::Defeated || !(damage > 0.0f) || !std::isfinite(damage)) return false;
    hp_ = std::max(std::min(least, hp_), hp_ - damage);
    damaged_=true;
    if (hp_ > 0.0f) return false;
    plan_ = {}; combo_index_ = 0;
    attack_hit_=false;
    enter(AsylumDemonState::Dying);
    return true;
}

bool AsylumDemonController::killByEnvironment() {
    if(state_==AsylumDemonState::Inactive || state_==AsylumDemonState::Dying ||
       state_==AsylumDemonState::Defeated)return false;
    hp_=0;plan_={};combo_index_=0;attack_hit_=false;damaged_=false;
    enter(AsylumDemonState::Dying);return true;
}

void AsylumDemonController::resetAfterPlayerDeath() {
    if (state_ == AsylumDemonState::Inactive || state_ == AsylumDemonState::Defeated) return;
    state_ = AsylumDemonState::Idle;
    hp_ = profile_.hp;
    clearTransient();
    victory_sent_ = false;
}

const char* asylumDemonStateName(AsylumDemonState s) {
    static const char* const names[] = {"inactive", "standby", "entrance", "idle", "turning", "approach",
                                        "attack", "recovery", "dying", "defeated", "side-step", "back-step", "source-action"};
    const unsigned i = static_cast<unsigned>(s);
    return i < sizeof(names) / sizeof(names[0]) ? names[i] : "?";
}

const char* asylumGoalEventName(AsylumGoalEvent event) {
    static const char* const names[]={"none","completed","expired","blocked","cancelled","failed"};
    const unsigned i=static_cast<unsigned>(event);
    return i<sizeof(names)/sizeof(names[0])?names[i]:"?";
}

} // namespace ds::gameplay
