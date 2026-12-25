// Public animation API: independent animation instances driven through handles, original TAE events
// delivered as plain data, crossfades and pose level of detail. Callers never see DSA1 structures;
// models are registered once (CharacterData) and shared by all their instances.
//
// Frame order:  setLodInput(...) per instance  ->  update(dt)  ->  evaluate()  ->  takeEvents(...)
//   update()   advances every clock and produces events (independent of LOD and visibility);
//   evaluate() samples poses of the instances that are due this frame (LOD decides how often).
// A pose sampled every 2nd or 4th frame is always sampled at the instance's current clock time, so
// skipping samples never shifts animation time and never drops or repeats an event.
//
// Event semantics (see docs/ENGINE_API.md for the full table):
//   - TAE event intervals are [start, min(end, clip duration)); Begin is delivered when playback
//     crosses `start`, End when it crosses the (clamped) end. A zero-length event gets Begin and End.
//   - Records are queued in timeline order; at equal times End < ClipLooped/ClipFinished < Begin <
//     End of a zero-length event, then event index. Begin and End of one event strictly alternate,
//     so applying the records in order always leaves open exactly activeEvents().
//   - A looping clip that wraps more than twice in one update (huge dt) skips whole loops in the
//     middle; the first ClipLooped record then has kAnimEvSkipped and `count` = loops passed.
//   - play()/stop()/destroy(): End with kAnimEvInterrupted for every event active in the old
//     playback, then (play) Begin with kAnimEvStarted for events active at the start time.
//   - seek(): End/Begin with kAnimEvSeek only for events whose active state changes; intervals jumped
//     over are not delivered. seek() never emits ClipLooped/ClipFinished.
//   - pause()/resume()/setSpeed()/setLoop(): no events. Paused instances keep their events active.
//   - A crossfade's outgoing clip keeps moving but emits nothing (its events ended at play()).
#pragma once

#include <cstdint>

#include "../core/handle.h"
#include "character.h"
#include "pose.h"

namespace ds {

// Generational handle (core/handle.h): stale after destroy(), 0 = invalid.
using AnimHandle = SlotHandle<struct AnimHandleTag>;

enum class AnimLoop : uint8_t { ClipDefault, Loop, Once };
enum class AnimState : uint8_t { Invalid, Stopped, Playing, Paused, Finished };
enum class AnimEventKind : uint8_t { Begin, End, ClipLooped, ClipFinished };

enum : uint8_t {
    kAnimEvInterrupted = 1,  // End because the playback was replaced, stopped or destroyed
    kAnimEvSeek = 2,         // produced by seek()
    kAnimEvStarted = 4,      // Begin because play() started inside the event
    kAnimEvSkipped = 8,      // ClipLooped: whole loops were skipped in one huge step (count = loops)
};

struct AnimPlayParams {
    AnimLoop loop = AnimLoop::ClipDefault;
    float speed = 1.0f;       // >= 0, clamped to kMaxSpeed
    float start_time = 0.0f;  // seconds; wrapped (looping) or clamped (once)
    float fade = 0.0f;        // crossfade seconds from the current pose; 0 = cut
};

struct AnimEvent {
    AnimHandle instance;
    uint32_t clip_id = 0;      // original animation id (e.g. 3000)
    int16_t clip = -1;         // clip index within the model
    int16_t event = -1;        // event index within the clip; -1 for ClipLooped/ClipFinished
    AnimEventKind kind = AnimEventKind::Begin;
    uint8_t flags = 0;
    uint16_t count = 1;        // 1, or loops passed for a ClipLooped record with kAnimEvSkipped
    uint32_t type = 0;         // original TAE event type id (not interpreted)
    float start = 0, end = 0;  // clip-local seconds, clamped to [0, clip duration]
    uint16_t param_size = 0;   // size of the original parameter block
    uint8_t payload_size = 0;  // valid bytes in payload (first bytes of the parameter block)
    uint8_t payload[16] = {};
};

struct AnimClipInfo {
    uint32_t id = 0;
    float duration = 0;  // seconds ((frames - 1) / fps)
    float fps = 0;
    uint32_t frames = 0;
    bool looping = false;  // converter default; play() can override
    uint32_t event_count = 0;
};

struct AnimLodConfig {
    float lod0_px = 48.0f;               // projected height (pixels) at or above which poses update every frame
    float lod1_px = 24.0f;               // ... every interval[1] frames; below: interval[2]
    uint8_t interval[3] = {1, 2, 4};     // frames between pose samples for LOD 0, 1, 2 (LOD 3 = not sampled)
    float hysteresis = 0.15f;            // relative threshold band against LOD flicker
};

struct AnimSystemConfig {
    uint32_t max_instances = 64;  // <= 65535
    uint32_t max_models = 8;
    uint32_t event_capacity = 512;
    AnimLodConfig lod;
};

struct AnimStats {
    uint32_t instances = 0;
    uint32_t sampled = 0;      // poses built in the last evaluate()
    uint32_t blended = 0;      // of which crossfades
    uint32_t skipped = 0;      // due to LOD interval or nothing changed
    uint32_t invisible = 0;    // LOD 3
    uint32_t lod_count[4] = {};
    uint32_t events = 0;       // queued by the last update() and API calls since the previous update()
    uint32_t dropped = 0;      // total events lost to a full queue
};

// Live requested normal-heap bytes owned by AnimationSystem, excluding allocator
// overhead and borrowed CharacterData. Categories are disjoint, not heap samples.
struct AnimMemory {
    uint32_t registry_bytes=0, event_bytes=0, skeleton_bytes=0, boundary_bytes=0;
    uint32_t pose_bytes=0, scratch_bytes=0, models=0, instances=0;
    uint32_t total() const { return registry_bytes+event_bytes+skeleton_bytes+boundary_bytes+pose_bytes+scratch_bytes; }
};

class AnimationSystem {
public:
    static constexpr float kMaxSpeed = 16.0f;
    static constexpr float kMaxFade = 10.0f;

