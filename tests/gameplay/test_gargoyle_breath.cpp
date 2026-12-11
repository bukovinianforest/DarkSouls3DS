// GargoyleBreath: spawn cadence inside the clip window, growth, life, hit record, ring, flame points.
#include <cmath>
#include <cstdio>
#include "gameplay/boss/gargoyle_breath.h"

using namespace ds;
using namespace ds::gameplay;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
static_assert(sizeof(GargoyleBreath) < 4096, "fixed storage");

static const bell_gargoyle_source::BreathWindow* find(unsigned clip) {
    for (const auto& w : bell_gargoyle_source::kBreath) if (w.clip == clip) return &w;
    return nullptr;
}

int main() {
    const float dt = 1.0f / 30.0f;
    const auto* w = find(3026);
    CHECK(w);
    if (!w) return 1;
    const Vec3 o(0, 5, 0);

    // Spawn count over the clip, window pointer only while inside [start,end).
    {
        GargoyleBreath br; br.reset();
        int before_start = 0, after_end = 0, last = 0;
        float t = 0, max_age = 0;
        for (int f = 0; f < 200; ++f, t += dt) {
            const bool inside = t >= w->start && t < w->end;
            br.update(inside ? w : nullptr, t, o, 0.0f, dt);
            const int born = br.spawnedTotal() - last; last = br.spawnedTotal();
            if (t < w->start - 1e-4f) before_start += born;
            if (t >= w->end) after_end += born;
            for (int i = 0; i < GargoyleBreath::kBullets; ++i) max_age = std::fmax(max_age, br.age(i));
        }
        std::printf("spawned %d\n", br.spawnedTotal());
        CHECK(br.spawnedTotal() >= 70 && br.spawnedTotal() <= 72);
        CHECK(before_start == 0 && after_end == 0);
        CHECK(max_age < w->life);
    }
    // Radius at age 0.35 and death at 1.2.
    {
        GargoyleBreath br; br.reset();
        br.update(w, 1.52f, o, 0.0f, dt);  // one bullet at k=38 (1.52 s), age 0
        Vec3 a, b; float r = 0; int slot = -1;
        for (int i = 0; i < GargoyleBreath::kBullets; ++i) if (br.segment(i, &a, &b, &r)) slot = i;
        CHECK(slot >= 0);
        float t = 1.52f;
        while (br.age(slot) < 0.35f - 1e-3f) { t += dt; br.update(nullptr, t, o, 0.0f, dt); }
        float age = br.age(slot);
        br.segment(slot, &a, &b, &r);
        std::printf("age %f radius %f\n", age, r);
        CHECK(std::fabs(r - (0.3f + 0.9f * (age / 0.7f))) < 0.01f);
        // Exact age 0.35 s: one bullet aged by a single 0.35 s step (formula check, not a frame step).
        GargoyleBreath c; c.reset();
        c.update(w, 1.52f, o, 0.0f, dt);
        int s2 = -1; for (int i = 0; i < GargoyleBreath::kBullets; ++i) if (c.age(i) >= 0) s2 = i;
        const float a0 = c.age(s2);
        c.update(nullptr, 1.52f, o, 0.0f, 0.35f);
        c.segment(s2, &a, &b, &r);
        CHECK(std::fabs(c.age(s2) - (a0 + 0.35f)) < 1e-5f);
        CHECK(std::fabs(r - (0.3f + 0.9f * ((a0 + 0.35f) / 0.7f))) < 0.01f);
        CHECK(std::fabs(r - 0.75f) < 0.01f + 0.9f * a0 / 0.7f);
        while (br.age(slot) >= 0 && br.age(slot) < 1.2f) { t += dt; br.update(nullptr, t, o, 0.0f, dt); }
        CHECK(br.age(slot) < 0);
        CHECK(br.count() == 0);
    }
    // Direction: yaw 0 faces +Z, angle -7 degrees points slightly down; yaw pi/2 faces +X.
    {
        GargoyleBreath br; br.reset();
        br.update(w, 1.52f, o, 1.5707963f, dt);
        br.update(nullptr, 1.52f + dt, o, 1.5707963f, dt);
        Vec3 a, b; float r; int seen = 0;
        for (int i = 0; i < GargoyleBreath::kBullets; ++i) if (br.segment(i, &a, &b, &r)) {
            CHECK(b.x > o.x && std::fabs(b.z - o.z) < 1e-3f && b.y < o.y);
            ++seen;
        }
        CHECK(seen == 1);
    }
    // Clip restart resets the cursor: a new pass spawns again.
    {
        GargoyleBreath br; br.reset();
        float t = 2.0f; int n1 = 0, n2 = 0;
        for (int f = 0; f < 10; ++f, t += dt) { br.update(w, t, o, 0, dt); }
        n1 = br.count();
        br.reset();
        br.update(w, 3.0f, o, 0, dt);
        br.update(w, 1.6f, o, 0, dt);  // time going backwards
        br.update(w, 1.6f + dt, o, 0, dt);
        n2 = br.count();
        CHECK(n1 > 0 && n2 > 0);
    }
    // Hit record.
    {
        GargoyleBreath br; br.reset();
        br.update(w, 1.6f, o, 0, dt);
        CHECK(br.hitAllowed(10.0f));
        br.noteHit(10.0f);
        CHECK(!br.hitAllowed(10.0f) && !br.hitAllowed(11.49f) && br.hitAllowed(11.5f));
    }
    // Ring overflow and flame points.
    {
        GargoyleBreath br; br.reset();
        float t = w->start; for (int f = 0; f < 60; ++f, t += dt) br.update(w, t, o, 0, dt);
        CHECK(br.count() <= GargoyleBreath::kBullets && br.count() > 0);
        Vec3 pts[4]; float dia[4];
        const int n3 = br.flamePoints(pts, dia, 3);
        CHECK(n3 >= 1 && n3 <= 3);
        CHECK(br.flamePoints(pts, dia, 4) <= 4);
        for (int i = 0; i < n3; ++i) CHECK(dia[i] >= 0.6f - 1e-3f);
        br.reset();
        CHECK(br.count() == 0);
        CHECK(br.flamePoints(pts, dia, 3) == 0);
    }
    std::printf(fails ? "FAILED %d\n" : "OK\n", fails);
    return fails ? 1 : 0;
}
