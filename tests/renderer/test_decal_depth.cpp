// Map decals against the surface they lie on (engine/renderer/fog_curve.h, decalDepthMapping): the depth the PICA200
// compares, with its 16-bit mantissas and the 24-bit buffer, for both depth modes. The order of the steps is the one of
// Azahar's fragment shader; a model on the PC, not a picture from the console.
#include "engine/math3d.h"
#include "engine/renderer/fog_curve.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
using namespace ds;
static unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
constexpr float kNear = .15f;
const float kFocal = 1 / std::tan(55.f * 3.14159265f / 360);  // of the 240-pixel side
constexpr FogDepthMode kModes[] = {FogDepthMode::Perspective, FogDepthMode::Linear};
// The far planes: the game's own (32 m of draw distance and 20 m more), and those of cutscenes that film past the wall of fog.
constexpr float kGameFar = 52, kFarPlanes[] = {kGameFar, 100, 300};

// 16 bits of mantissa: dropped as libctru's f32tof24 does, or rounded.
float f24(float v, bool nearest = false) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    if (nearest) u += 0x40u;
    u &= ~0x7Fu;
    std::memcpy(&v, &u, 4);
    return v;
}
// What the surfaces below are drawn with.
DepthMapping plainMapping(FogDepthMode mode) { return {fogDepthScale(mode, kNear), 0}; }
// citro3d's projection: z/w is -1 at the near plane and 0 at the far one.
double mapped(FogDepthMode mode, DepthMapping m, double z, double zfar) {
    const double over_w = (kNear * z - zfar * kNear) / (zfar - kNear) / z;
    return (over_w * m.scale + m.offset) * (mode == FogDepthMode::Linear ? z : 1.0);
}
// How much nearer the decal answers than it is, in metres, from the numbers the GPU registers hold.
double nearer(FogDepthMode mode, double z, double zfar) {
    const DepthMapping m = decalDepthMapping(mode, kNear, float(zfar));
    const double wanted = mapped(mode, {f24(m.scale), f24(m.offset)}, z, zfar);
    const DepthMapping plain{f24(fogDepthScale(mode, kNear)), 0};
    double lo = z * .9, hi = z;
    for (int i = 0; i < 60; i++) {
        const double mid = (lo + hi) / 2;
        (mapped(mode, plain, mid, zfar) > wanted ? lo : hi) = mid;
    }
    return z - lo;
}

// Corners in the 16-bit steps of their map chunk.
struct Triangle { int q[3][3]; };
struct Gpu {
    FogDepthMode mode;
    float zfar;
    bool nearest;
    float r(float v) const { return f24(v, nearest); }

    // The 24-bit depth of a triangle at a pixel of the 400x240 screen (centre 0, 0); -1 outside it. `view`: steps to
    // camera space, which looks along -z.
    int32_t depth(const Triangle& t, const Mat4& view, bool as_decal, float px, float py) const {
        const DepthMapping m = as_decal ? decalDepthMapping(mode, kNear, zfar) : plainMapping(mode);
        const float scale = f24(m.scale), offset = f24(m.offset), range = kNear - zfar;
        float row[4][4];  // the vertex uniforms: x, y, z and w
        for (int c = 0; c < 4; c++) {
            row[0][c] = f24(view.m[0][c] * kFocal);
            row[1][c] = f24(view.m[1][c] * kFocal);
            row[2][c] = f24(view.m[2][c] * (kNear / range) + (c == 3 ? zfar * kNear / range : 0));
            row[3][c] = f24(-view.m[2][c]);
        }
        float x[3], y[3], over_w[3], inverse_w[3];
        for (int i = 0; i < 3; i++) {
            float clip[4];
            for (int k = 0; k < 4; k++) {
                float sum = 0;
                for (int c = 0; c < 4; c++) sum = r(sum + r(row[k][c] * (c < 3 ? float(t.q[i][c]) : 1.f)));
                clip[k] = sum;
            }
            if (clip[3] < kNear) return -1;
            inverse_w[i] = r(1 / clip[3]);
            x[i] = clip[0] * inverse_w[i] * 120;
            y[i] = clip[1] * inverse_w[i] * 120;
            over_w[i] = r(clip[2] * inverse_w[i]);
        }
        const double area = double(x[1] - x[0]) * (y[2] - y[0]) - double(x[2] - x[0]) * (y[1] - y[0]);
        if (std::fabs(area) < 1e-6) return -1;
        const double u = (double(px - x[0]) * (y[2] - y[0]) - double(x[2] - x[0]) * (py - y[0])) / area;
        const double v = (double(x[1] - x[0]) * (py - y[0]) - double(px - x[0]) * (y[1] - y[0])) / area;
        if (u < 0 || v < 0 || u + v > 1) return -1;
        const auto blend = [&](const float* q) { return r(float((1 - u - v) * q[0] + u * q[1] + v * q[2])); };
        float d = r(r(blend(over_w) * scale) + offset);
        if (mode == FogDepthMode::Linear) d = r(d * r(1 / blend(inverse_w)));
        return int32_t(std::fmin(1.f, std::fmax(0.f, d)) * double(0xFFFFFF));
    }
};

