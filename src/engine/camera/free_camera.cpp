#include "free_camera.h"

#include <cmath>

namespace ds {

namespace {
constexpr float kTurnRate = 1.8f;      // rad/s
constexpr float kPitchLimit = 1.45f;
constexpr float kGravity = 18.0f;
constexpr float kMinSpeed = 0.5f, kMaxSpeed = 40.0f;
}  // namespace

void FreeCamera::setStart(const Vec3& pos, float yaw) {
    start_pos_ = pos;
    start_yaw_ = yaw;
    pos_ = pos;
    yaw_ = yaw;
    pitch_ = 0;
    vel_y_ = 0;
}

void FreeCamera::teleport(const Vec3& pos, float yaw, float pitch) {
    pos_ = pos;
    yaw_ = yaw;
    pitch_ = pitch;
    vel_y_ = 0;
}

void FreeCamera::update(const CameraInput& in, float dt, const CollisionWorld* world) {
    if (in.reset) {
        setStart(start_pos_, start_yaw_);
        return;
    }
    if (in.toggle_walk && world && world->valid()) {
        mode_ = mode_ == Mode::Fly ? Mode::Walk : Mode::Fly;
        vel_y_ = 0;
    }
    if (in.speed_up) speed_ = std::fmin(speed_ * 1.5f, kMaxSpeed);
    if (in.speed_down) speed_ = std::fmax(speed_ / 1.5f, kMinSpeed);

    yaw_ += in.turn * kTurnRate * dt;
    if (yaw_ > 3.14159265f) yaw_ -= 6.2831853f;
    if (yaw_ < -3.14159265f) yaw_ += 6.2831853f;
    pitch_ += in.look * kTurnRate * 0.7f * dt;
    pitch_ = std::fmax(-kPitchLimit, std::fmin(kPitchLimit, pitch_));

    Vec3 fwd = mode_ == Mode::Fly ? forwardFromAngles(yaw_, pitch_) : forwardFromAngles(yaw_, 0);
    Vec3 right = normalize(cross(forwardFromAngles(yaw_, 0), Vec3(0, 1, 0)));
    Vec3 wish = fwd * in.move_z + right * in.move_x;
    if (mode_ == Mode::Fly) {
        pos_ += (wish + Vec3(0, in.rise, 0)) * (speed_ * dt);
        grounded_ = false;
    } else {
        walk(wish, dt, world);
    }
}

void FreeCamera::walk(const Vec3& wish, float dt, const CollisionWorld* world) {
    // Body sphere centre sits one radius above the step height so small ledges are climbed by the
    // ground probe instead of blocking the sphere.
    float walk_speed = std::fmin(speed_, 6.0f);
    Vec3 feet = pos_ - Vec3(0, kEyeHeight, 0);
    Vec3 body = feet + Vec3(0, kStepHeight + kRadius, 0);
    body += Vec3(wish.x, 0, wish.z) * (walk_speed * dt);
    world->resolveSphere(&body, kRadius, 4, nullptr);
    feet = body - Vec3(0, kStepHeight + kRadius, 0);

    vel_y_ -= kGravity * dt;
    float fall = -vel_y_ * dt;
    RayHit hit;
    Vec3 probe = feet + Vec3(0, kStepHeight, 0);
    bool has_ground = world->raycastDown(probe, kStepHeight + std::fmax(fall, 0.0f) + 0.05f, &hit) &&
                      hit.normal.y > 0.5f;
    if (has_ground && vel_y_ <= 0) {
        feet.y = hit.point.y;
        vel_y_ = 0;
        grounded_ = true;
    } else {
        feet.y -= fall;
        grounded_ = false;
    }
    pos_ = feet + Vec3(0, kEyeHeight, 0);
}

}  // namespace ds
