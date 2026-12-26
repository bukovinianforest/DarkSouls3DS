// Attack and body volumes of a character model (optional DSA sections DMY1, ATK1, BDV1, CMB1) placed
// in the world from a sampled pose, the TAE attack windows that drive CombatWorld swings, and the
// movement of a large body (a boss) against the map and other characters. Platform independent and
// rule free: who is hit and by which source attack is reported; damage and reactions are the caller's.
//
//   once:  trackVolumeBones(anim, anim_model, data)   (skin matrices exist for palette bones only)
//   per frame, after AnimationSystem::evaluate():
//     PoseSource pose{&anim, handle};  Mat34 world = transformMatrix(t);
//     n = bodyVolumes(data, pose, world, parts, kMax);  combat.setBodyParts(id, parts, n);   // defence
//     driver.update(combat, id, data, clip, t_prev, t_now, pose, world);                    // attacks
//     takeHits() -> HitEvent.swing -> driver.attackOfSwing(swing) -> dsf::CharAttack (AtkParam row)
#pragma once

#include <cstdint>

#include "../anim/animation.h"
#include "../anim/character.h"
#include "../collision/collision_query.h"
#include "combat_world.h"

namespace ds {

// Model-space bone transforms of one sampled pose: an AnimationSystem instance (its last sampled pose;
// call trackVolumeBones() once per model), or an array of bone_count matrices (evaluatePose()).
struct PoseSource {
    const AnimationSystem* anim = nullptr;
    AnimHandle handle;
    const Mat34* model = nullptr;
    bool bone(int b, Mat34* out) const;
};
// Makes every bone DMY1 and BDV1 use available in the instances' sampled poses (AnimationSystem
// evaluates palette bones and tracked bones only). False if the model is invalid.
bool trackVolumeBones(AnimationSystem& anim, int anim_model, const CharacterData& c);

// World position of DMY1 dummy `index` (false if out of range or the pose lacks its bone).
bool dummyWorldPosition(const CharacterData& c, uint32_t index, const PoseSource& pose, const Mat34& world, Vec3* out);
// A point of the bind pose's model space that moves with `bone`, as the dummies do.
bool bindPointWorld(const CharacterData& c, const PoseSource& pose, const Mat34& world, uint32_t bone, const float p[3], Vec3* out);
// The hit capsules of `attack` in world space (a == b: a sphere); returns the count written (<= 4).
uint32_t attackVolumes(const CharacterData& c, const dsf::CharAttack& attack, const PoseSource& pose,
                       const Mat34& world, BodyPart out[4]);
// BDV1 bodies in world space, in file order (part i = BDV1 record i); returns the count written
// (min(count, max)), or 0 if the pose lacks one of their bones.
uint32_t bodyVolumes(const CharacterData& c, const PoseSource& pose, const Mat34& world, BodyPart* out, uint32_t max);

// Opens a CombatWorld swing when a TAE type 1 event (attack window) of the playing clip starts, sweeps
// each hit volume at source poses inside the overlap of this frame and the active window, and ends the swing
// when the window ends or the clip changes. Overlapping windows (a hammer and its shockwave) use their
// own channels, so each is a separate attack: a target can be hit once by each.
class TaeAttackDriver {
public:
    static constexpr uint32_t kMaxWindows = CombatWorld::kSwingChannels;
    static constexpr uint32_t kMaxClipEvents = 8;  // type 1 events of one clip that are tracked

    struct Window {
        uint32_t behavior_judge_id = 0;
        const dsf::CharAttack* attack = nullptr;  // nullptr: no ATK1 record for the judge (counted, no swing)
        int clip = -1, event = -1;                // clip index, event index within the clip
        int swing = -1, channel = -1;
        uint32_t volume_count = 0;
        BodyPart volumes[4];                      // this frame's world volumes
        BodyPart from[4];                         // where they were last frame (in the window's first frame: the same)
        uint32_t hits = 0;                        // hits this window added
    };
    struct Stats {
        uint32_t windows_opened = 0, windows_closed = 0, hits = 0, sweeps = 0;
        uint32_t unknown_judges = 0;              // windows naming no ATK1 record
        uint32_t no_channel = 0;                  // frames a window could not open: all channels busy
        uint32_t untracked_events = 0;            // type 1 events beyond kMaxClipEvents in a clip
        int max_substeps = 0;
    };

