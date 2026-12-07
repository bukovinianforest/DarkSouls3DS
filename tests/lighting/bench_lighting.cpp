// CPU cost of the lighting module on this PC (-O2 -ffast-math like the 3DS build, no sanitizers).
//   lighting_bench [lighting.dsl collision.dsc]   real map data if given, else a synthetic map
// PC numbers only: they rank the parts of the module; the Old 3DS cost comes from LightingPreview.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "lighting/lighting_file.h"
#include "lighting/lighting_system.h"
#include "lighting_fixture.h"

using namespace ds;
using Clock = std::chrono::steady_clock;

static volatile float g_sink;

static double nsSince(Clock::time_point t0, int n) {
    return std::chrono::duration<double, std::nano>(Clock::now() - t0).count() / n;
}

struct Names {
    std::vector<const char*> names;
};
static const char* namesFn(const void* ctx, uint32_t i) { return static_cast<const Names*>(ctx)->names[i]; }
static const char* collFn(const void* ctx, uint32_t i) { return static_cast<const CollisionData*>(ctx)->parts[i].name; }

int main(int argc, char** argv) {
    LightingData d;
    CollisionData coll;
    Names names;
    LightingSystem sys;
    LightingConfig cfg;
    cfg.scene_fog_color[0] = cfg.scene_fog_color[1] = cfg.scene_fog_color[2] = 0.48f;
    std::vector<Vec3> probes;
    bool ok = false;
    if (argc == 3) {
        ok = loadLighting(argv[1], &d) == LoadError::None && loadCollision(argv[2], &coll) == LoadError::None &&
             sys.init(&d, collFn, &coll, coll.part_count, cfg);
        for (uint32_t i = 0; ok && i < coll.part_count; i++) {
            const dsf::CollPart& p = coll.parts[i];
            probes.push_back(Vec3((p.aabb_min[0] + p.aabb_max[0]) * 0.5f, p.aabb_min[1] + 1.0f,
                                  (p.aabb_min[2] + p.aabb_max[2]) * 0.5f));
        }
        for (uint32_t i = 0; ok && i < d.point_count; i++)  // characters next to every light, too
            probes.push_back(Vec3(d.points[i].pos[0] + 0.7f, d.points[i].pos[1] - 0.5f, d.points[i].pos[2]));
        printf("real map: %u zones, %u point lights, %u collision parts\n", d.zone_count, d.point_count,
               coll.part_count);
    } else {
        fixture::Lighting l = fixture::standard();
        l.points.clear();
        for (int i = 0; i < 30; i++) l.points.push_back(fixture::point(float(i % 6) * 6, 1, float(i / 6) * 6, 0.3f, 0.5f, 3.5f));
        const std::vector<uint8_t> f = fixture::build(l);
        ok = parseLighting(fixture::mallocCopy(f), uint32_t(f.size()), &d) == LoadError::None;
        names.names = {"hA", "hB", "hC"};
        ok = ok && sys.init(&d, namesFn, &names, 3, cfg);
        for (int i = 0; i < 64; i++) probes.push_back(Vec3(float(i % 8) * 4, 1, float(i / 8) * 4));
        printf("synthetic map: 3 zones, 30 point lights\n");
    }
    if (!ok) {
        fprintf(stderr, "lighting_bench: could not load the data\n");
        return 1;
    }
    const uint32_t parts = argc == 3 ? coll.part_count : 3;
    const float env[3][4] = {{0.05f, 0.1f, 0.0f, 0.3f}, {0.05f, 0.1f, 0.0f, 0.3f}, {0.05f, 0.1f, 0.0f, 0.3f}};
    int first = 0;
    while (first < int(parts) && sys.zoneOfPart(first) < 0) first++;
    sys.update(first, 1.0f / 30);

    // characterLight: one call per drawn character per frame.
    const int kCalls = 200000;
    lighting::CharacterLight out;
    uint32_t applied = 0, considered = 0, frames = 0;
    Clock::time_point t0 = Clock::now();
    for (int i = 0; i < kCalls; i++) {
        if (i % 16 == 0) {
            applied += sys.stats().lights_applied;
            considered += sys.stats().lights_considered;
            frames++;
            sys.update(first, 0.0f);  // settled, resets the per-frame counters
        }
        sys.characterLight(probes[size_t(i) % probes.size()], env, &out);
        g_sink = out.sh[0][3];
    }
    const double per_char = nsSince(t0, kCalls);
    printf("characterLight: %.0f ns/call (%.2f lights in the box test, %.2f applied per call)\n", per_char,
           double(considered) / (frames * 16.0), double(applied) / (frames * 16.0));

    // update(): settled (the common frame) and during a zone blend (two 129-entry LUT mixes).
    const int kUpdates = 200000;
    t0 = Clock::now();
    for (int i = 0; i < kUpdates; i++) sys.update(first, 1.0f / 30);
    printf("update settled: %.0f ns\n", nsSince(t0, kUpdates));
    int other = first + 1;
    while (other < int(parts) && (sys.zoneOfPart(other) < 0 || sys.zoneOfPart(other) == sys.zoneOfPart(first)))
        other++;
    if (other < int(parts)) {
        double total = 0;
        int n = 0;
        for (int r = 0; r < 2000; r++) {
            sys.update(r % 2 ? first : other, 0.0f);  // zone change: retarget
            t0 = Clock::now();
            for (int i = 0; i < 29; i++) sys.update(r % 2 ? first : other, 1.0f / 30);
            total += nsSince(t0, 29) * 29;
            n += 29;
        }
        printf("update blending: %.0f ns (fog LUT mixes: %u)\n", total / n, sys.stats().fog_rebuilds);
    }

    // parse + validate the file (load time; one per map load).
    std::vector<uint8_t> copy(d.data, d.data + d.size);
    const int kParses = 20000;
    t0 = Clock::now();
    for (int i = 0; i < kParses; i++) {
        LightingData tmp;
        uint8_t* buf = fixture::mallocCopy(copy);
        if (parseLighting(buf, uint32_t(copy.size()), &tmp) == LoadError::None) freeLighting(&tmp);
        else free(buf);
    }
    printf("parse+validate %u bytes: %.0f ns\n", d.size, nsSince(t0, kParses));
    printf("resident: file %u bytes + part map %u bytes + LightingSystem %zu bytes\n", d.size,
           uint32_t(parts * sizeof(uint16_t)), sizeof(LightingSystem));
    sys.shutdown();
    freeLighting(&d);
    if (argc == 3) freeCollision(&coll);
    return 0;
}
