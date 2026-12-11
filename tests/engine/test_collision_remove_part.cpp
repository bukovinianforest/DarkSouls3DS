// Breakable-prop collision parts: CollisionWorld::removePart (gone for every query and broad phase,
// no allocation), CollisionFilter::skip_part_flags and the EngineWorldCollision camera adapter.
// Standalone: it wraps malloc/calloc/realloc (-Wl,--wrap) and operator new to count allocations.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "collision_test_util.h"
#include "engine/collision/collision_world.h"
#include "gameplay/core/world_collision.h"
#include "visuals/visual_zone.h"

static unsigned long g_allocs = 0;
extern "C" {
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void* __wrap_malloc(size_t n) { ++g_allocs; return __real_malloc(n); }
void* __wrap_calloc(size_t n, size_t m) { ++g_allocs; return __real_calloc(n, m); }
void* __wrap_realloc(void* p, size_t n) { ++g_allocs; return __real_realloc(p, n); }
}
// operator new/delete over the wrapped malloc, so new[] counts as well.
void* operator new(size_t n) { if (void* p = malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void* operator new[](size_t n) { if (void* p = malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return malloc(n ? n : 1); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return malloc(n ? n : 1); }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { free(p); }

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

constexpr uint32_t kBreakable = dsf::kCollPartObject | dsf::kCollPartBreakable;
constexpr uint32_t kBreakableNoCam = kBreakable | dsf::kCollPartNoCamera;

// part 0 floor, part 1 breakable box, part 2 breakable box without camera hit, part 3 static prop,
// part 4 shares a vertex with the floor (cannot be removed).
void buildWorld(TestWorld* w) {
    w->quad(Vec3(0, 0, 0), Vec3(0, 0, 20), Vec3(20, 0, 20), Vec3(20, 0, 0), 0);
    w->box(Vec3(4, 0, 2), Vec3(5, 2, 4), 1);
    w->box(Vec3(10, 0, 2), Vec3(11, 2, 4), 2);
    w->box(Vec3(14, 0, 8), Vec3(15, 1, 9), 3);
    w->tri(Vec3(1, 0, 18), Vec3(1, 1, 18), Vec3(2, 1, 18), 4);
    w->tris.back().v[0] = w->tris[0].v[0];
    w->part_flags = {0, kBreakable, kBreakableNoCam, dsf::kCollPartObject, 0};
    w->finish(4.0f);
}

bool rayHits(const CollisionQuery& q, float x0, float z, uint32_t skip = 0, int part = -1) {
    CollisionFilter f;
    f.skip_part_flags = skip;
    CollisionHit h;
    return q.raycast(Vec3(x0, 1, z), Vec3(1, 0, 0), 4, f, &h) && (part < 0 || h.surface.part == uint32_t(part));
}

void test_remove_part_blocks_no_query() {
    TestWorld w;
    buildWorld(&w);
    coltest::TestBvh tb(w);  // built while every part is in place
    CCHECK(tb.error == LoadError::None);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CollisionQuery qf, qg, qb;
    CollisionQueryConfig gc, bc;
    gc.broad_phase = CollisionBroadPhase::Grid;
    gc.grid_cell = 1.0f;
    bc.bvh = &tb.bvh;
    CCHECK(qf.init(&world) && qg.init(&world, gc) && qb.init(&world, bc));
    CCHECK(qb.broadPhase() == CollisionBroadPhase::Bvh && qg.broadPhase() == CollisionBroadPhase::Grid &&
           qf.broadPhase() == CollisionBroadPhase::FileGrid);
    auto sweep = [&](const CollisionQuery& q) {
        CollisionHit h;
        return q.sweepCapsule(Vec3(1, 0.5f, 3), Vec3(1, 1.6f, 3), 0.3f, Vec3(6, 0, 0), CollisionFilter(), &h) &&
               h.surface.part == 1;
    };
    auto overlap = [&](const CollisionQuery& q) {
        OverlapContact oc[4];
        return q.overlapCapsule(Vec3(4.2f, 0.5f, 3), Vec3(4.2f, 1.5f, 3), 0.3f, CollisionFilter(), oc, 4) > 0;
    };
    const std::vector<float> original = w.verts;
    RayHit rh;
    CCHECK(world.raycast(Vec3(1, 1, 3), Vec3(1, 0, 0), 10, &rh) && rh.part == 1);
    CCHECK(rayHits(qf, 1, 3, 0, 1) && rayHits(qg, 1, 3, 0, 1) && rayHits(qb, 1, 3, 0, 1));
    CCHECK(sweep(qf) && sweep(qg) && sweep(qb) && overlap(qf) && overlap(qg) && overlap(qb));
    CCHECK(world.partEnabled(1) && !world.partRemoved(1) && world.preparePartRemoval(1));

    CCHECK(world.removePart(1));
    CCHECK(world.partRemoved(1) && !world.partEnabled(1) && world.partEnabled(2));
    CCHECK(!world.raycast(Vec3(1, 1, 3), Vec3(1, 0, 0), 5, &rh));
    CCHECK(!rayHits(qf, 1, 3) && !rayHits(qg, 1, 3) && !rayHits(qb, 1, 3));
    CCHECK(!sweep(qf) && !sweep(qg) && !sweep(qb) && !overlap(qf) && !overlap(qg) && !overlap(qb));
    // straight down onto the removed box falls through to the floor, from above and from far above
    CollisionHit h;
    CCHECK(qb.raycast(Vec3(4.5f, 5, 3), Vec3(0, -1, 0), 10, CollisionFilter(), &h) && h.surface.part == 0);
    CCHECK(qf.raycast(Vec3(4.5f, 5, 3), Vec3(0, -1, 0), 10, CollisionFilter(), &h) && h.surface.part == 0);
    CCHECK(qg.raycast(Vec3(4.5f, 5, 3), Vec3(0, -1, 0), 10, CollisionFilter(), &h) && h.surface.part == 0);
    // the neighbours are untouched
    CCHECK(rayHits(qf, 8, 3, 0, 2) && rayHits(qb, 8, 3, 0, 2) && rayHits(qg, 12, 8.5f, 0, 3));
    // gone for good: no switching back, removing twice is fine, other parts and bad indices refused
    CCHECK(!world.setPartEnabled(1, true) && world.setPartEnabled(1, false) && world.removePart(1) && !world.partEnabled(1));
    CCHECK(!rayHits(qb, 1, 3));
    CCHECK(!world.removePart(4) && !world.removePart(0) && world.partEnabled(4) && !world.removePart(99));
    // a switched-off part can be removed too, then it stays gone
    CCHECK(world.setPartEnabled(2, false) && world.removePart(2) && !world.setPartEnabled(2, true) && !rayHits(qf, 7, 3));
    // shutdown does not resurrect removed parts; the data stays moved
    world.shutdown();
    CCHECK(w.verts != original);
    printf("collision remove_part: removed for CollisionWorld + file grid + grid + BVH, rays, sweeps, overlaps\n");
}

void test_remove_part_without_prepare() {
    TestWorld w;
    buildWorld(&w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CCHECK(!world.removePart(4) && world.removePart(1));  // the scan path decides without a table
    RayHit rh;
    CCHECK(!world.raycast(Vec3(1, 1, 3), Vec3(1, 0, 0), 3, &rh) && world.raycast(Vec3(8, 1, 3), Vec3(1, 0, 0), 3, &rh));
    CCHECK(world.preparePartRemoval(2) && !world.preparePartRemoval(4) && world.removePart(2));  // table path
    CCHECK(!world.raycast(Vec3(8, 1, 3), Vec3(1, 0, 0), 3, &rh));
    world.shutdown();
}

void test_remove_part_no_allocation() {
    TestWorld w;
    buildWorld(&w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CCHECK(world.preparePartRemoval(1));  // load time: may allocate
    unsigned long before = g_allocs;
    CCHECK(world.removePart(1) && world.removePart(1) && !world.removePart(4));
    CCHECK(g_allocs == before);
    // without the table, and for a switched-off part with a reserved backup
    TestWorld w2;
    buildWorld(&w2);
    CollisionWorld world2;
    CCHECK(world2.init(&w2.data) && world2.preparePartDisable(2));
    before = g_allocs;
    CCHECK(world2.removePart(1) && world2.removePart(2));
    CCHECK(g_allocs == before);
    world.shutdown();
    world2.shutdown();
    printf("collision remove_part: no allocation (table path, scan path, reserved backup)\n");
}

// A part whose backup was reserved at load (preparePartDisable) keeps that buffer across
// enable/disable cycles: no switch after the reservation allocates, and every cycle restores the
// vertices bit for bit and switches the part out of and back into queries.
void test_prepared_disable_reuses_backup() {
    TestWorld w;
    buildWorld(&w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CollisionQuery q;
    CCHECK(q.init(&world));
    const std::vector<float> loaded(w.data.vertices, w.data.vertices + 3 * w.data.vertex_count);
    auto hitsProp = [&]() {
        CollisionHit h;
        return q.raycast(Vec3(12, .5f, 8.5f), Vec3(1, 0, 0), 4, CollisionFilter{}, &h) && h.surface.part == 3u;
    };
    CCHECK(world.preparePartDisable(3));  // load time: may allocate
    CCHECK(hitsProp());
    const unsigned long before = g_allocs;
    bool cycles = true;
    for (int i = 0; i < 8; ++i) {
        cycles = world.setPartEnabled(3, false) && !world.partEnabled(3) && !hitsProp() && cycles;
        cycles = world.setPartEnabled(3, true) && world.partEnabled(3) && hitsProp() && cycles;
        cycles = std::memcmp(loaded.data(), w.data.vertices, loaded.size() * sizeof(float)) == 0 && cycles;
    }
    CCHECK(cycles);
    CCHECK(g_allocs == before);
    // a kept backup is still released by removePart (ASan reports a leak otherwise)
    CCHECK(world.removePart(3) && !world.partEnabled(3) && !hitsProp());
    // a part never prepared keeps the old path: the first disable allocates its backup
    const unsigned long unprepared = g_allocs;
    CCHECK(world.setPartEnabled(1, false) && g_allocs == unprepared + 1 && world.setPartEnabled(1, true));
    world.shutdown();
    printf("collision prepared disable: 8 off/on cycles, no allocation, bit-exact restore\n");
}

void test_skip_part_flags_camera() {
    TestWorld w;
    buildWorld(&w);
    coltest::TestBvh tb(w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CollisionQuery qf, qg, qb;
    CollisionQueryConfig gc, bc;
    gc.broad_phase = CollisionBroadPhase::Grid;
    gc.grid_cell = 1.0f;
    bc.bvh = &tb.bvh;
    CCHECK(qf.init(&world) && qg.init(&world, gc) && qb.init(&world, bc));
    const uint32_t cam = dsf::kCollPartNoCamera;
    // part 2 carries kCollPartNoCamera: hit with flags 0, missed with the skip flag; part 1 is hit either way
    for (const CollisionQuery* q : {&qf, &qg, &qb}) {
        CCHECK(rayHits(*q, 7, 3, 0, 2) && !rayHits(*q, 7, 3, cam));
        CCHECK(rayHits(*q, 1, 3, cam, 1) && rayHits(*q, 12, 8.5f, cam, 3));
        CollisionFilter f;
        f.skip_part_flags = cam;
        CollisionHit h;
        CCHECK(q->raycast(Vec3(10.5f, 5, 3), Vec3(0, -1, 0), 10, f, &h) && h.surface.part == 0);   // lands on the floor
        CCHECK(!q->sweepCapsule(Vec3(7, 0.5f, 3), Vec3(7, 1.6f, 3), 0.3f, Vec3(6, 0, 0), f, &h) ||
               h.surface.part != 2);
        OverlapContact oc[4];
        CCHECK(q->overlapCapsule(Vec3(10.8f, 0.5f, 3), Vec3(10.8f, 1.5f, 3), 0.3f, CollisionFilter(), oc, 4) > 0);
        CCHECK(q->overlapCapsule(Vec3(10.8f, 0.5f, 3), Vec3(10.8f, 1.5f, 3), 0.3f, f, oc, 4) == 0);
    }
    // the camera adapter skips, the player adapter does not
    gameplay::EngineWorldCollision player, camera;
    CCHECK(player.bind(&qb) && camera.bind(&qb));
    camera.setSkipPartFlags(cam);
    gameplay::SurfaceHit sh;
    CCHECK(player.raycast(Vec3(7, 1, 3), Vec3(1, 0, 0), 4, &sh) && sh.part == 2);
    CCHECK(!camera.raycast(Vec3(7, 1, 3), Vec3(1, 0, 0), 4, &sh));
    CCHECK(camera.raycast(Vec3(0, 1, 3), Vec3(1, 0, 0), 6, &sh) && sh.part == 1);
    Vec3 feet(10.8f, 0, 3);
    CCHECK(player.resolveCapsule(&feet, 0.3f, 1.7f) > 0);
    Vec3 feet2(10.8f, 0, 3);
    CCHECK(camera.resolveCapsule(&feet2, 0.3f, 1.7f) == 0);
    world.shutdown();
    printf("collision skip_part_flags: NoCamera part hit with 0, missed with the flag, adapters differ\n");
}


// A horizontal zone-only plane (GroupSwitch, hit filter 17) above a floor: every character-facing query
// passes through it, CollisionWorld::raycastDown and the visual-zone probe still see it.
void test_zone_only_skipped() {
    constexpr uint32_t kZone = dsf::kCollPartSourceFilter | (17u << dsf::kCollPartFilterShift) | dsf::kCollPartZoneOnly;
    TestWorld w;
    w.quad(Vec3(0, 0, 0), Vec3(0, 0, 20), Vec3(20, 0, 20), Vec3(20, 0, 0), 0);          // floor
    w.quad(Vec3(0, 3, 0), Vec3(0, 3, 20), Vec3(20, 3, 20), Vec3(20, 3, 0), 1);          // zone plane at y = 3
    w.part_flags = {dsf::kCollPartSourceFilter, kZone};
    w.finish(4.0f);
    coltest::TestBvh tb(w);
    CollisionWorld world;
    CCHECK(world.init(&w.data));
    CollisionQuery qf, qg, qb;
    CollisionQueryConfig gc, bc;
    gc.broad_phase = CollisionBroadPhase::Grid;
    gc.grid_cell = 1.0f;
    bc.bvh = &tb.bvh;
    CCHECK(qf.init(&world) && qg.init(&world, gc) && qb.init(&world, bc));
    for (const CollisionQuery* q : {&qf, &qg, &qb}) {
        for (int include = 0; include < 2; include++) {
            CollisionFilter f;
            f.include_zone_only = include != 0;
            const uint32_t want = include ? 1u : 0u;
            CollisionHit h;
            CCHECK(q->raycast(Vec3(5, 6, 5), Vec3(0, -1, 0), 10, f, &h) && h.surface.part == want);
            CCHECK(q->sweepCapsule(Vec3(5, 4.3f, 5), Vec3(5, 5.7f, 5), 0.3f, Vec3(0, -6, 0), f, &h) &&
                   h.surface.part == want);
            GroundHit g;
            CCHECK(q->groundQuery(Vec3(5, 4, 5), 0.0f, 6.0f, 0.3f, f, &g) && g.surface.part == want);
            OverlapContact oc[4];
            CCHECK((q->overlapCapsule(Vec3(5, 3.0f, 5), Vec3(5, 4.0f, 5), 0.3f, f, oc, 4) > 0) == (include != 0));
        }
        CollisionHit h;
        CollisionFilter def;   // default filter skips zone-only parts
        CCHECK(q->raycast(Vec3(5, 2.9f, 5), Vec3(0, 1, 0), 2, def, &h) == false);
    }
    // the visual probe and CollisionWorld ray queries still see the plane
    RayHit rh;
    CCHECK(world.raycastDown(Vec3(5, 6, 5), 10, &rh) && rh.part == 1);
    // plane carries display groups: visualPartBelow returns it
    w.parts[1].display_groups[0] = 1u;
    CCHECK(visuals::visualPartBelow(world, Vec3(5, 5, 5)) == 1);
    // character adapters: engine adapter passes through the plane
    gameplay::EngineWorldCollision player;
    CCHECK(player.bind(&qb));
    gameplay::SurfaceHit sh;
    CCHECK(player.ground(Vec3(5, 6, 5), 10, &sh) && sh.part == 0);
    Vec3 feet(5, 2.5f, 5);
    CCHECK(player.resolveCapsule(&feet, 0.3f, 1.7f) == 0 && feet.y == 2.5f);
    CCHECK(player.groundSupport(Vec3(5, 6, 5), 10, 0.3f, &sh) && sh.part == 0);
    // legacy adapter, both without and with a triangle filter
    for (int filtered = 0; filtered < 2; filtered++) {
        gameplay::StaticWorldCollision legacy;
        CCHECK(legacy.bind(&world, &qb));
        if (filtered) CCHECK(legacy.setTriangleFilter([](uint32_t, void*) { return true; }, nullptr));
        CCHECK(legacy.ground(Vec3(5, 6, 5), 10, &sh) && sh.part == 0);
        CCHECK(legacy.groundSupport(Vec3(5, 6, 5), 10, 0.3f, &sh) && sh.part == 0);
        Vec3 f2(5, 2.5f, 5);
        CCHECK(legacy.resolveCapsule(&f2, 0.3f, 1.7f) == 0 && f2.y == 2.5f);
        legacy.setRubbleFootprintSupport(true);
        CCHECK(legacy.groundSupport(Vec3(5, 6, 5), 10, 0.3f, &sh) && sh.part == 0);
    }
    world.shutdown();
    printf("collision zone-only: every query skips the plane, raycastDown and the visual probe see it\n");
}

}  // namespace

int main() {
    test_remove_part_blocks_no_query();
    test_remove_part_without_prepare();
    test_remove_part_no_allocation();
    test_prepared_disable_reuses_backup();
    test_skip_part_flags_camera();
    test_zone_only_skipped();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
