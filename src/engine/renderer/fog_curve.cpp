#include "engine/renderer/fog_curve.h"

#include <algorithm>
#include <cmath>

namespace ds {

namespace {

float ramp(float a, float b, float z) {
    if (!(b > a)) return 0.0f;
    float t = (z - a) / (b - a);
    return t < 0 ? 0 : (t > 1 ? 1 : t);
}

}  // namespace

float fogAmount(const FogCurve& c, float z) {
    float d = c.density < 0 ? 0 : (c.density > 1 ? 1 : c.density);
    float f = d * ramp(c.begin, c.end, z);
    float t = ramp(c.tail_begin, c.tail_end, z);
    return f > t ? f : t;
}

void fogVisibilityLut(const FogCurve& c, float znear, float zfar, float out[kFogLutEntries],FogDepthMode mode) {
    for (int i = 0; i < kFogLutEntries; i++) out[i] = 1.0f - fogAmount(c, fogLutDepth(i / 128.0f, znear, zfar,mode));
}

FogCurve engineFogCurve(float fog_near, float fog_far, const float color[3]) {
    FogCurve c;
    for (int k = 0; k < 3; k++) c.color[k] = color ? color[k] : 0.0f;
    c.begin = fog_near;
    c.end = fog_far;
    c.density = 1.0f;
    return c;
}

namespace {
constexpr float kClearDistance = 18.0f;  // owner 2026-11-14: no fog veil over the foreground
}  // namespace

FogCurve distanceFogCurve(const FogCurve& source) {
    constexpr float clear_distance = kClearDistance;
    constexpr float minimum_ramp = 40.0f;
    constexpr float density_scale = 0.55f;
    constexpr float maximum_density = 0.40f;
    FogCurve c = source;
    c.begin = source.begin > clear_distance ? source.begin : clear_distance;
    c.end = source.end > c.begin + minimum_ramp ? source.end : c.begin + minimum_ramp;
    const float density = source.density * density_scale;
    c.density = !(density > 0.0f) ? 0.0f : (density > maximum_density ? maximum_density : density);
    // The background pass is unfogged. An opaque engine tail would leave
    // solid fog-coloured silhouettes over that backdrop, not hide the far edge.
    // Full keeps source-coloured distance haze while retaining surface detail.
    c.tail_begin = c.tail_end = 0.0f;
    return c;
}

FogCurve fogWallCurve(const FogCurve& source, float fog_far, float clear) {
    FogCurve c = source;
    c.tail_end = fog_far;
    c.tail_begin = clear > 0.0f && clear < fog_far ? clear : fogWallClearDistance(fog_far);
    return c;
}

float fogWallClearDistance(float fog_far) {
    return std::fmin(kClearDistance, 0.6f * fog_far);  // a ramp even for a short draw distance
}

float fogEdgeDepthFactor(float fovy_deg, float aspect) {
    if (!(fovy_deg > 1.0f && fovy_deg < 170.0f) || !(aspect > 0.0f)) return 1.0f;
    const float t = std::tan(fovy_deg * (3.14159265358979f / 360.0f));
    return 1.0f / std::sqrt(1.0f + t * t * (1.0f + aspect * aspect));
}

float fogVisibilityAt(const float visibility[kFogLutEntries], float z, float znear, float zfar, FogDepthMode mode) {
    z = std::fmin(std::fmax(z, znear), zfar);
    const float depth = mode == FogDepthMode::Linear ? (zfar - z) / (zfar - znear)   // fogLutDepth turned round
                                                     : (zfar * znear / z - znear) / (zfar - znear);
    const float at = std::fmin(std::fmax(depth, 0.0f), 1.0f) * float(kFogLutEntries - 1);
    const int i = std::min(int(at), kFogLutEntries - 2);
    return visibility[i] + (visibility[i + 1] - visibility[i]) * (at - float(i));
}

void fogLutArray(const float v[kFogLutEntries], float data[256]) {
    // Same layout as Renderer::setupFog: data[i] = v[i] (i < 128), data[i + 127] = v[i] - v[i - 1] (i > 0).
    for (int i = 0; i <= 128; i++) {
        if (i < 128) data[i] = v[i];
        if (i > 0) data[i + 127] = v[i] - v[i - 1];
    }
}

}  // namespace ds
