#pragma once

#include <cstdint>

#include "../core/world_collision.h"

namespace ds::gameplay {

// Every tunable of the game camera, in one place (the app keeps one instance; tests change copies).
struct CameraSettings {
    float distance = 3.2f;            // m from the focus to the eye when nothing is in the way
    float height = 1.5f;              // focus above the feet
    float pitch = -0.12f;             // default orbit pitch (radians; negative puts the eye above the focus)
    float lock_pitch = -0.32f;        // orbit pitch while locked on: the target shows above the character's head
    float close_pitch = 0.45f;        // rad added downwards when walls press the eye fully in (looks over the head)
    float follow_smoothing = 0.2f;    // s: time constant of the focus following the feet, of turns
                                      // towards a lock-on target and of a recentre
    float recenter_delay = 0.3f;      // s of steady walking before automatic turns start
    float recenter_distance = 1.0f;   // m from where the walk began before they start: turning on the spot is no walk
    float max_turn_rate = 4.18879f;   // rad/s (240 deg/s): cap of every automatic turn
    float align_time = 1.2f;          // s: time constant of the automatic turn behind the character
    float back_angle = 2.62f;         // rad (150 deg): walking this far from the view direction (towards
                                      // the camera) turns the camera no more; from 90 deg it fades out
    float manual_turn_rate = 1.8f;    // rad/s of the orbit buttons
    float manual_look_rate = 1.2f;    // rad/s of OrbitInput::look
    float probe_radius = 0.18f;       // spread of the ray bundle and the gap kept from walls
    float return_time = 0.35f;        // s: time constant of the way back to `distance` once a wall is gone
    float max_lag = 1.0f;             // m the smoothed focus may trail the feet
    float lock_look_blend = 0.5f;     // lock-on: the view aims this far from the focus towards the target
    float lock_max_rise = 1.5f;       // m: cap of that aim point's height above or below the focus
    float lock_min_distance = 0.6f;   // m: closer (horizontally) than this the target no longer turns the camera
};

constexpr float kMaxOrbitInput = 12.0f;  // above the greatest camera speed of the System page (ui_types.h)
struct OrbitInput {
    float turn = 0;   // +1: the orbit buttons or a full stick turn left at manual_turn_rate, -1 right; the camera speed
                      // of the player multiplies it, up to kMaxOrbitInput
    float look = 0;   // pitch (manual orbit only)
};

// What the automatic follow reads from the character each frame.
struct CameraSubject {
    Vec3 feet;
    float yaw = 0;        // the character's facing (CharacterController::yaw)
    bool moving = false;  // walking, running or climbing
    bool hold = false;    // evading, acting (attacks, doors), jumping, staggered, dead: no automatic turn
};

enum class CameraMode : uint8_t { Follow, LockOn };

// The game camera: orbits the character at `distance`, aims at the focus above its feet, and comes
// closer when a wall is between them (a bundle of five rays from the focus; never through geometry).
// Follow mode turns behind the character on its own: behind the walking direction after
// recenter_delay and recenter_distance (not when walking towards the camera), never while it stands or turns on the
// spot (unless walls press the eye into its back) nor during evades, actions or jumps. LockOn mode (setLockTarget) turns to look past the character at
// the target and aims between the two, from higher up (lock_pitch) so that the target shows above the
// character's head. While walls press the eye in, it also rises to look down over the head
// (close_pitch). Follow mode releases that lift under a ceiling and uses the
// capped recenter response when a cramped view would otherwise linger inside the
// character; manual orbit and action holds still take precedence. All smoothing
// is exponential in dt (frame rate independent).
class ThirdPersonCamera {
public:
    void setSettings(const CameraSettings& s) { settings_ = s; }
    const CameraSettings& settings() const { return settings_; }

    void reset(const Vec3& feet, float yaw, const WorldCollision* world);
    // Manual orbit only (no automatic turns, no lock-on aim).
    void update(const Vec3& feet, const OrbitInput& input, float dt, const WorldCollision* world);
    // Automatic follow, or the lock-on view while a lock target is set. The orbit buttons still turn the
    // camera; then automatic turns wait for the character to move again.
    void update(const CameraSubject& subject, const OrbitInput& input, float dt, const WorldCollision* world);

    void recenter();                         // turn behind the character's facing (Follow mode)
    void setLockTarget(const Vec3& point);   // a point to keep in view (the target's chest); call every frame
    void clearLockTarget();                  // back to Follow (no jump: the camera stays where it is)
    CameraMode mode() const { return mode_; }
    bool recentering() const { return recenter_; }

    // The followed character was carried by `delta` (a moving platform): move the eye and the focus with it
    // so the follow smoothing sees no jump. Non-finite input is ignored.
    void translate(const Vec3& delta);
    Vec3 position() const { return pos_; }
    float yaw() const { return yaw_; }        // view
    float pitch() const { return pitch_; }
    float orbitYaw() const { return orbit_yaw_; }  // horizontal direction from the eye to the focus
    Vec3 focus() const { return focus_; }
    Vec3 lookPoint() const { return focus_ + look_offset_; }
    float collisionDistance() const { return distance_; }  // eye to focus now (shorter while walls press in)
    float orbitPitch() const { return orbit_pitch_; }
    uint32_t raysLastUpdate() const { return rays_; }

private:
    float safeDistance(const Vec3& focus, const Vec3& dir, float distance, const WorldCollision* world, bool* ceiling);
    void place(const Vec3& feet, float dt, bool lock_aim, const WorldCollision* world);
    void turnTowards(float yaw, float time_constant, float weight, float dt);
    void aimAt(const Vec3& point);
    CameraSettings settings_;
    CameraMode mode_ = CameraMode::Follow;
    Vec3 pos_, focus_, look_offset_;
    Vec3 target_, target_raw_;  // lock target point: smoothed, as last set
    float yaw_ = 0;
    float pitch_ = -0.12f;
    float orbit_yaw_ = 0;
    float orbit_pitch_ = -0.12f;
    float distance_ = 3.2f;
    float squeeze_ = 0;         // 1 - distance_ / settings_.distance after the last update
    float pitch_bias_ = 0;      // OrbitInput::look in the automatic update
    float auto_time_ = 0;       // seconds the character has walked (or stood) without a pause
    Vec3 walk_start_, last_feet_;
    bool was_moving_ = false;
    bool walked_ = false;       // this walk has led recenter_distance away from its start
    bool manual_hold_ = false;  // orbit buttons used: no automatic turns until the character moves
    bool recenter_ = false;
    bool target_set_ = false;   // target_ holds a smoothed target point
    uint32_t rays_ = 0;
};

}  // namespace ds::gameplay
