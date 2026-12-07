// Debug free camera with an optional walk mode that uses the map collision (eye-height capsule
// approximated by a sphere + ground probe) to check walkable surfaces, stairs and height changes.
#pragma once

#include "../collision/collision_world.h"
#include "../math3d.h"

namespace ds {

struct CameraInput {
    float move_x = 0, move_z = 0;   // circle pad, [-1, 1]; +z = forward
    float turn = 0;                 // [-1, 1], +1 turns left
    float look = 0;                 // [-1, 1], +1 looks up
    float rise = 0;                 // [-1, 1], +1 moves up (fly mode)
    bool speed_up = false, speed_down = false;
    bool reset = false;
    bool toggle_walk = false;
};

class FreeCamera {
public:
    enum class Mode { Fly, Walk };

    void setStart(const Vec3& pos, float yaw);
    void teleport(const Vec3& pos, float yaw, float pitch);
    void update(const CameraInput& in, float dt, const CollisionWorld* world);

    Vec3 position() const { return pos_; }
    float yaw() const { return yaw_; }
    float pitch() const { return pitch_; }
    float speed() const { return speed_; }
    Mode mode() const { return mode_; }
    bool grounded() const { return grounded_; }

    static constexpr float kEyeHeight = 1.6f;
    static constexpr float kRadius = 0.35f;
    static constexpr float kStepHeight = 0.45f;

private:
    void walk(const Vec3& wish, float dt, const CollisionWorld* world);

    Vec3 pos_;
    Vec3 start_pos_;
    float yaw_ = 0, pitch_ = 0, start_yaw_ = 0;
    float speed_ = 4.0f;            // metres per second
    float vel_y_ = 0;
    bool grounded_ = false;
    Mode mode_ = Mode::Fly;
};

}  // namespace ds