    // `clip`: the playing clip index (-1: none); the frame covers clip time (t0, t1] (t0 = the previous
    // frame's clip time; pass t0 > t1 or a new clip when it restarted). Call after the pose for t1 was
    // sampled. Returns the hits added this frame.
    uint32_t update(CombatWorld& cw, int attacker, const CharacterData& c, int clip, float t0, float t1,
                    const PoseSource& pose, const Mat34& world);
    void endAll(CombatWorld& cw) {  // ends every swing (death, despawn); the next update starts afresh
        if (window_count_) closeAll(cw);
        prev_valid_ = false;
        prev_clip_ = -1;
    }
    uint32_t activeWindows(const Window** out) const {
        *out = windows_;
        return window_count_;
    }
    const dsf::CharAttack* attackOfSwing(int swing) const;  // nullptr if not one of this driver's swings
    const Stats& stats() const { return stats_; }
    // Bit n: the behaviour judges n00 to n99 open no window.
    void mute(uint16_t groups) { muted_ = groups; }
    uint16_t muted() const { return muted_; }

private:
    Window windows_[kMaxWindows];
    uint32_t window_count_ = 0;
    // last frame's volumes of every tracked type 1 event of `prev_clip_` (the start of a sweep)
    int prev_clip_ = -1;
    BodyPart prev_[kMaxClipEvents][4];
    uint32_t prev_count_[kMaxClipEvents] = {};
    bool prev_valid_ = false;
    Mat34 prev_world_{};
    // swings ended this session and the attack they ran (HitEvents may arrive after the window closed)
    static constexpr uint32_t kRecent = 8;
    int recent_swing_[kRecent] = {-1, -1, -1, -1, -1, -1, -1, -1};
    const dsf::CharAttack* recent_attack_[kRecent] = {};
    uint32_t recent_next_ = 0;
    Stats stats_;
    uint16_t muted_ = 0;
    void close(CombatWorld& cw, uint32_t i);
    void closeAll(CombatWorld& cw);
};

// An upright body another character must not walk through (the player as seen by a boss).
struct UprightBody {
    Vec3 feet;
    float radius = 0.35f;
    float height = 1.7f;
};

struct LargeBodyDesc {
    float radius = 2.5f;          // NpcParam hitRadius (CMB1 body_radius)
    float height = 7.5f;          // NpcParam hitHeight (CMB1 body_height)
    float step_height = 0.5f;     // ledges lower than this do not block the horizontal move
    float ground_probe = 1.0f;    // how far below the feet the ground is searched after the move
    float skin = 0.01f;           // distance kept from walls
    float ground_radius = 0.5f;   // legacy support footprint; source-bound actors may use their body radius
    bool ground_reference_known = false;
    float ground_reference_y = 0; // source NVM support: step limits stay relative to the walk surface
    bool walls = true;            // false: only the ground carries it, nothing in its way stops it
};

struct LargeBodyMove {
    Vec3 feet;                    // where the body ends
    bool blocked = false;         // a wall stopped part of the move
    Vec3 wall_normal;             // last wall contact (horizontal), if blocked
    bool on_ground = false;
    float ground_height = 0.0f;
    uint32_t body_contacts = 0;   // bodies that took part of the move away
    uint32_t iterations = 0;
};

// Optional borrowed output. Captures the existing sweep decisions without changing
// their admission or response. Stable triangle IDs refer to the bound collision file.
struct LargeBodyDiagnostics {
    struct Sweep { Vec3 a,b,delta; CollisionHit hit; bool contact=false; } sweeps[3]{};
    uint32_t sweep_count=0;
    Vec3 requested,after_bodies,applied;
    GroundHit support{};
    bool supported=false;
};

// Moves `feet` by `delta`: horizontally as a capsule (feet raised by step_height) that slides along
// walls, never into an UprightBody (the part of the move that would close in on one is removed), then
// onto the ground below if `follow_ground` (else delta.y is applied as given: a scripted drop).
// Deterministic for the same inputs.
LargeBodyMove moveLargeBody(const CollisionQuery& query, const CollisionFilter& filter, const LargeBodyDesc& desc,
                            const Vec3& feet, const Vec3& delta, const UprightBody* bodies, uint32_t body_count,
                            bool follow_ground, LargeBodyDiagnostics* diagnostics=nullptr);

}  // namespace ds
