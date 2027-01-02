// Fog curves and the fog override Renderer::setFogOverride takes. Platform independent (no citro3d) so
// tests/lighting checks the LUT values on the PC.
#pragma once

#include <cstdint>

namespace ds {

// fog(z) = max(density * ramp(begin, end, z), ramp(tail_begin, tail_end, z)), ramp = linear 0..1.
// The tail is an engine fade over the end of the draw distance (tail_end <= tail_begin: none).
struct FogCurve {
    float color[3] = {0, 0, 0};  // display colour, 0..1
    float begin = 0.0f, end = 1.0f;
    float density = 0.0f;        // fog reached at `end`, 0..1
    float tail_begin = 0.0f, tail_end = 0.0f;
};

constexpr int kFogLutEntries = 129;  // FogLut position i = 0..128 (citro3d's FogLut_FromArray layout)

enum class FogDepthMode : uint8_t { Perspective, Linear };

// View depth at LUT position (0..1). Perspective matches citro3d FogLut_CalcZ;
// Linear matches C3D_DepthMap(false,-1/znear,0) with the same projection.
inline float fogLutDepth(float depth, float znear, float zfar, FogDepthMode mode=FogDepthMode::Perspective) {
    if(mode==FogDepthMode::Linear)return zfar+(znear-zfar)*depth;
    return zfar * znear / (depth * (zfar - znear) + znear);
}

// PICA W buffering multiplies mapped z/w by clip.w. With the unchanged
// citro3d perspective projection, scale=-1/near gives (far-view_z)/(far-near).
// Use the matching linear LUT on every world/character/surface pass.
inline float fogDepthScale(FogDepthMode mode,float znear) {
    return mode==FogDepthMode::Linear ? -1.0f/znear : -1.0f;
}

// C3D_DepthMap's numbers: mapped depth = z/w * scale + offset, times w in Linear mode.
struct DepthMapping { float scale, offset; };

// The mapping of map decals. They lie exactly on the surface below them, where the rounding of the GPU's 16-bit mantissas
// picks another winner on every frame, so the see-through and the alpha-tested batches are compared as if they were a few
// millimetres nearer. What stands further in front of them still hides them. At view depth z and far = 52 m:
// Linear: 2 mm + 0.5 mm per metre (3 mm at 2 m, 12 mm at 20 m). Its rounding costs up to 3 mm at any distance, hence the
// constant part: (far - z + lift + share * z) / (far - near) takes the scale as well as the offset. The rounding is a part of
// the whole range: past a far plane of 52 m (cutscenes) the 3 mm grow in proportion to it, and with them the constant part:
// 5 mm at 100 m, 16 mm at 300 m.
// Perspective: 0.75 mm per metre (1.5 mm at 2 m, 15 mm at 20 m), the depth of z * (1 - share). The offset alone would grow
// with z squared there: 15 mm at 20 m is then 0.15 mm at 2 m.
// The fog table is read at this same depth: the fog moves by those millimetres, less than one step of 255 (checked to 300 m).
inline DepthMapping decalDepthMapping(FogDepthMode mode, float znear, float zfar) {
    const float plain = fogDepthScale(mode, znear), range = zfar - znear;
    if (mode == FogDepthMode::Linear) {
        constexpr float kLift = 0.002f, kShare = 0.0005f, kFar = 52.0f, kRounding = 0.003f;  // at that far plane
        const float lift = zfar > kFar ? kRounding * (zfar / kFar) - (kRounding - kLift) : kLift;
        return {plain * (1.0f + lift / zfar), (kShare + lift / zfar) / range};
    }
    constexpr float kShare = 0.00075f;
    return {plain / (1.0f - kShare), kShare / (1.0f - kShare) * (znear / range)};
}

float fogAmount(const FogCurve& c, float z);  // 0 = no fog, 1 = fog colour

// Visibility (1 - fog) per LUT position for the projection AND depth-map mode.
void fogVisibilityLut(const FogCurve& c, float znear, float zfar, float out[kFogLutEntries],
                      FogDepthMode mode=FogDepthMode::Perspective);

// The same table read back at one view depth, for what is faded on the CPU.
float fogVisibilityAt(const float visibility[kFogLutEntries], float z, float znear, float zfar,
                      FogDepthMode mode=FogDepthMode::Perspective);

// The engine's own linear fog (RenderSettings fog_near..fog_far, full at fog_far) as a curve.
FogCurve engineFogCurve(float fog_near, float fog_far, const float color[3]);

// Full presentation policy, not a source-data rewrite. Keep zone hue/density differences and leave
// nearby objects clear. Omit the opaque engine tail: it cannot conceal a draw-distance boundary
// against the unfogged background pass, and would erase texture/lighting on distant silhouettes.
FogCurve distanceFogCurve(const FogCurve& source);

// Dense fog wall (owner request 2026-12-06, a PS1-style presentation choice, not source behaviour):
// `source` plus an opaque ramp from the clear foreground (18 m, as distanceFogCurve) to `fog_far`.
// Only valid when the frame is cleared to the fog colour and the sky/far background is not drawn;
// then nothing beyond fog_far differs from the backdrop.
// `clear` in (0, fog_far) starts the ramp there instead: a source cinematic filming a subject beyond
// the gameplay wall (owner 2026-12-09: the wall moves past the subject in cutscenes only).
FogCurve fogWallCurve(const FogCurve& source, float fog_far, float clear = 0.0f);
// Where fogWallCurve's ramp starts for `fog_far` without a `clear` distance.
float fogWallClearDistance(float fog_far);

// Geometry appears by distance from the camera, fog thickens by view depth. A point `d` away in a
// corner of the screen is only d * fogEdgeDepthFactor deep, so fog that hides the far edge on the
// whole screen must be complete at draw distance * this factor. fovy in degrees (the 240-pixel side
// of the top screen), aspect = width / height. 1 for an unusable field of view.
float fogEdgeDepthFactor(float fovy_deg, float aspect);

// LUT bound for a curve with an opaque tail: one interval after fog_far accounts
// for interpolation across the kink. This is NOT a visibility/culling bound:
// even a fully fogged surface still occludes the unfogged background pass.
inline float fogCompleteDepth(float fog_far, float znear, float zfar) { return fog_far + (zfar - znear) / 128.0f; }

// What Renderer::setFogOverride draws with: a colour and the visibility per LUT position for the
// renderer's projection/depth mode (RenderSettings znear/zfar/fog_depth). The renderer rebuilds its C3D_FogLut only when
// `revision` (or the pointer) changes.
struct FogOverride {
    float color[3] = {0, 0, 0};
    float visibility[kFogLutEntries] = {};
    uint32_t revision = 0;
};

// citro3d FogLut_FromArray input: [0..127] values, [128..255] differences to the next value.
void fogLutArray(const float visibility[kFogLutEntries], float data[256]);

}  // namespace ds
