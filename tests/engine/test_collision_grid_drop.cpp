// CollisionWorld over collision.bvh in place of the file's grid, and dropCollisionGrid: the same answers as before on the
// maps given (directories with collision.dsc and collision.bvh; the fixture's map by default).
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using namespace ds;

static int failures = 0;
#define DCHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static void compare(const std::string& dir) {
    const std::string dsc = dir + "/collision.dsc", bvh = dir + "/collision.bvh";
    CollisionData whole, less;
    CollisionBvh tree;
    DCHECK(loadCollision(dsc.c_str(), &whole) == LoadError::None && loadCollision(dsc.c_str(), &less) == LoadError::None);
    if (failures) return;
    DCHECK(loadCollisionBvh(bvh.c_str(), less, &tree) == LoadError::None);
    if (failures) return;
    CollisionWorld grid, dropped;
    DCHECK(grid.init(&whole) && dropped.init(&less) && dropped.useBvh(&tree));
    const uint32_t size = less.size, freed = dropCollisionGrid(&less);
    DCHECK(freed && less.size == size - freed && !less.grid_offsets && !less.grid_indices && !dropCollisionGrid(&less));
    DCHECK(!memcmp(whole.vertices, less.vertices, whole.vertex_count * 12u));
    DCHECK(!memcmp(whole.triangles, less.triangles, whole.triangle_count * sizeof(dsf::CollTriangle)));
    DCHECK(!memcmp(whole.parts, less.parts, whole.part_count * sizeof(dsf::CollPart)));
    DCHECK(whole.nav_vertex_count == less.nav_vertex_count && whole.nav_triangle_count == less.nav_triangle_count);
    if (whole.nav_vertices) DCHECK(!memcmp(whole.nav_vertices, less.nav_vertices, whole.nav_vertex_count * 12u));
    if (whole.nav_triangles)
        DCHECK(!memcmp(whole.nav_triangles, less.nav_triangles, whole.nav_triangle_count * sizeof(dsf::NavTriangle)));
    CollisionQuery no_grid, by_tree;
    CollisionQueryConfig file, auto_tree;
    file.broad_phase = CollisionBroadPhase::FileGrid;
    auto_tree.bvh = &tree;
    DCHECK(!no_grid.init(&dropped, file) && by_tree.init(&dropped, auto_tree) && by_tree.broadPhase() == CollisionBroadPhase::Bvh);

    std::mt19937 random(20261226);
    std::uniform_real_distribution<float> unit(0, 1);
    std::uniform_int_distribution<uint32_t> pick(0, whole.triangle_count - 1);
    const auto spot = [&] {  // near the map's own surfaces
        const auto& t = whole.triangles[pick(random)];
        float u = unit(random), v = unit(random);
        if (u + v > 1) { u = 1 - u; v = 1 - v; }
        const Vec3 a = vec3(whole.vertices + 3 * t.v[0]), b = vec3(whole.vertices + 3 * t.v[1]), c = vec3(whole.vertices + 3 * t.v[2]);
        return a + (b - a) * u + (c - a) * v;
    };
    uint32_t rays = 0, hits = 0, ties = 0, pushed = 0, worst = 0;
    float furthest = 0;
    for (int i = 0; i < 20000; i++) {
        const Vec3 from = spot() + Vec3(unit(random) * 4 - 2, unit(random) * 3, unit(random) * 4 - 2);
        Vec3 way(0, -1, 0);
        float most = 80;
        if (i % 2) {
            way = Vec3(unit(random) * 2 - 1, unit(random) * 2 - 1, unit(random) * 2 - 1);
            if (length(way) < 1e-3f) continue;
            way = normalize(way);
            most = 40;
        }
        RayHit a, b;
        const bool ha = grid.raycast(from, way, most, &a), hb = dropped.raycast(from, way, most, &b);
        worst = std::max(worst, dropped.lastTrianglesTested());
        rays++;
        DCHECK(ha == hb);
        if (!ha || !hb) continue;
        hits++;
        DCHECK(a.t == b.t);
        if (a.triangle != b.triangle) ties++;  // two triangles at one distance: which is named may differ
    }
    for (int i = 0; i < 5000; i++) {
        const Vec3 at = spot() + Vec3(unit(random) - .5f, unit(random) - .5f, unit(random) - .5f);
        Vec3 a = at, b = at, na, nb;
        const int ca = grid.resolveSphere(&a, .35f, 1, &na), cb = dropped.resolveSphere(&b, .35f, 1, &nb);
        DCHECK(!ca == !cb);
        pushed += ca != 0;
        furthest = std::max(furthest, length(a - b));  // the order of the pushes differs
    }
    DCHECK(ties * 100 < hits);
    printf("%s: %u KiB dropped, %u rays, %u hits, %u ties, most triangles tested %u; %u pushes, at most %.3f m apart\n", dir.c_str(),
           freed / 1024, rays, hits, ties, worst, pushed, furthest);
    dropped.shutdown();
    grid.shutdown();
    freeCollision(&whole);
    freeCollision(&less);
    freeCollisionBvh(&tree);
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: collision_grid_drop_tests MAP_DIR...\n"); return 2; }
    for (int i = 1; i < argc; i++) compare(argv[i]);
    printf("collision grid drop: %d failures\n", failures);
    return failures ? 1 : 0;
}
