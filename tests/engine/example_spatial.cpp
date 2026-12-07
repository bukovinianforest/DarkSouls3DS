// Spatial queries through the public API, as a gameplay module would use them:
//   spatial_example [map_dir]     (map_dir with collision.dsc; without it a small synthetic room)
#include <cstdio>
#include <string>

#include "collision_test_util.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/nav/nav_query.h"
#include "engine/nav/navmesh.h"

using namespace ds;

int main(int argc, char** argv) {
    CollisionData real;
    coltest::TestWorld synth;
    const CollisionData* data = nullptr;
    Vec3 start(2, 0, 2);
    if (argc > 1 && loadCollision((std::string(argv[1]) + "/collision.dsc").c_str(), &real) == LoadError::None) {
        data = &real;
        start = Vec3(0.5f * (real.info->bounds_min[0] + real.info->bounds_max[0]), real.info->bounds_max[1],
                     0.5f * (real.info->bounds_min[2] + real.info->bounds_max[2]));
    } else {  // 12 x 12 m room, a wall at x = 6 with a gap at z 10..12, navmesh on the floor
        for (int x = 0; x < 12; x++)
            for (int z = 0; z < 12; z++) {
                synth.quad(Vec3(float(x), 0, float(z)), Vec3(float(x), 0, float(z + 1)), Vec3(float(x + 1), 0, float(z + 1)),
                           Vec3(float(x + 1), 0, float(z)));
                if (x == 6 && z < 10) continue;  // wall cells: no navmesh
                uint16_t v = uint16_t(synth.nav_verts.size() / 3);
                float c[4][3] = {{float(x), 0, float(z)}, {float(x + 1), 0, float(z)}, {float(x + 1), 0, float(z + 1)}, {float(x), 0, float(z + 1)}};
                for (auto& p : c) synth.nav_verts.insert(synth.nav_verts.end(), p, p + 3);
                dsf::NavTriangle t1{}, t2{};
                t1.v[0] = v; t1.v[1] = uint16_t(v + 1); t1.v[2] = uint16_t(v + 2);
                t2.v[0] = v; t2.v[1] = uint16_t(v + 2); t2.v[2] = uint16_t(v + 3);
                for (int k = 0; k < 3; k++) t1.adjacent[k] = t2.adjacent[k] = -1;
                t1.adjacent[2] = int16_t(synth.nav_tris.size() + 1);  // shared diagonal v2 -> v0
                t2.adjacent[0] = int16_t(synth.nav_tris.size());
                t1.navmesh = t2.navmesh = uint16_t(x * 12 + z);  // every cell its own part: stitching joins them
                synth.nav_tris.push_back(t1);
                synth.nav_tris.push_back(t2);
            }
        synth.quad(Vec3(6.5f, 0, 0), Vec3(6.5f, 3, 0), Vec3(6.5f, 3, 10), Vec3(6.5f, 0, 10));  // the wall
        synth.finish();
        data = &synth.data;
    }

    // --- collision ------------------------------------------------------------------------------
    CollisionWorld world;
    world.init(data);
    CollisionQuery col;
    col.init(&world);
    CollisionFilter any;
    GroundHit ground;
    if (col.groundQuery(start, 0.0f, 200.0f, 0.0f, &ground))
        printf("ground below (%.2f %.2f %.2f): height %.2f, slope %.1f deg, surface tri %u part %u material %u\n", start.x,
               start.y, start.z, ground.height, ground.slope_deg, ground.surface.triangle, ground.surface.part,
               ground.surface.material);
    Vec3 feet = ground.point;
    CollisionHit hit;
    if (col.raycast(feet + Vec3(0, 1.0f, 0), Vec3(1, 0, 0), 30.0f, any, &hit))
        printf("ray +x from chest height: %.2f m, normal (%.2f %.2f %.2f)\n", hit.distance, hit.normal.x, hit.normal.y, hit.normal.z);
    Vec3 a = feet + Vec3(0, 0.45f, 0), b = feet + Vec3(0, 1.55f, 0);
    if (col.sweepCapsule(a, b, 0.4f, Vec3(10, 0, 0), any, &hit))
        printf("capsule sweep +x 10 m: stops after %.2f m (fraction %.3f), contact (%.2f %.2f %.2f) normal (%.2f %.2f %.2f)%s\n",
               hit.distance, hit.fraction, hit.point.x, hit.point.y, hit.point.z, hit.normal.x, hit.normal.y, hit.normal.z,
               hit.start_penetrating ? " (started inside)" : "");
    OverlapContact contacts[8];
    uint32_t total = 0;
    col.overlapCapsule(a - Vec3(0, 0.1f, 0), b, 0.4f, any, contacts, 8, &total);
    printf("capsule lowered 10 cm overlaps %u triangles (deepest %.3f m)\n", total, total ? contacts[0].depth : 0.0f);

    // --- navigation -----------------------------------------------------------------------------
    NavMesh nav;
    if (!nav.init(data)) {
        printf("no navmesh\n");
        return 0;
    }
    NavQuery query;
    query.init(&nav, 4096);
    NavFilter f;
    NavPoint from, to;
    nav.nearestPoly(feet, 5.0f, f, &from);
    // farthest reachable polygon centroid from here, as an arbitrary goal
    NavPath path;
    float best = 0;
    for (uint32_t p = 0; p < nav.polyCount(); p += 7) {
        NavPoint g;
        g.poly = int(p);
        g.pos = nav.centroid(int(p));
        if (!nav.passable(g.poly, f) || nav.component(g.poly) != nav.component(from.poly)) continue;
        float d = length(g.pos - from.pos);
        if (d > best) {
            best = d;
            to = g;
        }
    }
    NavStatus st = query.findPath(from, to, f, &path, 4096);
    printf("navmesh: %u polygons, %u components, %u stitched links\n", nav.polyCount(), nav.componentCount(),
           nav.stitchedLinkCount());
    printf("path %s: %u polygons, %u waypoints, %.1f m (straight %.1f m), %u iterations, valid %d\n", navStatusString(st),
           path.poly_count, path.point_count, path.length, length(to.pos - from.pos), path.iterations,
           int(query.pathValid(path, f)));
    for (uint32_t i = 0; i < path.point_count && i < 12; i++)
        printf("  waypoint %u: (%.2f %.2f %.2f)\n", i, path.points[i].x, path.points[i].y, path.points[i].z);
    // the same search spread over frames with a budget of 64 node expansions per frame
    query.beginPath(from, to, f);
    uint32_t frames = 1;
    while (query.stepPath(64) == NavStatus::InProgress) frames++;
    NavPath sliced;
    printf("sliced search: %s after %u frames of 64 iterations\n", navStatusString(query.finishPath(&sliced)), frames);
    world.shutdown();
    if (data == &real) freeCollision(&real);
    return 0;
}