struct Count { unsigned pixels = 0, won = 0, changed = 0, pairs = 0; };

// A decal on a floor or wall `distance` away: two triangles of one plane that share no corner, as chunks store them.
// `ahead`: the base stands that far before the decal, towards the camera. The camera goes 1.3 cm a frame, three frames.
void look(std::mt19937& rng, const Gpu& gpu, float distance, float ahead, bool as_decal, Count* out) {
    auto any = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    constexpr float kStep = 1 / 2048.f;  // the usual one of the converted maps
    const int axis = int(rng() % 3);
    Vec3 back;                           // from the surface to the camera
    do {
        back = Vec3(any(-1, 1), any(-1, 1), any(-1, 1));
        back = back * (1 / std::fmax(1e-3f, length(back)));
    } while ((&back.x)[axis] < .15f);
    Triangle base, decal;
    for (Triangle* t : {&base, &decal}) {
        const float turn = any(0, 6.28f);
        for (int i = 0; i < 3; i++) {
            const float angle = turn + 2.0944f * float(i) + any(-.3f, .3f), radius = any(.5f, 1.5f) / kStep;
            t->q[i][axis] = t == &base ? int(std::lround(ahead * (&back.x)[axis] / kStep)) : 0;
            t->q[i][(axis + 1) % 3] = int(std::cos(angle) * radius);
            t->q[i][(axis + 2) % 3] = int(std::sin(angle) * radius);
        }
    }
    // The chunk lies anywhere on the map: what the steps are added to reaches the view matrix only.
    const Vec3 aim = back * -1 + Vec3(any(-.15f, .15f), any(-.15f, .15f), any(-.15f, .15f));
    const Vec3 ahead_dir = aim * (1 / length(aim));
    Vec3 right = cross(ahead_dir, std::fabs(ahead_dir.y) < .95f ? Vec3(0, 1, 0) : Vec3(1, 0, 0));
    right = right * (1 / length(right));
    const Vec3 rows[3] = {right, cross(right, ahead_dir), ahead_dir * -1};
    int8_t before[16][16];
    float cx = 0, cy = 0;
    for (int frame = 0; frame < 3; frame++) {
        const Vec3 eye = back * distance + Vec3(.01f, .003f, .008f) * float(frame);
        Mat4 view;
        for (int k = 0; k < 3; k++) {
            view.m[k][0] = rows[k].x * kStep, view.m[k][1] = rows[k].y * kStep, view.m[k][2] = rows[k].z * kStep;
            view.m[k][3] = -dot(rows[k], eye);
        }
        if (!frame) {
            cx = std::floor(view.m[0][3] / -view.m[2][3] * kFocal * 120);
            cy = std::floor(view.m[1][3] / -view.m[2][3] * kFocal * 120);
        }
        for (int i = 0; i < 16; i++)
            for (int j = 0; j < 16; j++) {
                const float px = cx + float(i - 8) + .5f, py = cy + float(j - 8) + .5f;
                const int32_t under = gpu.depth(base, view, false, px, py), over = gpu.depth(decal, view, as_decal, px, py);
                const int8_t won = under < 0 || over < 0 ? -1 : over > under;  // GPU_GREATER, the decal is drawn later
                if (won >= 0) {
                    ++out->pixels;
                    out->won += unsigned(won);
                    if (frame && before[i][j] >= 0) { ++out->pairs; out->changed += won != before[i][j]; }
                }
                before[i][j] = won;
            }
    }
}
}  // namespace

