// Integration example: an external module that uses only the public engine API (CharacterWorld +
// AnimationSystem) to spawn a character, move, turn and scale it, and play arbitrary animations.
// It knows nothing about DSA1 data, the renderer or the GPU. Enabled in the app with demo_char=1;
// tests/engine runs the same code on the PC.
#pragma once

#include <cstdint>

#include "engine/anim/animation.h"
#include "engine/scene/character_world.h"

namespace ds {
namespace examples {

class CharacterDemo {
public:
    // Spawns `model_name` on a circle of `radius` metres around `center`. False if the model is missing.
    bool start(CharacterWorld* world, AnimationSystem* anim, const char* model_name, const Vec3& center,
               float radius = 1.5f, float scale = 1.25f, uint32_t seed = 1);
    // Moves along the circle facing the direction of travel; every `clip_seconds` plays a random clip
    // (looping, 0.3 s crossfade).
    void update(float dt);
    void stop();

    bool active() const { return world_ && world_->valid(handle_); }
    CharHandle handle() const { return handle_; }
    uint32_t clipChanges() const { return clip_changes_; }
    uint32_t currentClipId() const { return clip_id_; }
    float angle() const { return angle_; }

    float clip_seconds = 4.0f;
    float angular_speed = 0.6f;  // rad/s along the circle

private:
    void playRandomClip();

    CharacterWorld* world_ = nullptr;
    AnimationSystem* anim_ = nullptr;
    CharHandle handle_;
    Vec3 center_;
    float radius_ = 1.5f;
    float angle_ = 0.0f;
    float until_ = 0.0f;
    uint32_t rng_ = 1;
    uint32_t clip_changes_ = 0;
    uint32_t clip_id_ = 0;
};

}  // namespace examples
}  // namespace ds
