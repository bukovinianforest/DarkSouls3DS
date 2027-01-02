// A world plane in clip coordinates (engine/renderer/clip_plane.h), as the PICA200 uses it: both eyes, the screen's
// tilted projection, the GPU's 24-bit floats.
#include "engine/renderer/clip_plane.h"
#include "engine/renderer/stereo_view.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
using namespace ds;
static unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
constexpr float kPi = 3.14159265f;
// citro3d's Mtx_PerspTilt(fovy, C3D_AspectRatioTop, near, far, right-handed) with worldProjection's eye shift.
Mat4 projection(float fovy, float near, float far, float eye) {
    Mat4 p{};
    const float t = std::tan(fovy * .5f);
    p.m[0][1] = 1 / t;
    p.m[1][0] = -1 / (t * (400.f / 240.f));
    p.m[2][2] = near / (near - far);
    p.m[2][3] = far * near / (near - far);
    p.m[3][2] = -1;
    if (eye != 0) {
        const StereoShift s = stereoShift(eye, -p.m[1][0]);
        p.m[1][3] = s.translation;
        p.m[1][2] = s.shear;
    }
    return p;
}
void transform(const Mat4& m, const Vec3& p, float out[4]) {
    for (int r = 0; r < 4; r++) out[r] = m.m[r][0] * p.x + m.m[r][1] * p.y + m.m[r][2] * p.z + m.m[r][3];
}
float dot4(const float a[4], const float b[4]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; }
// 16 bits of mantissa, the rest dropped (libctru's f32tof24).
float f24(float v) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    u &= ~0x7Fu;
    std::memcpy(&v, &u, 4);
    return v;
}
}  // namespace

int main() {
    std::mt19937 rng(1460);
    auto any = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    const float ceiling = 33.9f, lift[4] = {0, -1, 0, ceiling};
    float worst = 0, worst_gpu = 0;
    for (int view_i = 0; view_i < 4000; view_i++) {
        // Anywhere round the lift shaft of Firelink, looking anywhere, above the ceiling too.
        const Vec3 eye(-7.22f + any(-24, 24), any(-45, 60), -108.07f + any(-24, 24));
        const Mat4 view = viewMatrix(eye, any(-kPi, kPi), any(-1.5f, 1.5f));
        const float fovy = any(.5f, 1.2f), far = any(45, 100);
        for (float side : {0.f, -1.f, 1.f}) {
            const Mat4 clip = projection(fovy, .15f, far, side * stereoHalfSeparation(any(.1f, 1))) * view;
            float plane[4];
            CHECK(clipSpacePlane(clip, lift, plane));
            float gpu[4];
            for (int k = 0; k < 4; k++) gpu[k] = f24(plane[k]);
            for (int i = 0; i < 24; i++) {
                // The chains' places; some are behind the eye, where the plane must hold as well.
                const Vec3 p(-7.22f + any(-1.5f, 1.5f), any(-45, 107), -108.07f + any(-2.5f, 2.5f));
                float c[4], g[4];
                transform(clip, p, c);
                const float want = ceiling - p.y;
                worst = std::fmax(worst, std::fabs(dot4(plane, c) - want));
                for (int k = 0; k < 4; k++) g[k] = f24(c[k]);
                float sum = 0;
                for (int k = 0; k < 4; k++) sum = f24(sum + f24(gpu[k] * g[k]));
                worst_gpu = std::fmax(worst_gpu, std::fabs(sum - want));
                if (std::fabs(want) > .05f) CHECK((sum >= 0) == (want > 0));
            }
        }
    }
    std::printf("clip plane: worst error %.2f mm, with the GPU's floats %.2f mm\n", worst * 1000, worst_gpu * 1000);
    CHECK(worst < .005f && worst_gpu < .02f);
    // Any plane, any invertible matrix.
    for (int i = 0; i < 2000; i++) {
        Mat4 m;
        for (auto& row : m.m)
            for (float& v : row) v = any(-2, 2);
        for (int k = 0; k < 4; k++) m.m[k][(k + i) % 4] += 9;
        const float plane[4] = {any(-1, 1), any(-1, 1), any(-1, 1), any(-20, 20)};
        float out[4], c[4];
        CHECK(clipSpacePlane(m, plane, out));
        const Vec3 p(any(-9, 9), any(-9, 9), any(-9, 9));
        transform(m, p, c);
        CHECK(std::fabs(dot4(out, c) - (plane[0] * p.x + plane[1] * p.y + plane[2] * p.z + plane[3])) < .001f);
    }
    float out[4];
    CHECK(!clipSpacePlane(Mat4{}, lift, out));
    std::printf("clip plane: %u checks\n", checks);
}
