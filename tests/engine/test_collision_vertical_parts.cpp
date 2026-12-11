// Several vertical collision parts: CollisionWorld::bindVerticalPart / setVerticalOffset /
// verticalOffset with up to kMaxVerticalParts parts moving independently.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "collision_test_util.h"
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

constexpr uint32_t kParts = 5;

float baseY(uint32_t p) { return 1.0f + 0.5f * float(p); }
float centerX(uint32_t p) { return 2.0f * float(p) + 0.5f; }

// Five door parts, each a unit quad (facing up) at x = 2p..2p+1 and height baseY(p).
// Non-door part 5 is a floor quad far away.
void buildWorld(TestWorld* w) {
    for (uint32_t p = 0; p < kParts; ++p) {
        const float x = 2.0f * float(p), y = baseY(p);
        w->quad(Vec3(x, y, 0), Vec3(x, y, 1), Vec3(x + 1, y, 1), Vec3(x + 1, y, 0), uint16_t(p));
    }
    w->quad(Vec3(20, 0, 0), Vec3(20, 0, 1), Vec3(21, 0, 1), Vec3(21, 0, 0), 5);
    w->part_flags = {dsf::kCollPartDoor, dsf::kCollPartDoor, dsf::kCollPartDoor, dsf::kCollPartDoor,
                     dsf::kCollPartDoor, 0};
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
    CCHECK(CollisionWorld::kMaxVerticalParts == 4);
    for (uint32_t p = 0; p < 4; ++p) CCHECK(world.bindVerticalPart(p));
    CCHECK(!world.bindVerticalPart(4));
    CCHECK(world.bindVerticalPart(2));
    CCHECK(!world.bindVerticalPart(5));  // not a door
    CCHECK(!world.setVerticalOffset(4, 1.f) && world.verticalOffset(4) == 0.f);
    CCHECK(!world.setVerticalOffset(0, INFINITY));
    CCHECK(!world.setPartEnabled(1, false));
    CCHECK(!world.removePart(1));
    CCHECK(world.setPartEnabled(4, false) && world.setPartEnabled(4, true));  // unbound parts still work
    world.shutdown();
}

void test_non_door_refused_with_free_slot() {
    TestWorld w;
    buildWorld(&w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CCHECK(!world.bindVerticalPart(5));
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

}  // namespace

int main() {
    test_two_parts_move_independently();
    test_bind_limits();
    test_non_door_refused_with_free_slot();
    test_offset_matches_single_part_arithmetic();
    test_shutdown_restores_all();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
