#pragma once
#include <cstdio>
#include <cstdint>
#include "../character/character_controller.h"

namespace ds::gameplay {
struct GameplayFrame {
    uint32_t frame = 0;
    float frame_ms = 0, controller_ms = 0, camera_ms = 0, collision_ms = 0, animation_ms = 0;
    int steps = 0;
    float dropped_ms = 0;
    // camera: 0 FOLLOW / 1 LOCK_ON, lock-on target (-1: none) and its distance, the yaw the camera still
    // has to turn (degrees, to behind the character or towards the target), eye-to-focus distance,
    // rays of the camera and the lock this frame, why the last lock ended
    int camera_mode = 0, target = -1;
    float target_distance = 0, camera_yaw_diff = 0, camera_distance = 0;
    uint32_t camera_rays = 0;
    const char* lock_loss = "none";
    // combat: the last hit on the player this frame (HitResult, -1: none) and the NPCs swinging near it
    int hit = -1, attackers = 0;
};

// Optional separate CSV so engine benchmark readers and FrameSample stay compatible.
class GameplayTrace {
public:
    ~GameplayTrace() { stop(); }
    bool start(const char* path);
    void stop();
    bool enabled() const { return file_ != nullptr && enabled_; }
    void setEnabled(bool enabled) { if (file_) enabled_ = enabled; }
    void record(const GameplayFrame& frame, const CharacterController& player, bool paused);
    bool active() const { return file_ != nullptr; }
    bool failed() const { return failed_; }
private:
    FILE* file_ = nullptr;
    char* buffer_ = nullptr;
    bool failed_ = false;
    bool queued_ = false;
    bool enabled_ = false;
};
}  // namespace ds::gameplay
