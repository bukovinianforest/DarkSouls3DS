#include "character_controller.h"

#include <cmath>
#include <algorithm>

#include "engine/core/finite.h"

namespace ds::gameplay {

namespace {
constexpr float kClearlyBelow=.05f; // m the floor under the centre may lie below the feet before it can be a slit's (overSlit)
constexpr float kSlide=.02f;        // m a tick by which the capsule slides off an edge that cannot hold it
bool validWindows(const ActionWindow* windows,unsigned count,float duration) {
    if(count>CharacterController::ActionClip::kMaxWindows)return false;
    for(unsigned i=0;i<count;++i) {
        const auto& w=windows[i];
        if(!std::isfinite(w.start)||!std::isfinite(w.end)||w.start<0||w.end<=w.start||
           w.end>duration+0.0001f||!w.gate||(w.gate&~uint16_t(2047)))return false;
    }
    return true;
}
bool windowOpen(const ActionWindow* windows,unsigned count,uint16_t gate,float time) {
    for(unsigned i=0;i<count;++i) {
        const auto& w=windows[i];
        if((w.gate&gate) && (w.start_exclusive?time>w.start:time>=w.start) && time<w.end)return true;
    }
    return false;
}
}

bool CharacterController::setResourceMaximums(float hp,float stamina,bool preserve_current) {
    if(!std::isfinite(hp)||!std::isfinite(stamina)||hp<=0||stamina<=0)return false;
    // Native level-up update RVA69598a..695a4d adds the maximum delta, clamps at max.
    // A dead actor remains dead; loading/respawn restores separately via setStart.
    if(health_>0)health_=std::fmax(0.f,std::fmin(hp,health_+(preserve_current?0.f:hp-max_health_)));
    stamina_=std::fmin(stamina,stamina_+(preserve_current?0.f:stamina-max_stamina_));
    max_health_=hp;max_stamina_=stamina;return true;
}

void CharacterController::changeState(CharacterState state) {
    if(state!=CharacterState::Moving && state!=CharacterState::Running) {
        locomotion_clip_=-1;locomotion_time_=0;dashing_=false;
    }
    if(state!=CharacterState::Acting)falling_phase_=0;
    if(state!=CharacterState::Climbing){slide_move_=-1;slide_request_=false;}
    if(state==CharacterState::Dead)resetFallHistory();
    if(state==CharacterState::Dead && state_!=state){combat_.death_time=plain_death_time_;falls_dead_=!grounded_;}
    if (state_ != state) { state_ = state; state_time_ = 0; }
}

bool CharacterController::setLocomotionClips(const LocomotionClip* clips,unsigned count,
                                            float enter,float exit,float interval) {
    if(!clips || (count!=4 && count!=9) || !std::isfinite(enter) || !std::isfinite(exit) ||
       !std::isfinite(interval) || exit<=0 || enter<exit || enter>1 || interval<=0)return false;
    for(unsigned i=0;i<count;++i) {
        const auto& c=clips[i];
        if(count==9 && i>=4 && i<8 && !clips[4].id) {if(c.id)return false;continue;} // deep water: no run at full stick
        if(!c.id || !std::isfinite(c.duration) || c.duration<=0 || !c.stamina.valid(c.duration))return false;
        for(float d:c.distance)if(!std::isfinite(d))return false;
        if(c.distance[LocomotionClip::kMaxSamples-1]<=.05f)return false;
    }
    const float phase=locomotion_clip_>=0?locomotion_time_/locomotion_[locomotion_clip_].duration:0;
    for(unsigned i=0;i<count;++i)locomotion_[i]=clips[i];
    locomotion_count_=count;dash_enter_=enter;dash_exit_=exit;sprint_interval_=interval;
    // From a run into deep water, which has none: its walk goes on in step.
    if(count==9 && !clips[4].id && locomotion_clip_>=4 && locomotion_clip_<8)locomotion_clip_-=4;
    if(locomotion_clip_>=int(count))locomotion_clip_=-1;
    locomotion_time_=locomotion_clip_>=0?phase*locomotion_[locomotion_clip_].duration:0;
    return true; // never resets resources, exhaustion, action clocks or i-frames
}

float CharacterController::locomotionDisplacement(unsigned index,float dt) {
    const auto& c=locomotion_[index];
    if(locomotion_clip_!=int(index)) {
        const float phase=locomotion_clip_>=0?locomotion_time_/locomotion_[locomotion_clip_].duration:0;
        locomotion_time_=phase*c.duration;locomotion_clip_=int(index);
    }
    auto distance=[&c](float time) {
        const float k=std::fmin(float(LocomotionClip::kMaxSamples-1),time/c.duration*float(LocomotionClip::kMaxSamples-1));
        const int a=int(k),b=std::min(a+1,LocomotionClip::kMaxSamples-1);
        return c.distance[a]+(c.distance[b]-c.distance[a])*(k-float(a));
    };
    const float before=distance(locomotion_time_),end=locomotion_time_+dt;
    const float loops=std::floor(end/c.duration);
    locomotion_time_=end-loops*c.duration;
    return distance(locomotion_time_)-before+loops*c.distance[LocomotionClip::kMaxSamples-1];
}

void CharacterController::spendStamina(float amount,bool source_debt) {
    if(combat_.native_stamina) {
        // Native guard kernel truncates the cost before its signed SP debit.
        const float debit=std::trunc(amount);
        stamina_=std::fmax(combat_.stamina_floor,std::fmin(maxStamina(),stamina_-debit));
    } else stamina_=source_debt ? stamina_-amount : std::fmax(0.f,stamina_-amount);
}

void CharacterController::regenerateStamina(float dt,unsigned percent) {
    if(health_<=0)return;
    if(combat_.native_stamina) {
        float scale=float(percent)/100.f;
        scale*=combat_.load_regen_scale;
        const float rate=combat_.native_regen*scale;
        const float delta=rate*dt+stamina_carry_;
        const float whole=std::trunc(delta);
        stamina_carry_=delta-whole;
        stamina_=std::fmax(combat_.stamina_floor,std::fmin(maxStamina(),stamina_+whole));
    } else if(regen_delay_<=0 && state_!=CharacterState::Rolling && state_!=CharacterState::Acting)
        stamina_=std::fmin(maxStamina(),stamina_+settings_.stamina_regen*(guarding()?combat_.guard_regen_scale:1.f)*dt);
}

unsigned CharacterController::staminaPercent() const {
    if(guard_hit_clip_>=0)return guard_hit_clips_[guard_hit_clip_].stamina.percent(guard_hit_time_);
    if(state_==CharacterState::Acting)return action_.stamina.percent(state_time_);
    if(state_==CharacterState::Rolling && evade_clip_>=0)return evade_clips_[evade_clip_].stamina.percent(state_time_);
    if(state_==CharacterState::Staggered)
        return staggerClip().stamina.percent(state_time_);
    if(guarding() && guard_loop_clip_.duration>0) {
        if(guard_time_<guard_raise_clip_.duration)return guard_raise_clip_.stamina.percent(guard_time_);
        return guard_loop_clip_.stamina.percent(std::fmod(guard_time_-guard_raise_clip_.duration,guard_loop_clip_.duration));
    }
    if(locomotionClipId())return locomotion_[locomotion_clip_].stamina.percent(locomotion_time_);
    return 100;
}

bool CharacterController::guardUp() const {
    if(!guarding())return false;
    if(!combat_.native_stamina || !guard_raise_clip_.source_windows || !guard_loop_clip_.source_windows)
        return guard_time_>=combat_.guard_raise_time;
    if(guard_hit_clip_>=0) {
        const auto& c=guard_hit_clips_[guard_hit_clip_];
        return windowOpen(c.windows,c.window_count,ActionClip::GuardActive,guard_hit_time_);
    }
    if(guard_time_<guard_raise_clip_.duration)
        return windowOpen(guard_raise_clip_.windows,guard_raise_clip_.window_count,ActionClip::GuardActive,guard_time_);
    const float t=std::fmod(guard_time_-guard_raise_clip_.duration,guard_loop_clip_.duration);
    return windowOpen(guard_loop_clip_.windows,guard_loop_clip_.window_count,ActionClip::GuardActive,t);
}

bool CharacterController::poiseResetHeld() const {
    if(state_==CharacterState::Staggered) {
        const auto& clip=staggerClip();
        return windowOpen(clip.windows,clip.window_count,ActionClip::PoiseResetHold,state_time_);
    }
    if(state_==CharacterState::Acting)return windowOpen(action_.windows,action_.window_count,ActionClip::PoiseResetHold,state_time_);
    if(state_==CharacterState::Rolling && evade_clip_>=0) {
        const auto& c=evade_clips_[evade_clip_];
        return windowOpen(c.windows,c.window_count,ActionClip::PoiseResetHold,state_time_);
    }
    return false;
}

void CharacterController::setStart(const Vec3& feet, float yaw, const WorldCollision* world) {
    ++action_serial_;
    slide_move_=-1;slide_request_=false;
    feet_ = feet;
    yaw_ = yaw;
    velocity_y_ = speed_ = state_time_ = regen_delay_ = 0;
    health_ = maxHealth();stamina_ = maxStamina();
    stamina_carry_=sprint_debit_carry_=sprint_recovery_=0;
    locomotion_clip_=-1;locomotion_time_=0;dashing_=false;
    poise_.reset(combat_.poise_max);
    exhausted_ = grounded_ = strafing_ = false;falling_phase_=0;wedged_=0;
    guard_time_ = -1.0f;
    recoil_ = 0;
    reaction_time_ = combat_.stagger_time;
    last_hit_ = HitResult::Ignored;
    blocked_hit_serial_ = 0;
    guard_hit_clip_=-1;guard_hit_time_=0;
    reaction_id_=0;reaction_bound_=false;push_={};
    state_ = CharacterState::Idle;combat_.death_time=plain_death_time_;
    evade_clip_ = -1;
    ladder_move_ = -1;
    since_run_ = 1e9f;
    floor_gap_=step_lift_=0;
    untouchable_=through_map_=false;
    SurfaceHit hit;
    if (world && world->valid() && world->ground(feet + Vec3(0, 0.5f, 0), 2.0f, &hit) && hit.normal.y >= 0.65f) {
        feet_.y = hit.point.y;
        world->resolveCapsule(&feet_, settings_.radius, settings_.height);
        grounded_ = true;
        if(feet_.x!=feet.x || feet_.z!=feet.z) {   // moved aside, out of a slit or a wall: another floor
            if(!world->ground(feet_+Vec3(0,.5f,0),.5f+settings_.step_down,&hit) || hit.normal.y<.65f)hit.point.y=feet_.y;
        }
        floor_gap_=hit.point.y-feet_.y;
        if(floor_gap_<-kClearlyBelow && overSlit(*world,true))floor_gap_=0;
    }
    resetFallHistory();
}

bool CharacterController::shortMove(const Vec3& feet, float yaw, const WorldCollision* world, bool end_action) {
    if (!std::isfinite(feet.x) || !std::isfinite(feet.y) || !std::isfinite(feet.z) || !std::isfinite(yaw) ||
        state_ == CharacterState::Dead || state_ == CharacterState::Climbing ||
        (state_ == CharacterState::Acting && !canChain() && !end_action) || !world || !world->valid())
        return false;
    SurfaceHit ground;
    if (!world->ground(feet + Vec3(0, 0.5f, 0), 2.0f, &ground) || ground.normal.y < 0.65f) return false;
    const float hp = health_;
    const float stamina = stamina_;
    const float carry=stamina_carry_,sprint_carry=sprint_debit_carry_;
    const float sprint_recovery=sprint_recovery_;
    const bool exhausted=exhausted_;
    const auto poise=poise_;
    Vec3 grounded_feet = feet;
    grounded_feet.y = ground.point.y;
    world->resolveCapsule(&grounded_feet, settings_.radius, settings_.height);
    setStart(grounded_feet, yaw, world);
    health_ = hp;
    stamina_ = stamina;
    stamina_carry_=carry;sprint_debit_carry_=sprint_carry;poise_=poise;
    sprint_recovery_=sprint_recovery;exhausted_=exhausted;
    return grounded_;
}

bool CharacterController::recoverSupportedPosition(const Vec3& feet,const WorldCollision* world) {
    if(!std::isfinite(feet.x)||!std::isfinite(feet.y)||!std::isfinite(feet.z)||!world||!world->valid())return false;
    SurfaceHit hit;
    if(!world->groundSupport(feet+Vec3(0,.04f,0),.08f,settings_.radius,&hit) || hit.normal.y<.65f ||
       std::fabs(hit.point.y-feet.y)>.04f)return false;
    Vec3 checked=feet;
    world->resolveCapsule(&checked,settings_.radius,settings_.height);
    if(length(checked-feet)>.01f)return false;
    feet_=checked;velocity_y_=speed_=0;grounded_=true;
    resetFallHistory();
    return true;
}

bool CharacterController::usable(const EvadeClip& c) {
    if (c.count < 2 || c.count > EvadeClip::kMaxSamples || !(c.duration > 0) || !std::isfinite(c.duration) || !std::isfinite(c.direction) ||
        (c.source_stamina && (!std::isfinite(c.stamina_cost) || c.stamina_cost<=0 ||
                              !std::isfinite(c.minimum_stamina) || c.minimum_stamina<0)) ||
        !validWindows(c.windows,c.window_count,c.duration) || !c.stamina.valid(c.duration) ||
        !(c.distance[c.count - 1] > 0.05f))
        return false;  // no usable motion
    bool finite=true;
    for(int k=0;k<c.count;++k)finite=finite && std::isfinite(c.distance[k]);
    return finite;
}

int CharacterController::setEvadeClips(const EvadeClip* clips, int count) {
    evade_clip_count_ = 0;
    evade_clip_ = -1;
    for (int i = 0; clips && i < count && evade_clip_count_ < kMaxEvadeClips; i++)
        if (usable(clips[i])) evade_clips_[evade_clip_count_++] = clips[i];
    return evade_clip_count_;
}

bool CharacterController::setLeapClip(const EvadeClip& clip) {
    if (leaping()) return leap_bound_;
    leap_bound_ = clip.source_stamina && usable(clip);
    if (leap_bound_) evade_clips_[kLeap] = clip;
    return leap_bound_;
}

// c0000 clip 900: TAE0 flag 27 (no gravity) over 0-0.1 s, then TAE300 output 27 (gravity multiplier) from 0 to 1 over 0.1-0.3 s.
float CharacterController::gravityShare() const {
    constexpr float kNone=.1f,kFull=.3f;
    if(!leaping() || state_time_>=kFull)return 1.f;
    return state_time_<=kNone?0.f:(state_time_-kNone)/(kFull-kNone);
}

uint32_t CharacterController::evadeClipId() const {
    return evade_clip_ >= 0 ? evade_clips_[evade_clip_].clip_id : 0;
}

int CharacterController::selectEvade(const Vec3& direction,float* yaw) const {
    const float want=std::atan2(direction.x,direction.z);
    float best_turn=1e9f;int result=-1;*yaw=yaw_;
    for(int i=0;i<evade_clip_count_;++i) {
        const float y=std::remainder(want-evade_clips_[i].direction-3.14159265f,6.2831853f);
        const float turn=std::fabs(std::remainder(y-yaw_,6.2831853f));
        if(turn<best_turn-1e-4f){best_turn=turn;*yaw=y;result=i;}
    }
    return result;
}

float CharacterController::evadeClipTime() const {
    if (evade_clip_ < 0) return state_time_ / settings_.roll_duration;
    return std::fmin(1.0f, state_time_ / evade_clips_[evade_clip_].duration);
}

float CharacterController::evadeDistance(const EvadeClip& c, float t) const {
    float u = std::fmax(0.0f, std::fmin(1.0f, t / c.duration)) * float(c.count - 1);
    int i = int(u);
    if (i > c.count - 2) i = c.count - 2;
    return c.distance[i] + (c.distance[i + 1] - c.distance[i]) * (u - float(i));
}

bool CharacterController::startAction(const ActionClip& clip,const Vec3& stand,float yaw,ActionClip::Gate transition) {
    return startActionImpl(clip,stand,yaw,transition,false);
}
bool CharacterController::startFallingAction(const ActionClip& startup,const ActionClip& air,const ActionClip& landing,float yaw) {
    if(grounded_ || velocity_y_>0 || (state_!=CharacterState::Idle && state_!=CharacterState::Moving &&
       state_!=CharacterState::Running && state_!=CharacterState::Jumping))return false;
    auto valid=[](const ActionClip& clip){return clip.duration>0 && std::isfinite(clip.duration) &&
        clip.count==0 && !clip.loop_in_place && std::isfinite(clip.stamina_cost) && clip.stamina_cost>=0 &&
        validWindows(clip.windows,clip.window_count,clip.duration) && clip.stamina.valid(clip.duration);};
    if(!valid(air)||!valid(landing) || air.stamina_cost!=0)return false;
    if(!startActionImpl(startup,feet_,yaw,ActionClip::Attack,true))return false;
    falling_air_=air;falling_land_=landing;falling_phase_=1;return true;
}
bool CharacterController::land(const ActionClip& clip) {
    if(!grounded_ || health_<=0 || (state_!=CharacterState::Idle && !moving() && state_!=CharacterState::Jumping))return false;
    return startActionImpl(clip,feet_,yaw_,ActionClip::Attack,true);
}
bool CharacterController::startActionImpl(const ActionClip& clip,const Vec3& stand,float yaw,ActionClip::Gate transition,bool airborne) {
    if ((!grounded_ && !airborne) || health_ <= 0 || !(clip.duration > 0) || !std::isfinite(clip.duration) || !std::isfinite(yaw) ||
        !std::isfinite(stand.x) || !std::isfinite(stand.y) || !std::isfinite(stand.z) || clip.count < 0 ||
        clip.count == 1 || clip.count > ActionClip::kMaxSamples || !std::isfinite(clip.stamina_cost) || clip.stamina_cost<0)
        return false;
    if(!std::isfinite(clip.success_attack_start) || !std::isfinite(clip.success_attack_end) ||
       ((clip.success_attack_start>=0 || clip.success_attack_end>=0) &&
        (clip.success_attack_start<0 || clip.success_attack_end<=clip.success_attack_start || clip.success_attack_end>clip.duration)))return false;
    for (int i = 0; i < clip.count; i++)
        if (!std::isfinite(clip.distance[i])) return false;
    if(clip.loop_in_place && (clip.count || clip.stamina_cost || clip.window_count || clip.cancel_time>=0 || clip.chain_time>=0))return false;
    if(!validWindows(clip.windows,clip.window_count,clip.duration) || !clip.stamina.valid(clip.duration))return false;
    if ((recoiling() && (guard_hit_clip_<0 || !canTransition(transition))) || state_ == CharacterState::Dead ||
        (state_ == CharacterState::Jumping && !airborne) || state_ == CharacterState::Climbing ||
        ((state_ == CharacterState::Acting || state_ == CharacterState::Rolling || state_ == CharacterState::Staggered) && !canTransition(transition)))
        return false;
    if (clip.stamina_cost > 0.0f) {
        if (stamina_ <= 0.0f) return false;
        spendStamina(clip.stamina_cost,clip.source_stamina);
        regen_delay_ = 0.65f;
    }
    action_ = clip;falling_phase_=0;action_success_=false;
    ++action_serial_;
    guard_hit_clip_=-1;recoil_=0;
    action_stand_ = stand;
    action_yaw_ = std::remainder(yaw, 6.2831853f);
    guard_time_ = -1;
    speed_ = 0;
    state_ = CharacterState::Acting;  // also when chaining from another action: its time starts again
    state_time_ = 0;
    return true;
}

bool CharacterController::canChain() const {
    return canTransition(ActionClip::Attack);
}

bool CharacterController::cancelAction(uint32_t clip_id) {
    if(state_!=CharacterState::Acting || action_.clip_id!=clip_id)return false;
    changeState(CharacterState::Idle);state_time_=0;return true;
}

bool CharacterController::canTransition(ActionClip::Gate gate) const {
    if(gate==ActionClip::GuardActive)return guardUp(); // an observed flag, never permission to start an action
    if(guard_hit_clip_>=0) {
        const auto& c=guard_hit_clips_[guard_hit_clip_];
        return windowOpen(c.windows,c.window_count,gate,guard_hit_time_);
    }
    if(state_==CharacterState::Staggered) {
        const auto& clip=staggerClip();
        return clip.source_windows && windowOpen(clip.windows,clip.window_count,gate,state_time_);
    }
    if(state_==CharacterState::Rolling) {
        if(evade_clip_<0)return false;
        const auto& c=evade_clips_[evade_clip_];
        return c.source_windows && windowOpen(c.windows,c.window_count,gate,state_time_);
    }
    if(state_!=CharacterState::Acting)return false;
    if(gate==ActionClip::Attack && action_success_ && state_time_>=action_.success_attack_start &&
       state_time_<action_.success_attack_end)return true;
    if(action_.source_windows) {
        return windowOpen(action_.windows,action_.window_count,gate,state_time_);
    }
    if(gate==ActionClip::RightInput || gate==ActionClip::LeftInput)return false; // only the source flags say so
    const float time=gate==ActionClip::Attack ? action_.chain_time : action_.cancel_time;
    return time>=0 && state_time_>=time;
}

bool CharacterController::setReactionClip(HitResult reaction,const ActionClip& clip) {
    if((reaction!=HitResult::Staggered && reaction!=HitResult::GuardBroken) || !clip.source_windows ||
       !std::isfinite(clip.duration) || clip.duration<=0 || !validWindows(clip.windows,clip.window_count,clip.duration) ||
       !clip.stamina.valid(clip.duration))return false;
    if(reaction==HitResult::GuardBroken){guard_break_clip_=clip;combat_.guard_break_time=clip.duration;}
    else {stagger_clip_=clip;combat_.stagger_time=clip.duration;}
    return true;
}

bool CharacterController::setGuardReactionClip(unsigned action,const ActionClip& clip) {
    const int index=action==1?0:action==3?1:action==4?2:-1;
    if(index<0 || !clip.source_windows || !std::isfinite(clip.duration) || clip.duration<=0 ||
       !validWindows(clip.windows,clip.window_count,clip.duration) || !clip.stamina.valid(clip.duration))return false;
    if(clip.count<0 || clip.count==1 || clip.count>ActionClip::kMaxSamples)return false;
    for(int i=0;i<clip.count;++i)if(!std::isfinite(clip.distance[i]))return false;
    guard_hit_clips_[index]=clip;return true;
}

bool CharacterController::setGuardStaminaClips(const ActionClip& raise,const ActionClip& loop) {
    if(!std::isfinite(raise.duration)||raise.duration<0||!std::isfinite(loop.duration)||loop.duration<=0||
       !raise.stamina.valid(raise.duration)||!loop.stamina.valid(loop.duration)||
       !validWindows(raise.windows,raise.window_count,raise.duration)||
       !validWindows(loop.windows,loop.window_count,loop.duration))return false;
    guard_raise_clip_=raise;guard_loop_clip_=loop;return true;
}

uint32_t CharacterController::actionClipId() const {
    return state_ == CharacterState::Acting ? action_.clip_id : 0;
}

float CharacterController::actionClipTime() const {
    return action_.loop_in_place ? std::fmod(state_time_,action_.duration)/action_.duration : std::fmin(1.0f, state_time_ / action_.duration);
}

float CharacterController::actionDistance(float t) const {
    return clipDistance(action_,t);
}

float CharacterController::clipDistance(const ActionClip& clip,float t) {
    return clipSample(clip,clip.distance,t);
}

float CharacterController::clipSample(const ActionClip& clip,const float* samples,float t) {
    if (clip.count < 2) return 0.0f;
    float u = std::fmax(0.0f, std::fmin(1.0f, t / clip.duration)) * float(clip.count - 1);
    int i = int(u);
    if (i > clip.count - 2) i = clip.count - 2;
    return samples[i] + (samples[i + 1] - samples[i]) * (u - float(i));
}

Vec3 CharacterController::actionAside(float t) const {
    return Vec3(-std::cos(action_yaw_), 0, std::sin(action_yaw_)) * clipSample(action_, action_.path->left, t);
}

bool CharacterController::setLadderClips(const LadderClip* clips) {
    ladder_ready_ = false;
    if (!clips) return false;
    for (int i = 0; i < kLadderMoves; i++) {
        const LadderClip& c = clips[i];
        if (c.count < 2 || c.count > LadderClip::kMaxSamples || !(c.duration > 0) || !std::isfinite(c.duration)) return false;
        for (int k = 0; k < c.count; k++)
            if (!std::isfinite(c.forward[k]) || !std::isfinite(c.up[k]) || !std::isfinite(c.turn[k])) return false;
        const float up = c.up[c.count - 1];
        if (i <= kLadderOffTopB ? !(up > 0.1f) : !(up < -0.1f)) return false;  // each move climbs (or descends)
    }
    const LadderClip& on_top = clips[kLadderOnTop];
    if (!(std::fabs(on_top.turn[on_top.count - 1]) > 1.5f)) return false;  // getting on from above turns round
    for (int i = 0; i < kLadderMoves; i++) ladder_clips_[i] = clips[i];
    ladder_ready_ = true;
    return true;
}

bool CharacterController::setLadderSlideClips(const LadderClip* clips) {
    slide_ready_=false;
    if(!clips)return false;
    const uint32_t ids[]={7000,7001,7005,7002};
    for(unsigned i=0;i<4;++i) {
        const auto& c=clips[i];
        if(c.clip_id!=ids[i] || c.count<2 || c.count>LadderClip::kMaxSamples ||
           !std::isfinite(c.duration) || c.duration<=0)return false;
        for(int k=0;k<c.count;++k)
            if(!std::isfinite(c.up[k]) || !std::isfinite(c.forward[k]) || !std::isfinite(c.turn[k]))return false;
        if(i && c.up[c.count-1]>=-.1f)return false;
    }
    for(unsigned i=0;i<4;++i)slide_clips_[i]=clips[i];
    slide_ready_=true;return true;
}

bool CharacterController::cancelClimb() {
    if(state_!=CharacterState::Climbing)return false;
    slide_move_=ladder_move_=-1;slide_request_=false;rung_=rungs_=0;
    velocity_y_=speed_=0;grounded_=false;
    resetFallHistory();
    changeState(health_>0?CharacterState::Idle:CharacterState::Dead);state_time_=0;
    return true;
}

bool CharacterController::startClimb(const LadderSpec& ladder, bool from_top, const WorldCollision* world) {
    if (!ladder_ready_ || !grounded_ || health_ <= 0 || state_ == CharacterState::Rolling ||
        state_ == CharacterState::Staggered || state_ == CharacterState::Dead || state_ == CharacterState::Jumping ||
        state_ == CharacterState::Acting || state_ == CharacterState::Climbing)
        return false;
    Vec3 f(ladder.facing.x, 0, ladder.facing.z);
    if (!std::isfinite(f.x) || !std::isfinite(f.z) || !(length(f) > 0.5f) || !std::isfinite(ladder.foot.x) ||
        !std::isfinite(ladder.foot.y) || !std::isfinite(ladder.foot.z) || !std::isfinite(ladder.top))
        return false;
    f = normalize(f);
    LadderSpec l = ladder;
    l.facing = f;
    if (world && world->valid()) {  // the floors where getting off ends: before the face, and over the top
        const Vec3 hang = l.foot - f * settings_.ladder_standoff;
        const LadderClip& off_top = ladder_clips_[kLadderOffTopA];
        const Vec3 over = hang + f * off_top.forward[off_top.count - 1];
        SurfaceHit hit;
        if (world->ground(Vec3(hang.x, l.foot.y + 0.5f, hang.z), 1.0f, &hit) && hit.normal.y >= 0.65f) l.foot.y = hit.point.y;
        if (world->ground(Vec3(over.x, l.top + 0.5f, over.z), 1.0f, &hit) && hit.normal.y >= 0.65f) l.top = hit.point.y;
    }
    // whole rungs between getting on and getting off; every vertical motion scaled to fit the height
    auto rise = [&](int m) { return ladder_clips_[m].up[ladder_clips_[m].count - 1]; };
    const float height = l.top - l.foot.y, on = rise(kLadderOnBottom), step = rise(kLadderUpA),
                off = rise(kLadderOffTopA);
    const long steps = std::lround((height - on - off) / step);
    const int n = steps > 0 ? int(steps < 200 ? steps : 200) : 0;
    const float scale = height / (on + off + float(n) * step);
    if (!(scale > 0.6f && scale < 1.6f)) return false;
    ladder_ = l;
    slide_move_=-1;slide_request_=false;
    rung_base_ = on * scale;
    rung_step_ = step * scale;
    rungs_ = n;
    rung_ = from_top ? n : 0;
    pose_b_ = false;
    speed_ = velocity_y_ = 0;
    grounded_ = false;
    step_lift_+=floor_gap_;floor_gap_=0;   // fades out on the first rungs
    state_ = CharacterState::Climbing;
    resetFallHistory();
    beginLadderMove(from_top ? kLadderOnTop : kLadderOnBottom);
    return true;
}

uint32_t CharacterController::climbClipId() const {
    if (state_ != CharacterState::Climbing) return 0;
    if(slide_move_>=0)return slide_clips_[slide_move_].clip_id;
    return ladder_clips_[ladder_move_ >= 0 ? ladder_move_ : (pose_b_ ? kLadderUpB : kLadderUpA)].clip_id;
}

float CharacterController::climbClipTime() const {
    if(ladderSliding())return std::fmin(1.0f,state_time_/slide_clips_[slide_move_].duration);
    if (state_ != CharacterState::Climbing || ladder_move_ < 0) return 0.0f;
    return std::fmin(1.0f, state_time_ / ladder_clips_[ladder_move_].duration);
}

float CharacterController::ladderSample(const float* samples, int move, float t) const {
    const LadderClip& c = ladder_clips_[move];
    float u = std::fmax(0.0f, std::fmin(1.0f, t / c.duration)) * float(c.count - 1);
    int i = int(u);
    if (i > c.count - 2) i = c.count - 2;
    return samples[i] + (samples[i + 1] - samples[i]) * (u - float(i));
}

void CharacterController::beginLadderMove(int move) {
    ladder_move_ = move;
    state_time_ = 0;
    move_from_ = feet_;
    move_yaw_ = yaw_;
    switch (move) {
        case kLadderOnBottom: move_y1_ = ladderLevel(0); break;
        case kLadderUpA: case kLadderUpB: move_y1_ = ladderLevel(rung_ + 1); break;
        case kLadderOffTopA: case kLadderOffTopB: move_y1_ = ladder_.top; break;
        case kLadderOnTop: move_y1_ = ladderLevel(rungs_); break;
        case kLadderDownA: case kLadderDownB: move_y1_ = ladderLevel(rung_ - 1); break;
        default: move_y1_ = ladder_.foot.y; break;  // off at the bottom
    }
}

bool CharacterController::ladderExitSupported(const Vec3& feet,const WorldCollision& world)const {
    SurfaceHit hit;
    if(!world.ground(feet+Vec3(0,.5f,0),1,&hit) || hit.normal.y<.65f)return false;
    Vec3 resolved(feet.x,hit.point.y,feet.z);
    world.resolveCapsule(&resolved,settings_.radius,settings_.height);
    // The existing resolver may legitimately move an endpoint away from a
    // wall/rubble edge. Requiring zero XZ correction rejected the accepted
    // Asylum exit. Its supported, resolved floor remains authoritative.
    return world.ground(resolved+Vec3(0,.5f,0),1,&hit) && hit.normal.y>=.65f;
}

void CharacterController::updateLadderSlide(float,const WorldCollision& world) {
    const auto& c=slide_clips_[slide_move_];
    const auto sample=[&](const float* values) {
        const float u=std::fmin(1.f,state_time_/c.duration)*float(c.count-1);
        const int i=std::min(int(u),c.count-2);
        return values[i]+(values[i+1]-values[i])*(u-float(i));
    };
    const float scale=rung_step_/ladder_clips_[kLadderUpA].up[ladder_clips_[kLadderUpA].count-1];
    const Vec3 hang=ladder_.foot-ladder_.facing*settings_.ladder_standoff;
    const auto& exit=slide_clips_[3];
    const float exit_height=-exit.up[exit.count-1]*scale;
    feet_=hang+ladder_.facing*sample(c.forward);
    feet_.y=std::fmax(ladder_.foot.y+(slide_move_==3?0:exit_height),move_from_.y+sample(c.up)*scale);
    yaw_=std::atan2(-ladder_.facing.x,-ladder_.facing.z);
    speed_=0;velocity_y_=0;
    if(state_time_<c.duration)return;
    if(slide_move_==3) {
        slide_move_=-1;slide_request_=false;ladder_move_=-1;
        SurfaceHit hit;
        grounded_=world.ground(feet_+Vec3(0,.5f,0),1,&hit) && hit.normal.y>=.65f;
        if(grounded_)feet_.y=hit.point.y;
        world.resolveCapsule(&feet_,settings_.radius,settings_.height);
        changeState(CharacterState::Idle);return;
    }
    if(slide_move_!=0)pose_b_=!pose_b_;
    if(feet_.y-ladder_.foot.y<=exit_height+1e-5f) {
        Vec3 destination=hang+ladder_.facing*exit.forward[exit.count-1];destination.y=ladder_.foot.y;
        if(!ladderExitSupported(destination,world)) {
            // Keep a real rung and permit ordinary reversal when the endpoint
            // has no support/clearance. Never advance through the platform.
            rung_=std::max(0,int(std::lround((feet_.y-ladder_.foot.y-rung_base_)/rung_step_)));
            feet_.y=ladderLevel(rung_);slide_move_=-1;ladder_move_=-1;slide_request_=false;state_time_=0;return;
        }
        slide_move_=3;
    } else slide_move_=pose_b_?1:2;
    move_from_=feet_;state_time_=0;
}

void CharacterController::updateClimb(float stick, bool slide, float dt, const WorldCollision& world) {
    slide_request_|=slide && slide_ready_ && (ladder_move_<0 || ladder_move_==kLadderUpA || ladder_move_==kLadderUpB ||
                                             ladder_move_==kLadderDownA || ladder_move_==kLadderDownB);
    if(slide_move_>=0){updateLadderSlide(dt,world);return;}
    if (ladder_move_ < 0) {  // on a rung: the stick starts the next move
        if(slide_request_) {
            slide_request_=false;
            if(rung_>0){slide_move_=0;move_from_=feet_;state_time_=0;updateLadderSlide(dt,world);return;}
        }
        int next = -1;
        if (stick > settings_.ladder_stick)
            next = rung_ >= rungs_ ? (pose_b_ ? kLadderOffTopB : kLadderOffTopA) : (pose_b_ ? kLadderUpB : kLadderUpA);
        else if (stick < -settings_.ladder_stick)
            next = rung_ <= 0 ? (pose_b_ ? kLadderOffBottomB : kLadderOffBottomA) : (pose_b_ ? kLadderDownB : kLadderDownA);
        speed_ = 0;
        if (next < 0) return;
        beginLadderMove(next);
    }
    const LadderClip& c = ladder_clips_[ladder_move_];
    const float t = std::fmin(state_time_, c.duration);
    const Vec3 face = ladder_.facing;
    const Vec3 hang(ladder_.foot.x - face.x * settings_.ladder_standoff, 0.0f, ladder_.foot.z - face.z * settings_.ladder_standoff);
    const float face_yaw = std::atan2(-face.x, -face.z);
    const float forward = ladderSample(c.forward, ladder_move_, t);
    const float align = std::fmin(1.0f, t / std::fmax(1e-4f, settings_.action_align_time));
    const Vec3 before = feet_;
    Vec3 pos;
    if (ladder_move_ == kLadderOnBottom) {  // step onto the ladder's line and turn to it while the clip starts
        Vec3 from(move_from_.x, 0.0f, move_from_.z);
        pos = from + (hang - from) * align + face * forward;
        yaw_ = std::remainder(move_yaw_ + std::remainder(face_yaw - move_yaw_, 6.2831853f) * align, 6.2831853f);
    } else if (ladder_move_ == kLadderOnTop) {
        // the clip starts facing away from the face (towards the drop) where its motion ends on the line,
        // then turns round: its turn scaled to exactly half a turn
        const Vec3 stand = hang + face * c.forward[c.count - 1];
        const float away_yaw = std::atan2(face.x, face.z);
        const float turn_end = c.turn[c.count - 1];
        Vec3 from(move_from_.x, 0.0f, move_from_.z);
        pos = from + (stand - from) * align - face * forward;
        yaw_ = std::remainder(move_yaw_ + std::remainder(away_yaw - move_yaw_, 6.2831853f) * align +
                                  ladderSample(c.turn, ladder_move_, t) * (3.14159265f / std::fabs(turn_end)),
                              6.2831853f);
    } else {
        pos = hang + face * forward;
        yaw_ = face_yaw;
    }
    pos.y = move_from_.y + (move_y1_ - move_from_.y) * (ladderSample(c.up, ladder_move_, t) / c.up[c.count - 1]);
    if(ladder_move_==kLadderOffBottomA || ladder_move_==kLadderOffBottomB)
        pos.y=std::fmax(ladder_.foot.y,pos.y); // source exit root can overshoot its supported floor
    feet_ = pos;
    speed_ = length(Vec3(feet_.x - before.x, 0.0f, feet_.z - before.z)) / dt;
    if (state_time_ < c.duration) return;
    const int done = ladder_move_;
    ladder_move_ = -1;
    switch (done) {
        case kLadderOnBottom: rung_ = 0; pose_b_ = false; return;
        case kLadderUpA: case kLadderUpB: rung_++; pose_b_ = !pose_b_; return;
        case kLadderDownA: case kLadderDownB: rung_--; pose_b_ = !pose_b_; return;
        case kLadderOnTop: rung_ = rungs_; pose_b_ = false; return;
        default: break;  // off at the top or at the bottom: standing again
    }
    SurfaceHit hit;
    grounded_ = world.ground(feet_ + Vec3(0, 0.5f, 0), 1.0f, &hit) && hit.normal.y >= 0.65f;
    if (grounded_) feet_.y = hit.point.y;
    world.resolveCapsule(&feet_, settings_.radius, settings_.height);
    velocity_y_ = 0;
    changeState(CharacterState::Idle);
}

bool CharacterController::invulnerable() const {
    return untouchable_ || (guard_hit_clip_>=0 && canTransition(ActionClip::Invulnerable)) ||
           (state_ == CharacterState::Rolling &&
           (evade_clip_>=0 && evade_clips_[evade_clip_].source_windows ? canTransition(ActionClip::Invulnerable) :
            state_time_ >= settings_.invulnerable_start && state_time_ < settings_.invulnerable_end)) ||
           (state_==CharacterState::Acting && action_.source_windows && canTransition(ActionClip::Invulnerable)) ||
           (state_==CharacterState::Staggered && reaction_bound_ && canTransition(ActionClip::Invulnerable));
}

void CharacterController::react(const Reaction& reaction,const Vec3& travel,float push) {
    reaction_id_=reaction.clip;reaction_bound_=false;
    reaction_yaw_=std::remainder(yaw_+reaction.turn,6.2831853f);
    const float length=std::sqrt(travel.x*travel.x+travel.z*travel.z);
    push_=length>1e-4f?slideMotion(reaction.slide,push):SlideMotion();
    push_way_=length>1e-4f?Vec3(travel.x/length,0,travel.z/length):Vec3();
}

bool CharacterController::bindReaction(const ActionClip& clip) {
    if(!reactionClipId() || reaction_bound_ || clip.clip_id!=reaction_id_ || !std::isfinite(clip.duration) || clip.duration<=0 ||
       clip.count<0 || clip.count==1 || clip.count>ActionClip::kMaxSamples ||
       !validWindows(clip.windows,clip.window_count,clip.duration) || !clip.stamina.valid(clip.duration))return false;
    for(int i=0;i<clip.count;++i)if(!std::isfinite(clip.distance[i]))return false;
    reaction_=clip;reaction_.path=nullptr;reaction_bound_=true;
    if(state_==CharacterState::Dead){combat_.death_time=state_time_+clip.duration;state_time_=0;}
    else reaction_time_=clip.duration;
    return true;
}

bool CharacterController::chooseDeath(uint32_t clip) {
    if(state_!=CharacterState::Dead || reaction_bound_ || !reaction_id_)return false;
    reaction_id_=clip;return true;
}

bool CharacterController::rebound(uint32_t clip,float stamina) {
    if(!clip || state_!=CharacterState::Acting || health_<=0 || falling_phase_)return false;
    spendStamina(stamina,true);
    regen_delay_=0.65f;guard_time_=-1;recoil_=0;
    changeState(CharacterState::Staggered);
    state_time_=0;reaction_time_=combat_.stagger_time;last_hit_=HitResult::Staggered;
    react({clip,0,Slide::None},Vec3(),0);
    return true;
}

HitResult CharacterController::hit(const HitInfo& h) {
    const bool stamina_only = h.damage == 0 && std::isfinite(h.stamina_damage) && h.stamina_damage > 0;
    if ((!stamina_only && !(h.damage > 0)) || !std::isfinite(h.damage) || health_ <= 0 || (h.undodged ? untouchable_ : invulnerable()))
        return HitResult::Ignored;
    const Vec3 travel(feet_.x-h.from.x,0,feet_.z-h.from.z);
    const bool sourced=combat_.native_stamina && h.source_damage_level>=0 && h.source_damage_level<12 && state_!=CharacterState::Climbing;
    const unsigned level=sourced?unsigned(h.source_damage_level):0;
    const BlowSide side=blowSide(yaw_,travel);
    const auto killed=[&] {
        guard_time_=-1;guard_hit_clip_=-1;recoil_=0;
        react(sourced?deathReaction(level,side,h.physical,h.fire):Reaction{},travel,h.push);
        changeState(CharacterState::Dead);
        state_time_=0;
        return last_hit_=HitResult::Killed;
    };
    if (guardFacesContact(h)) {
            const auto count=[&](uint8_t& n){if(!h.missile && h.damage>0 && n<UINT8_MAX)++n;};
            const float cost=guardStaminaCost(h);
            const float cut=std::isfinite(combat_.physical_guard_fraction) ?
                std::fmax(0.0f,std::fmin(1.0f,combat_.physical_guard_fraction)) : 0;
            const float chip=std::isfinite(h.blocked_damage) && h.blocked_damage>=0 ? h.blocked_damage : h.damage*(1-cut);
            regen_delay_ = 0.65f;
            // Native compares SP strictly above the truncated cost: zero stamina
            // cannot block even a zero-cost guard impact.
            if (combat_.native_stamina ? stamina_>cost : stamina_>=cost) {
                count(wear_contacts_.guard);
                spendStamina(cost);
                recoil_ = combat_.block_recoil;
                guard_hit_clip_=-1;guard_hit_time_=0;guard_hit_yaw_=yaw_;
                if(h.guard_action>=0) {
                    const int index=h.guard_action==1?0:h.guard_action==3?1:h.guard_action==4?2:-1;
                    if(index>=0 && guard_hit_clips_[index].clip_id) {
                        guard_hit_clip_=index;recoil_=guard_hit_clips_[index].duration;
                    } else if(h.guard_action==0)recoil_=0; // native action0 deliberately has no impact motion
                }
                health_=std::fmax(0.0f,health_-std::fmin(h.damage,chip));
                if(health_<=0)return killed();
                if(guard_hit_clip_>=0 && sourced)
                    react({0,0,guard_hit_clip_==0?Slide::GuardS:guard_hit_clip_==1?Slide::GuardL:Slide::GuardLL},travel,h.push);
                else push_={};
                ++blocked_hit_serial_;
                return last_hit_ = HitResult::Blocked;
            }
            count(wear_contacts_.broken);
            // The native query uses SP BEFORE the debit. Guard break and HP
            // damage are separate: retain channel chip unless this damage
            // level/motion/requirements branch removes guard for the impact.
            bool removed=false;
            if(combat_.native_stamina && h.source_damage_level>=0 && h.source_damage_level<12) {
                removed=sourceGuardBreakRemovesGuard(unsigned(h.source_damage_level),
                    combat_.source_guard_weapon_motion,int(stamina_),combat_.source_guard_requirements_met,combat_.source_guard_two_handed);
                health_=std::fmax(0.f,health_-(removed?h.damage:std::fmin(h.damage,chip)));
            }
            if(combat_.native_stamina)spendStamina(cost);
            else stamina_ = std::fmin(0.f,stamina_); // legacy guard-break policy
            guard_time_ = -1.0f;
            guard_hit_clip_=-1;
            recoil_ = 0;
            if(health_<=0)return killed();
            react(sourced?guardBreakReaction(level,side,combat_.source_guard_motion,removed,combat_.source_guard_family):Reaction{},travel,h.push);
            reaction_time_ = combat_.guard_break_time;
            changeState(CharacterState::Staggered);
            state_time_ = 0;
            // Hits without a bound source damage level retain the legacy no-HP
            // breaking-hit policy; source hits used the native branch above.
            return last_hit_ = HitResult::GuardBroken;
    }
    // Source attacks with zero physical damage may still damage a raised guard.
    // Do not invent an unguarded HP hit or stagger for those attacks.
    if (stamina_only) return HitResult::Ignored;
    if(wear_contacts_.body<UINT8_MAX)++wear_contacts_.body;
    health_ = std::fmax(0.0f, health_ - h.damage);
    if (health_ <= 0) return killed();
    if(combat_.source_poise && h.poise_damage>=0 && std::isfinite(h.poise_damage) &&
       !poise_.hit(h.poise_damage,combat_.poise_max,combat_.poise_recovery)) {
        // HP damage is accepted, but a surviving poise bucket preserves the
        // current attack/item/guard state and its owner. This is not invulnerability.
        return HitResult::Damaged;
    }
    const Reaction reaction=sourced?damageReaction(level,side,++reaction_count_):Reaction{};
    if(sourced && !reaction.clip)return HitResult::Damaged; // level 0: felt, not answered
    guard_time_ = -1.0f;guard_hit_clip_=-1;
    recoil_ = 0;
    if (state_ == CharacterState::Climbing) return last_hit_ = HitResult::Staggered;  // holds on to the ladder
    react(reaction,travel,h.push);
    reaction_time_ = combat_.stagger_time;
    changeState(CharacterState::Staggered);
    state_time_ = 0;
    return last_hit_ = HitResult::Staggered;
}

bool CharacterController::guardFacesContact(const HitInfo& h) const {
    if(h.unblockable || !guardUp() || !std::isfinite(h.from.x) || !std::isfinite(h.from.z))return false;
    const Vec3 to(h.from.x - feet_.x, 0.0f, h.from.z - feet_.z);
    const float len = length(to);
    // An attacker standing on the character counts as in front.
    return !(len > 1e-3f) || dot(to, forwardFromAngles(yaw_, 0)) >= std::cos(combat_.guard_half_angle) * len;
}
float CharacterController::guardStaminaCost(const HitInfo& h) const {
    const float stamina_hit=std::isfinite(h.stamina_damage) && h.stamina_damage>=0 ? h.stamina_damage : h.damage;
    const float raw_cost = stamina_hit * combat_.block_stamina_per_damage;
    return combat_.native_stamina ? std::trunc(raw_cost) : raw_cost;
}
bool CharacterController::guardedStatusContact(const HitInfo& h) const {
    if(health_<=0 || invulnerable() || !guardFacesContact(h))return false;
    const float cost=guardStaminaCost(h);
    if(combat_.native_stamina && stamina_<=cost && h.source_damage_level>=0 && h.source_damage_level<12)
        return !sourceGuardBreakRemovesGuard(unsigned(h.source_damage_level),combat_.source_guard_weapon_motion,
                                            int(stamina_),combat_.source_guard_requirements_met,combat_.source_guard_two_handed);
    return true;
}

bool CharacterController::damage(float amount) {
    HitInfo h;
    h.damage = amount;
    h.unblockable = true;
    return hit(h) != HitResult::Ignored;
}

bool CharacterController::kill() {
    if(health_<=0)return false;
    health_=0;guard_time_=-1;guard_hit_clip_=-1;recoil_=0;
    react(combat_.native_stamina && state_!=CharacterState::Climbing?deathReaction(0,BlowSide::Front,0,false):Reaction{},Vec3(),0);
    changeState(CharacterState::Dead);state_time_=0;last_hit_=HitResult::Killed;
    return true;
}

float CharacterController::heal(float amount) {
    if (!(amount > 0.0f) || !std::isfinite(amount) || health_ <= 0.0f) return 0.0f;
    const float before = health_;
    health_ = std::fmin(maxHealth(), health_ + amount);
    return health_ - before;
}

float CharacterController::drainHealth(float amount) {
    if(!(amount>0) || !std::isfinite(amount) || health_<=0)return 0;
    const float before=health_;
    if(amount>=health_)kill();
    else health_-=amount;
    return before-health_;
}

bool CharacterController::resumeHealth(float health) {
    if(!std::isfinite(health) || health<=0 || health>maxHealth() ||
       state_!=CharacterState::Idle || !grounded_ || health_<=0)return false;
    health_=health;return true;
}

float CharacterController::restoreAtBonfire() {
    if (health_ <= 0 || !grounded_ || (state_ != CharacterState::Idle && !moving())) return 0;
    const float healed = heal(maxHealth());
    stamina_ = maxStamina();
    stamina_carry_ = sprint_debit_carry_ = sprint_recovery_ = regen_delay_ = 0;
    exhausted_ = false;
    poise_.reset(combat_.poise_max);
    guard_time_ = -1;
    guard_hit_clip_ = -1; guard_hit_time_ = recoil_ = 0;
    return healed;
}

// Whether the capsule, its centre over a clearly lower floor, stands over a slit: lowered a little, the edge that holds it pushes it
// away from itself, and there, across the hole, is floor at its level again. Beside a step there is none. Whoever walks has just
// come from such a floor; whoever stands may stand on a stone or a crest, so the near side is asked too.
bool CharacterController::overSlit(const WorldCollision& world,bool stands) const {
    Vec3 lowered=feet_-Vec3(0,kClearlyBelow,0),across;float aside=0;
    for(int i=0;i<2 && aside<1e-4f;++i) {
        // No push aside: in the very middle of a slit, or right on top of an edge. 2 mm beside it the one leads back, the other away.
        if(i)lowered=lowered+Vec3(.0012f,0,.0016f);
        Vec3 held=lowered;world.resolveCapsule(&held,settings_.radius,settings_.height);
        if(held.y<lowered.y+1e-4f)return false;
        across=Vec3(held.x-lowered.x,0,held.z-lowered.z);aside=length(across);
    }
    if(aside<1e-4f)return false;
    across=across*(settings_.radius/aside);
    const auto level=[&](const Vec3& side) {
        SurfaceHit hit;const float up=settings_.step_height+.04f;
        return world.groundSupport(feet_+side+Vec3(0,up,0),up+settings_.step_down,settings_.radius,&hit) && hit.normal.y>=.65f &&
            hit.point.y>=feet_.y-kClearlyBelow && hit.point.y<=feet_.y+2*kClearlyBelow;
    };
    return level(across) && (!stands || level(across*-1.0f));
}

void CharacterController::move(const Vec3& wanted, float dt, const WorldCollision& world, const Body* bodies,
                               int body_count) {
    // Out of the other characters' bodies first (sliding round them); the world resolves afterwards.
    Vec3 displacement = wanted;
    for (int i = 0; bodies && i < body_count; i++) {
        const Body& b = bodies[i];
        const Vec3 p = feet_ + displacement;
        if (!std::isfinite(b.feet.x) || !std::isfinite(b.feet.y) || !std::isfinite(b.feet.z) || !(b.radius > 0) ||
            p.y >= b.feet.y + b.height || b.feet.y >= p.y + settings_.height)
            continue;
        Vec3 off(p.x - b.feet.x, 0.0f, p.z - b.feet.z);
        const float reach = b.radius + settings_.radius, dist = length(off);
        if (!(dist < reach)) continue;
        if (dist > 1e-4f) {
            displacement += off * ((reach - dist) / dist);
        } else {  // on its axis: back the way the character came
            off = Vec3(-wanted.x, 0.0f, -wanted.z);
            displacement += (length(off) > 1e-4f ? normalize(off) : Vec3(1, 0, 0)) * reach;
        }
    }
    Vec3 before = feet_;
    Vec3 next = feet_ + displacement;
    // Every question below is about the body, its leading edge and a step up or down.
    const Vec3 around(2.0f * settings_.radius, settings_.step_height + 0.1f, 2.0f * settings_.radius);
    world.prepare(vmin(before, next) - around, vmax(before, next) + around + Vec3(0, settings_.height, 0));
    const Vec3 asked = next;
    const bool clear = world.resolveCapsule(&next, settings_.radius, settings_.height) == 0;
    Vec3 horizontal(next.x - before.x, 0, next.z - before.z);
    float requested = dot(displacement, displacement);
    // Try a step only if the standing capsule was blocked. Reject steps with insufficient headroom.
    if (grounded_ && requested > 1e-8f && dot(horizontal, displacement) < requested * 0.9f) {
        Vec3 raised = before + Vec3(0, settings_.step_height, 0);
        world.resolveCapsule(&raised, settings_.radius, settings_.height);
        if (raised.y >= before.y + settings_.step_height - 0.01f) {
            raised += displacement;
            world.resolveCapsule(&raised, settings_.radius, settings_.height);
            SurfaceHit hit;
            Vec3 toe = normalize(displacement) * settings_.radius;
            if (world.groundSupport(raised + toe + Vec3(0, 0.02f, 0), settings_.step_height + 0.08f,
                                    settings_.radius, &hit) &&
                hit.normal.y >= 0.65f && hit.point.y <= before.y + settings_.step_height + 0.01f) {
                raised.y = hit.point.y;
                Vec3 checked = raised;
                world.resolveCapsule(&checked, settings_.radius, settings_.height);
                Vec3 progress(checked.x - before.x, 0, checked.z - before.z);
                if (std::fabs(checked.y - raised.y) < 0.01f &&
                    dot(progress, displacement) > dot(horizontal, displacement)) {
                    next = checked;
                }
            }
        }
    }
    const bool was_grounded = grounded_;
    const float clear_y = next.y;  // at this height nothing touches the capsule
    velocity_y_ = std::fmax(-settings_.terminal_speed, velocity_y_ - settings_.gravity * dt * gravityShare());
    float fall = -velocity_y_ * dt;
    SurfaceHit hit;
    // On the ground it steps down a little further than it steps up: the asylum's stairs have risers of up
    // to 0.21 m, and at run speed a shorter snap launched it over several steps.
    float snap = grounded_ ? settings_.step_down : 0.03f;
    // Support under the capsule centre and, while moving on the ground, under its leading edge; the
    // higher wins. On the ground both probes start a step height above the feet: right after a step
    // the centre is still over the lower floor, and on treads shallower than the capsule radius the
    // leading edge is already over the next tread, whose top a probe from the feet would start under.
    const float rise = grounded_ ? settings_.step_height : 0.0f;
    bool floor = world.groundSupport(next + Vec3(0, rise + 0.04f, 0), rise + fall + snap + 0.04f,
                                     settings_.radius, &hit) && hit.normal.y >= 0.65f;
    const bool under_centre = floor;
    const float centre_y = hit.point.y;
    if (grounded_ && requested > 1e-8f) {
        // One step at a time: the edge may lie past a wall, where the support sphere starts inside it and reports its
        // own start height, and `next` may have climbed a step already.
        SurfaceHit edge;
        if (world.groundSupport(next + normalize(displacement) * settings_.radius + Vec3(0, rise + 0.04f, 0),
                                rise + fall + snap + 0.04f, settings_.radius, &edge) && edge.normal.y >= 0.65f &&
            edge.point.y <= before.y + displacement.y + settings_.step_height + 0.01f &&
            (!floor || edge.point.y > hit.point.y)) {
            hit = edge;
            floor = true;
        }
    }
    if (floor) {
        // A capsule can be supported by terrain beside the centre/toe rays. On an uneven slope,
        // horizontal depenetration already lifts it onto that support. Snapping it back below that
        // valid position repeats the collision and can cancel every forward step (h0008B1).
        // Preserve only an actual, bounded collision lift of an already grounded character;
        // ordinary step-down, airborne motion and ceiling contacts retain the usual snap.
        bool collision_lift = grounded_ && next.y > before.y + displacement.y + 1e-4f &&
            next.y <= before.y + settings_.step_height + 0.01f;
        if (!collision_lift && grounded_ && requested <= 1e-8f && hit.point.y < next.y - 1e-4f) {
            // Releasing the stick must not undo that support on the next idle tick. Verify a
            // real bottom contact with a small downward probe; an empty gap or a vertical wall
            // cannot hold the character up. The minimum lift corresponds to the walkable normal
            // threshold already used above (normal.y >= .65). No probe is needed on flat ground.
            constexpr float drop = 0.02f;
            Vec3 support = next - Vec3(0, drop, 0);
            world.resolveCapsule(&support, settings_.radius, settings_.height);
            collision_lift = support.y >= next.y - drop + drop * 0.65f * 0.65f - 1e-4f;
        }
        next.y = collision_lift ? std::fmax(next.y, hit.point.y) : hit.point.y;
        velocity_y_ = 0;
        grounded_ = true;
        wedged_ = 0;
    } else {
        // Substep the descending capsule too, so high fall speeds cannot cross thin obstacles.
        int parts = int(std::ceil(fall / 0.10f));
        if (parts < 1) parts = 1;
        for (int i = 0; i < parts; i++) {
            const float wanted = next.y - fall / float(parts);
            next.y = wanted;
            world.resolveCapsule(&next, settings_.radius, settings_.height);
            if (velocity_y_ > 0 && next.y < wanted - 1e-4f) velocity_y_ = 0;  // a ceiling ends the rise
        }
        // Walls too steep to stand on can hold the capsule between them. It would hang there for good, faster and faster,
        // so after half a second without any descent they count as its floor and the character walks out.
        // The lowest place of this fall. Being pushed back up between the walls does not begin a new one; a fall from well
        // above, also one that began in the air, does.
        if (before.y > wedge_low_ + 0.5f) {
            wedge_low_ = before.y;
            wedged_ = 0;
        }
        if (fall < 0 || next.y < wedge_low_ - 0.05f) {
            wedge_low_ = next.y;
            wedged_ = 0;
        } else {
            wedged_ += dt;
        }
        grounded_ = wedged_ > kWedgeSeconds;
        if (grounded_) velocity_y_ = 0;
    }
    // A floor snap changes the capsule's relation to adjacent stair risers and walls. On an even floor it ends where the
    // first question was asked, and nothing touched it there.
    if (!clear || next.x != asked.x || next.y != asked.y || next.z != asked.z) {
        const Vec3 snapped = next;
        world.resolveCapsule(&next, settings_.radius, settings_.height);
        // Going down a slope or over the edge of a stair, the floor under the centre lies too low for the lower sphere, and
        // the way out of the surface leads downhill: tick after tick it carried the character several times faster than it
        // walked. Weight rests on a floor and does not slide, so the capsule goes up instead, no higher than it came from.
        const Vec3 push = next - snapped;
        const float aside = std::sqrt(push.x * push.x + push.z * push.z), deep = length(push);
        const bool ahead = push.x * displacement.x + push.z * displacement.z > 0.5f * aside * std::sqrt(requested);
        if (floor && was_grounded && snapped.y < clear_y && aside > 1e-5f) {
            const float centre = settings_.radius - deep, offset = centre * aside / deep;  // the sphere's, from the contact
            float lift = 0;
            if (push.y <= 0 || deep >= settings_.radius) {
                // The face of a ledge, or the sides of a slit, higher than the sphere's centre: back up, as long as the walk
                // leads past the edge, or to where edges a little lower hold the sphere (normal.y >= .65 again).
                constexpr float drop = 0.08f;
                Vec3 held(snapped.x, clear_y - drop, snapped.z);
                if (!ahead) world.resolveCapsule(&held, settings_.radius, settings_.height);
                if (ahead) lift = clear_y - snapped.y;
                else if (held.y >= clear_y - drop + drop * 0.65f * 0.65f) lift = held.y + 0.001f - snapped.y;
            } else if (push.y >= 0.65f * deep || ahead) {
                // By what takes it out of that plane, and a little more: two surfaces may hold it. What is too steep to
                // stand on counts only when the character walks away from it, as from the edge of the stair behind it.
                lift = 1.05f * deep * deep / push.y;
            } else if (offset < 0.75f * settings_.radius) {
                // Onto the edge, if it is one the sphere can stand on (normal.y >= .65 there). A steep plane takes more than
                // this to leave; the question below finds that out, and it still pushes aside.
                lift = std::sqrt(settings_.radius * settings_.radius - offset * offset) - centre * push.y / deep + 0.001f;
            }
            Vec3 rested = snapped;
            rested.y = std::fmin(clear_y, snapped.y + lift);
            if (lift > 0 && world.resolveCapsule(&rested, settings_.radius, settings_.height) == 0) {
                next = rested;
            } else if (aside > kSlide) {
                // What cannot hold the sphere lets it slide off, not jump off; whoever walks off it needs no push.
                const float slide = ahead ? 0.0f : kSlide / aside;
                rested = Vec3(snapped.x + push.x * slide, clear_y, snapped.z + push.z * slide);
                if (world.resolveCapsule(&rested, settings_.radius, settings_.height) == 0) next = rested;
            }
        }
    }
    feet_ = next;
    // The body is drawn on the floor under the centre, over a slit at the capsule's own level. That is asked when this floor has just
    // dropped away from under the body, or under whoever stands; a body already down on a lower floor walks on there.
    const float body = before.y + floor_gap_;
    floor_gap_=under_centre?centre_y-feet_.y:0;
    const bool stands = requested <= 1e-8f;
    if (grounded_ && floor_gap_ < -kClearlyBelow && (stands || body - centre_y > kClearlyBelow) && overSlit(world, stands)) floor_gap_ = 0;
    if(grounded_) {
        if(fall_ready_ && health_>0)landed_height_=std::fmax(landed_height_,fall_origin_y_-feet_.y);
        fall_origin_y_=feet_.y;fall_ready_=true;
    }
    horizontal = Vec3(next.x - before.x, 0, next.z - before.z);
    speed_ = length(horizontal) / dt;
}

namespace {
constexpr float kStepLiftTime=.07f,kStepSlope=1.f; // drawnFeet(): s in which the body follows a step; the steepest ramp
constexpr float kReactionTurn=.12f; // s in which a thrown character turns to the side of the blow (hit_reactions.h throwClip)
struct NoMap final : WorldCollision {  // setThroughMap()
    bool valid() const override { return true; }
    bool raycast(const Vec3&, const Vec3&, float, SurfaceHit*) const override { return false; }
    int resolveCapsule(Vec3*, float, float) const override { return 0; }
};
const NoMap kNoMap;
}

void CharacterController::update(const PlayerInput& input, float camera_yaw, float dt, const WorldCollision* world) {
    if (through_map_) world = &kNoMap;
    if (!(dt > 0) || !std::isfinite(dt) || !std::isfinite(camera_yaw) || !world || !world->valid()) return;
    // FixedStep supplies 1/60 s; also guard tools/tests and accidental large caller dt.
    dt = std::fmin(dt, 1.0f / 60.0f);
    // Capture support before a jump changes grounded_, and never move the
    // origin upward during its ballistic ascent.
    if(grounded_){fall_origin_y_=feet_.y;fall_ready_=true;}
    sprint_recovery_=std::fmax(0.f,sprint_recovery_-dt);
    const bool sprint_allowed=combat_.source_movement_class!=4 && locomotion_count_!=4; // four clips: a row that only walks
    const bool dash_allowed=sprint_allowed && (locomotion_count_!=9 || locomotion_[4].id); // MoveParam dash and dashEscape
    float mx = std::isfinite(input.move_x) ? input.move_x : 0;
    float mz = std::isfinite(input.move_z) ? input.move_z : 0;
    mx = std::fmax(-1.0f, std::fmin(1.0f, mx));
    mz = std::fmax(-1.0f, std::fmin(1.0f, mz));
    float magnitude = std::sqrt(mx * mx + mz * mz);
    if (magnitude > 1) { mx /= magnitude; mz /= magnitude; magnitude = 1; }
    if (magnitude < 0.05f) mx = mz = magnitude = 0;
    Vec3 fwd = forwardFromAngles(camera_yaw, 0);
    Vec3 wish = fwd * mz + cross(fwd, Vec3(0, 1, 0)) * mx;
    const Vec3 evade_direction=magnitude>0 ? normalize(wish) : -forwardFromAngles(yaw_,0);
    float evade_yaw=yaw_;
    const int candidate_evade=input.roll ? selectEvade(evade_direction,&evade_yaw) : -1;
    const EvadeClip* source_evade=candidate_evade>=0 && evade_clips_[candidate_evade].source_stamina ?
                                 &evade_clips_[candidate_evade] : nullptr;
    const float roll_cost=source_evade ? source_evade->stamina_cost : settings_.roll_cost;
    const bool roll_affordable=(combat_.native_stamina && !source_evade) ? false :
        source_evade ? stamina_>source_evade->minimum_stamina : stamina_>=roll_cost;
    const bool jump_affordable=leap_bound_ ? stamina_>evade_clips_[kLeap].minimum_stamina : stamina_>=settings_.jump_cost;
    if(combat_.source_poise)poise_.update(dt,combat_.poise_max,combat_.poise_recovery,poiseResetHeld());
    const bool attack_was_open=canTransition(ActionClip::Attack);
    state_time_ += dt;
    if(fallsDead()){state_time_=0;falls_dead_=!grounded_;}
    if(state_==CharacterState::Acting && action_.loop_in_place)state_time_=std::fmod(state_time_,action_.duration);
    regen_delay_ = std::fmax(0.0f, regen_delay_ - dt);
    strafing_ = false;
    recoil_ = std::fmax(0.0f, recoil_ - dt);
    if(guard_hit_clip_>=0) {
        guard_hit_time_+=dt;
        const auto& c=guard_hit_clips_[guard_hit_clip_];
        if(guard_hit_time_>=c.duration ||
           (input.roll && grounded_ && roll_affordable && canTransition(ActionClip::Evade)) ||
           (input.guard && canTransition(ActionClip::Guard)) ||
           (magnitude>0 && !input.roll && !input.guard && canTransition(ActionClip::Move))) {
            guard_hit_clip_=-1;recoil_=0;
        }
    }
    step_lift_*=std::exp(-dt/kStepLiftTime);
    if (state_ == CharacterState::Climbing) {
        guard_time_ = -1.0f;
        updateClimb(mz, input.ladder_slide, dt, *world);
        resetFallHistory();
        since_run_ += dt;
        regenerateStamina(dt,100);
        return;
    }
    if (state_ == CharacterState::Rolling) {
        if (evade_clip_ < 0 ? state_time_ >= settings_.roll_duration
                            : state_time_ >= evade_clips_[evade_clip_].duration ||
                              (!evade_clips_[evade_clip_].source_windows && state_time_ >= motion_end_ && magnitude > 0))
            changeState(CharacterState::Idle);
        // TAE0 flag 51 (no fall motion) of clip 900 ends at 0.567 s: whoever is over a drop then falls.
        constexpr float kFallMotion=.567f;
        if (leaping() && !grounded_ && state_time_ >= kFallMotion)
            changeState(input.run && magnitude > 0 ? CharacterState::Running : CharacterState::Idle);
    }
    if (state_ == CharacterState::Staggered && state_time_ >= reaction_time_) changeState(CharacterState::Idle);
    if(state_==CharacterState::Acting && falling_phase_ && falling_phase_<3) {
        if(grounded_) {
            action_=falling_land_;falling_phase_=3;state_time_=0;action_stand_=feet_;
            spendStamina(action_.stamina_cost,action_.source_stamina);regen_delay_=0.65f;
        }
        else if(state_time_>=action_.duration) {
            const float carry=state_time_-action_.duration;action_=falling_air_;falling_phase_=2;
            state_time_=std::fmod(carry,action_.duration);
        }
    }
    if (state_ == CharacterState::Acting && state_time_ >= action_.duration && !action_.loop_in_place) changeState(CharacterState::Idle);
    if(state_==CharacterState::Acting || state_==CharacterState::Rolling || state_==CharacterState::Staggered) {
        const bool source=state_!=CharacterState::Acting || action_.source_windows;
        // Admission must succeed BEFORE releasing the current action. An exhausted
        // roll or a jump without run history cannot become a free cancel.
        const bool roll=input.roll && grounded_ && roll_affordable && !recoiling();
        const bool jump=dash_allowed && input.jump && grounded_ && since_run_+dt<=settings_.run_jump_window &&
                        jump_affordable && !recoiling();
        const bool evade=(roll || jump) && canTransition(ActionClip::Evade);
        // TAE0 of the rolls opens attack, walk and guard on the same frame, and the attack is admitted before this update:
        // on that one tick a held stick or shield may not end the action, or the roll's attack becomes an ordinary one.
        // In c0000.esd machine 1 the states after an action (32-34) leave for an attack or at the end of the clip only.
        const bool attack_next=input.attack && !attack_was_open && canTransition(ActionClip::Attack);
        const bool guard=source && input.guard && canTransition(ActionClip::Guard) && !attack_next;
        const bool move=magnitude>0 && canTransition(ActionClip::Move) && !attack_next;
        if(evade || guard || (move && (!source || (!input.roll && !input.jump && !input.guard))))
            changeState(CharacterState::Idle);
    }
    if (state_ == CharacterState::Jumping && grounded_ && state_time_ > dt) changeState(CharacterState::Idle);  // landed
    since_run_ = state_ == CharacterState::Running ? 0.0f : since_run_ + dt;
    bool mobile = state_ != CharacterState::Rolling && state_ != CharacterState::Staggered &&
                  state_ != CharacterState::Dead && state_ != CharacterState::Jumping && state_ != CharacterState::Acting;
    const bool guard_wanted = input.guard && mobile && grounded_;
    if (mobile && recoil_ > 0) {  // a blocked hit: held in place, the guard stays up
        mobile = false;
        changeState(CharacterState::Idle);
    }
    if (mobile && dash_allowed && input.jump && grounded_ && since_run_ <= settings_.run_jump_window && jump_affordable && leap_bound_) {
        const EvadeClip& c = evade_clips_[kLeap];
        spendStamina(c.stamina_cost,true);
        regen_delay_ = 0.65f;
        roll_direction_ = magnitude > 0 ? normalize(wish) : forwardFromAngles(yaw_, 0);
        yaw_ = std::remainder(std::atan2(roll_direction_.x,roll_direction_.z)-c.direction-3.14159265f,6.2831853f);
        evade_clip_ = kLeap;
        motion_end_ = c.duration;
        changeState(CharacterState::Rolling);
        mobile = false;
    } else if (mobile && dash_allowed && input.jump && grounded_ && since_run_ <= settings_.run_jump_window && jump_affordable) {
        spendStamina(settings_.jump_cost);
        regen_delay_ = 0.65f;
        Vec3 dir = magnitude > 0 ? normalize(wish) : forwardFromAngles(yaw_, 0);
        jump_velocity_ = dir * settings_.run_speed;
        yaw_ = std::atan2(-dir.x, -dir.z);
        velocity_y_ = settings_.jump_speed;
        grounded_ = false;
        changeState(CharacterState::Jumping);
        mobile = false;
    }
    if (mobile && input.roll && grounded_ && roll_affordable) {
        // Original ESD permits this action above10 even when the full30 is not
        // available, and recognizes negative stamina. Preserve the full debit.
        spendStamina(roll_cost,source_evade!=nullptr);
        regen_delay_ = 0.65f;
        roll_direction_ = evade_direction;
        evade_clip_ = candidate_evade;
        if (evade_clip_>=0) {
            yaw_ = evade_yaw;
            const EvadeClip& c = evade_clips_[evade_clip_];
            const float total = c.distance[c.count - 1];
            int k = 0;
            while (k < c.count - 1 && c.distance[k] < 0.98f * total) k++;
            motion_end_ = c.duration * float(k) / float(c.count - 1);
        }
        changeState(CharacterState::Rolling);
        mobile = false;
    }
    Vec3 displacement;
    bool sprinting=false;
    if(guard_hit_clip_>=0) {
        const auto& clip=guard_hit_clips_[guard_hit_clip_];
        displacement=forwardFromAngles(guard_hit_yaw_,0)*
            (clipDistance(clip,guard_hit_time_)-clipDistance(clip,guard_hit_time_-dt))+
            push_way_*(push_.at(guard_hit_time_)-push_.at(guard_hit_time_-dt));
        yaw_=guard_hit_yaw_;
    } else if (state_ == CharacterState::Acting) {
        if(falling_phase_ && falling_phase_<3) {
            displacement=Vec3();yaw_=action_yaw_; // gravity/support still resolved by move() below
        } else {
        if (action_.track_lock_target && input.lock_on) {
            const Vec3 gap = input.lock_target - feet_;
            if (std::isfinite(gap.x) && std::isfinite(gap.z) &&
                gap.x * gap.x + gap.z * gap.z > 0.05f * 0.05f) {
                const float want = std::atan2(-gap.x, -gap.z);
                const float turn = std::remainder(want - action_yaw_, 6.2831853f);
                // Same bounded turn policy as normal lock-on locomotion. This is a
                // port policy, not a recovered native BowTurn angular-speed constant.
                action_yaw_ = std::remainder(action_yaw_ + std::fmax(-10 * dt, std::fmin(10 * dt, turn)), 6.2831853f);
            }
        }
        const Vec3 fwd = forwardFromAngles(action_yaw_, 0);
        const float t0 = state_time_ - dt;
        const float facing = action_.path ? std::remainder(action_yaw_ + clipSample(action_, action_.path->turn, state_time_), 6.2831853f)
                                          : action_yaw_;
        if (t0 < settings_.action_align_time) {
            // close the remaining gap to where the clip's motion would have the character now, and the
            // remaining turn, at an even rate over the rest of the alignment time
            const float k = std::fmin(1.0f, dt / std::fmax(1e-4f, settings_.action_align_time - t0));
            Vec3 gap = action_stand_ + fwd * actionDistance(state_time_) - feet_;
            if (action_.path) gap += actionAside(state_time_);
            gap.y = 0;
            displacement = gap * k;
            yaw_ = std::remainder(yaw_ + std::remainder(facing - yaw_, 6.2831853f) * k, 6.2831853f);
        } else {
            displacement = fwd * (actionDistance(state_time_) - actionDistance(t0));
            if (action_.path) displacement += actionAside(state_time_) - actionAside(t0);
            yaw_ = facing;
        }
        }
    } else if (state_==CharacterState::Staggered || state_==CharacterState::Dead) {
        const float t0=std::fmax(0.f,state_time_-dt);
        displacement=push_way_*(push_.at(state_time_)-push_.at(t0));
        if(reaction_bound_) {
            displacement+=forwardFromAngles(reaction_yaw_,0)*(clipDistance(reaction_,state_time_)-clipDistance(reaction_,t0));
            const float turn=std::remainder(reaction_yaw_-yaw_,6.2831853f);
            if(turn!=0)yaw_=std::remainder(yaw_+turn*std::fmin(1.f,dt/std::fmax(1e-4f,kReactionTurn-t0)),6.2831853f);
        }
    } else if (state_ == CharacterState::Jumping) {
        displacement = jump_velocity_ * dt;  // ballistic: the run's speed, gravity in move()
    } else if (state_ == CharacterState::Rolling) {
        if (evade_clip_ < 0) {
            displacement = roll_direction_ * (settings_.roll_speed * dt);
        } else {  // exactly the distance the clip covers in this step
            const EvadeClip& c = evade_clips_[evade_clip_];
            displacement = roll_direction_ * (evadeDistance(c, state_time_) - evadeDistance(c, state_time_ - dt));
        }
    } else if (mobile) {
        if(combat_.native_stamina) {
            if(sprint_recovery_<=0 && stamina_>0)exhausted_=false;
        } else if (!input.run || stamina_>=25)exhausted_=false;
        // a run carries on through short airborne moments (a step down, a bump, a ledge): only the
        // start of a run needs the ground
        bool sprint = sprint_allowed && input.run && magnitude > 0 && !exhausted_ && (combat_.native_stamina ? stamina_>0 : stamina_>=0) &&
                      (grounded_ || state_ == CharacterState::Running);
        const bool paying_sprint=sprint;
        if (sprint && !sourceLocomotion()) {
            if(combat_.native_stamina) {
                // Preserve the unbound port rate and its fractional carry.
                const float cost=settings_.sprint_cost_per_second*dt+sprint_debit_carry_;
                const float whole=std::trunc(cost);
                sprint_debit_carry_=cost-whole;
                spendStamina(std::fmin(whole,std::fmax(0.f,stamina_)));
            } else stamina_ = std::fmax(0.0f, stamina_ - settings_.sprint_cost_per_second * dt);
            regen_delay_ = 0.4f;
            if (stamina_ <= 0) {
                exhausted_ = true;
                sprint = false;
                if(combat_.native_stamina)
                    sprint_recovery_=std::fmax(0.f,combat_.sprint_exhaustion_seconds-dt);
            }
        }
        // A paid final tick must not also regenerate after crossing zero.
        sprinting=combat_.native_stamina?paying_sprint:sprint;
        // locked on, standing and walking turn to the target (the stick strafes); a run faces where it goes
        Vec3 to_target = input.lock_on ? input.lock_target - feet_ : Vec3();
        to_target.y = 0;
        const bool face_target = input.lock_on && !sprint && length(to_target) > 0.05f;
        float want = yaw_;
        if (face_target) want = std::atan2(-to_target.x, -to_target.z);
        else if (magnitude > 0) want = std::atan2(-wish.x, -wish.z);
        const float turn = std::remainder(want - yaw_, 6.2831853f);
        yaw_ = std::remainder(yaw_ + std::fmax(-10 * dt, std::fmin(10 * dt, turn)), 6.2831853f);
        strafing_ = face_target && magnitude > 0;
        if (strafing_) {
            const Vec3 f = forwardFromAngles(yaw_, 0), r = cross(f, Vec3(0, 1, 0));
            walk_local_ = normalize(Vec3(dot(wish, r), 0, dot(wish, f)));
        }
        float surface=1;   // surface_speed: the share of the flat distance
        if(settings_.surface_speed && grounded_ && magnitude>0 && grade_run_>1e-3f) {
            const float grade=std::fmin(grade_rise_/grade_run_,settings_.surface_grade_max);
            surface=1.0f/std::sqrt(1.0f+grade*grade);
        }
        if(sourceLocomotion() && magnitude>0) {
            // WalkAnim_Twist defaults: enter dash above .97+.01, retain at
            // .97-.01. SuperDash remains the existing run-button admission.
            dashing_=dash_allowed && (dashing_?magnitude>=dash_exit_:magnitude>dash_enter_);
            unsigned direction=0;
            if(strafing_) {
                if(std::fabs(walk_local_.x)>std::fabs(walk_local_.z))direction=walk_local_.x>0?3:2;
                else if(walk_local_.z<0)direction=1;
            }
            const unsigned clip=sprint && locomotion_count_==9?8:(dashing_?4:0)+direction;
            // on a slope the clip slows down with the distance, so the feet keep to the ground
            const float advance=dt*magnitude*(guard_wanted?combat_.guard_walk_scale:1.f)*surface;
            displacement=normalize(wish)*locomotionDisplacement(clip,advance);
        } else {
            const float walk = settings_.walk_speed * (guard_wanted ? combat_.guard_walk_scale : 1.0f);
            displacement = wish * ((sprint ? settings_.run_speed : walk) * dt) * surface;
        }
        changeState(magnitude > 0 ? (sprint ? CharacterState::Running : CharacterState::Moving) : CharacterState::Idle);
    }
    const Vec3 feet_before_move=feet_;
    const bool grounded_before_move=grounded_;
    const float gap_before_move=floor_gap_;
    move(displacement, dt, *world, input.bodies, input.body_count);
    const float gap_change=floor_gap_-gap_before_move;
    if(grounded_before_move && grounded_) {
        const float rise=feet_.y-feet_before_move.y+gap_change;   // of the floor under the centre
        const float dx=feet_.x-feet_before_move.x,dz=feet_.z-feet_before_move.z;
        const float walked=std::fmin(std::sqrt(dx*dx+dz*dz),std::sqrt(displacement.x*displacement.x+displacement.z*displacement.z));
        const float slope=kStepSlope*walked+.005f;   // what a ramp of this length climbs is no step; a shove is not walked
        if(std::fabs(rise)>slope)step_lift_-=rise>0?rise-slope:rise+slope;
    } else step_lift_-=gap_change;   // into the air, through it and out of it the body moves with the capsule
    step_lift_=std::fmax(-settings_.step_down,std::fmin(settings_.step_down,floor_gap_+step_lift_))-floor_gap_;
    if(mobile && grounded_before_move && grounded_) {
        // About a 0.25 s window at 60 Hz: one stair riser per tread averages into the grade.
        const float dx=feet_.x-feet_before_move.x,dz=feet_.z-feet_before_move.z;
        const float run=std::sqrt(dx*dx+dz*dz);
        if(run>1e-5f) {
            grade_rise_=grade_rise_*0.94f+std::fabs(feet_.y-feet_before_move.y);
            grade_run_=grade_run_*0.94f+run;
        }
    } else if(!grounded_) grade_rise_=grade_run_=0;
    // Source locomotion keeps its clock while pushing a wall or crossing a
    // zero-motion part of the root curve. Collision clips displacement, not pose.
    if (mobile && speed_ < 0.05f && !sourceLocomotion()) changeState(CharacterState::Idle);
    if(sourceLocomotion() && sprinting) {
        // Mirror the native predicate: pay only while the selected superDash
        // is active, after collision has determined the actual locomotion state.
        sprinting=state_==CharacterState::Running && locomotionKind()==3;
        if(sprinting) {
            const float elapsed=sprint_debit_carry_+dt;
            if(elapsed>=sprint_interval_) {
                spendStamina(std::fmin(1.f,std::fmax(0.f,stamina_)));
                sprint_debit_carry_=0; // native +1f0 reset; retained across run edges
            } else sprint_debit_carry_=elapsed;
            if(stamina_<=0) {
                exhausted_=true;
                sprint_recovery_=std::fmax(0.f,combat_.sprint_exhaustion_seconds-dt);
            }
        }
    }
    // the guard: held while standing or walking (also through a blocked hit's recoil); not running
    if ((guard_wanted || guard_hit_clip_>=0) && (state_ == CharacterState::Idle || state_ == CharacterState::Moving))
        guard_time_ = guard_time_ < 0.0f ? 0.0f : guard_time_ + dt;
    else
        guard_time_ = -1.0f;
    if(!combat_.native_stamina || !sprinting)regenerateStamina(dt,staminaPercent());
}

void CharacterController::carry(const Vec3& delta, float turn) {
    if (!ds::isFinite(delta) || !ds::isFinite(turn)) return;
    if (turn != 0) {
        yaw_ = std::remainder(yaw_ + turn, 6.2831853f);
        action_yaw_ = std::remainder(action_yaw_ + turn, 6.2831853f);
        move_yaw_ = std::remainder(move_yaw_ + turn, 6.2831853f);
    }
    feet_ += delta;
    fall_origin_y_ += delta.y;
}

}  // namespace ds::gameplay
