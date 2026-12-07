// Inline math of the pose hot path (internal to src/engine/anim). Written out by hand so the ARM11
// compiler emits straight-line VFP code: no loops, no calls, no sqrt.
#pragma once

#include <cmath>

#include "../assets/dsm_format.h"
#include "character.h"

namespace ds {
namespace kernels {

// Rotation from a quaternion of any non-zero length (s = 2 / |q|^2 replaces normalisation) plus
// translation. A zero quaternion gives the identity rotation, like the old normalising code.
inline void tqToMat(float x, float y, float z, float w, float tx, float ty, float tz, Mat34& r) {
    float n = x * x + y * y + z * z + w * w;
    float s = n > 1e-30f ? 2.0f / n : 0.0f;
    float xs = x * s, ys = y * s, zs = z * s;
    float wx = w * xs, wy = w * ys, wz = w * zs;
    float xx = x * xs, xy = x * ys, xz = x * zs;
    float yy = y * ys, yz = y * zs, zz = z * zs;
    r.m[0][0] = 1.0f - (yy + zz); r.m[0][1] = xy - wz;          r.m[0][2] = xz + wy;          r.m[0][3] = tx;
    r.m[1][0] = xy + wz;          r.m[1][1] = 1.0f - (xx + zz); r.m[1][2] = yz - wx;          r.m[1][3] = ty;
    r.m[2][0] = xz - wy;          r.m[2][1] = yz + wx;          r.m[2][2] = 1.0f - (xx + yy); r.m[2][3] = tz;
}

// r = a * b for affine 3x4 matrices (b given as 12 row-major floats). r must not alias a or b.
inline void composeRow(const float* __restrict a, const float* __restrict b, float* __restrict r) {
    float a0 = a[0], a1 = a[1], a2 = a[2];
    r[0] = a0 * b[0] + a1 * b[4] + a2 * b[8];
    r[1] = a0 * b[1] + a1 * b[5] + a2 * b[9];
    r[2] = a0 * b[2] + a1 * b[6] + a2 * b[10];
    r[3] = a0 * b[3] + a1 * b[7] + a2 * b[11] + a[3];
}

inline void compose(const Mat34& a, const float* __restrict b, Mat34& r) {
    composeRow(a.m[0], b, r.m[0]);
    composeRow(a.m[1], b, r.m[1]);
    composeRow(a.m[2], b, r.m[2]);
}

inline void compose(const Mat34& a, const Mat34& b, Mat34& r) { compose(a, &b.m[0][0], r); }

// Linear interpolation of one key pair; quaternion stays in key units (x32767).
inline void lerpKey(KeyRef p, KeyRef n, float f, float ts, float q[4], float t[3]) {
    q[0] = float(p.q[0]) + float(int32_t(n.q[0]) - p.q[0]) * f;
    q[1] = float(p.q[1]) + float(int32_t(n.q[1]) - p.q[1]) * f;
    q[2] = float(p.q[2]) + float(int32_t(n.q[2]) - p.q[2]) * f;
    q[3] = float(p.q[3]) + float(int32_t(n.q[3]) - p.q[3]) * f;
    t[0] = (float(p.t[0]) + float(int32_t(n.t[0]) - p.t[0]) * f) * ts;
    t[1] = (float(p.t[1]) + float(int32_t(n.t[1]) - p.t[1]) * f) * ts;
    t[2] = (float(p.t[2]) + float(int32_t(n.t[2]) - p.t[2]) * f) * ts;
}

// Key row index pair and fraction for clip time `time` (original evaluatePose rules; NaN -> frame 0).
inline void keyPosition(const dsf::CharAnim& a, float time, bool loop, uint32_t* i0, uint32_t* i1, float* frac) {
    float frames = float(a.frame_count - 1);
    float f = time * a.fps;
    if (loop && frames > 0 && !(f >= 0.0f && f < frames)) f = std::fmod(f, frames) + (f < 0 ? frames : 0.0f);
    if (!(f >= 0.0f)) f = 0.0f;
    if (f > frames) f = frames;
    uint32_t k = uint32_t(f);
    *i0 = k;
    *i1 = k + 1 < a.frame_count ? k + 1 : k;
    *frac = f - float(k);
}

}  // namespace kernels
}  // namespace ds
