#pragma once
// What of a skinned character a frame needs: nothing of one whose surface is outside the view in its present pose,
// and of the others the lightest of their surfaces (CharacterData::levels) that looks like the full one.
// Host-buildable: no SDK headers.
#include <algorithm>
#include <cmath>
#include "engine/anim/character.h"
#include "engine/math3d.h"
#include "render_settings.h"
#include "stereo_view.h"

namespace ds {

constexpr float kCharacterScreenLines = 240.0f, kCharacterScreenAspect = 400.0f / 240.0f;
// A lighter surface is shown from the distance on where 99 % of it lies within this many pixels of the full one.
// So nobody sees it change, and no memory of the last frame's choice is needed.
constexpr float kCharacterLevelPixels = 1.0f;

struct CharacterView {
    bool visible;
    uint32_t level;  // 0: the batches' own triangles, else 1 + the index of the level
};
struct CharacterIndices {
    uint32_t offset, count;  // 16-bit indices in VDAT
};

// A skinned vertex lies between the places its bones carry it to. So the spheres round what every bone carries
// (CharacterData::bone_spheres), carried along, hold the whole surface in any pose. This is a sphere's centre.
inline Vec3 posedCenter(const dsf::CharBoneSphere& s, const Mat34& skin) {
    const float (*m)[4] = skin.m;
    const float* c = s.center;
    return {m[0][0] * c[0] + m[0][1] * c[1] + m[0][2] * c[2] + m[0][3], m[1][0] * c[0] + m[1][1] * c[1] + m[1][2] * c[2] + m[1][3],
            m[2][0] * c[0] + m[2][1] * c[1] + m[2][2] * c[2] + m[2][3]};
}

// The lightest level that strays from the full surface by a pixel at most, seen from `eye` (world space).
inline uint32_t characterLevel(const CharacterData& c, const Mat34* skin, const Mat34& world, const Vec3& eye, float half_tan) {
    if (!c.level_count || !c.bone_spheres) return 0;
    // In the model's own metres its scale does not matter: a pixel covers as much of it as of the way to it.
    const float (*m)[4] = world.m;
    const float square = m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0];
    const Vec3 d(eye.x - m[0][3], eye.y - m[1][3], eye.z - m[2][3]);
    const Vec3 at((m[0][0] * d.x + m[1][0] * d.y + m[2][0] * d.z) / square, (m[0][1] * d.x + m[1][1] * d.y + m[2][1] * d.z) / square,
                  (m[0][2] * d.x + m[1][2] * d.y + m[2][2] * d.z) / square);
    const float pixel = half_tan * (2.0f / kCharacterScreenLines) * kCharacterLevelPixels;  // metres per metre away
    for (uint32_t level = c.level_count; level; level--) {
        const float clear = c.levels[(level - 1) * c.batch_count].stray / pixel;
        uint32_t i = 0;
        for (; i < c.bone_count; i++) {
            const dsf::CharBoneSphere& s = c.bone_spheres[i];
            if (s.radius < 0) continue;
            const Vec3 way = posedCenter(s, skin[i]) - at;
            if (dot(way, way) < (clear + s.radius) * (clear + s.radius)) break;
        }
        if (i == c.bone_count) return level;
    }
    return 0;
}

inline CharacterIndices characterIndices(const CharacterData& c, uint32_t batch, uint32_t level) {
    if (level) {
        const dsf::CharLevel& l = c.levels[(level - 1) * c.batch_count + batch];
        return {l.index_offset, l.index_count};
    }
    return {c.batches[batch].index_offset, c.batches[batch].index_count};
}

// False when one plane of the view has every sphere outside. `view` takes world space to the eye's: x right, y up,
// -z forward; both eyes of the stereo picture are covered.
inline bool characterInView(const CharacterData& c, const Mat34* skin, const Mat34& world, const Mat4& view, float half_tan,
                            float farthest) {
    if (!c.bone_spheres) return true;
    float to_eye[3][4];
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++)
            to_eye[r][k] = view.m[r][0] * world.m[0][k] + view.m[r][1] * world.m[1][k] + view.m[r][2] * world.m[2][k] +
                           (k == 3 ? view.m[r][3] : 0.0f);
    const float scale = std::sqrt(world.m[0][0] * world.m[0][0] + world.m[1][0] * world.m[1][0] + world.m[2][0] * world.m[2][0]);
    // An eye stands `apart` from the middle and sees the point ahead of it at the convergence distance.
    const float apart = stereoHalfSeparation(1.0f), side = half_tan * kCharacterScreenAspect + apart / kStereoConvergence;
    const float side_length = std::sqrt(1.0f + side * side), top_length = std::sqrt(1.0f + half_tan * half_tan);
    uint32_t outside = 63;  // the planes that every sphere so far is outside of
    for (uint32_t i = 0; i < c.bone_count && outside; i++) {
        const dsf::CharBoneSphere& s = c.bone_spheres[i];
        if (s.radius < 0) continue;
        const Vec3 p = posedCenter(s, skin[i]);
        float q[3];
        for (int r = 0; r < 3; r++) q[r] = to_eye[r][0] * p.x + to_eye[r][1] * p.y + to_eye[r][2] * p.z + to_eye[r][3];
        const float radius = s.radius * scale, depth = -q[2];
        const float x = depth * side + apart + radius * side_length, y = depth * half_tan + radius * top_length;
        outside &= (depth < -radius ? 1u : 0u) | (depth - radius > farthest ? 2u : 0u) | (q[0] > x ? 4u : 0u) |
                   (-q[0] > x ? 8u : 0u) | (q[1] > y ? 16u : 0u) | (-q[1] > y ? 32u : 0u);
    }
    return !outside;
}

inline CharacterView characterView(const CharacterData& c, const Mat34* skin, const Mat34& world, const Vec3& eye,
                                   const Mat4& view, const RenderSettings& s) {
    if (!c.bone_spheres) return {true, 0};
    const float half_tan = std::tan(s.fovy_deg * float(M_PI) / 360.0f);
    // Behind a fog wall everything has the colour of the backdrop.
    const float farthest = s.fog && s.fog_wall ? std::min(s.zfar, fogCompleteDepth(s.fog_far, s.znear, s.zfar)) : s.zfar;
    if (!characterInView(c, skin, world, view, half_tan, farthest)) return {false, 0};
    return {true, characterLevel(c, skin, world, eye, half_tan)};
}

}  // namespace ds
