// Character instances: placed copies of character models with a transform, visibility and their
// own animation instance. Platform independent; external code works only with handles, the
// renderer side gets world matrices and skin matrices through buildDrawList().
//
//   CharacterWorld world;  world.init(&anim);
//   int model = world.addModel(&character_data, "c2500");
//   CharHandle h = world.create(model, CharTransform{pos, quatFromYaw(yaw), 1.0f});
//   world.setPosition(h, p);  anim.play(world.animation(h), clip);
//   per frame: world.updateVisibility(view) -> anim.update(dt) -> anim.evaluate() -> buildDrawList()
#pragma once

#include <cstdint>

#include "../anim/animation.h"
#include "../core/handle.h"
#include "../math3d.h"

namespace ds {

// Generational handle (core/handle.h): stale after destroy(), 0 = invalid.
using CharHandle = SlotHandle<struct CharHandleTag>;

struct CharTransform {
    Vec3 position = Vec3(0, 0, 0);
    float rotation[4] = {0, 0, 0, 1};  // unit quaternion x, y, z, w (runtime space, Y up)
    float scale = 1.0f;                 // uniform, > 0
};

// Rotation about +Y by `yaw` radians (the convention of MSB instances and dsf::CharInstance::yaw).
void quatFromYaw(float yaw, float out[4]);
// World matrix of a transform: translate * rotate * scale.
Mat34 transformMatrix(const CharTransform& t);

struct CharView {
    Vec3 eye = Vec3(0, 0, 0);
    Frustum frustum;
    float draw_distance = 80.0f;
    float px_per_unit = 400.0f;      // projected height of 1 m at 1 m distance, in pixels
    bool use_draw_groups = false;
    uint32_t draw_groups[4] = {};    // camera's collision display groups (original MSB visibility)
};

struct CharDrawItem {
    int model;
    Mat34 world;
    const Mat34* skin;   // valid until the next AnimationSystem::evaluate()
    uint32_t disp_mask;  // optional parts (NpcParam modelDispMask | 0x80000000), 0 = all parts
    float distance;
    AnimHandle anim;     // what it plays
};

class CharacterWorld {
public:
    CharacterWorld() = default;
    ~CharacterWorld() { shutdown(); }
    CharacterWorld(const CharacterWorld&) = delete;
    CharacterWorld& operator=(const CharacterWorld&) = delete;

    // `anim` must outlive the world; models and instances are registered there too.
    bool init(AnimationSystem* anim, uint32_t max_instances = 64, uint32_t max_models = 8);
    void shutdown();
    bool initialized() const { return slots_ != nullptr; }

    // Models: `data` (loaded by the caller) must stay loaded until removeModel()/shutdown().
    int addModel(const CharacterData* data, const char* name);
    void removeModel(int model);  // destroys the model's instances (handles become stale)
    int findModel(const char* name) const;
    bool modelValid(int model) const;
    int animationModel(int model) const;  // model id inside the AnimationSystem
    const CharacterData* modelData(int model) const;  // as passed to addModel, nullptr if invalid

    CharHandle create(int model, const CharTransform& t = CharTransform());
    void destroy(CharHandle h);
    bool valid(CharHandle h) const;
    uint32_t count() const { return live_; }
    uint32_t memoryBytes() const; // own registry only; excludes borrowed models and animation poses
    // Iteration helper: handle of the i-th slot (invalid handle for empty slots), i < capacity().
    CharHandle handleAt(uint32_t i) const;
    uint32_t capacity() const { return max_instances_; }

