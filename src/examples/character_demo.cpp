#include "character_demo.h"

#include <cmath>

namespace ds {
namespace examples {

bool CharacterDemo::start(CharacterWorld* world, AnimationSystem* anim, const char* model_name, const Vec3& center,
                          float radius, float scale, uint32_t seed) {
    stop();
    int model = world ? world->findModel(model_name) : -1;
    if (model < 0 || !anim) return false;
    world_ = world;
    anim_ = anim;
    center_ = center;
    radius_ = radius;
    angle_ = 0.0f;
    rng_ = seed ? seed : 1;
    CharTransform t;
    t.position = center + Vec3(radius, 0, 0);
    t.scale = scale;
    handle_ = world->create(model, t);
    if (!handle_) return false;
    world->setName(handle_, "demo");
    world->setDisplayMask(handle_, 0x80000000u);  // base body only, no optional parts (weapons)
    anim->setForcedLod(world->animation(handle_), 0);  // the example's character always animates at full rate
    update(0.0f);
    playRandomClip();
    return true;
}

void CharacterDemo::stop() {
    if (world_) world_->destroy(handle_);
    handle_ = CharHandle();
    world_ = nullptr;
    anim_ = nullptr;
    clip_changes_ = 0;
}

void CharacterDemo::playRandomClip() {
    AnimHandle a = world_->animation(handle_);
    int model = anim_->modelOf(a);
    uint32_t clips = anim_->clipCount(model);
    if (!clips) return;
    rng_ = rng_ * 1664525u + 1013904223u;
    int clip = int((rng_ >> 8) % clips);
    AnimPlayParams p;
    p.loop = AnimLoop::Loop;
    p.fade = 0.3f;
    if (anim_->play(a, clip, p)) {
        AnimClipInfo info;
        anim_->clipInfo(model, clip, &info);
        clip_id_ = info.id;
        clip_changes_++;
    }
    until_ = clip_seconds;
}

void CharacterDemo::update(float dt) {
    if (!active()) return;
    angle_ += angular_speed * dt;
    if (angle_ > 6.2831853f) angle_ -= 6.2831853f;
    float c = std::cos(angle_), s = std::sin(angle_);
    world_->setPosition(handle_, center_ + Vec3(radius_ * c, 0, -radius_ * s));
    // Travel direction of the counter-clockwise circle seen from above is (-sin, 0, -cos). With the
    // instance yaw convention (rotation about +Y, model forward = +Z) that heading is yaw = angle + pi.
    world_->setYaw(handle_, angle_ + 3.14159265f);
    if (dt > 0 && (until_ -= dt) <= 0) playRandomClip();
}

}  // namespace examples
}  // namespace ds
