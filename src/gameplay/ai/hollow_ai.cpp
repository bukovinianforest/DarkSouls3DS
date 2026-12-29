#include "hollow_ai.h"
#include "common_goal_policy.h"

#include <cmath>

namespace ds::gameplay {
void HollowAiController::beginPairedReaction(const Vec3& attacker) {
    clearBowPlan();clearMeleePlan();last_known_player_=attacker;lost_time_=0;
    enter(HollowAiState::Stagger);reaction_time_=0;
}

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTau = 6.28318530717958647692f;

float horizontalDistanceSquared(const Vec3& a, const Vec3& b) {
    const float x = a.x - b.x, z = a.z - b.z;
    return x * x + z * z;
}

bool finiteVec(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
}  // namespace

const char* hollowAiStateName(HollowAiState s) {
    switch (s) {
        case HollowAiState::Idle: return "idle";
        case HollowAiState::Alert: return "alert";
        case HollowAiState::Chase: return "chase";
        case HollowAiState::Approach: return "approach";
        case HollowAiState::Attack: return "attack";
        case HollowAiState::Recover: return "recover";
        case HollowAiState::Stagger: return "stagger";
        case HollowAiState::ReturnHome: return "return-home";
        case HollowAiState::Dead: return "dead";
        case HollowAiState::AimWait: return "aim-wait";
        case HollowAiState::Retreat: return "retreat";
        case HollowAiState::Tactic: return "tactic";
        case HollowAiState::Evade: return "evade";
        case HollowAiState::Action: return "action";
    }
    return "unknown";
}

bool HollowAiController::validSettings(const HollowAiSettings& s) const {
    return std::isfinite(s.detection_range) && s.detection_range > 0.0f &&
           std::isfinite(s.vertical_range) && s.vertical_range > 0.0f &&
           std::isfinite(s.field_of_view_degrees) && s.field_of_view_degrees > 0.0f &&
           s.field_of_view_degrees <= 360.0f && std::isfinite(s.reaction_delay) && s.reaction_delay >= 0.0f &&
           std::isfinite(s.lose_target_seconds) && s.lose_target_seconds > 0.0f &&
           std::isfinite(s.attack_range) && s.attack_range > 0.0f && std::isfinite(s.approach_range) &&
           s.approach_range >= s.attack_range && std::isfinite(s.home_radius) && s.home_radius > 0.0f &&
           std::isfinite(s.retained_target_range) && s.retained_target_range >= 0 &&
           std::isfinite(s.retained_home_range) && s.retained_home_range >= 0 &&
           unsigned(s.melee)<=unsigned(HollowMeleePolicy::Heavy) &&
           (!s.ranged || s.melee==HollowMeleePolicy::Legacy);
}

bool HollowAiController::init(const HollowAiSettings& s) {
    initialized_ = false;
    if (!validSettings(s)) return false;
    settings_ = s;
    initialized_ = true;
    reset(Vec3());
    return true;
}

void HollowAiController::reset(const Vec3& home) {
    if (!finiteVec(home)) return;
    if(settings_.source_reset)settings_.source_reset(settings_.source_context,true);
    home_ = last_known_player_ = home;
    state_ = HollowAiState::Idle;
    state_time_ = lost_time_ = reaction_time_ = 0.0f;
    target_visible_ = false;
    rng_=settings_.seed ? settings_.seed : 1;
    clearBowPlan();
    clearMeleePlan();
    previous_player_attack_=-1;previous_item_=previous_guard_=damage_pending_=false;
}

uint32_t HollowAiController::roll() {
    rng_=rng_*1664525u+1013904223u;
    return rng_>>8;
}

void HollowAiController::clearBowPlan() {
    bow_plan_=HollowBowPlan();bow_shots_=0;bow_pending_=false;
}

void HollowAiController::clearMeleePlan() {
    melee_plan_=HollowMeleePlan();melee_pending_=false;melee_index_=0;attack_completed_=melee_hit_=false;
    melee_result_=0;
    action_pending_=false;
    melee_goal_time_=0;
}

void HollowAiController::finishMeleePlan(int result) {
    if(melee_pending_&&melee_plan_.source_goal) {
        completed_goal_=melee_plan_.count?melee_plan_.attack_goals[melee_index_]:melee_plan_.source_goal;
        goal_result_=int8_t(result);
    }
    if(melee_pending_&&settings_.source_complete)settings_.source_complete(settings_.source_context,result);
    clearMeleePlan();
}

uint32_t HollowAiController::meleeClip() const {
    const uint32_t logical=melee_plan_.clips[melee_index_];
    if(logical==700 && settings_.roll_clip)return settings_.roll_clip;
    if(logical>=3000 && logical<3015 && settings_.melee_clips[logical-3000])
        return settings_.melee_clips[logical-3000];
    return settings_.animation_offset+logical;
}

void HollowAiController::setSourceAnimationFamily(uint32_t offset,bool ranged) {
    if(!initialized_ || !settings_.source_plan)return;
    settings_.animation_offset=offset;settings_.ranged=ranged;
    // This explicit family contract uses logical3000..3009. Source resource
    // admission still rejects a requested clip absent from the actor's list.
    for(auto& clip:settings_.melee_clips)clip=0;
}

void HollowAiController::setSourceClips(uint32_t offset,const uint32_t (&clips)[15]) {
    settings_.animation_offset=offset;
    for(unsigned i=0;i<15;++i)settings_.melee_clips[i]=clips[i];
}

void HollowAiController::replan() {
    if(!initialized_ || !settings_.source_plan || !melee_pending_)return;
    if(state_!=HollowAiState::Tactic && state_!=HollowAiState::Approach && state_!=HollowAiState::Chase)return;
    if(settings_.source_reset)settings_.source_reset(settings_.source_context,false);
    clearMeleePlan();
    state_=HollowAiState::Chase;state_time_=0;
}

bool HollowAiController::beginTactic(const HollowAiInput& in,const HollowMeleePlan& plan) {
    clearMeleePlan();
    if(settings_.source_plan && !plan.count && !plan.source_goal && !plan.unsupported_action && plan.duration==0) {
        // OnIf/Interupt may legitimately leave no child. Do not manufacture a
        // Wait whose completion re-enters Alert and repeats detection latency.
        // The existing scheduler may call Activate once on its next tick.
        enter(HollowAiState::Chase);state_time_=0;return false;
    }
    melee_plan_=plan;melee_pending_=true;
    const Vec3& centre=plan.around_host?in.host:in.player;
    Vec3 away(in.feet.x-centre.x,0,in.feet.z-centre.z);
    const float radius=length(away);
    away=radius<0.01f ? Vec3(std::sin(in.yaw),0,std::cos(in.yaw)) : away*(1/radius);
    if(plan.tactic==HollowTactic::MovePoint || plan.turn_to_point)melee_destination_=plan.destination;
    else if(plan.tactic==HollowTactic::Side) {
        const float c=std::cos(plan.angle),s=std::sin(plan.angle);
        melee_destination_=centre+Vec3(c*away.x+s*away.z,0,-s*away.x+c*away.z)*std::fmax(0.7f,radius);
    } else melee_destination_=centre+away*plan.reach;
    if(plan.tactic!=HollowTactic::MovePoint && !plan.turn_to_point)melee_destination_.y=in.feet.y;
    action_pending_=plan.tactic==HollowTactic::AnimationAction;
    enter(action_pending_ ? HollowAiState::Action : plan.tactic==HollowTactic::Step ? HollowAiState::Evade : HollowAiState::Tactic);
    state_time_=0; // a replacement source goal owns a new local clock, even in the same state
    return true;
}

void HollowAiController::enter(HollowAiState s) {
    if (state_ == s) return;
    if((s==HollowAiState::ReturnHome || s==HollowAiState::Dead || s==HollowAiState::Stagger) && settings_.source_reset)
        settings_.source_reset(settings_.source_context,false);
    state_ = s;
    state_time_ = 0.0f;
}

void HollowAiController::markDead() {
    target_visible_ = false;
    clearBowPlan();
    clearMeleePlan();
    enter(HollowAiState::Dead);
}

HollowAiOutput HollowAiController::update(const HollowAiInput& in) {
    HollowAiOutput out;
    completed_goal_=0;goal_result_=0;
    out.destination = home_;
    if (!initialized_ || !finiteVec(in.feet) || !finiteVec(in.player) || !finiteVec(in.home)) return out;
    const HollowAiState previous = state_;
    bool continue_combo=false,source_empty=false,source_resume=false;
    const float dt = std::isfinite(in.dt) && in.dt > 0.0f ? in.dt : 0.0f;
    state_time_ += dt;
    if(melee_pending_)melee_goal_time_+=dt;
    home_ = in.home;
    auto approachReached=[&](const HollowMeleePlan& plan) {
        const Vec3& to=plan.around_host?in.host:in.player;
        float distance=std::sqrt(horizontalDistanceSquared(in.feet,to));
        // aiCommon ApproachTarget uses the same GetDist as source Attack.
        // Compare bound body surfaces; do not strand small actors at a rounded
        // centre-distance destination or require capsule overlap to finish.
        if(plan.source_goal==2015)
            sourceAttackDistance(to-in.feet,settings_.source_body_radius,plan.around_host?in.host_radius:in.player_radius,distance);
        return distance<=plan.reach;
    };

    cautious_=false;
    if(!in.heard)cautious_walk_=false;
    if (in.dead) markDead();
    if (state_ != HollowAiState::Dead) {
        const float d2 = horizontalDistanceSquared(in.feet, in.player);
        const float distance = std::sqrt(d2);
        const float dy = std::fabs(in.player.y - in.feet.y);
        // The way to the target against its facing: asked for only where nothing cheaper has decided already.
        const auto bearing = [&] { return std::atan2(in.player.x - in.feet.x, in.player.z - in.feet.z); };
        const auto angle = [&] { return std::fabs(std::remainder(bearing() - in.yaw, kTau)); };
        const auto arrived = [&] { // a MovePoint is there; the points of a route hang up to 2 m above the floor
            if(melee_plan_.tactic!=HollowTactic::MovePoint)return false;
            return melee_plan_.source_goal==2019 ? horizontalDistanceSquared(in.feet,melee_destination_)<=melee_plan_.reach*melee_plan_.reach
                                                 : length(in.feet-melee_destination_)<=melee_plan_.reach;
        };
        const auto turned = [&] { // a Turn has come round to what it faces
            const Vec3 to=melee_destination_-in.feet;
            return (melee_plan_.turn_to_point ? std::fabs(std::remainder(std::atan2(to.x,to.z)-in.yaw,kTau)) : angle())<=melee_plan_.turn_tolerance;
        };
        const bool engaged = state_ != HollowAiState::Idle && state_ != HollowAiState::ReturnHome &&
                             state_ != HollowAiState::Dead;
        const bool retained = engaged && settings_.retained_target_range > 0 && settings_.retained_home_range > 0 &&
            distance <= settings_.retained_target_range &&
            horizontalDistanceSquared(in.feet, in.home) <= settings_.retained_home_range * settings_.retained_home_range;
        const float sees=in.sight_range>0?in.sight_range:settings_.detection_range;
        target_visible_ = in.player_alive && (in.smelled || (in.line_of_sight && distance <= sees && dy <= settings_.vertical_range &&
                          (retained || angle() <= (settings_.field_of_view_degrees * (kPi / 360.0f)))));
        // Whom a helper fights is chosen by sight already (runtime/helpers.cpp); without anybody it minds its host.
        if(in.escort)target_visible_=in.player_alive && (in.no_target || in.line_of_sight);
        // CommonAttack already owns TARGET_ENE_0 outside the acquisition cone
        // (see Attack's LOS-gated may_attack below). Do not expire that same
        // target while its committed clip is still executing. Visibility and
        // facing admission remain unchanged; walls still stop memory refresh.
        const bool committed_target = state_==HollowAiState::Attack && in.attack_active &&
            settings_.source_plan && melee_pending_ && melee_plan_.source_attack && !in.staggered &&
            in.player_alive && in.line_of_sight && distance<=sees && dy<=settings_.vertical_range;
        if (target_visible_ || committed_target) {
            last_known_player_ = in.player;
            lost_time_ = 0.0f;
        } else {
            lost_time_ += in.sight_range>0?dt*kForgetHidden:dt;
            if(settings_.as_original && engaged && in.player_alive && lost_time_<settings_.lose_target_seconds)last_known_player_=in.player;
        }

        const bool attack_edge=in.player_attacking && in.player_attack_serial>=0 && in.player_attack_serial!=previous_player_attack_;
        const bool item_edge=in.player_using_item&&!previous_item_;
        const bool guard_begin=in.player_guarding&&!previous_guard_;
        const bool guard_finish=!in.player_guarding&&previous_guard_;
        previous_player_attack_=in.player_attacking?in.player_attack_serial:-1;
        previous_item_=in.player_using_item;
        previous_guard_=in.player_guarding;
        if((in.combat_events&HollowDamaged) ||
           (!in.damage_events_valid && in.staggered&&state_!=HollowAiState::Stagger))damage_pending_=true;
        bool source_ok=false,source_handled=false;
        if(settings_.source_interrupt && !in.staggered && in.player_alive && state_!=HollowAiState::Idle) {
            uint32_t mask=0;
            if(attack_edge&&target_visible_)mask|=1u<<1; // original INTERUPT_FindAttack
            if(damage_pending_)mask|=1u<<2;
            if(item_edge&&target_visible_)mask|=1u<<12;
            if(in.blocked_attack)mask|=1u<<17;
            mask|=in.combat_events&HollowSuccessGuard;
            if(target_visible_)mask|=in.combat_events&HollowPlayerMiss;
            if(target_visible_) {
                mask|=in.combat_events&(HollowTargetGuardBreak|HollowTargetShot);
                if(guard_begin)mask|=HollowGuardBegin|HollowTargetIsGuard;
                if(guard_finish)mask|=HollowGuardFinish;
            }
            HollowMeleePlan response;
            source_ok=settings_.source_interrupt(settings_.source_context,in,mask,response,source_handled);
            damage_pending_=false;
            if(source_ok&&source_handled) {
                out.cancel_attack=true;clearBowPlan();clearMeleePlan();
                if(response.count){melee_plan_=response;melee_pending_=true;enter(HollowAiState::Approach);state_time_=0;}
                else source_empty=!beginTactic(in,response);
            }
        }

        if (in.staggered) {
            if(state_!=HollowAiState::Stagger && in.player_alive) {
                // A confirmed player hit supplies attacker awareness even from behind. This
                // remembers a position, not visibility: LOS/FOV still gate the next attack.
                last_known_player_=in.player;lost_time_=0;
            }
            clearBowPlan(); // interrupted source shot plans cannot resume after the reaction
            clearMeleePlan();
            if (state_ != HollowAiState::Stagger) enter(HollowAiState::Stagger);
            reaction_time_ = 0.0f;
        } else if(source_ok && source_handled) {
            // The original Interupt queue has sole command ownership for this tick.
        } else if (state_ == HollowAiState::Stagger) {
            if (!source_ok && (settings_.melee==HollowMeleePolicy::Sword || settings_.melee==HollowMeleePolicy::Torch) &&
                in.player_alive && distance<=3 && 1+roll()%100<=15) {
                HollowMeleePlan plan;plan.tactic=HollowTactic::Step;plan.duration=5;
                const unsigned choice=1+roll()%100;plan.step_clip=choice<=30 ? 701 : choice<=65 ? 702 : 703;
                beginTactic(in,plan);
            }
            else if (target_visible_) enter(HollowAiState::Chase);
            else if (lost_time_ >= settings_.lose_target_seconds) enter(HollowAiState::ReturnHome);
            else enter(HollowAiState::Chase);
            // The receiving animation has released ownership. As after normal
            // recovery, let the source queue decide before generic Chase can
            // steer to a nav waypoint and lose the close attacker's sight cone.
            source_resume=settings_.source_plan && state_==HollowAiState::Chase;
        } else if (!source_ok && in.blocked_attack && (sourceMelee(settings_.melee) || settings_.source_plan) && state_==HollowAiState::Attack &&
                   1+roll()%100<=(settings_.melee==HollowMeleePolicy::Heavy ? 20u : 10u)) {
            HollowMeleePlan plan;plan.tactic=HollowTactic::Step;plan.duration=5;
            const unsigned choice=1+roll()%100;const unsigned back=settings_.melee==HollowMeleePolicy::Heavy ? 40u : 30u;
            plan.step_clip=choice<=back ? 701 : choice<=back+(100-back)/2 ? 702 : 703;
            beginTactic(in,plan);
        } else if (in.heard && !target_visible_ && in.player_alive && (state_==HollowAiState::Idle || state_==HollowAiState::ReturnHome)) {
            // AI state 1 of the original: a sound and no sight target (common_logic_func.lua, 3 and 2.5 metres).
            const float gap=horizontalDistanceSquared(in.feet,in.heard_point);
            cautious_walk_=in.heard>1 && gap>(cautious_walk_?2.5f*2.5f:3.f*3.f);
            cautious_=true;last_known_player_=in.heard_point;
            if(state_==HollowAiState::Idle)enter(HollowAiState::ReturnHome); // where it goes once the sound is forgotten
        } else {
            switch (state_) {
                case HollowAiState::Idle:
                    if (target_visible_) {
                        reaction_time_ = settings_.reaction_delay;
                        enter(HollowAiState::Alert);
                    } else if (settings_.as_original && horizontalDistanceSquared(in.feet, home_) >
                               (in.on_route ? settings_.home_radius * settings_.home_radius : kIdleFromNest * kIdleFromNest)) {
                        enter(HollowAiState::ReturnHome); // an event moved its nest, or its route goes on
                    }
                    break;
                case HollowAiState::Alert:
                    if (target_visible_) {
                        reaction_time_ = std::fmax(0.0f, reaction_time_ - dt);
                        if (reaction_time_ <= 0.0f) {
                            enter(HollowAiState::Chase);
                            // The source provider owns the first approach too.
                            // A generic Chase frame can choose a nav fallback
                            // behind a tunnel actor before Lua has decided.
                            source_resume=settings_.source_plan!=nullptr;
                        }
                    } else if (lost_time_ >= settings_.lose_target_seconds) {
                        enter(HollowAiState::ReturnHome);
                    }
                    break;
                case HollowAiState::Chase:
                case HollowAiState::Approach:
                    if(melee_pending_&&melee_plan_.source_timed_attacks&&
                       melee_plan_.attack_lifetime[melee_index_]>=0&&
                       melee_goal_time_>=melee_plan_.attack_lifetime[melee_index_]) {
                        out.cancel_attack=true;finishMeleePlan(-1);enter(HollowAiState::Recover);
                    }
                    else if(melee_pending_&&melee_plan_.movement_defined&&melee_plan_.duration>=0&&state_time_>=melee_plan_.duration) {
                        finishMeleePlan(-1);enter(HollowAiState::Recover);
                    }
                    else if (in.attack_active) {
                        if(settings_.ranged && bow_shots_)--bow_shots_;
                        enter(HollowAiState::Attack);
                    }
                    else if (in.recovering) enter(HollowAiState::Recover);
                    else if (!target_visible_ && lost_time_ >= settings_.lose_target_seconds) {
                        clearBowPlan();clearMeleePlan();enter(HollowAiState::ReturnHome);
                    }
                    else if(target_visible_ && settings_.melee==HollowMeleePolicy::Passive && !settings_.source_plan) {
                        const uint32_t action=roll(),time=roll(),side=roll();
                        beginTactic(in,hollowPassivePlan(distance,action,time,side));
                    }
                    else if(target_visible_ && (sourceMelee(settings_.melee) || settings_.source_plan)) {
                        if(!melee_pending_) {
                            const bool from_source=settings_.source_plan && settings_.source_plan(settings_.source_context,in,melee_plan_);
                            const uint32_t action=roll(),fate=roll(),fate2=roll();
                            if(!from_source && settings_.require_source_plan) {
                                melee_plan_={};melee_plan_.duration=0.5f;melee_plan_.unsupported_action=UINT32_MAX;
                            }
                            else if(!from_source && settings_.melee==HollowMeleePolicy::Passive)
                                melee_plan_=hollowPassivePlan(distance,action,fate,fate2);
                            else if(!from_source && settings_.ranged) {
                                // A failed native script must never turn an archer into a sword NPC.
                                melee_plan_={};melee_plan_.duration=0.5f;melee_plan_.unsupported_action=250005;
                            }
                            else if(!from_source)melee_plan_=settings_.melee==HollowMeleePolicy::Torch ? hollowTorchPlan(distance,action,fate,fate2) :
                                settings_.melee==HollowMeleePolicy::Heavy ? hollowHeavyPlan(distance,in.player_guarding,in.health_ratio<=0.4f,action,fate,fate2) :
                                hollowSwordPlan(distance,action,fate,fate2);
                            melee_index_=0;melee_pending_=true;melee_goal_time_=0;
                        }
                        if(!melee_plan_.count) {const auto plan=melee_plan_;source_empty=!beginTactic(in,plan);}
                        else enter(HollowAiState::Approach);
                    }
                    else {
                        const float last_d2 = horizontalDistanceSquared(in.feet, last_known_player_);
                        const float player_d2 = horizontalDistanceSquared(in.feet, in.player);
                        const float d = std::sqrt(player_d2);
                        if (target_visible_ && d <= settings_.approach_range) {
                            if(settings_.ranged && !bow_pending_) {
                                const uint32_t action=roll(),shots=roll(),wait=roll();
                                bow_plan_=hollowBowPlan(d,action,shots,wait);
                                bow_shots_=bow_plan_.shots;bow_pending_=true;
                            }
                            enter(HollowAiState::Approach);
                        }
                        else if (target_visible_ && d > settings_.approach_range) enter(HollowAiState::Chase);
                        else if (!settings_.ranged && settings_.melee==HollowMeleePolicy::Legacy &&
                                 last_d2 <= settings_.attack_range * settings_.attack_range) enter(HollowAiState::ReturnHome);
                    }
                    break;
                case HollowAiState::Attack: {
                    if(melee_plan_.source_timed_attacks && melee_pending_ &&
                       melee_plan_.attack_lifetime[melee_index_]>=0 &&
                       melee_goal_time_>=melee_plan_.attack_lifetime[melee_index_] && !in.attack_finished) {
                        out.cancel_attack=true;finishMeleePlan(-1);enter(HollowAiState::Recover);break;
                    }
                    // A requested successor is not a started animation. Keep its
                    // command until the group acknowledges the expected source clip;
                    // otherwise the predecessor's TAE23 can skip another child.
                    // animation==0 remains the legacy/unknown-pose test interface.
                    if(settings_.source_plan && melee_plan_.source_attack && melee_index_>0 &&
                       in.attack_active && in.animation && in.animation!=meleeClip()) {
                        continue_combo=in.player_alive && in.line_of_sight;
                        out.source_combo_window=continue_combo && in.source_combo;
                        break;
                    }
                    melee_hit_|=in.attack_hit;
                    bool success=true;
                    const bool combo_sight=settings_.source_plan && melee_pending_ && melee_plan_.source_attack ?
                                           in.line_of_sight : target_visible_;
                    if(settings_.source_plan && melee_pending_) {
                        float native_distance=0;
                        const bool distance_known=!melee_hit_ && sourceAttackDistance(in.player-in.feet,settings_.source_body_radius,
                                                                                     in.player_radius,native_distance);
                        success=sourceAttackSuccess(melee_plan_.attack_goals[melee_index_],melee_hit_,
                            distance_known,native_distance,melee_plan_.attack_distance_known&(1u<<melee_index_),
                            melee_plan_.attack_distance[melee_index_],bearing()-in.yaw);
                    }
                    if(in.attack_finished){attack_completed_=true;melee_result_=!settings_.source_plan||success?1:-1;}
                    // Preserve source ranged successors across floors after
                    // sight/LOS admission; melee keeps its existing1m band.
                    const bool attack_height=std::fabs(in.player.y-in.feet.y)<=
                        ((settings_.ranged || settings_.as_original) && melee_plan_.source_attack?settings_.vertical_range:1.f);
                    out.source_combo_window=settings_.source_plan && melee_pending_ && in.attack_active &&
                        !in.recovering && (melee_plan_.source_attack || distance<=melee_plan_.reach+1) && attack_height &&
                        sourceComboAttack(melee_plan_.attack_goals[melee_index_]) && in.source_combo && success;
                    out.source_combo_hit=out.source_combo_window && melee_hit_;
                    if((sourceMelee(settings_.melee) || settings_.source_plan) && melee_pending_ &&
                       ((in.attack_finished && (!settings_.source_plan || success)) || out.source_combo_window) &&
                       (melee_plan_.source_attack || distance<=melee_plan_.reach+1) && attack_height &&
                       combo_sight && melee_index_+1<melee_plan_.count) {
                        if(melee_plan_.source_attack) {
                            completed_goal_=melee_plan_.attack_goals[melee_index_];goal_result_=1;
                            if(settings_.source_complete)settings_.source_complete(settings_.source_context,1);
                        }
                        ++melee_index_;continue_combo=true;attack_completed_=melee_hit_=false;state_time_=melee_goal_time_=0;
                        melee_result_=0;
                    } else if (in.recovering || (!in.attack_active && state_time_ > 0.0f)) {
                        if((sourceMelee(settings_.melee) || settings_.source_plan) && in.player_alive && !settings_.source_plan) {
                            const uint32_t action=roll(),time=roll(),side=roll();
                            const auto plan=hollowAfterAttack(settings_.melee,action,time,side,in.friends());
                            if(plan.duration>0)beginTactic(in,plan);
                            else {clearMeleePlan();enter(HollowAiState::Recover);}
                        } else {
                            const bool finished=attack_completed_&&melee_index_+1>=melee_plan_.count;
                            finishMeleePlan(finished?melee_result_:-1);enter(HollowAiState::Recover);
                        }
                    }
                    out.source_combo_window&=continue_combo;
                    out.source_combo_hit&=out.source_combo_window;
                    break;
                }
                case HollowAiState::Recover:
                    if (!in.recovering) {
                        if(settings_.ranged && bow_pending_ && !bow_shots_) enter(HollowAiState::AimWait);
                        else if (target_visible_) enter(HollowAiState::Chase);
                        else if (lost_time_ >= settings_.lose_target_seconds) enter(HollowAiState::ReturnHome);
                        else enter(HollowAiState::Chase);
                        // The animation/group has already acknowledged recovery.
                        // A source Wait, if queued, owns the next delay; don't
                        // insert a generic Chase movement before decoding it.
                        source_resume=settings_.source_plan && state_==HollowAiState::Chase;
                    }
                    break;
                case HollowAiState::AimWait:
                    if(!in.player_alive) {clearBowPlan();enter(HollowAiState::ReturnHome);}
                    else if(state_time_>=bow_plan_.wait) {
                        if(bow_plan_.leave_seconds>0) enter(HollowAiState::Retreat);
                        else {clearBowPlan();enter(HollowAiState::Chase);}
                    }
                    break;
                case HollowAiState::Retreat:
                    if(!in.player_alive) {clearBowPlan();enter(HollowAiState::ReturnHome);}
                    else if(state_time_>=bow_plan_.leave_seconds ||
                            distance>=HollowBowPlan::leave_distance) {
                        clearBowPlan();lost_time_=0;reaction_time_=settings_.reaction_delay;
                        enter(HollowAiState::Alert); // bounded reacquisition after facing the movement direction
                    }
                    break;
                case HollowAiState::Tactic: {
                    const float gap=melee_plan_.around_host?std::sqrt(horizontalDistanceSquared(in.feet,in.host)):distance;
                    // A helper with nobody to fight stands by its host: its script would ask for the same step every frame.
                    const bool beside=in.no_target && melee_plan_.around_host && state_time_<.3f;
                    if(!in.player_alive || (melee_plan_.tactic!=HollowTactic::MovePoint && !target_visible_ && lost_time_>=settings_.lose_target_seconds)) {
                        clearMeleePlan();enter(HollowAiState::ReturnHome);
                    } else if(in.navigation_failed && state_time_>0 &&
                              melee_plan_.tactic!=HollowTactic::Wait && melee_plan_.tactic!=HollowTactic::Turn) {
                        // A replacement admitted by this tick's interrupt has clock zero;
                        // an immediate request failure arrives on its first positive tick.
                        // Do not discard that one-shot event by requiring a second tick.
                        // A source side/leave action may request a point outside this corridor.
                        // End that action rather than repeatedly pathing to the same invalid point.
                        const bool source=melee_plan_.source_goal!=0;
                        finishMeleePlan(-1);
                        if(source){enter(HollowAiState::Chase);source_resume=true;}
                        else {reaction_time_=settings_.reaction_delay;enter(HollowAiState::Alert);}
                    } else if((melee_plan_.duration>=0 && state_time_>=melee_plan_.duration) ||
                        arrived() ||
                        (melee_plan_.tactic==HollowTactic::ApproachPlayer && approachReached(melee_plan_) && !beside) ||
                        (melee_plan_.tactic==HollowTactic::Turn && turned()) ||
                        (melee_plan_.tactic==HollowTactic::Leave && gap>=melee_plan_.reach)) {
                        if(melee_plan_.then_side) {
                            auto plan=melee_plan_;plan.then_side=false;plan.tactic=HollowTactic::Side;plan.duration=3;
                            beginTactic(in,plan);state_time_=0;
                        } else {
                            const bool success=!melee_plan_.unsupported_action && (
                                melee_plan_.tactic==HollowTactic::Wait ||
                                (melee_plan_.tactic==HollowTactic::Side && (!melee_plan_.source_goal || melee_plan_.source_life_success)) ||
                                (melee_plan_.source_life_success && melee_plan_.duration>=0 && state_time_>=melee_plan_.duration) ||
                                arrived() ||
                                (melee_plan_.tactic==HollowTactic::ApproachPlayer && approachReached(melee_plan_)) ||
                                (melee_plan_.tactic==HollowTactic::Turn && turned()) ||
                                (melee_plan_.tactic==HollowTactic::Leave && gap>=melee_plan_.reach));
                            const bool source=melee_plan_.source_goal!=0;
                            finishMeleePlan(success?1:-1);
                            // Source child completion continues the original queue. Detection's
                            // initial reaction delay is not a cooldown between every child GOAL.
                            if(source){enter(HollowAiState::Chase);source_resume=true;}
                            else {lost_time_=0;reaction_time_=settings_.reaction_delay;enter(HollowAiState::Alert);}
                        }
                    }
                    break;
                }
                case HollowAiState::Evade:
                    if(in.evasion_failed || in.evasion_finished || state_time_>=melee_plan_.duration || !in.player_alive) {
                        finishMeleePlan(!in.evasion_failed&&in.evasion_finished&&in.player_alive?1:-1);
                        enter(in.player_alive ? HollowAiState::Recover : HollowAiState::ReturnHome);
                    }
                    break;
                case HollowAiState::Action:
                    if(!in.player_alive) {finishMeleePlan(-1);enter(HollowAiState::ReturnHome);}
                    else if(in.action_failed || !in.action_available) {
                        if(settings_.source_reset)settings_.source_reset(settings_.source_context,false);
                        finishMeleePlan(-1);enter(HollowAiState::Recover);
                    } else if(in.action_finished) {finishMeleePlan(1);enter(HollowAiState::Recover);}
                    break;
                case HollowAiState::ReturnHome:
                    if (target_visible_) {
                        reaction_time_ = settings_.reaction_delay;
                        enter(HollowAiState::Alert);
                    } else if (horizontalDistanceSquared(in.feet, home_) <= settings_.home_radius * settings_.home_radius) {
                        enter(HollowAiState::Idle);
                    }
                    break;
                case HollowAiState::Dead:
                    break;
                case HollowAiState::Stagger:
                    break;
            }
        }
    }

    // A completed movement/Wait child has no animation left to recover from.
    // Consume its successor at this same existing scheduler boundary instead of
    // inserting a generic Chase frame. At most one provider call; an empty OnIf
    // still yields until the next tick (no recursive Activate/catch-up loop).
    if(source_resume && settings_.source_plan && state_==HollowAiState::Chase && target_visible_ &&
       in.player_alive && !in.staggered && !in.attack_active && !in.recovering) {
        HollowMeleePlan next;
        if(settings_.source_plan(settings_.source_context,in,next)) {
            if(next.count) {
                clearMeleePlan();melee_plan_=next;melee_pending_=true;
                enter(HollowAiState::Approach);
            } else source_empty=!beginTactic(in,next);
        }
    }

    out.state = state_;
    out.completed_goal=completed_goal_;out.goal_result=goal_result_;
    out.state_changed = state_ != previous;
    out.target_visible = target_visible_;
    switch (state_) {
        case HollowAiState::Chase:
            out.destination = target_visible_ ? in.player : last_known_player_;
            out.move = true;
            out.run = true;
            break;
        case HollowAiState::Approach:
            out.destination = last_known_player_;
            // Steering towards an approach-ring waypoint can face away from the player. Keep
            // turning towards the last observed target during the existing loss grace period;
            // sight/FOV/LOS still gate new attacks. Attack animations keep their fixed facing.
            {
                const float distance = std::sqrt(horizontalDistanceSquared(in.feet, in.player));
                const float reach=(sourceMelee(settings_.melee) || settings_.source_plan) && melee_pending_ ? melee_plan_.reach : settings_.attack_range;
                out.preferred_range=reach;
                out.move = !melee_plan_.source_attack && target_visible_ && distance > reach;
                // The legacy NpcAttackGroup may schedule clips only after this FSM explicitly
                // reaches attack range; its old proximity trigger must not pull the AI into combat
                // while it is still approaching.
                // Original CommonAttack owns the queued swing. Its distance field
                // is a success/combo predicate, not the legacy proximity admission.
                // A retreating target may make it miss; do not discard it here.
                out.may_attack = target_visible_ && (melee_plan_.source_attack || distance <= reach) &&
                    (!settings_.ranged || settings_.source_plan || bow_shots_>0);
                out.guard=melee_pending_ && melee_plan_.guard && out.move;
                if((sourceMelee(settings_.melee) || settings_.source_plan) && melee_pending_)out.attack_clip=meleeClip();
            }
            out.run = melee_pending_&&melee_plan_.movement_defined ? melee_plan_.run :
                (sourceMelee(settings_.melee) || settings_.source_plan) && std::sqrt(horizontalDistanceSquared(in.feet,in.player))>out.preferred_range+2;
            // The caller has directional walk clips but only a forward run. During a fast
            // approach keep path steering's facing/500; use target-facing walk at close range.
            out.face_target=!out.run;
            break;
        case HollowAiState::Attack:
            out.destination = last_known_player_;
            // Detection FOV does not cancel an already committed CommonAttack.
            // A hit or the recovered success cone admits the queued successor;
            // the runtime's independent wall ray still gates that admission.
            out.may_attack = settings_.source_plan && melee_pending_ && melee_plan_.source_attack ?
                             in.player_alive && in.line_of_sight : target_visible_;
            if((sourceMelee(settings_.melee) || settings_.source_plan) && melee_pending_) {
                out.attack_clip=meleeClip();out.combo_continue=continue_combo;
                out.preferred_range=melee_plan_.reach;
            }
            break;
        case HollowAiState::Recover:
            out.destination = last_known_player_;
            break;
        case HollowAiState::AimWait:
            out.destination=last_known_player_;out.face_target=true;
            break;
        case HollowAiState::Retreat: {
            Vec3 away(in.feet.x-last_known_player_.x,0,in.feet.z-last_known_player_.z);
            const float d=length(away);
            if(d<0.01f)away=Vec3(std::sin(in.yaw),0,std::cos(in.yaw));
            else away=away*(1/d);
            out.destination=last_known_player_+away*HollowBowPlan::leave_distance;
            out.move=true;out.run=false;
            break;
        }
        case HollowAiState::Alert:
            out.destination=last_known_player_;out.face_target=settings_.ranged || settings_.melee==HollowMeleePolicy::Passive;
            break;
        case HollowAiState::Evade:
            out.evade_clip=melee_plan_.step_clip;out.face_target=true;
            break;
        case HollowAiState::Action:
            out.face_target=melee_plan_.turn_in_action;
            // No combat-group attack command or target turning during source DisableTurning.
            if(action_pending_) {
                out.start_action=melee_plan_.animation_action;
                out.action_lifetime=melee_plan_.duration;action_pending_=false;
                out.cancel_attack=true;
            }
            break;
        case HollowAiState::Tactic:
            out.unsupported_action=melee_plan_.unsupported_action;
            out.destination=melee_destination_;out.face_target=melee_plan_.face_target;
            out.source_approach=melee_plan_.source_goal==2015 && melee_plan_.tactic==HollowTactic::ApproachPlayer;
            out.fixed_point=melee_plan_.tactic==HollowTactic::MovePoint;
            out.face_point=melee_plan_.turn_to_point;
            out.source_retreat=melee_plan_.source_goal==2016 && melee_plan_.tactic==HollowTactic::Leave;
            if(out.source_approach || out.source_retreat)out.preferred_range=melee_plan_.reach;
            if(melee_plan_.tactic==HollowTactic::ApproachPlayer ||
               melee_plan_.tactic==HollowTactic::Leave || melee_plan_.tactic==HollowTactic::Side) {
                // These source GOALs track TARGET_ENE_0, not a point captured at Activate.
                // Only MovePoint owns a fixed world destination. NavQuery still validates
                // every requested point and the existing bounded jobs own replanning.
                const Vec3& centre=melee_plan_.around_host?in.host:in.player;
                Vec3 away(in.feet.x-centre.x,0,in.feet.z-centre.z);
                const float d=length(away);
                away=d>0.01f ? away*(1/d) : Vec3(std::sin(in.yaw),0,std::cos(in.yaw));
                if(melee_plan_.tactic==HollowTactic::Side) {
                    const float c=std::cos(melee_plan_.angle),s=std::sin(melee_plan_.angle);
                    away=Vec3(c*away.x+s*away.z,0,-s*away.x+c*away.z);
                }
                const float radius=melee_plan_.tactic==HollowTactic::Side ? std::fmax(0.7f,d) : melee_plan_.reach;
                out.destination=centre+away*radius;out.destination.y=in.feet.y;
                out.around_host=melee_plan_.around_host;
            }
            out.move=melee_plan_.tactic!=HollowTactic::Wait && melee_plan_.tactic!=HollowTactic::Turn &&
                horizontalDistanceSquared(in.feet,out.destination)>0.01f;
            if(out.source_approach)out.move=!approachReached(melee_plan_);
            out.run=melee_plan_.run;out.guard=melee_plan_.guard;out.may_attack=false;
            break;
        case HollowAiState::ReturnHome:
            out.destination = home_;
            out.fixed_point = in.on_route;  // the points of a route hang up to 2 m above the floor
            out.move = horizontalDistanceSquared(in.feet, home_) > settings_.home_radius * settings_.home_radius;
            out.run = false;
            if(cautious_) {
                out.move=cautious_walk_;out.run=in.heard==3;out.face_target=!cautious_walk_;
                if(cautious_walk_)out.destination=in.heard_point;
            }
            break;
        default:
            break;
    }
    // If sight prevents continuation, don't issue an unrelated generic Chase
    // command on a successful child boundary. Empty callbacks also yield.
    if(source_empty || (out.completed_goal && out.goal_result==1 && state_==HollowAiState::Chase))out.move=false;
    if(melee_pending_ && melee_plan_.source_attack && melee_plan_.count &&
       (state_==HollowAiState::Approach || state_==HollowAiState::Attack)) {
        out.source_attack_facing=true;
        out.attack_turn_remaining=(state_==HollowAiState::Approach || continue_combo) ?
            std::fmax(0.0f,melee_plan_.attack_turn_seconds[melee_index_]-melee_goal_time_) : 0;
        out.attack_turn_tolerance=melee_plan_.attack_turn_radians[melee_index_];
        // Preserve awareness of the last observed position while sight is lost.
        // The group is busy on this path, so it cannot rotate the actor again or
        // attack through a wall. Never grant unlimited generic approach turning.
        out.face_target=!target_visible_ && state_==HollowAiState::Approach && out.attack_turn_remaining>0;
    }
    return out;
}

}  // namespace ds::gameplay