    AnimationSystem() = default;
    ~AnimationSystem() { shutdown(); }
    AnimationSystem(const AnimationSystem&) = delete;
    AnimationSystem& operator=(const AnimationSystem&) = delete;

    bool init(const AnimSystemConfig& cfg = AnimSystemConfig());
    void shutdown();
    bool initialized() const { return slots_ != nullptr; }
    AnimMemory memory() const; // owner-thread diagnostic; no allocation or mutation

    // Models: `data` must stay loaded until unregisterModel(). Returns a model id or -1.
    int registerModel(const CharacterData* data);
    void unregisterModel(int model);  // destroys its instances (their End events are queued)
    bool modelValid(int model) const;
    uint32_t clipCount(int model) const;
    int findClip(int model, uint32_t clip_id) const;  // original id -> clip index, -1 if absent
    bool clipInfo(int model, int clip, AnimClipInfo* out) const;
    // Root motion recorded in a clip (the bones play in place): translation between clip times t0 and
    // t1 (seconds, clamped) in model space (runtime coordinates, bind pose facing +z) and the change of
    // yaw. False if the clip has none (older converted files, or no motion was extracted).
    bool rootMotion(int model, int clip, float t0, float t1, Vec3* delta, float* yaw_delta = nullptr) const;
    uint32_t boneCount(int model) const;
    int findBone(int model, const char* name) const;
    bool boneParent(int model, int bone, int* parent) const;
    // Makes boneModelTransform() of `bone` available for every instance of the model (costs one
    // matrix per bone and frame); skin bones and their ancestors are always available.
    bool trackBone(int model, int bone);

    AnimHandle create(int model);
    void destroy(AnimHandle h);
    bool valid(AnimHandle h) const { return get(h) != nullptr; }
    int modelOf(AnimHandle h) const;

    bool play(AnimHandle h, int clip, const AnimPlayParams& p = AnimPlayParams());
    bool pause(AnimHandle h);
    bool resume(AnimHandle h);
    bool stop(AnimHandle h);
    bool seek(AnimHandle h, float time);
    bool setSpeed(AnimHandle h, float speed);
    bool setLoop(AnimHandle h, bool loop);

    AnimState state(AnimHandle h) const {
        const Instance* in = get(h);
        return in ? in->st : AnimState::Invalid;
    }
    int clip(AnimHandle h) const {  // -1 = none (reference pose)
        const Instance* in = get(h);
        return in ? in->clip : -1;
    }
    float time(AnimHandle h) const {
        const Instance* in = get(h);
        return in ? in->time : 0.0f;
    }
    float normalizedTime(AnimHandle h) const;  // 0..1 (0 for zero-length clips)
    bool finished(AnimHandle h) const { return state(h) == AnimState::Finished; }
    float speed(AnimHandle h) const {
        const Instance* in = get(h);
        return in ? in->speed : 0.0f;
    }
    bool looping(AnimHandle h) const;
    bool fading(AnimHandle h) const;
    // Events active at the current time (Begin delivered, End not yet), as AnimEvent records.
    uint32_t activeEvents(AnimHandle h, AnimEvent* out, uint32_t max) const;

