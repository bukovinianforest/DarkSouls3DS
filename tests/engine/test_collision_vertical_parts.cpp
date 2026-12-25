// Several vertical collision parts: CollisionWorld::bindVerticalPart / setVerticalOffset /
// verticalOffset with up to kMaxVerticalParts parts moving independently.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <random>
#include <vector>

#include "collision_test_util.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"

using namespace ds;
using coltest::TestWorld;

static int g_checks = 0, g_failures = 0;
#define CCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

namespace {

constexpr uint32_t kParts = CollisionWorld::kMaxVerticalParts + 1;

float baseY(uint32_t p) { return 1.0f + 0.5f * float(p); }
float centerX(uint32_t p) { return 2.0f * float(p) + 0.5f; }

// One door part more than can move, each a unit quad (facing up) at x = 2p..2p+1 and height baseY(p).
// The non-door part after them is a floor quad far away.
void buildWorld(TestWorld* w) {
    for (uint32_t p = 0; p < kParts; ++p) {
        const float x = 2.0f * float(p), y = baseY(p);
        w->quad(Vec3(x, y, 0), Vec3(x, y, 1), Vec3(x + 1, y, 1), Vec3(x + 1, y, 0), uint16_t(p));
    }
    w->quad(Vec3(40, 0, 0), Vec3(40, 0, 1), Vec3(41, 0, 1), Vec3(41, 0, 0), kParts);
    w->part_flags.assign(kParts, dsf::kCollPartDoor);
    w->part_flags.push_back(0);
    w->finish(4.0f);
}

bool downY(const CollisionWorld& world, uint32_t p, float* y) {
    RayHit h;
    if (!world.raycastDown(Vec3(centerX(p), 50, 0.5f), 200, &h)) return false;
    *y = h.point.y;
    return true;
}

void test_two_parts_move_independently() {
    TestWorld w;
    buildWorld(&w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CCHECK(world.bindVerticalPart(0) && world.bindVerticalPart(1));
    CCHECK(world.setVerticalOffset(0, -3.f) && world.setVerticalOffset(1, 2.f));
    float y = 0;
    CCHECK(downY(world, 0, &y) && y == baseY(0) - 3.f);
    CCHECK(downY(world, 1, &y) && y == baseY(1) + 2.f);
    CCHECK(downY(world, 2, &y) && y == baseY(2));
    CCHECK(world.verticalOffset(0) == -3.f && world.verticalOffset(1) == 2.f && world.verticalOffset(2) == 0.f);
    // moving one part leaves the other where it was
    CCHECK(world.setVerticalOffset(0, 4.f));
    CCHECK(downY(world, 0, &y) && y == baseY(0) + 4.f);
    CCHECK(downY(world, 1, &y) && y == baseY(1) + 2.f);
    world.shutdown();
}

void test_bind_limits() {
    TestWorld w;
    buildWorld(&w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    constexpr uint32_t last = CollisionWorld::kMaxVerticalParts;
    CCHECK(last == 32);
    for (uint32_t p = 0; p < last; ++p) CCHECK(world.bindVerticalPart(p));
    CCHECK(!world.bindVerticalPart(last));
    CCHECK(world.bindVerticalPart(2));
    CCHECK(!world.bindVerticalPart(kParts));  // not a door
    CCHECK(!world.setVerticalOffset(last, 1.f) && world.verticalOffset(last) == 0.f);
    CCHECK(!world.setVerticalOffset(0, INFINITY));
    CCHECK(!world.setPartEnabled(1, false));
    CCHECK(!world.removePart(1));
    CCHECK(world.setPartEnabled(last, false) && world.setPartEnabled(last, true));  // unbound parts still work
    world.shutdown();
}

void test_non_door_refused_with_free_slot() {
    TestWorld w;
    buildWorld(&w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CCHECK(!world.bindVerticalPart(kParts));
    CCHECK(world.bindVerticalPart(0));
    world.shutdown();
}

void test_offset_matches_single_part_arithmetic() {
    const float offsets[] = {-5.023195f, 0.127562f, -72.755f, 0.195f};
    TestWorld w;
    buildWorld(&w);
    const std::vector<float> original = w.verts;
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CCHECK(world.bindVerticalPart(1) && world.bindVerticalPart(3));
    for (float off : offsets) {
        CCHECK(world.setVerticalOffset(1, off) && world.setVerticalOffset(3, off));
        for (uint32_t p : {1u, 3u}) {
            for (const auto& t : w.tris) {
                if (t.part != p) continue;
                for (int k = 0; k < 3; ++k) {
                    const size_t i = size_t(t.v[k]) * 3 + 1;
                    const float expected = original[i] + off;  // the old single-part expression
                    CCHECK(std::memcmp(&w.verts[i], &expected, sizeof(float)) == 0);
                }
            }
        }
    }
    // unbound parts never move
    for (const auto& t : w.tris) {
        if (t.part == 1 || t.part == 3) continue;
        for (int k = 0; k < 3; ++k) {
            const size_t i = size_t(t.v[k]) * 3 + 1;
            CCHECK(std::memcmp(&w.verts[i], &original[i], sizeof(float)) == 0);
        }
    }
    world.shutdown();
}

void test_shutdown_restores_all() {
    TestWorld w;
    buildWorld(&w);
    const std::vector<float> original = w.verts;
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CCHECK(world.bindVerticalPart(0) && world.bindVerticalPart(2));
    CCHECK(world.setVerticalOffset(0, -7.5f) && world.setVerticalOffset(2, 3.25f));
    CCHECK(w.verts != original);
    world.shutdown();
    CCHECK(w.verts.size() == original.size() &&
           std::memcmp(w.verts.data(), original.data(), original.size() * sizeof(float)) == 0);
    CCHECK(world.verticalOffset(0) == 0.f);
}

// A part that turns: every question gets the answer of a world that was loaded with the part already there.
void test_turned_part_is_found_where_it_is() {
    std::mt19937 rng(20261224);
    const auto real = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    TestWorld w;
    for (int i = 0; i < 40; ++i) {  // the walkway: slabs and walls up to 20 m from its axis
        const float x = real(-15, 15), y = real(-6, 6), z = real(-15, 15), a = real(.5f, 5), b = real(.5f, 5);
        if (i % 2) w.quad(Vec3(x, y, z), Vec3(x, y, z + b), Vec3(x + a, y, z + b), Vec3(x + a, y, z), 0);
        else w.quad(Vec3(x, y, z), Vec3(x, y + b, z), Vec3(x + a, y + b, z + a), Vec3(x + a, y, z + a), 0);
    }
    for (int i = 0; i < 30; ++i) {  // what stands round it
        const float x = real(-28, 28), y = real(-12, 12), z = real(-28, 28);
        w.quad(Vec3(x, y, z), Vec3(x, y, z + 4), Vec3(x + 4, y + 1, z + 4), Vec3(x + 4, y + 1, z), 1);
    }
    w.part_flags = {dsf::kCollPartDoor, 0};
    w.finish(4.0f);
    const std::vector<float> original = w.verts;
    coltest::TestBvh tree(w);
    CCHECK(tree.error == LoadError::None);
    CollisionWorld world;
    CCHECK(world.init(&w.data) && world.bindVerticalPart(0));
    CollisionQueryConfig by_tree, by_grid;
    by_tree.broad_phase = CollisionBroadPhase::Bvh; by_tree.bvh = &tree.bvh;
    by_grid.broad_phase = CollisionBroadPhase::FileGrid;
    CollisionQuery tree_query, grid_query;
    CCHECK(tree_query.init(&world, by_tree) && grid_query.init(&world, by_grid));
    CCHECK(!world.setPartTurn(1, 0, 0, 0, 1, 0) && !world.setPartTurn(0, 0, 0, NAN, 1, 0) && world.turnedCount() == 0);
    int hits = 0, grounds = 0, sweeps = 0, overlaps = 0;
    for (int pose = 0; pose < 24; ++pose) {
        const float angle = real(-3.2f, 3.2f), x = real(-2, 2), z = real(-2, 2), y = real(-8, 8);
        CCHECK(world.setPartTurn(0, x, z, std::sin(angle), std::cos(angle), y) && world.turnedCount() == 1);
        CCHECK(world.verticalOffset(0) == y);
        TestWorld there = w;  // same triangles, its grid built anew
        there.finish(4.0f);
        CollisionWorld still;
        CollisionQuery truth;
        CCHECK(still.init(&there.data) && truth.init(&still, by_grid));
        for (int i = 0; i < 250; ++i) {
            const Vec3 from(real(-26, 26), real(-14, 14), real(-26, 26)), way(real(-14, 14), real(-14, 14), real(-14, 14));
            for (const CollisionQuery* q : {&tree_query, &grid_query}) {
                CollisionHit a, b;
                const bool ha = truth.raycast(from, way, length(way), {}, &a), hb = q->raycast(from, way, length(way), {}, &b);
                CCHECK(ha == hb && (!ha || (a.surface.triangle == b.surface.triangle && a.distance == b.distance)));
                hits += hb && b.surface.part == 0;
                CCHECK(q->blocked(from, from + way, {}) == ha);
                CollisionHit c, d;
                const bool hc = truth.sweepCapsule(from, from + Vec3(0, 1.2f, 0), .4f, way * .3f, {}, &c);
                const bool hd = q->sweepCapsule(from, from + Vec3(0, 1.2f, 0), .4f, way * .3f, {}, &d);
                CCHECK(hc == hd && (!hc || (c.surface.triangle == d.surface.triangle && c.fraction == d.fraction)));
                sweeps += hd && d.surface.part == 0;
                GroundHit e, f;
                const bool he = truth.groundQuery(from, 1, 6, .3f, &e), hf = q->groundQuery(from, 1, 6, .3f, &f);
                CCHECK(he == hf && (!he || (e.surface.triangle == f.surface.triangle && e.height == f.height)));
                grounds += hf && f.surface.part == 0;
                OverlapContact near_a[32], near_b[32];
                uint32_t na = 0, nb = 0;
                const uint32_t wa = truth.overlapSphere(from, 1.5f, {}, near_a, 32, &na), wb = q->overlapSphere(from, 1.5f, {}, near_b, 32, &nb);
                CCHECK(na == nb && wa == wb);
                for (uint32_t k = 0; k < wa && k < wb; ++k) {
                    CCHECK(near_a[k].surface.triangle == near_b[k].surface.triangle && near_a[k].depth == near_b[k].depth);
                    overlaps += near_b[k].surface.part == 0;
                }
            }
        }
        truth.shutdown();
        still.shutdown();
    }
    CCHECK(hits > 300 && grounds > 100 && sweeps > 300 && overlaps > 300);
    // An ordinary height turns it back, bit for bit.
    CCHECK(world.setVerticalOffset(0, 0) && world.turnedCount() == 0);
    CCHECK(std::memcmp(w.verts.data(), original.data(), original.size() * sizeof(float)) == 0);
    CCHECK(world.setPartTurn(0, 1, 2, 1, 0, 3));
    tree_query.shutdown();
    grid_query.shutdown();
    world.shutdown();
    CCHECK(std::memcmp(w.verts.data(), original.data(), original.size() * sizeof(float)) == 0);
}

}  // namespace

int main() {
    test_turned_part_is_found_where_it_is();
    test_two_parts_move_independently();
    test_bind_limits();
    test_non_door_refused_with_free_slot();
    test_offset_matches_single_part_arithmetic();
    test_shutdown_restores_all();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
