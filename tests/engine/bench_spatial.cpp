// Host benchmark of the collision and navigation queries on a converted map (built -O2, no
// sanitizers):  spatial_bench <map_dir>. Host timings are relative; Old 3DS needs a console run.
#include <chrono>
#include <cstdio>
#include <string>

#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/nav/nav_query.h"
#include "engine/nav/navmesh.h"
#include "engine/profiling/spatial_benchmark.h"
#include <malloc.h>

using namespace ds;

static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    CollisionData c;
    if (loadCollision((std::string(argv[1]) + "/collision.dsc").c_str(), &c) != LoadError::None) return 1;
    CollisionWorld w;
    w.init(&c);
    CollisionQuery q;
    q.init(&w);
    NavMesh nav;
    double t0 = now();
    nav.init(&c);
    double init_ms = (now() - t0) * 1e3;
    NavQuery nq;
    nq.init(&nav, 4096);
    uint32_t rng = 1;
    auto rnd = [&](float lo, float hi) { rng = rng * 1664525u + 1013904223u; return lo + (hi - lo) * float(rng >> 8) / 16777216.0f; };
    // sample positions on the navmesh (where gameplay queries happen)
    const int N = 4000;
    static Vec3 pos[N];
    for (int i = 0; i < N; i++) {
        int p = int(rnd(0, float(nav.polyCount() - 1)));
        pos[i] = nav.centroid(p);
    }
    CollisionFilter any;
    volatile float sink = 0;
    auto bench = [&](const char* name, auto&& fn) {
        double s = now();
        uint32_t tris = 0;
        for (int i = 0; i < N; i++) {
            fn(i);
            tris += q.lastStats().exact;
        }
        double us = (now() - s) * 1e6 / N;
        printf("  %-46s %7.2f us  (%.1f exact triangle tests)\n", name, us, double(tris) / N);
    };
    printf("collision (%u triangles), per query on this host:\n", c.triangle_count);
    bench("raycast down 3 m", [&](int i) { CollisionHit h; q.raycast(pos[i] + Vec3(0, 1, 0), Vec3(0, -1, 0), 3, any, &h); sink = sink + h.distance; });
    bench("raycast horizontal 20 m", [&](int i) { CollisionHit h; q.raycast(pos[i] + Vec3(0, 1, 0), Vec3(rnd(-1, 1), 0, rnd(-1, 1)), 20, any, &h); sink = sink + h.distance; });
    bench("ground query (ray)", [&](int i) { GroundHit g; q.groundQuery(pos[i] + Vec3(0, 0.5f, 0), 0.5f, 2, 0, &g); sink = sink + g.height; });
    bench("ground query (sphere r 0.2)", [&](int i) { GroundHit g; q.groundQuery(pos[i] + Vec3(0, 0.5f, 0), 0.5f, 2, 0.2f, &g); sink = sink + g.height; });
    bench("capsule overlap r 0.4 h 1.6", [&](int i) { uint32_t t; OverlapContact oc[16]; q.overlapCapsule(pos[i] + Vec3(0, 0.45f, 0), pos[i] + Vec3(0, 1.55f, 0), 0.4f, any, oc, 16, &t); sink = sink + float(t); });
    bench("capsule sweep 0.1 m (one frame of walking)", [&](int i) { CollisionHit h; q.sweepCapsule(pos[i] + Vec3(0, 0.5f, 0), pos[i] + Vec3(0, 1.55f, 0), 0.4f, Vec3(rnd(-0.1f, 0.1f), 0, rnd(-0.1f, 0.1f)), any, &h); sink = sink + h.fraction; });
    bench("capsule sweep 2 m", [&](int i) { CollisionHit h; q.sweepCapsule(pos[i] + Vec3(0, 0.5f, 0), pos[i] + Vec3(0, 1.55f, 0), 0.4f, Vec3(rnd(-2, 2), 0, rnd(-2, 2)), any, &h); sink = sink + h.fraction; });
    printf("navigation (%u polygons, init %.2f ms):\n", nav.polyCount(), init_ms);
    NavFilter f;
    bench("nearestPoly r 2 m", [&](int i) { NavPoint p; nav.nearestPoly(pos[i] + Vec3(0.3f, 0.5f, 0.3f), 2, f, &p); sink = sink + float(p.poly); });
    bench("projectPoint", [&](int i) { NavPoint p; nav.projectPoint(pos[i] + Vec3(0, 0.5f, 0), 1, 2, f, &p); sink = sink + float(p.poly); });
    bench("surface raycast 8 m", [&](int i) { NavPoint s; nav.projectPoint(pos[i] + Vec3(0, 0.5f, 0), 1, 2, f, &s); NavRaycastHit h; if (s.poly >= 0) nav.raycast(s, pos[i] + Vec3(rnd(-8, 8), 0, rnd(-8, 8)), f, &h); sink = sink + h.fraction; });
    double s = now();
    uint32_t its = 0, ok = 0, pts = 0;
    const int P = 400;
    static NavPath path;
    for (int i = 0; i < P; i++) {
        NavPoint a, b;
        a.poly = int(rnd(0, float(nav.polyCount() - 1)));
        b.poly = int(rnd(0, float(nav.polyCount() - 1)));
        a.pos = nav.centroid(a.poly);
        b.pos = nav.centroid(b.poly);
        if (nq.findPath(a, b, f, &path, 8192) == NavStatus::Success) ok++;
        its += path.iterations;
        pts += path.point_count;
    }
    double us = (now() - s) * 1e6 / P;
    printf("  %-46s %7.1f us  (%.0f iterations, %.1f waypoints, %u/%d found)\n", "findPath, random pair across the map", us,
           double(its) / P, double(pts) / P, ok, P);
    // the benchmark module the 3DS app runs with bench_spatial=1: every broad phase, nav once
    SpatialBenchEnv env;
    env.nav = &nav;
    env.query = &nq;
    env.ticks = []() -> uint64_t { return uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()); };
    env.ticks_per_us = 1e3;  // steady_clock ticks are nanoseconds here
    env.heap_in_use = []() -> long { return long(mallinfo2().uordblks); };
    CollisionBvh bvh;
    t0 = now();
    LoadError be = loadCollisionBvh((std::string(argv[1]) + "/collision.bvh").c_str(), c, &bvh);
    printf("collision.bvh: %s (%.1f ms)\n", loadErrorString(be), (now() - t0) * 1e3);
    SpatialBenchResult res[64];
    uint32_t nres = 0;
    const char* names[4] = {"file4m", "grid2m", "grid1m", "bvh"};
    for (int v = 0; v < 4; v++) {
        CollisionQueryConfig qc;
        qc.broad_phase = v == 0 ? CollisionBroadPhase::FileGrid : (v == 3 ? CollisionBroadPhase::Bvh : CollisionBroadPhase::Grid);
        qc.grid_cell = v == 1 ? 2.0f : 1.0f;
        qc.bvh = be == LoadError::None ? &bvh : nullptr;
        CollisionQuery vq;
        t0 = now();
        if (!vq.init(&w, qc)) {
            printf("  %s: %s\n", names[v], vq.lastError());
            continue;
        }
        printf("  %s: index %u B, owned %u B, init %.1f ms\n", names[v], vq.indexBytes(), vq.ownedBytes(), (now() - t0) * 1e3);
        env.collision = &vq;
        SpatialBenchConfig bc;
        bc.label = names[v];
        bc.nav_tests = v == 0;
        nres += runSpatialBenchmark(env, bc, res + nres, 64 - nres);
    }
    if (be == LoadError::None) freeCollisionBvh(&bvh);
    printf("spatial benchmark module (median / p95 / p99 / max us, spread of round medians):\n");
    for (uint32_t i = 0; i < nres; i++)
        printf("  %-7s %-22s %7.2f %7.2f %7.2f %8.2f  spread %4.1f%%  tris %6.1f cand %7.1f nodes %6.1f it %6.1f found %u/%u heap %+ld\n",
               res[i].label, res[i].name, res[i].median_us, res[i].p95_us, res[i].p99_us, res[i].max_us, res[i].round_median_spread * 100,
               res[i].triangles, res[i].candidates, res[i].nav_nodes, res[i].nav_iterations, res[i].found, res[i].count,
               res[i].heap_delta);
    writeSpatialBenchCsv(stdout, res, nres);
    w.shutdown();
    freeCollision(&c);
    return sink > 0 ? 0 : 0;
}