    // Level of detail. visible=false -> LOD 3 (no pose sampling). Without calls: LOD 0.
    void setLodInput(AnimHandle h, bool visible, float projected_px) {
        Instance* in = get(h);
        if (in) in->lod = visible ? autoLod(*in, projected_px) : 3;
    }
    void setForcedLod(AnimHandle h, int lod);  // -1 automatic, 0..3
    int lod(AnimHandle h) const;

    void update(float dt);
    void evaluate();

    // A number of the caller's for the instance (0 until set, and again when its slot is reused): events name instances,
    // and this leads back to what one belongs to.
    void setOwner(AnimHandle h, uint32_t id) {
        if (Instance* in = get(h)) in->owner = id;
    }
    uint32_t owner(AnimHandle h) const {
        const Instance* in = get(h);
        return in ? in->owner : 0;
    }

    // Pops up to `max` queued events in delivery order. Events may name instances destroyed since.
    uint32_t takeEvents(AnimEvent* out, uint32_t max);
    uint32_t pendingEvents() const { return ev_count_; }

    // Model-space transform of `bone` in the last sampled pose (false: invalid, never sampled, or
    // an animated bone that is not evaluated - see trackBone()).
    bool boneModelTransform(AnimHandle h, int bone, Mat34* out) const;
    bool poseValid(AnimHandle h) const;

    // Engine side (renderer): skin matrices of the last sampled pose, bone_count entries; nullptr
    // if the instance is invalid or has never been sampled. Valid until the next evaluate()/destroy().
    // Only bones referenced by batch skin palettes have initialized skin matrices (see pose.h).
    const Mat34* skinMatrices(AnimHandle h) const;
    const CharacterData* modelData(int model) const;

    const AnimStats& stats() const { return stats_; }
    const AnimSystemConfig& config() const { return cfg_; }

private:
    struct Model;
    struct Instance {
        uint16_t gen = 1;
        bool live = false;
        int16_t model = -1;
        AnimState st = AnimState::Stopped;
        int16_t clip = -1;
        bool loop = false;
        float speed = 1.0f;
        float time = 0.0f;
        // crossfade source: a clip that keeps moving silently, or a frozen pose (fade during a fade)
        int16_t from_clip = -1;
        bool from_loop = false;
        bool from_frozen = false;
        float from_time = 0.0f, from_speed = 0.0f;
        float fade_elapsed = 0.0f, fade_len = 0.0f;  // fade_len 0 = no crossfade
        // level of detail
        int8_t forced_lod = -1;
        uint8_t lod = 0;
        bool pose_valid = false;
        bool dirty = true;   // state changed since the last sample
        bool stale = false;  // samples skipped while invisible
        uint32_t owner = 0;
        Mat34* model_m = nullptr;
        Mat34* skin = nullptr;
        LocalTq* frozen = nullptr;
        void* block = nullptr;
    };
    struct Boundary;

    Instance* get(AnimHandle h) { return const_cast<Instance*>(static_cast<const AnimationSystem*>(this)->get(h)); }
    const Instance* get(AnimHandle h) const {
        return handle_slots::find(static_cast<const Instance*>(slots_), cfg_.max_instances, h);
    }
    AnimHandle handleOf(uint32_t slot) const;
    void push(const AnimEvent& e);
    void makeEvent(AnimEvent* e, uint32_t slot, int clip, int ev, AnimEventKind kind, uint8_t flags, uint16_t count) const;
    void endActive(uint32_t slot, uint8_t flags);
    void beginActive(uint32_t slot, uint8_t flags);
    void advanceMain(uint32_t slot, float d);
    void sample(uint32_t slot);
    void blendInto(uint32_t slot, LocalTq* out);
    uint8_t autoLod(const Instance& in, float px) const;
    bool ensureScratch(uint32_t tracks);

    AnimSystemConfig cfg_;
    Model* models_ = nullptr;
    Instance* slots_ = nullptr;
    AnimEvent* events_ = nullptr;
    uint32_t ev_head_ = 0, ev_count_ = 0;
    LocalTq* scratch_ = nullptr;  // 3 x scratch_tracks_
    uint32_t scratch_tracks_ = 0;
    uint32_t frame_ = 0;
    AnimStats stats_;
};

}  // namespace ds
