#include "spatial_benchmark.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace ds {

namespace {

struct Rng {
    uint32_t s;
    uint32_t next() {
        s = s * 1664525u + 1013904223u;
        return s >> 8;
    }
    float unit() { return float(next()) / 16777216.0f; }
    float range(float lo, float hi) { return lo + (hi - lo) * unit(); }
};

void sortTicks(uint64_t* v, uint32_t n) {  // insertion sort is enough for a few hundred samples
    for (uint32_t i = 1; i < n; i++) {
        uint64_t x = v[i];
        uint32_t j = i;
        while (j > 0 && v[j - 1] > x) {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = x;
    }
}

}  // namespace

uint32_t runSpatialBenchmark(const SpatialBenchEnv& env, const SpatialBenchConfig& cfg, SpatialBenchResult* out,
                             uint32_t max) {
    if (!env.collision || !env.collision->valid() || !env.nav || !env.nav->valid() || !env.query || !env.ticks ||
        cfg.samples == 0 || cfg.rounds == 0)
        return 0;
    const NavMesh& nav = *env.nav;
    NavFilter nf;
    CollisionFilter cf;
    // Deterministic sample positions: centroids of walkable polygons.
    const uint32_t n_pos = cfg.samples;
    Vec3* pos = static_cast<Vec3*>(malloc(sizeof(Vec3) * n_pos));
    int* poly = static_cast<int*>(malloc(sizeof(int) * n_pos));
    uint64_t* t = static_cast<uint64_t*>(malloc(sizeof(uint64_t) * cfg.samples * cfg.rounds));
    uint64_t* round_t = static_cast<uint64_t*>(malloc(sizeof(uint64_t) * cfg.samples));
    NavPath* path = static_cast<NavPath*>(malloc(sizeof(NavPath)));
    if (!pos || !poly || !t || !round_t || !path) {
        free(pos);
        free(poly);
        free(t);
        free(round_t);
        free(path);
        return 0;
    }
    Rng rng{cfg.seed ? cfg.seed : 1};
    for (uint32_t i = 0; i < n_pos; i++) {
        int p;
        do p = int(rng.next() % nav.polyCount());
        while (!nav.passable(p, nf) || nav.polyTransition(p) != NavTransition::Walk);
        poly[i] = p;
        pos[i] = nav.centroid(p);
    }
    // Pairs for A*: short (1..10 m) and long (> 40 m) trips between sample positions, picked once.
    int* pairs = static_cast<int*>(malloc(sizeof(int) * n_pos * 4));
    uint32_t n_short = 0, n_long = 0;
    uint32_t n_written = 0;
    // fn(sample, &found, &tris, &cands, &nodes, &iters, &own): when fn sets `own` (ticks), that is the
    // sample's time instead of the whole call (for timing one phase of a longer operation).
    auto test = [&](const char* name, auto&& fn) {
        if (n_written >= max) return;
        SpatialBenchResult& r = out[n_written++];
        r = SpatialBenchResult();
        r.label = cfg.label ? cfg.label : "";
        r.name = name;
        double tris = 0, cands = 0, nodes = 0, iters = 0;
        double spread_min = 1e300, spread_max = 0;
        long heap0 = env.heap_in_use ? env.heap_in_use() : 0;
        uint32_t k = 0;
        for (uint32_t round = 0; round < cfg.rounds; round++) {
            for (uint32_t i = 0; i < cfg.samples; i++) {
                bool found = false;
                double a = 0, b = 0, c = 0, d = 0;
                uint64_t own = ~0ull;
                uint64_t t0 = env.ticks();
                fn(i, &found, &a, &b, &c, &d, &own);
                uint64_t dt = env.ticks() - t0;
                if (own != ~0ull) dt = own;
                t[k++] = dt;
                round_t[i] = dt;
                r.found += found ? 1 : 0;
                tris += a;
                cands += b;
                nodes += c;
                iters += d;
            }
            sortTicks(round_t, cfg.samples);
            double med = double(round_t[cfg.samples / 2]);
            spread_min = med < spread_min ? med : spread_min;
            spread_max = med > spread_max ? med : spread_max;
        }
        r.heap_delta = env.heap_in_use ? env.heap_in_use() - heap0 : 0;
        sortTicks(t, k);
        double sum = 0;
        for (uint32_t i = 0; i < k; i++) sum += double(t[i]);
        auto us = [&](uint64_t ticks) { return double(ticks) / env.ticks_per_us; };
        r.count = k;
        r.median_ticks = t[k / 2];
        r.max_ticks = t[k - 1];
        r.median_us = us(t[k / 2]);
        r.p95_us = us(t[(k * 95) / 100 < k ? (k * 95) / 100 : k - 1]);
        r.p99_us = us(t[(k * 99) / 100 < k ? (k * 99) / 100 : k - 1]);
        r.max_us = us(t[k - 1]);
        r.mean_us = sum / k / env.ticks_per_us;
        r.round_median_spread = spread_min > 0 ? (spread_max - spread_min) / spread_min : 0.0;
        r.triangles = tris / k;
        r.candidates = cands / k;
        r.nav_nodes = nodes / k;
        r.nav_iterations = iters / k;
    };
    const CollisionQuery& q = *env.collision;
    auto colStats = [&](double* tris, double* cands, double* nodes) {  // nodes: grid cells or BVH nodes visited
        *tris = q.lastStats().exact;
        *cands = q.lastStats().triangles;
        *nodes = q.lastStats().cells;
    };
    // Per-sample random parameters are derived from the sample index so every round repeats them.
    auto dirOf = [&](uint32_t i) {
        float a = float((i * 2654435761u) >> 8) / 16777216.0f * 6.2831853f;
        return Vec3(std::cos(a), 0, std::sin(a));
    };
    if (cfg.collision_tests) {
        test("raycast_10m", [&](uint32_t i, bool* f, double* tr, double* ca, double* nd, double*, uint64_t*) {
            CollisionHit h;
            *f = q.raycast(pos[i] + Vec3(0, 1.2f, 0), dirOf(i), 10.0f, cf, &h);
            colStats(tr, ca, nd);
        });
        test("ground_ray", [&](uint32_t i, bool* f, double* tr, double* ca, double* nd, double*, uint64_t*) {
            GroundHit g;
            *f = q.groundQuery(pos[i] + Vec3(0, 0.5f, 0), 0.5f, 2.5f, 0.0f, &g);
            colStats(tr, ca, nd);
        });
        test("ground_sphere_r0.2", [&](uint32_t i, bool* f, double* tr, double* ca, double* nd, double*, uint64_t*) {
            GroundHit g;
            *f = q.groundQuery(pos[i] + Vec3(0, 0.5f, 0), 0.5f, 2.5f, 0.2f, &g);
            colStats(tr, ca, nd);
        });
        test("capsule_sweep_0.5m", [&](uint32_t i, bool* f, double* tr, double* ca, double* nd, double*, uint64_t*) {
            CollisionHit h;
            Vec3 a = pos[i] + Vec3(0, 0.45f, 0), b = pos[i] + Vec3(0, 1.55f, 0);
            *f = q.sweepCapsule(a, b, 0.4f, dirOf(i) * 0.5f, cf, &h);
            colStats(tr, ca, nd);
        });
        test("capsule_overlap", [&](uint32_t i, bool* f, double* tr, double* ca, double* nd, double*, uint64_t*) {
            OverlapContact c[16];
            uint32_t total = 0;
            q.overlapCapsule(pos[i] + Vec3(0, 0.35f, 0), pos[i] + Vec3(0, 1.55f, 0), 0.4f, cf, c, 16, &total);
            *f = total > 0;
            colStats(tr, ca, nd);
        });
        test("depenetration", [&](uint32_t i, bool* f, double* tr, double* ca, double* nd, double*, uint64_t*) {
            Vec3 off;
            *f = q.computePenetration(pos[i] + Vec3(0, 0.3f, 0), pos[i] + Vec3(0, 1.5f, 0), 0.4f, cf, &off, 4) > 0;
            colStats(tr, ca, nd);
        });
        // What one character's movement frame asks for: feet on the ground, a step plus a slide along
        // what it hit, a line-of-sight ray and the navmesh position, timed as one block.
        test("frame_set", [&](uint32_t i, bool* f, double* tr, double* ca, double* nd, double*, uint64_t*) {
            GroundHit g;
            CollisionHit h1, h2, h3;
            NavPoint p;
            Vec3 dir = dirOf(i), side(-dir.z, 0, dir.x);
            Vec3 a = pos[i] + Vec3(0, 0.45f, 0), b = pos[i] + Vec3(0, 1.55f, 0);
            bool any = q.groundQuery(pos[i] + Vec3(0, 0.5f, 0), 0.5f, 2.5f, 0.0f, &g);
            double t = q.lastStats().exact, c = q.lastStats().triangles, cells = q.lastStats().cells;
            any |= q.sweepCapsule(a, b, 0.4f, dir * 0.5f, cf, &h1);
            t += q.lastStats().exact;
            c += q.lastStats().triangles;
            cells += q.lastStats().cells;
            any |= q.sweepCapsule(a, b, 0.4f, side * 0.5f, cf, &h2);
            t += q.lastStats().exact;
            c += q.lastStats().triangles;
            cells += q.lastStats().cells;
            any |= q.raycast(pos[i] + Vec3(0, 1.2f, 0), dir, 10.0f, cf, &h3);
            t += q.lastStats().exact;
            c += q.lastStats().triangles;
            cells += q.lastStats().cells;
            any |= nav.nearestPoly(pos[i] + Vec3(0.3f, 0.6f, -0.2f), 2.0f, nf, &p);
            *f = any;
            *tr = t;
            *ca = c;
            *nd = cells;
        });
    }
    if (cfg.nav_tests) {
        test("nav_nearest_poly_r2", [&](uint32_t i, bool* f, double*, double* ca, double*, double*, uint64_t*) {
            NavPoint p;
            *f = nav.nearestPoly(pos[i] + Vec3(0.3f, 0.6f, -0.2f), 2.0f, nf, &p);
            *ca = nav.lastPolysTested();
        });
    }
    if (pairs && cfg.nav_tests) {
        const uint32_t cache = env.query->pathCacheSize();
        env.query->setPathCache(0);  // the A* tests time searches, not cache hits
        int* short_a = pairs;
        int* short_b = pairs + n_pos;
        int* long_a = pairs + 2 * n_pos;
        int* long_b = pairs + 3 * n_pos;
        for (uint32_t tries = 0; tries < n_pos * 400 && (n_short < n_pos || n_long < n_pos); tries++) {
            int pa = poly[rng.next() % n_pos], pb = poly[rng.next() % n_pos];
            float d = length(nav.centroid(pa) - nav.centroid(pb));
            if (d > 1.0f && d < 10.0f && n_short < n_pos) {
                short_a[n_short] = pa;
                short_b[n_short++] = pb;
            } else if (d > 40.0f && n_long < n_pos) {
                long_a[n_long] = pa;
                long_b[n_long++] = pb;
            }
        }
        auto astar = [&](bool longp) {
            return [&, longp](uint32_t i, bool* f, double*, double*, double* nodes, double* iters, uint64_t*) {
                uint32_t n = longp ? n_long : n_short;
                if (!n) return;
                int a = longp ? long_a[i % n] : short_a[i % n], b = longp ? long_b[i % n] : short_b[i % n];
                NavPoint pa{nav.centroid(a), a}, pb{nav.centroid(b), b};
                *f = env.query->findPath(pa, pb, nf, path, 8192) == NavStatus::Success;
                *nodes = path->nodes;
                *iters = path->iterations;
            };
        };
        test("astar_short_<10m", astar(false));
        test("astar_long_>40m", astar(true));
        // Sliced: time of each stepPath call with a fixed budget (what a frame pays), long trips.
        // Long trips split into the search (beginPath + stepPath to the end) and the post-processing
        // (finishPath: corridor, funnel, surface-raycast checks, shortcuts, segment metadata).
        test("astar_long_search", [&](uint32_t i, bool* f, double*, double*, double* nodes, double* iters, uint64_t* own) {
            if (!n_long) return;
            int a = long_a[i % n_long], b = long_b[i % n_long];
            NavPoint pa{nav.centroid(a), a}, pb{nav.centroid(b), b};
            uint64_t t0 = env.ticks();
            if (env.query->beginPath(pa, pb, nf) == NavStatus::InProgress) env.query->stepPath(8192);
            *own = env.ticks() - t0;
            *f = env.query->finishPath(path) == NavStatus::Success;
            *nodes = path->nodes;
            *iters = path->iterations;
        });
        test("astar_long_finish", [&](uint32_t i, bool* f, double*, double* ca, double*, double* iters, uint64_t* own) {
            if (!n_long) return;
            int a = long_a[i % n_long], b = long_b[i % n_long];
            NavPoint pa{nav.centroid(a), a}, pb{nav.centroid(b), b};
            if (env.query->beginPath(pa, pb, nf) == NavStatus::InProgress) env.query->stepPath(8192);
            uint64_t t0 = env.ticks();
            *f = env.query->finishPath(path) == NavStatus::Success;
            *own = env.ticks() - t0;
            *ca = path->poly_count;     // corridor polygons
            *iters = path->point_count;  // waypoints
        });
        // The longest single call when the waypoints of a long trip are generated 8 raycasts per frame.
        test("astar_finish_slice8_max", [&](uint32_t i, bool* f, double*, double* ca, double*, double* iters, uint64_t* own) {
            if (!n_long) return;
            int a = long_a[i % n_long], b = long_b[i % n_long];
            NavPoint pa{nav.centroid(a), a}, pb{nav.centroid(b), b};
            if (env.query->beginPath(pa, pb, nf) == NavStatus::InProgress) env.query->stepPath(8192);
            uint64_t worst = 0;
            uint32_t calls = 0;
            NavStatus st;
            do {
                uint64_t t0 = env.ticks();
                st = env.query->finishPathSliced(path, 8);
                uint64_t dt = env.ticks() - t0;
                worst = dt > worst ? dt : worst;
                calls++;
            } while (st == NavStatus::InProgress);
            *own = worst;
            *f = st == NavStatus::Success;
            *ca = calls;               // calls (frames) needed
            *iters = path->point_count;
        });
        // A repeated identical request answered from the path cache (4 entries).
        test("astar_long_cached", [&](uint32_t i, bool* f, double*, double*, double*, double*, uint64_t* own) {
            if (!n_long) return;
            int a = long_a[i % n_long], b = long_b[i % n_long];
            NavPoint pa{nav.centroid(a), a}, pb{nav.centroid(b), b};
            env.query->setPathCache(4);
            env.query->findPath(pa, pb, nf, path, 8192);
            uint64_t t0 = env.ticks();
            *f = env.query->findPath(pa, pb, nf, path, 8192) == NavStatus::Success;
            *own = env.ticks() - t0;
            env.query->setPathCache(0);
        });
        test("astar_sliced_step", [&](uint32_t i, bool* f, double*, double*, double* nodes, double* iters, uint64_t*) {
            if (!n_long) return;
            int a = long_a[i % n_long], b = long_b[i % n_long];
            NavPoint pa{nav.centroid(a), a}, pb{nav.centroid(b), b};
            // timed: beginPath + one stepPath of slice_iterations expansions (the first frame of a
            // sliced search; later frames run the same budget)
            env.query->beginPath(pa, pb, nf);
            uint32_t done = 0;
            NavStatus st = env.query->stepPath(cfg.slice_iterations, &done);
            *f = st == NavStatus::InProgress || st == NavStatus::Success;
            *iters = done;
            *nodes = 0;
        });
        env.query->setPathCache(cache);
    }
    free(pos);
    free(poly);
    free(t);
    free(round_t);
    free(path);
    free(pairs);
    return n_written;
}

void writeSpatialBenchCsv(FILE* f, const SpatialBenchResult* r, uint32_t n) {
    if (!f) return;
    fputs("broad_phase,test,samples,found,median_us,p95_us,p99_us,max_us,mean_us,median_ticks,max_ticks,round_median_spread,"
          "triangles,candidates,nav_nodes,nav_iterations,heap_delta_bytes\n",
          f);
    for (uint32_t i = 0; i < n; i++)
        fprintf(f, "%s,%s,%lu,%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%llu,%llu,%.3f,%.1f,%.1f,%.1f,%.1f,%ld\n", r[i].label,
                r[i].name, (unsigned long)r[i].count, (unsigned long)r[i].found, r[i].median_us, r[i].p95_us, r[i].p99_us,
                r[i].max_us, r[i].mean_us, (unsigned long long)r[i].median_ticks, (unsigned long long)r[i].max_ticks,
                r[i].round_median_spread, r[i].triangles, r[i].candidates, r[i].nav_nodes, r[i].nav_iterations,
                r[i].heap_delta);
}

}  // namespace ds