int main() {
    // The game's own far plane keeps the register values it was checked with, bit for bit.
    const auto bits = [](float v) { uint32_t u; std::memcpy(&u, &v, 4); return u; };
    const DepthMapping game[2] = {decalDepthMapping(FogDepthMode::Perspective, kNear, kGameFar), decalDepthMapping(FogDepthMode::Linear, kNear, kGameFar)};
    std::printf("registers at 52 m: perspective %08x %08x, linear %08x %08x\n", bits(game[0].scale), bits(game[0].offset), bits(game[1].scale), bits(game[1].offset));
    CHECK(bits(game[0].scale) == 0xbf801898 && bits(game[0].offset) == 0x3611b77e &&
          bits(game[1].scale) == 0xc0d5576f && bits(game[1].offset) == 0x372e3b2e);
    // By how much, with the numbers as the registers hold them.
    for (FogDepthMode mode : kModes)
        for (float zfar : {45.f, 52.f, 100.f, 300.f}) {
            std::printf("%s far %3.0f m:", mode == FogDepthMode::Linear ? "linear     " : "perspective", double(zfar));
            for (float z : {2.f, 5.f, 10.f, 20.f}) {
                const double mm = nearer(mode, z, zfar) * 1000;
                std::printf("  %.0f m %.2f mm", double(z), mm);
                const double wanted = mode == FogDepthMode::Linear ? std::fmax(2., 3 * double(zfar) / 52 - 1) + .5 * double(z) : .75 * double(z);
                CHECK(std::fabs(mm - wanted) < .02 * wanted + double(zfar) * .01);  // one step of the scale register
                CHECK(mm < 15.5 || (zfar > 100 && mm < 28));
            }
            std::printf("\n");
        }
    // The fog reads the same depth: no visible step of it along the whole wall.
    for (float zfar : kFarPlanes) for (FogDepthMode mode : kModes) {
        FogCurve source;
        source.begin = -150, source.end = 70, source.density = .65f;
        float clear[kFogLutEntries];
        fogVisibilityLut(fogWallCurve(source, 22.5f), kNear, zfar, clear, mode);
        const DepthMapping plain = plainMapping(mode), pulled = decalDepthMapping(mode, kNear, zfar);
        const auto seen = [&](DepthMapping m, double z) {
            const double at = std::fmin(128.0, std::fmax(0.0, mapped(mode, m, z, zfar) * 128));
            const int i = std::min(127, int(at));
            return clear[i] + (clear[i + 1] - clear[i]) * (at - i);
        };
        double worst = 0;
        for (double z = .2; z < double(zfar); z += .01) worst = std::fmax(worst, std::fabs(seen(plain, z) - seen(pulled, z)));
        std::printf("far %3.0f m: fog shift at most %.2f of 255\n", double(zfar), worst * 255);
        CHECK(worst * 255 < 1);
    }
    std::mt19937 rng(20270102);
    for (float zfar : kFarPlanes) for (FogDepthMode mode : kModes)
        for (bool nearest : {false, true}) {
            const Gpu gpu{mode, zfar, nearest};
            // What surely stands in front: past the share of the distance, the constant lift and the rounding, which grow in Linear
            // mode with the far plane.
            const float clear = .006f * (mode == FogDepthMode::Linear ? zfar / kGameFar : 1);
            for (float distance : {2.f, 5.f, 10.f, 20.f}) {
                Count flat, pulled, hidden, close;
                for (int i = 0; i < 150; i++) {
                    look(rng, gpu, distance, 0, false, &flat);
                    look(rng, gpu, distance, 0, true, &pulled);
                    look(rng, gpu, distance, .05f, true, &hidden);
                    look(rng, gpu, distance, .00075f * distance + clear, true, &close);
                }
                std::printf("far %3.0f m %s %s %4.0f m: plain wins %.3f, changes %.3f; pulled wins %.5f, changes %.5f (%u pixels); 5 cm behind wins %u; "
                            "%.1f mm behind wins %u\n", double(zfar), mode == FogDepthMode::Linear ? "linear     " : "perspective", nearest ? "rounded" : "cut    ",
                            double(distance), double(flat.won) / flat.pixels, double(flat.changed) / flat.pairs, double(pulled.won) / pulled.pixels,
                            double(pulled.changed) / pulled.pairs, pulled.pixels, hidden.won, (.00075 * double(distance) + double(clear)) * 1000, close.won);
                CHECK(pulled.pixels > 20000 && hidden.pixels > 20000);
                CHECK(flat.won < flat.pixels * 9 / 10 && flat.changed > flat.pairs / 50);  // the defect is in the model
                CHECK(pulled.won == pulled.pixels);
                CHECK(hidden.won == 0 && close.won == 0);
            }
        }
    std::printf("decal depth checks=%u failures=0; not a console picture\n", checks);
}
