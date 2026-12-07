#pragma once

#include <cmath>

#include "../../engine/math3d.h"

namespace ds::gameplay::remo {

// DSR SIBCAM convention reproduced from Soulstruct's SibcamPlayer:
//   R = Ry(-y) * Rz(z) * Rx(-(x + pi/2)), position (x,y,-z).
// Runtime camera rotation is camera-to-world (local -Z forward, +Y up). Position origin
// translation is supplied separately because the +200 map offset is evidenced by HKX/MSB,
// while the SIBCAM format itself does not encode it.
struct CameraTransform {
    Vec3 position;
    float rotation[4] = {0, 0, 0, 1};  // x, y, z, w
};

inline bool finite(float x) { return std::isfinite(x); }

inline bool convertCameraTransform(const float source_position[3], const float source_euler_xzy[3],
                                   float world_y_offset, CameraTransform* out) {
    if (!source_position || !source_euler_xzy || !out || !finite(world_y_offset)) return false;
    for (int i = 0; i < 3; ++i)
        if (!finite(source_position[i]) || !finite(source_euler_xzy[i])) return false;

    constexpr float half_pi = 1.57079632679489661923f;
    const float rx = -(source_euler_xzy[0] + half_pi);
    const float ry = -source_euler_xzy[1];
    const float rz = source_euler_xzy[2];
    const float sx = std::sin(rx), cx = std::cos(rx);
    const float sy = std::sin(ry), cy = std::cos(ry);
    const float sz = std::sin(rz), cz = std::cos(rz);

    // Row-major R = Ry * Rz * Rx, applied to column vectors.
    float r[3][3] = {
        {cy * cz, -cy * sz * cx + sy * sx, cy * sz * sx + sy * cx},
        {sz, cz * cx, -cz * sx},
        {-sy * cz, sy * sz * cx + cy * sx, -sy * sz * sx + cy * cx},
    };
    // Rotation matrix to normalized quaternion (camera-to-world).
    float q[4];
    const float trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        q[3] = 0.25f * s;
        q[0] = (r[2][1] - r[1][2]) / s;
        q[1] = (r[0][2] - r[2][0]) / s;
        q[2] = (r[1][0] - r[0][1]) / s;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        const float s = std::sqrt(1.0f + r[0][0] - r[1][1] - r[2][2]) * 2.0f;
        q[3] = (r[2][1] - r[1][2]) / s;
        q[0] = 0.25f * s;
        q[1] = (r[0][1] + r[1][0]) / s;
        q[2] = (r[0][2] + r[2][0]) / s;
    } else if (r[1][1] > r[2][2]) {
        const float s = std::sqrt(1.0f + r[1][1] - r[0][0] - r[2][2]) * 2.0f;
        q[3] = (r[0][2] - r[2][0]) / s;
        q[0] = (r[0][1] + r[1][0]) / s;
        q[1] = 0.25f * s;
        q[2] = (r[1][2] + r[2][1]) / s;
    } else {
        const float s = std::sqrt(1.0f + r[2][2] - r[0][0] - r[1][1]) * 2.0f;
        q[3] = (r[1][0] - r[0][1]) / s;
        q[0] = (r[0][2] + r[2][0]) / s;
        q[1] = (r[1][2] + r[2][1]) / s;
        q[2] = 0.25f * s;
    }
    float norm2 = 0;
    for (float v : q) { if (!finite(v)) return false; norm2 += v * v; }
    if (!(norm2 > 1e-12f) || !finite(norm2)) return false;
    const float inv_norm = 1.0f / std::sqrt(norm2);
    for (int i = 0; i < 4; ++i) q[i] *= inv_norm;

    CameraTransform converted;
    converted.position = {source_position[0], source_position[1] + world_y_offset, -source_position[2]};
    for (int i = 0; i < 4; ++i) converted.rotation[i] = q[i];
    if (!finite(converted.position.x) || !finite(converted.position.y) || !finite(converted.position.z)) return false;
    *out = converted;
    return true;
}

inline bool slerp(const float a[4], const float b[4], float t, float out[4]) {
    if (!a || !b || !out || !finite(t)) return false;
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    float bb[4];
    float d = 0;
    for (int i = 0; i < 4; ++i) {
        if (!finite(a[i]) || !finite(b[i])) return false;
        bb[i] = b[i]; d += a[i] * bb[i];
    }
    if (d < 0) { d = -d; for (float& v : bb) v = -v; }
    if (d > 0.9995f) {
        float n2 = 0;
        for (int i = 0; i < 4; ++i) { out[i] = a[i] + t * (bb[i] - a[i]); n2 += out[i] * out[i]; }
        if (!(n2 > 1e-12f) || !finite(n2)) return false;
        const float inv = 1.0f / std::sqrt(n2);
        for (int i = 0; i < 4; ++i) out[i] *= inv;
        return true;
    }
    const float theta = std::acos(d), sin_theta = std::sin(theta);
    if (!(std::fabs(sin_theta) > 1e-8f)) return false;
    const float wa = std::sin((1.0f - t) * theta) / sin_theta;
    const float wb = std::sin(t * theta) / sin_theta;
    for (int i = 0; i < 4; ++i) out[i] = wa * a[i] + wb * bb[i];
    return true;
}

}  // namespace ds::gameplay::remo
