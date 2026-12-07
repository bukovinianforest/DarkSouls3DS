// Spatial query benchmark over the public collision and navigation APIs. Platform independent: the
// caller supplies a tick source (svcGetSystemTick on the 3DS, steady_clock on the PC) and runs it
// while nothing else works (after preload, before the render loop: no streaming I/O, no GPU).
//
// Each test runs `samples` queries at deterministic positions on the navmesh, `rounds` times
// (the same positions for every broad phase, so variants can be compared row by row); per
// test it reports median / p95 / p99 / max time (all rounds), the spread of the per-round medians
// (repeatability), triangles tested, navmesh polygons visited and heap change (newlib/glibc
// mallinfo: bytes in use before vs. after; the queries are designed not to allocate).
#pragma once

#include <cstdint>
#include <cstdio>

#include "../collision/collision_query.h"
#include "../nav/nav_query.h"
#include "../nav/navmesh.h"

namespace ds {

struct SpatialBenchConfig {
    uint32_t samples = 200;   // queries per test and round
    uint32_t rounds = 3;
    uint32_t seed = 1;
    uint32_t slice_iterations = 64;  // per stepPath call in the sliced A* test
    const char* label = "";          // copied to every result (e.g. the collision broad phase)
    bool collision_tests = true;     // ray / ground / sweep / overlap / depenetration / frame set
    bool nav_tests = true;           // nearest polygon, A* (blocking, sliced, search vs post-processing)
};

struct SpatialBenchResult {
    const char* label = "";
    const char* name = "";
    uint32_t count = 0;              // timed samples (all rounds)
    double median_us = 0, p95_us = 0, p99_us = 0, max_us = 0, mean_us = 0;
    uint64_t median_ticks = 0, max_ticks = 0;
    double round_median_spread = 0;  // (max - min) / min of the per-round medians
    double triangles = 0;            // mean exact triangle tests per query (collision)
    double candidates = 0;           // mean grid candidates per query (collision) / polygons tested (nav lookups)
    double nav_nodes = 0;            // mean polygons visited by A* (node pool entries); collision: cells / BVH nodes
    double nav_iterations = 0;       // mean A* expansions
    long heap_delta = 0;             // bytes in use after - before the test (all rounds)
    uint32_t found = 0;              // queries with a result (hit / path found)
};

struct SpatialBenchEnv {
    const CollisionQuery* collision = nullptr;
    const NavMesh* nav = nullptr;
    NavQuery* query = nullptr;
    uint64_t (*ticks)() = nullptr;
    double ticks_per_us = 1.0;
    long (*heap_in_use)() = nullptr;  // optional
};

// Runs all tests; returns how many results were written (at most `max`).
uint32_t runSpatialBenchmark(const SpatialBenchEnv& env, const SpatialBenchConfig& cfg, SpatialBenchResult* out,
                             uint32_t max);
// CSV with one row per test (header included).
void writeSpatialBenchCsv(FILE* f, const SpatialBenchResult* r, uint32_t n);

}  // namespace ds
