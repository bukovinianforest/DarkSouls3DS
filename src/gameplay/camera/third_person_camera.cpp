#include "third_person_camera.h"

#include <cmath>

#include "engine/core/finite.h"

namespace ds::gameplay {

namespace {
constexpr float kPi = 3.14159265f, kTwoPi = 6.2831853f;
constexpr float kMinPitch = -0.8f, kMaxPitch = 0.55f;

// Fraction of the remaining gap an exponential follow with this time constant closes in dt.
float smoothing(float dt, float time_constant) { return time_constant > 0 ? 1.0f - std::exp(-dt / time_constant) : 1.0f; }
float clampf(float v, float lo, float hi) { return std::fmax(lo, std::fmin(hi, v)); }
// The camera speed of the player is already in the axis, so it may be well above a full deflection of 1.
float orbitAxis(float v) { return ds::isFinite(v) ? clampf(v, -kMaxOrbitInput, kMaxOrbitInput) : 0.0f; }
}  // namespace

float ThirdPersonCamera::safeDistance(const Vec3& focus, const Vec3& dir, float distance, const WorldCollision* world, bool* ceiling) {
    *ceiling = false;
    if (!world || !world->valid() || distance < 1e-5f) return distance;
    const float r = settings_.probe_radius;
    Vec3 right = normalize(cross(dir, Vec3(0, 1, 0)));
    if (length(right) < 0.5f) right = Vec3(1, 0, 0);
    const Vec3 up = normalize(cross(right, dir)) * r;
    right = right * r;
    const Vec3 offsets[] = {Vec3(), right, -right, up, -up};
    float safe = distance;
    // A small ray bundle protects the near plane as well as the optical centre at wall edges.
    for (const Vec3& offset : offsets) {
        SurfaceHit hit;
        rays_++;
        if (world->raycast(focus + offset, dir, distance, &hit)) {
            const float candidate = std::fmax(0.0f, hit.distance - r);
            if (candidate < safe) {
                safe = candidate;
                *ceiling = hit.normal.y < -0.5f;
            }
        }
    }
    return safe;
}

void ThirdPersonCamera::aimAt(const Vec3& point) {
    Vec3 dir = point - pos_;
    float flat = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    if (length(dir) < 0.05f) { yaw_ = orbit_yaw_; pitch_ = orbit_pitch_; return; }
    yaw_ = std::atan2(-dir.x, -dir.z);
    pitch_ = std::atan2(dir.y, flat);
}

void ThirdPersonCamera::turnTowards(float yaw, float time_constant, float weight, float dt) {
    const float cap = settings_.max_turn_rate * dt;
    const float step = clampf(std::remainder(yaw - orbit_yaw_, kTwoPi) * smoothing(dt, time_constant) * weight, -cap, cap);
    orbit_yaw_ = std::remainder(orbit_yaw_ + step, kTwoPi);
}

// Focus, eye and view for this frame. dt = 0 (reset) places the eye without smoothing.
void ThirdPersonCamera::place(const Vec3& feet, float dt, bool lock_aim, const WorldCollision* world) {
    const Vec3 head = feet + Vec3(0, settings_.height, 0);
    focus_ += (head - focus_) * smoothing(dt, settings_.follow_smoothing);
    Vec3 lag = focus_ - head;
    float lag_len = length(lag);
    if (lag_len > settings_.max_lag) {
        focus_ = head + lag * (settings_.max_lag / lag_len);
        lag_len = settings_.max_lag;
    }
    const Vec3 dir = -forwardFromAngles(orbit_yaw_, orbit_pitch_);
    if (world) {  // the rays below: from the head to the focus and from there to the eye
        const Vec3 far_end = focus_ + dir * settings_.distance, around(settings_.probe_radius, settings_.probe_radius, settings_.probe_radius);
        world->prepare(vmin(vmin(head, focus_), far_end) - around, vmax(vmax(head, focus_), far_end) + around);
    }
    // The trailing focus cuts corners the character walked round: keep it on the head's side of a wall.
    if (lag_len > 0.02f && world && world->valid()) {
        const Vec3 d = (focus_ - head) * (1.0f / lag_len);
        SurfaceHit hit;
        rays_++;
        if (world->raycast(head, d, lag_len, &hit)) focus_ = head + d * std::fmax(0.0f, hit.distance - settings_.probe_radius);
    }
    bool ceiling;
    const float safe = safeDistance(focus_, dir, settings_.distance, world, &ceiling);
    // A wall pulls the eye in at once; once it is gone the eye goes back out gradually.
    distance_ = safe < distance_ ? safe : distance_ + (safe - distance_) * smoothing(dt, settings_.return_time);
    // Raising the eye to see over a nearby wall makes a ceiling collision worse.
    // Follow uses current clearance, not the slowly returning eye distance, so
    // that pitch correction stays released once the lower view is clear.
    // Keep lock-on's established pitch/aim response unchanged.
    const float pitch_distance = lock_aim ? distance_ : (ceiling ? settings_.distance : safe);
    squeeze_ = settings_.distance > 0 ? clampf(1.0f - pitch_distance / settings_.distance, 0.0f, 1.0f) : 0.0f;
    pos_ = focus_ + dir * distance_;
    Vec3 want;
    if (lock_aim && target_set_) {
        want = (target_ - focus_) * settings_.lock_look_blend;
        want.y = clampf(want.y, -settings_.lock_max_rise, settings_.lock_max_rise);
    }
    look_offset_ += (want - look_offset_) * smoothing(dt, settings_.follow_smoothing);
    aimAt(focus_ + look_offset_);
}

void ThirdPersonCamera::reset(const Vec3& feet, float yaw, const WorldCollision* world) {
    orbit_yaw_ = yaw;
    orbit_pitch_ = settings_.pitch;
    mode_ = CameraMode::Follow;
    target_set_ = recenter_ = manual_hold_ = was_moving_ = walked_ = false;
    walk_start_ = last_feet_ = feet;
    auto_time_ = squeeze_ = pitch_bias_ = 0;
    look_offset_ = Vec3();
    focus_ = feet + Vec3(0, settings_.height, 0);
    distance_ = settings_.distance;
    rays_ = 0;
    place(feet, 0.0f, false, world);
}

void ThirdPersonCamera::update(const Vec3& feet, const OrbitInput& input, float dt, const WorldCollision* world) {
    if (!(dt > 0) || !std::isfinite(dt)) return;
    rays_ = 0;
    const float turn = orbitAxis(input.turn), look = orbitAxis(input.look);
    orbit_yaw_ = std::remainder(orbit_yaw_ + turn * settings_.manual_turn_rate * dt, kTwoPi);
    orbit_pitch_ = clampf(orbit_pitch_ + look * settings_.manual_look_rate * dt, kMinPitch, kMaxPitch);
    place(feet, dt, false, world);
}

void ThirdPersonCamera::update(const CameraSubject& subject, const OrbitInput& input, float dt, const WorldCollision* world) {
    if (!(dt > 0) || !std::isfinite(dt)) return;
    rays_ = 0;
    const float turn = orbitAxis(input.turn), look = orbitAxis(input.look);
    pitch_bias_ = clampf(pitch_bias_ + look * settings_.manual_look_rate * dt, kMinPitch - settings_.pitch, kMaxPitch - settings_.pitch);
    // pitch: higher while locked on and while walls press the eye in (it then looks down over the head)
    const float pitch = (mode_ == CameraMode::LockOn ? settings_.lock_pitch : settings_.pitch) + pitch_bias_ -
                        settings_.close_pitch * squeeze_;
    orbit_pitch_ = clampf(orbit_pitch_ + (pitch - orbit_pitch_) * smoothing(dt, settings_.follow_smoothing), kMinPitch, kMaxPitch);
    // automatic turns wait until the character has walked (or stood) steadily for recenter_delay
    auto_time_ = subject.moving != was_moving_ || subject.hold ? 0.0f : auto_time_ + dt;
    // Turning on the spot is not a walk: the character has to get away from where the walk began, and a walk against a wall
    // turns nothing either.
    if (!subject.moving || !was_moving_) { walk_start_ = subject.feet; walked_ = false; }
    if (subject.moving && length(subject.feet - walk_start_) >= settings_.recenter_distance) walked_ = true;
    const bool advancing = walked_ && length(subject.feet - last_feet_) > 0.2f * dt;
    last_feet_ = subject.feet;
    was_moving_ = subject.moving;
    if (subject.moving) manual_hold_ = false;
    if (mode_ == CameraMode::LockOn && target_set_) target_ += (target_raw_ - target_) * smoothing(dt, settings_.follow_smoothing);
    if (turn != 0) {
        orbit_yaw_ = std::remainder(orbit_yaw_ + turn * settings_.manual_turn_rate * dt, kTwoPi);
        manual_hold_ = true;
        recenter_ = false;
        auto_time_ = 0;
    } else if (mode_ == CameraMode::LockOn && target_set_) {
        // look past the character at the target
        Vec3 d = target_ - subject.feet;
        d.y = 0;
        if (length(d) > settings_.lock_min_distance) turnTowards(std::atan2(-d.x, -d.z), settings_.follow_smoothing, 1.0f, dt);
    } else if (recenter_) {
        turnTowards(subject.yaw, settings_.follow_smoothing, 1.0f, dt);
        if (std::fabs(std::remainder(subject.yaw - orbit_yaw_, kTwoPi)) < 0.02f) recenter_ = false;
    } else if (!subject.hold && !manual_hold_ &&
               ((advancing && auto_time_ >= settings_.recenter_delay) || (!subject.moving && distance_ < settings_.height))) {
        // behind the character; walking towards the camera turns it less and less (none past back_angle)
        const float off = std::fabs(std::remainder(subject.yaw - orbit_yaw_, kTwoPi));
        float weight = 1.0f;
        if (subject.moving && off > 0.5f * kPi)
            weight = clampf((settings_.back_angle - off) / std::fmax(1e-3f, settings_.back_angle - 0.5f * kPi), 0.0f, 1.0f);
        // A standing character turns the camera only when walls press the eye closer
        // than the character's height: the view would otherwise stay inside their
        // back. Reuse the capped recenter response to leave that angle;
        // manual orbit, committed actions and lock-on keep their own branches.
        const float align = distance_ < settings_.height ? std::fmin(settings_.align_time, settings_.follow_smoothing)
                                                       : settings_.align_time;
        turnTowards(subject.yaw, align, weight, dt);
    }
    place(subject.feet, dt, mode_ == CameraMode::LockOn, world);
}

void ThirdPersonCamera::recenter() {
    if (mode_ == CameraMode::Follow) {
        recenter_ = true;
        manual_hold_ = false;
    }
}

void ThirdPersonCamera::setLockTarget(const Vec3& point) {
    if (mode_ != CameraMode::LockOn || !target_set_) target_ = point;  // no smoothing from a stale point
    target_raw_ = point;
    target_set_ = true;
    mode_ = CameraMode::LockOn;
    recenter_ = false;
}

void ThirdPersonCamera::clearLockTarget() {
    if (mode_ != CameraMode::LockOn) return;
    mode_ = CameraMode::Follow;  // the aim drifts back to the focus; the yaw stays until the next automatic turn
    auto_time_ = 0;
}

void ThirdPersonCamera::translate(const Vec3& delta) {
    if (!ds::isFinite(delta)) return;
    pos_ += delta;
    focus_ += delta;
}

}  // namespace ds::gameplay
