// Pose evaluation kernels shared by evaluatePose() and the AnimationSystem.
// Platform independent (host-tested). Hot path: per bone one key lerp, one quaternion -> matrix,
// one affine compose for the model matrix and one for the skin matrix (only for palette bones).
#pragma once

#include <cstdint>

#include "character.h"

namespace ds {

enum : uint8_t {
    kBoneSkin = 1,      // referenced by a skin palette: needs a skin matrix
    kBoneEval = 2,      // model matrix computed during evaluation (skin bones, their ancestors, tracked bones)
    kBoneAnimated = 4,  // has an animation track
};

// Immutable per-model data derived from CharacterData once and shared by every instance of the model.
// Only `flags` changes after building (trackBone adds kBoneEval).
struct Skeleton {
    uint32_t bone_count = 0;
    uint32_t track_count = 0;
    int16_t* parent = nullptr;      // parents precede children (validated by parseCharacter)
    int16_t* track = nullptr;       // -1 = static bone
    uint8_t* flags = nullptr;
    Mat34* inv_bind = nullptr;
    Mat34* static_local = nullptr;  // reference local transform of every bone
    void* block = nullptr;
};

bool buildSkeleton(const CharacterData& c, Skeleton* out);
void freeSkeleton(Skeleton* s);
// Marks `bone` and its ancestors for evaluation; returns how many flags changed.
uint32_t trackBone(Skeleton* s, uint32_t bone);
uint32_t countFlag(const Skeleton& s, uint8_t flag);

// One clip at one time: the two key rows around it and the interpolation factor.
struct ClipSample {
    const int16_t* rot0 = nullptr;  // the two frames' rotation and translation rows
    const int16_t* pos0 = nullptr;
    const int16_t* rot1 = nullptr;
    const int16_t* pos1 = nullptr;
    float frac = 0.0f;
    float trans_scale = 0.0f;
    ClipKeyRows rows;  // the clip's layout; read tracks through key0/key1, which handle every form
    KeyRef key0(uint32_t track) const { return clipTrackKey(rot0, pos0, rows, track); }
    KeyRef key1(uint32_t track) const { return clipTrackKey(rot1, pos1, rows, track); }
};

// Clip time -> keys. Looping clips wrap, others clamp to [0, duration]. False for an invalid clip.
bool sampleClip(const CharacterData& c, int clip, float time, bool loop, ClipSample* out);

// Local transform of one animation track: rotation as a unit-scale (not exactly normalised)
// quaternion x, y, z, w and translation in metres.
struct LocalTq {
    float q[4];
    float t[3];
};

void sampleLocals(const ClipSample& s, uint32_t track_count, LocalTq* out);
// Reference (bind) local transforms of the animated tracks.
void bindLocals(const CharacterData& c, LocalTq* out);
// out = nlerp(a, b, w) per track (shortest arc); `out` may alias `a` or `b`.
void blendLocals(const LocalTq* a, const LocalTq* b, float w, uint32_t n, LocalTq* out);

// Model and skin matrices of the kBoneEval bones (skin only where kBoneSkin). Bones without the
// flag are left untouched. `clip` null = reference pose.
void buildPose(const Skeleton& s, const ClipSample* clip, Mat34* model, Mat34* skin);
void buildPoseLocals(const Skeleton& s, const LocalTq* locals, Mat34* model, Mat34* skin);

}  // namespace ds
