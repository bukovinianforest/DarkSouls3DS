#pragma once
#include "../math3d.h"

namespace ds {

// Keeps -ffast-math from adding `sum` and what comes after it in another order.
inline float inOrder(float sum) {
#if defined(__has_builtin)
#if __has_builtin(__builtin_assoc_barrier)
    return __builtin_assoc_barrier(sum);
#endif
#endif
    return sum;
}

// view * dequantMatrix(scale, offset) without the products that are zero. The sum has the order the compiler gives
// that product in renderer.cpp, so both have the same bits: fast_submit=2 compares them on every chunk drawn.
// `Matrix`: rows r[0..3] with x, y, z, w (C3D_Mtx).
template <typename Matrix>
inline void chunkView(const Mat4& view, const float scale[3], const float offset[3], Matrix* out) {
    for (int i = 0; i < 4; i++) {
        const float* v = view.m[i];
        out->r[i].x = v[0] * scale[0];
        out->r[i].y = v[1] * scale[1];
        out->r[i].z = v[2] * scale[2];
        out->r[i].w = inOrder(inOrder(v[2] * offset[2] + v[1] * offset[1]) + v[0] * offset[0]) + v[3];
    }
}

}  // namespace ds
