#pragma once

#include <cmath>

#include "character_controller.h"

namespace ds::gameplay {

// Original clips selected from the local HKX data. The renderer/decoder remains engine-owned.
struct AnimationRequest {
    uint32_t id = 0;
    float time = 0;
    bool normalized = false;  // for single actions: time is [0,1], scale by clip duration
};

// A clip layered over part of the skeleton (the app's bone mask), blended over the base by `weight`.
struct LayerRequest {
    uint32_t id = 0;     // 0 = no layer
    float time = 0;      // seconds (the clip loops), or [0,1] when normalized
    float weight = 0;
    bool normalized = false;
};

// Clip ids the state machine requests. Defaults: the Hollow (c2500), which the player model c0000
// shares for locomotion; c0000 also has jump clips.
struct AnimationClips {
    uint32_t idle = 0, walk = 200, run = 500, evade = 701, stagger = 2000, death = 9000;
    // walking locked on (CharacterController::strafing): back, left and right steps; 0 = the walk clip
    uint32_t walk_back = 0, walk_left = 0, walk_right = 0;
    // jump: take-off played over jump_start_seconds, then the air clip (looping) until touch-down, then
    // the first land_portion of the landing clip over land_seconds (unless the character evades); with
    // jump_start 0 a run-cycle frame with the legs apart is held in the air (the Hollow has no jump)
    uint32_t jump_start = 0, jump_air = 0, jump_land = 0;
    float jump_start_seconds = 0.45f, land_seconds = 0.3f, land_portion = 0.55f;
    // guard (upper-body layer while CharacterController::guarding): `guard_start` brings the shield up
    // over guard_start_seconds (its length; 0 = none), then `guard` holds it (looping); the layer fades
    // in over guard_fade_in and, once the guard drops, out over guard_fade_out on the last pose. guard 0 =
    // no layer. guard_break: the reaction to a broken guard (0 = the stagger clip). Reactions and the
    // death play over the controller's CombatSettings times.
    uint32_t guard_start = 0, guard = 0, guard_break = 0;
    uint32_t guard_hit = 0;
    float guard_hit_seconds = 0;
    float guard_start_seconds = 0.5f, guard_fade_in = 0.1f, guard_fade_out = 0.2f;
};

class AnimationState {
public:
    void reset() {
        const AnimationClips clips = clips_;
        *this = AnimationState();
        clips_ = clips;
    }
    void setClips(const AnimationClips& clips) { clips_ = clips; }
    const AnimationClips& clips() const { return clips_; }
    void update(const CharacterController& player, float dt) {
        updateGuard(player, dt);
        CharacterState next = player.state();
        if (next != state_) {
            const bool landed = state_ == CharacterState::Jumping && clips_.jump_land &&
                                (next == CharacterState::Idle || next == CharacterState::Moving || next == CharacterState::Running);
            landing_ = landed ? 0.0f : -1.0f;
            state_ = next;
            loop_time_ = 0;
        } else {
            loop_time_ += dt;
            if (landing_ >= 0) landing_ += dt;
        }
        if (landing_ >= 0 && landing_ < clips_.land_seconds) {
            request_ = {clips_.jump_land, landing_ / clips_.land_seconds * clips_.land_portion, true};
            return;
        }
        landing_ = -1.0f;
        request_ = {};
        if(player.guardHitClipId() && player.guardHitDuration()>0 &&
           state_!=CharacterState::Dead && state_!=CharacterState::Staggered) {
            request_={player.guardHitClipId(),player.guardHitTime()/player.guardHitDuration(),true};
            layer_={};return; // ESD GeneralAnim/layer4 and SwitchMotion0, including the legs
        }
        switch (state_) {
            case CharacterState::Idle: request_ = {clips_.idle, loop_time_, false}; break;
            case CharacterState::Moving:
                request_ = player.locomotionClipId()?AnimationRequest{player.locomotionClipId(),player.locomotionTime(),false}:
                           AnimationRequest{walkClip(player), loop_time_ * 1.5f, false}; break;
            case CharacterState::Running:
                request_ = player.locomotionClipId()?AnimationRequest{player.locomotionClipId(),player.locomotionTime(),false}:
                           AnimationRequest{clips_.run, loop_time_ * 1.3f, false}; break;
            // With evade clips from the app the controller picks one and drives the timing.
            case CharacterState::Rolling:
                request_ = {player.evadeClipId() ? player.evadeClipId() : clips_.evade, player.evadeClipTime(), true}; break;
            case CharacterState::Staggered: {
                if(player.reactionBound()){request_={player.reactionClipId(),player.reactionClipTime(),true};break;}
                const bool broken = player.lastHit() == HitResult::GuardBroken && clips_.guard_break;
                request_ = {broken ? clips_.guard_break : clips_.stagger, player.stateTime() / player.reactionTime(), true};
                break;
            }
            case CharacterState::Dead:
                if(player.reactionBound()){request_={player.reactionClipId(),player.reactionClipTime(),true};break;}
                // The clip of this death is still on its way from the card: the flinch, held where the body is off balance.
                if(player.reactionClipId()) {
                    request_={clips_.stagger,std::fmin(.4f,player.stateTime()/player.combatSettings().stagger_time),true};break;
                }
                request_ = {clips_.death, player.stateTime() / player.combatSettings().death_time, true}; break;
            case CharacterState::Jumping: {
                const float t = player.stateTime();
                if (!clips_.jump_start) request_ = {clips_.run, 0.25f, true};
                else if (t < clips_.jump_start_seconds || !clips_.jump_air) request_ = {clips_.jump_start, t / clips_.jump_start_seconds, true};
                else request_ = {clips_.jump_air, t - clips_.jump_start_seconds, false};
                break;
            }
            case CharacterState::Acting: request_ = {player.actionClipId(), player.actionClipTime(), true}; break;
            case CharacterState::Climbing: request_ = {player.climbClipId(), player.climbClipTime(), true}; break;
        }
    }
    AnimationRequest request() const { return request_; }
    LayerRequest layer() const { return layer_; }

private:
    void updateGuard(const CharacterController& player, float dt) {
        layer_ = {};
        if (!clips_.guard) return;
        if(player.state()==CharacterState::Staggered || player.state()==CharacterState::Dead ||
           player.state()==CharacterState::Acting || player.state()==CharacterState::Rolling) {
            // An interrupted shield pose must not cover a hit/death, attack or evade.
            guard_weight_=0;guard_pose_={};guard_hit_time_=-1;
            guard_hit_serial_=player.blockedHitSerial();return;
        }
        if(player.blockedHitSerial()!=guard_hit_serial_) {
            guard_hit_serial_=player.blockedHitSerial();
            guard_hit_time_=!player.sourceGuardReactions() && player.recoiling() && clips_.guard_hit && clips_.guard_hit_seconds>0 ? 0 : -1;
        } else if(guard_hit_time_>=0)guard_hit_time_+=dt;
        if(guard_hit_time_>=clips_.guard_hit_seconds)guard_hit_time_=-1;
        if(guard_hit_time_>=0)guard_pose_={clips_.guard_hit,guard_hit_time_,0,false};
        if (player.guarding()) {
            const float t = player.guardTime();
            const bool starting = clips_.guard_start && clips_.guard_start_seconds > 0;
            if(guard_hit_time_<0) {
                if (starting && t < clips_.guard_start_seconds)
                    guard_pose_ = {clips_.guard_start, t / clips_.guard_start_seconds, 0, true};
                else
                    guard_pose_ = {clips_.guard, starting ? t - clips_.guard_start_seconds : t, 0, false};
            }
            guard_weight_ += clips_.guard_fade_in > 0 ? dt / clips_.guard_fade_in : 1.0f;
        } else {
            guard_weight_ -= clips_.guard_fade_out > 0 ? dt / clips_.guard_fade_out : 1.0f;
        }
        guard_weight_ = guard_weight_ < 0 ? 0 : (guard_weight_ > 1 ? 1 : guard_weight_);
        if (guard_weight_ > 0 && guard_pose_.id) {
            layer_ = guard_pose_;
            layer_.weight = guard_weight_;
        }
    }
    // The walk clip whose direction is nearest the strafe direction (each covers a 90 degree sector).
    uint32_t walkClip(const CharacterController& player) const {
        if (!player.strafing()) return clips_.walk;
        const Vec3 d = player.walkDirection();
        uint32_t id = clips_.walk;
        if (std::fabs(d.x) > std::fabs(d.z)) id = d.x > 0 ? clips_.walk_right : clips_.walk_left;
        else if (d.z < 0) id = clips_.walk_back;
        return id ? id : clips_.walk;
    }
    AnimationClips clips_;
    CharacterState state_ = CharacterState::Idle;
    float loop_time_ = 0;
    float landing_ = -1.0f;  // seconds since touch-down while the landing clip plays, else -1
    float guard_weight_ = 0;
    LayerRequest guard_pose_;  // the guard's clip and time while it is up, held while it fades out
    uint32_t guard_hit_serial_=0;
    float guard_hit_time_=-1;
    AnimationRequest request_;
    LayerRequest layer_;
};

}  // namespace ds::gameplay
