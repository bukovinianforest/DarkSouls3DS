#pragma once
// A plane of the world in the coordinates the vertex shader puts out, for the PICA200's user clipping plane
// (GPUREG_FRAGOP_CLIP, Renderer::setCharacterClip). Host-buildable: no SDK headers.
#include <cmath>
#include "engine/math3d.h"

namespace ds {
// `plane` keeps the points p with dot(plane.xyz, p) + plane.w >= 0. `out` gives every p that same value from its clip
// position c = world_to_clip * (p, 1): dot(out, c), whatever the projection (tilted for the screen, off-axis for an eye)
// and on both sides of the eye. That is transpose(world_to_clip) * out = plane. False: the matrix has no inverse.
inline bool clipSpacePlane(const Mat4& world_to_clip, const float plane[4], float out[4]) {
    float a[4][5];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) a[r][c] = world_to_clip.m[c][r];
        a[r][4] = plane[r];
    }
    for (int i = 0; i < 4; i++) {
        int pivot = i;
        for (int r = i + 1; r < 4; r++)
            if (std::fabs(a[r][i]) > std::fabs(a[pivot][i])) pivot = r;
        if (!(std::fabs(a[pivot][i]) > 1e-9f)) return false;
        for (int c = i; c < 5; c++) {
            const float v = a[i][c];
            a[i][c] = a[pivot][c];
            a[pivot][c] = v;
        }
        for (int r = i + 1; r < 4; r++) {
            const float f = a[r][i] / a[i][i];
            for (int c = i; c < 5; c++) a[r][c] -= f * a[i][c];
        }
    }
    for (int i = 3; i >= 0; i--) {
        float v = a[i][4];
        for (int c = i + 1; c < 4; c++) v -= a[i][c] * out[c];
        out[i] = v / a[i][i];
    }
    return true;
}
}  // namespace ds