    bool setTransform(CharHandle h, const CharTransform& t);
    bool getTransform(CharHandle h, CharTransform* out) const;
    // The transform in place (null for an invalid handle), good until the instance is destroyed: loops over every
    // character read it here instead of copying it out.
    const CharTransform* transform(CharHandle h) const {
        const Instance* in = get(h);
        return in ? &in->xf : nullptr;
    }
    bool setPosition(CharHandle h, const Vec3& p);
    bool setRotation(CharHandle h, const float q[4]);  // normalised internally; zero/NaN rejected
    bool setYaw(CharHandle h, float yaw);
    bool setScale(CharHandle h, float s);              // finite and > 0
    bool setVisible(CharHandle h, bool visible);       // false: never drawn, pose not sampled
    bool setDisplayMask(CharHandle h, uint32_t mask);
    uint32_t displayMask(CharHandle h) const;  // as set (0 for an invalid handle)
    // Optional externally sampled cinematic skin matrices. The caller owns the buffer; it must
    // remain valid until cleared or the instance is destroyed. This does not alter its AnimSystem.
    bool setExternalSkinMatrices(CharHandle h, const Mat34* skin, uint32_t bone_count);
    bool setDrawGroups(CharHandle h, const uint32_t groups[4]);  // all zero = visible from everywhere
    bool setOccluded(CharHandle h, bool occluded);  // the caller knows the camera cannot see it: not drawn, still `visible`
    bool setName(CharHandle h, const char* name);

    int model(CharHandle h) const;
    AnimHandle animation(CharHandle h) const {  // control playback through the AnimationSystem
        const Instance* in = get(h);
        return in ? in->anim : AnimHandle();
    }
    // The character an animation instance belongs to, as events name it; invalid when it is nobody's here.
    CharHandle ofAnimation(AnimHandle a) const {
        CharHandle h;
        h.id = anim_ ? anim_->owner(a) : 0;
        return h;
    }
    // A number of the caller's for the character, -1 until set.
    void setTag(CharHandle h, int tag) {
        if (Instance* in = get(h)) in->tag = int16_t(tag);
    }
    int tag(CharHandle h) const {
        const Instance* in = get(h);
        return in ? in->tag : -1;
    }
    bool visible(CharHandle h) const {          // user flag
        const Instance* in = get(h);
        return in && in->user_visible;
    }
    bool onScreen(CharHandle h) const {         // result of the last updateVisibility()
        const Instance* in = get(h);
        return in && in->on_screen;
    }
    float distance(CharHandle h) const {        // to the eye at the last updateVisibility()
        const Instance* in = get(h);
        return in ? in->distance : 0.0f;
    }
    const char* name(CharHandle h) const;      // "" if none
    bool worldBounds(CharHandle h, float mn[3], float mx[3]) const;  // AABB of the bounding sphere
    // World transform of a bone in the last sampled pose (see AnimationSystem::boneModelTransform).
    bool boneWorldTransform(CharHandle h, int bone, Mat34* out) const;

    // Culls every instance (user flag, draw groups, distance, frustum) and feeds the animation LOD.
    uint32_t updateVisibility(const CharView& view);
    // On-screen instances whose pose has been sampled, in slot order.
    uint32_t buildDrawList(CharDrawItem* out, uint32_t max) const;

private:
    struct Model;
    struct Instance {
        uint16_t gen = 1;
        bool live = false;
        bool user_visible = true;
        bool on_screen = false;
        bool occluded = false;
        int16_t model = -1, tag = -1;
        AnimHandle anim;
        const Mat34* external_skin = nullptr;
        CharTransform xf;
        uint32_t disp_mask = 0;
        uint32_t draw_groups[4] = {};
        float distance = 0.0f;
        char name[32] = {};
    };
    Instance* get(CharHandle h) { return const_cast<Instance*>(static_cast<const CharacterWorld*>(this)->get(h)); }
    const Instance* get(CharHandle h) const {
        return handle_slots::find(static_cast<const Instance*>(slots_), max_instances_, h);
    }
    CharHandle handleOf(uint32_t slot) const;
    void boundsOf(const Instance& in, float mn[3], float mx[3]) const;

    AnimationSystem* anim_ = nullptr;
    Model* models_ = nullptr;
    Instance* slots_ = nullptr;
    uint32_t max_instances_ = 0, max_models_ = 0, live_ = 0;
};

}  // namespace ds
