// Finite checks that survive -ffast-math. The 3DS build compiles most files with -ffast-math, which
// implies -ffinite-math-only: devkitARM GCC then folds std::isfinite(x) to `true` and std::isnan(x)
// to `false`, so validation written with them silently disappears on the console while host tests
// (built without fast-math) still pass. These helpers test the exponent bits instead and compile to
// the same check under every flag set. Platform independent, header only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "../math3d.h"

namespace ds {

// false for +-inf and NaN (all exponent bits set)
inline bool isFinite(float x) {
    uint32_t u;
    std::memcpy(&u, &x, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

inline bool isFinite(const Vec3& v) { return isFinite(v.x) && isFinite(v.y) && isFinite(v.z); }

inline bool allFinite(const float* p, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (!isFinite(p[i])) return false;
    return true;
}

}  // namespace ds
