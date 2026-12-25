// Host tests of the public Collision API (CollisionQuery): exact primitives against a sampling
// reference, grid traversal against brute force, and the situations movement code runs into
// (walls, stairs, thin obstacles, starting inside geometry, cell boundaries, huge motions).
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "collision_test_util.h"
#include "engine/collision/collision_window.h"
#include "engine/collision/collision_world.h"

using namespace ds;
using coltest::TestWorld;

namespace {

int g_checks = 0, g_failures = 0;
#define CCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

uint32_t g_rng = 12345;
float rnd(float lo, float hi) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return lo + (hi - lo) * float(g_rng >> 8) / 16777216.0f;
}
Vec3 rndv(float lo, float hi) { return Vec3(rnd(lo, hi), rnd(lo, hi), rnd(lo, hi)); }

// Floor 0..24 x -8..24 at y = 0 split in 1 m quads (triangles straddle no cells, many per cell);
// wall at x = 12 (z -8..8, two-sided by construction of a single quad); thin board at z = 16;
// stairs of 0.25 m rise / 0.4 m run starting at z = 20 (x 16..20); 30 deg ramp at x 0..4;
// box 6..8 x 1..3; slit 0.2 m wide at x = 20 in the floor; one huge triangle spanning many cells.
void buildScene(TestWorld* w) {
    for (int x = 0; x < 24; x++)
        for (int z = -8; z < 24; z++) {
            if (x == 20 && z >= 0 && z < 4) continue;  // slit row handled below
            if (x >= 16 && x < 20 && z >= 20) continue; // stairs area
            if (x < 4 && z >= 8 && z < 16) continue;    // ramp area
            w->quad(Vec3(float(x), 0, float(z)), Vec3(float(x), 0, float(z + 1)), Vec3(float(x + 1), 0, float(z + 1)),
                    Vec3(float(x + 1), 0, float(z)), 1, 3);
        }
    for (int z = 0; z < 4; z++) {  // floor around a 0.2 m slit at x 20.4..20.6
        w->quad(Vec3(20, 0, float(z)), Vec3(20, 0, float(z + 1)), Vec3(20.4f, 0, float(z + 1)), Vec3(20.4f, 0, float(z)), 1, 3);
        w->quad(Vec3(20.6f, 0, float(z)), Vec3(20.6f, 0, float(z + 1)), Vec3(21, 0, float(z + 1)), Vec3(21, 0, float(z)), 1, 3);
    }
    w->quad(Vec3(12, 0, -8), Vec3(12, 3, -8), Vec3(12, 3, 8), Vec3(12, 0, 8), 2, 7);  // wall, normal -x
    w->quad(Vec3(4, 0, 16), Vec3(10, 0, 16), Vec3(10, 2, 16), Vec3(4, 2, 16), 3, 9);  // thin board, normal -z
    for (int s = 0; s < 6; s++) {  // stairs: tread + riser
        float y0 = 0.25f * float(s), y1 = 0.25f * float(s + 1), z0 = 20.0f + 0.4f * float(s), z1 = z0 + 0.4f;
        w->quad(Vec3(16, y0, z0), Vec3(16, y1, z0), Vec3(20, y1, z0), Vec3(20, y0, z0), 4, 5);  // riser (-z)
        w->quad(Vec3(16, y1, z0), Vec3(16, y1, z1), Vec3(20, y1, z1), Vec3(20, y1, z0), 4, 5);  // tread (+y)
    }
    float h = 8.0f * std::tan(30.0f * 3.14159265f / 180.0f);
    w->quad(Vec3(0, 0, 8), Vec3(0, h, 16), Vec3(4, h, 16), Vec3(4, 0, 8), 5, 2);  // ramp rising +z
    w->box(Vec3(6, 0, 1), Vec3(8, 2, 3), 6);
    w->tri(Vec3(30, 5, -6), Vec3(30, 5, 30), Vec3(58, 5, -6), 7, 1);  // big slab at y = 5, x 30..58
    w->finish(4.0f);
}

void test_primitives() {
    // analytic sweep vs sampling on random capsules / triangles (no tunnelling, same time)
    int compared = 0, bad = 0, both_miss = 0;
    for (int i = 0; i < 3000; i++) {
        Vec3 va = rndv(-1, 1), vb = rndv(-1, 1), vc = rndv(-1, 1);
        Vec3 n = cross(vb - va, vc - va);
        if (length(n) < 0.05f) continue;
        n = normalize(n);
        Vec3 a = rndv(-4, 4), b = a + rndv(-1, 1) * (i % 3 == 0 ? 0.0f : 1.0f);
        float r = rnd(0.05f, 0.6f);
        Vec3 aim = (va + vb + vc) * (1.0f / 3.0f) + rndv(-1, 1) - (a + b) * 0.5f;  // mostly towards the triangle
        Vec3 dlt = aim * rnd(0.3f, 2.0f) + rndv(-0.5f, 0.5f);
        Vec3 s, q;
        if (std::sqrt(geom::closestSegTri(a, b, va, vb, vc, &s, &q)) <= r + 1e-3f) continue;  // start overlap: other path
        geom::SweepContact c;
        geom::sweepCapsuleTriangle(a, b, r, dlt, va, vb, vc, n, true, &c);
        float ref = coltest::sampledSweepTriangle(a, b, r, dlt, va, vb, vc);
        float exact = c.t <= 1 ? c.t : -1;
        if (ref < 0 && exact < 0) {
            both_miss++;
            continue;
        }
        compared++;
        float tol = 2.0f / 4000.0f + 1e-4f;
        if ((ref < 0) != (exact < 0) || std::fabs(ref - exact) * length(dlt) > 2e-3f + tol * length(dlt)) {
            if (bad < 5)
                fprintf(stderr, "sweep mismatch %d: exact %.5f ref %.5f r %.3f len %.2f\n", i, exact, ref, r, length(dlt));
            bad++;
            continue;
        }
        // contact really is at distance r and normal points from the triangle to the capsule
        Vec3 sa = a + dlt * c.t, sb = b + dlt * c.t;
        float dd = std::sqrt(geom::closestSegTri(sa, sb, va, vb, vc, &s, &q));
        if (std::fabs(dd - r) > 2e-3f || dot(c.normal, s - q) < 0) bad++;
    }
    printf("collision primitives: %d sweeps compared with sampling, %d both miss, %d mismatches\n", compared, both_miss, bad);
    CCHECK(compared > 1000 && bad == 0);
    // regression (real map): triangle edge almost parallel to the capsule axis, 20 m above it
    {
        Vec3 s0(18.9594231f, 166.419983f, 5.99063873f), dl(-0.672954559f, -2.30703092f, -0.0796144009f);
        Vec3 ta(18.4930f, 190.8980f, 5.4190f), tb(18.4931f, 187.5710f, 6.0540f), tc(18.4929f, 191.1040f, 6.0541f);
        geom::SweepContact c;
        geom::sweepCapsuleTriangle(s0, s0 + Vec3(0, 1.2f, 0), 0.4f, dl, ta, tb, tc, normalize(cross(tb - ta, tc - ta)), true, &c);
        CCHECK(c.t > 1);
    }
    // ray capsule basics
    float t;
    CCHECK(geom::rayCapsule(Vec3(-5, 0, 0), Vec3(10, 0, 0), Vec3(0, -1, 0), Vec3(0, 1, 0), 0.5f, &t) && std::fabs(t - 0.45f) < 1e-5f);
    CCHECK(geom::rayCapsule(Vec3(0, 5, 0), Vec3(0, -10, 0), Vec3(0, -1, 0), Vec3(0, 1, 0), 0.5f, &t) && std::fabs(t - 0.35f) < 1e-5f);
    CCHECK(!geom::rayCapsule(Vec3(-5, 2, 0), Vec3(10, 0, 0), Vec3(0, -1, 0), Vec3(0, 1, 0), 0.5f, &t));
}

void test_rays_and_ground(const CollisionQuery& q, const TestWorld& w) {
    CollisionFilter all;
    CollisionHit h;
    // straight down onto the floor exactly on a cell corner (x = 4, z = 4)
    CCHECK(q.raycast(Vec3(4, 3, 4), Vec3(0, -1, 0), 10, all, &h) && std::fabs(h.distance - 3) < 1e-5f &&
           h.normal.y > 0.999f && h.surface.part == 1 && h.surface.material == 3 && (h.surface.flags & 1));
    // horizontal into the wall from both sides (normal faces the ray)
    CCHECK(q.raycast(Vec3(10, 1, 0), Vec3(1, 0, 0), 10, all, &h) && std::fabs(h.distance - 2) < 1e-5f && h.normal.x < -0.999f);
    CCHECK(q.raycast(Vec3(14, 1, 0), Vec3(-3, 0, 0), 10, all, &h) && std::fabs(h.distance - 2) < 1e-5f && h.normal.x > 0.999f);
    CollisionFilter front;
    front.backfaces = false;
    CCHECK(!q.raycast(Vec3(14, 1, 0), Vec3(-1, 0, 0), 1.5f, front, &h));               // too short anyway
    CCHECK(!q.raycast(Vec3(10, 1, -7.5f), Vec3(1, 0, 0), 5, front, &h));               // wall (normal +x) from behind
    CCHECK(q.raycast(Vec3(14, 1, -7.5f), Vec3(-1, 0, 0), 5, front, &h));
    // ray lying in the floor plane does not hit it; almost parallel hits far away, exactly
    CCHECK(!q.raycast(Vec3(0.5f, 0, -7.5f), Vec3(1, 0, 0), 11, all, &h));
    CCHECK(q.raycast(Vec3(0.5f, 0.01f, -7.5f), Vec3(1, -0.001f, 0), 50, all, &h) && std::fabs(h.distance - 10.0f) < 0.02f);
    // very long ray: clipped to the grid, still exact
    CCHECK(q.raycast(Vec3(-1e5f, 1, 2), Vec3(1, 0, 0), 2e5f, all, &h) && std::fabs(h.point.x - 6.0f) < 1e-2f);
    CCHECK(q.lastStats().cells < 60);
    // invalid input
    CCHECK(!q.raycast(Vec3(NAN, 1, 0), Vec3(0, -1, 0), 10, all, &h) && !q.raycast(Vec3(1, 1, 1), Vec3(0, 0, 0), 10, all, &h));
    CCHECK(!q.raycast(Vec3(1, 1, 1), Vec3(0, -1, 0), INFINITY, all, &h) && !q.raycast(Vec3(1, 1, 1), Vec3(0, -1, 0), -1, all, &h));
    // all hits, sorted: box top + floor at x 7 z 2 (box bottom coincides with the floor)
    CollisionHit hits[16];
    uint32_t total = 0;
    uint32_t n = q.raycastAll(Vec3(7, 5, 2), Vec3(0, -1, 0), 10, all, hits, 16, &total);
    CCHECK(n == total && n >= 3 && std::fabs(hits[0].distance - 3) < 1e-5f && hits[0].surface.part == 6);
    for (uint32_t i = 1; i < n; i++) CCHECK(hits[i - 1].distance <= hits[i].distance);
    // filters
    CollisionFilter walls;
    walls.non_walkable_only = true;
    CCHECK(!q.raycast(Vec3(1, 3, 1), Vec3(0, -1, 0), 10, walls, &h));
    CollisionFilter no_box;
    no_box.ignore_part = 6;
    CCHECK(q.raycast(Vec3(7, 5, 2), Vec3(0, -1, 0), 10, no_box, &h) && std::fabs(h.distance - 5) < 1e-5f);
    uint32_t mask[8] = {};
    mask[0] = 1u << 7;  // only material 7 (the wall)
    CollisionFilter only_wall;
    only_wall.material_mask = mask;
    CCHECK(q.raycast(Vec3(1, 1, 0), Vec3(1, 0, 0), 20, only_wall, &h) && h.surface.part == 2);
    // ground: stairs heights, ramp slope, slit bridged only by a sphere
    GroundHit g;
    for (int s = 0; s < 6; s++) {
        float z = 20.2f + 0.4f * float(s);
        CCHECK(q.groundQuery(Vec3(18, 3, z), 0, 5, 0, &g) && std::fabs(g.height - 0.25f * float(s + 1)) < 1e-5f);
    }
    CCHECK(q.groundQuery(Vec3(18, 0.3f, 20.2f), 0.5f, 1, 0, &g) && std::fabs(g.height - 0.25f) < 1e-5f && g.distance > 0);
    CCHECK(q.groundQuery(Vec3(2, 4, 12), 0, 10, 0, &g) && std::fabs(g.slope_deg - 30) < 0.01f);
    CCHECK(!q.groundQuery(Vec3(20.5f, 1, 2), 0, 5, 0, &g));                             // through the slit
    CCHECK(q.groundQuery(Vec3(20.5f, 1, 2), 0, 5, 0.15f, &g) && std::fabs(g.height) < 1e-4f);  // sphere spans it
    CCHECK(!q.groundQuery(Vec3(12, 2, 0), 0, 5, 0, &g) || g.height < 1e-4f);            // wall is not ground
    (void)w;
}

void test_overlaps(const CollisionQuery& q) {
    CollisionFilter all;
    OverlapContact c[16];
    uint32_t total;
    // sphere sinking 0.1 into the floor at a cell corner: contacts from all touching triangles, depth 0.1
    uint32_t n = q.overlapSphere(Vec3(4, 0.4f, 4), 0.5f, all, c, 16, &total);
    CCHECK(n == total && n >= 4);
    for (uint32_t i = 0; i < n; i++) CCHECK(std::fabs(c[i].depth - 0.1f) < 1e-4f && c[i].normal.y > 0.999f);
    for (uint32_t i = 1; i < n; i++) CCHECK(c[i - 1].surface.triangle < c[i].surface.triangle);
    // capsule in the box corner region: box faces + floor
    n = q.overlapCapsule(Vec3(5.8f, 0.3f, 0.8f), Vec3(5.8f, 1.5f, 0.8f), 0.3f, all, c, 16, &total);
    bool box = false;
    for (uint32_t i = 0; i < n; i++) box |= c[i].surface.part == 6;
    CCHECK(box && total == n);
    // truncated output keeps the lowest triangle indices
    OverlapContact two[2];
    uint32_t n2 = q.overlapCapsule(Vec3(5.8f, 0.3f, 0.8f), Vec3(5.8f, 1.5f, 0.8f), 0.3f, all, two, 2, &total);
    CCHECK(n2 == 2 && two[0].surface.triangle == c[0].surface.triangle && two[1].surface.triangle == c[1].surface.triangle);
    CCHECK(!q.anyOverlapCapsule(Vec3(2, 1.5f, -4), Vec3(2, 2.5f, -4), 0.4f, all));
    CCHECK(q.anyOverlapCapsule(Vec3(2, 0.39f, -4), Vec3(2, 2.5f, -4), 0.4f, all));
    // triangle soup: a capsule inside the closed box touches nothing until it reaches a face
    CCHECK(q.overlapCapsule(Vec3(7, 1, 2), Vec3(7, 1.5f, 2), 0.2f, all, c, 16, &total) == 0);
    n = q.overlapCapsule(Vec3(7, 1, 2), Vec3(7, 1.5f, 2), 0.6f, all, c, 16, &total);  // only the top is 0.5 away
    CCHECK(n == 2 && c[0].surface.part == 6 && c[0].normal.y < -0.999f);
    for (uint32_t i = 0; i < n; i++) CCHECK(std::fabs(c[i].depth - 0.1f) < 1e-4f);
    // segment crossing a face: depth pushes the whole segment out of the plane
    n = q.overlapCapsule(Vec3(5.5f, 1, 2), Vec3(6.5f, 1, 2), 0.2f, all, c, 16, &total);
    CCHECK(n >= 1 && c[0].surface.part == 6);
    for (uint32_t i = 0; i < n; i++) CCHECK(std::fabs(c[i].depth - 0.7f) < 1e-4f);
    // invalid
    CCHECK(q.overlapSphere(Vec3(NAN, 0, 0), 1, all, c, 16, &total) == 0 && q.overlapSphere(Vec3(1, 1, 1), 0, all, c, 16) == 0);
}

void test_sweeps(const CollisionQuery& q, const TestWorld& w) {
    CollisionFilter all;
    CollisionHit h;
    const float r = 0.4f;
    // A ground-following actor may be a few millimetres below the raw floor due to navmesh height
    // sampling. Ignore walkable surfaces in its horizontal capsule sweep; the navmesh supplies Y.
    Vec3 floor_a(2, r, 2), floor_b(2, 1.6f, 2);
    CCHECK(q.sweepCapsule(floor_a, floor_b, r, Vec3(0, -0.02f, 0), all, &h) && h.normal.y > 0.99f);
    CollisionFilter non_walkable;
    non_walkable.non_walkable_only = true;
    CCHECK(!q.sweepCapsule(floor_a, floor_b, r, Vec3(0, 0, 0.2f), non_walkable, &h));
    // capsule (feet at y = 0.05) walking into the wall: stops r before it, normal -x
    Vec3 a(9, 0.45f, 0), b(9, 1.6f, 0);
    CCHECK(q.sweepCapsule(a, b, r, Vec3(5, 0, 0), all, &h) && !h.start_penetrating &&
           std::fabs(h.distance - (12 - r - 9)) < 1e-4f && h.normal.x < -0.999f && h.surface.part == 2);
    CCHECK(std::fabs(h.fraction - h.distance / 5.0f) < 1e-6f);
    // resting against the wall: sliding along it or leaving is free, pushing into it is blocked at 0
    Vec3 ta(12 - r, 0.45f, 0), tb(12 - r, 1.6f, 0);
    CCHECK(!q.sweepCapsule(ta, tb, r, Vec3(0, 0, 3), all, &h));
    CCHECK(!q.sweepCapsule(ta, tb, r, Vec3(-0.5f, 0, 3), all, &h));
    CCHECK(q.sweepCapsule(ta, tb, r, Vec3(0.2f, 0, 3), all, &h) && h.distance == 0 && !h.start_penetrating && h.normal.x < -0.99f);
    // collide-and-slide built on the API (test only): a diagonal push along the wall keeps moving
    // along it and never ends inside it
    Vec3 pa = a, pb = b, want(0.7f, 0, 0.7f);
    float travelled_z = 0;
    for (int step = 0; step < 40; step++) {
        Vec3 move = want * 0.25f;
        for (int it = 0; it < 3 && length(move) > 1e-6f; it++) {
            if (!q.sweepCapsule(pa, pb, r, move, all, &h)) {
                pa += move;
                pb += move;
                travelled_z += move.z;
                break;
            }
            Vec3 done = move * h.fraction;
            pa += done;
            pb += done;
            travelled_z += done.z;
            Vec3 rest = move - done;
            move = rest - h.normal * dot(rest, h.normal);  // slide
        }
    }
    CCHECK(pa.x <= 12 - r + 1e-3f && travelled_z > 5.0f && !q.anyOverlapCapsule(pa, pb, r - 1e-3f, all));
    // stairs: walking at floor level hits the first riser; lifted above the step it passes onto the tread
    Vec3 sa(18, 0.45f, 19), sb(18, 1.6f, 19);
    // (the bottom sphere, centre 0.45, meets the step nosing at y 0.25 first: edge contact)
    float nose = 20 - std::sqrt(r * r - 0.2f * 0.2f) - 19;
    CCHECK(q.sweepCapsule(sa, sb, r, Vec3(0, 0, 1), all, &h) && std::fabs(h.distance - nose) < 1e-4f &&
           std::fabs(h.normal.y - 0.5f) < 1e-3f && std::fabs(h.point.y - 0.25f) < 1e-4f && h.surface.part == 4);
    Vec3 low(0, -0.3f, 0);  // a sphere low enough meets the riser face itself
    CCHECK(q.sweepSphere(Vec3(18, 0.12f, 19), 0.1f, Vec3(0, 0, 2), all, &h) && std::fabs(h.normal.z + 1) < 1e-4f &&
           std::fabs(h.distance - (20 - 0.1f - 19)) < 1e-4f);
    (void)low;
    Vec3 lift(0, 0.26f, 0);
    CCHECK(!q.sweepCapsule(sa + lift, sb + lift, r, Vec3(0, 0, 0.8f), all, &h));
    // thin board, huge motion: no tunnelling, exact distance
    Vec3 ba(7, 0.5f, 10), bb(7, 1.4f, 10);
    CCHECK(q.sweepCapsule(ba, bb, 0.3f, Vec3(0, 0, 200), all, &h) && std::fabs(h.distance - (16 - 0.3f - 10)) < 1e-3f);
    CCHECK(q.sweepSphere(Vec3(7, 1, 10), 0.05f, Vec3(0, 0, 1e4f), all, &h) && std::fabs(h.point.z - 16) < 1e-3f);
    // starting 0.1 m past the box's -x face: blocked at once (with depth) when moving through it,
    // free when moving away from it; computePenetration separates
    Vec3 ia(6.1f, 1, 2), ib(6.1f, 1.5f, 2);
    CCHECK(q.sweepCapsule(ia, ib, r, Vec3(-1, 0, 0), all, &h) && h.start_penetrating && h.distance == 0 &&
           std::fabs(h.penetration - 0.3f) < 1e-4f && h.normal.x > 0.999f);
    CCHECK(!q.sweepCapsule(ia, ib, r, Vec3(0.5f, 0, 0), all, &h));
    Vec3 off;
    CCHECK(q.computePenetration(ia, ib, r, all, &off, 8) >= 1 && length(off) > 0.3f);
    CCHECK(!q.anyOverlapCapsule(ia + off, ib + off, r - 1e-3f, all));
    Vec3 none;
    CCHECK(q.computePenetration(Vec3(2, 1, -4), Vec3(2, 2, -4), 0.4f, all, &none) == 0 && length(none) == 0);
    // zero motion: behaves as an overlap test
    CCHECK(q.sweepCapsule(ia, ib, r, Vec3(0, 0, 0), all, &h) && h.start_penetrating);
    CCHECK(!q.sweepCapsule(Vec3(2, 1, -4), Vec3(2, 2, -4), 0.4f, Vec3(0, 0, 0), all, &h));
    // invalid
    CCHECK(!q.sweepCapsule(ia, ib, r, Vec3(NAN, 0, 0), all, &h) && !q.sweepCapsule(ia, ib, -1, Vec3(1, 0, 0), all, &h));
    // big slab (one triangle across many cells) hit from far away, and at cell corners
    CCHECK(q.sweepSphere(Vec3(44, 20, 8), 0.5f, Vec3(0, -100, 0), all, &h) && std::fabs(h.point.y - 5) < 1e-4f);
    // grid vs brute force on random sweeps, including long ones and ones along cell boundaries
    int mismatch = 0, hits = 0;
    for (int i = 0; i < 4000; i++) {
        Vec3 s0 = i % 4 == 0 ? Vec3(4.0f * float(int(rnd(0, 6))), rnd(0.3f, 3), 4.0f * float(int(rnd(-2, 6)))) : rndv(-2, 26);
        if (i % 4 != 0) s0.y = rnd(0.2f, 4);
        Vec3 s1 = s0 + Vec3(0, rnd(0, 1.5f), 0);
        Vec3 dlt = i % 10 == 0 ? rndv(-80, 80) : rndv(-4, 4);
        float rr = rnd(0.1f, 0.6f);
        CollisionHit gh;
        bool g = q.sweepCapsule(s0, s1, rr, dlt, all, &gh);
        uint32_t bt;
        float bf = coltest::bruteSweep(w.data, s0, s1, rr, dlt, &bt);
        bool brute = bf >= 0;
        if (g != brute || (g && std::fabs(gh.fraction - bf) * length(dlt) > 1e-4f)) {
            if (mismatch < 5) fprintf(stderr, "grid/brute mismatch %d: grid %d %.6f brute %d %.6f\n", i, g, g ? gh.fraction : -1.0f, brute, bf);
            mismatch++;
        }
        hits += g;
    }
    printf("collision sweeps: 4000 random sweeps vs brute force, %d hits, %d mismatches\n", hits, mismatch);
    CCHECK(mismatch == 0 && hits > 500);
    // determinism
    CollisionHit h1, h2;
    q.sweepCapsule(a, b, r, Vec3(5, 0, 1), all, &h1);
    q.raycast(Vec3(3, 3, 3), Vec3(0, -1, 0), 5, all, &h2);
    CollisionHit h3;
    q.sweepCapsule(a, b, r, Vec3(5, 0, 1), all, &h3);
    CCHECK(h1.distance == h3.distance && h1.surface.triangle == h3.surface.triangle && h1.normal.x == h3.normal.x);
}


// --- broad phases ------------------------------------------------------------------------------
// Every query type through every broad phase must give the same answer: the narrow phase decides
// with a total order (time / depth, then triangle index), so only pruning could change a result.

struct QueryCase {
    int kind;  // 0 raycast, 1 raycastAll, 2 ground, 3 sweepCapsule, 4 overlapCapsule, 5 computePenetration
    Vec3 a, b, d;
    float r;
    bool backfaces;
};

struct QueryResult {
    bool hit = false, start = false;
    uint32_t tri = 0xFFFFFFFFu, n = 0;
    float dist = 0, pen = 0;
    Vec3 normal, off;
    uint32_t tris[16] = {};
    float depths[16] = {};
};

// blocked() against raycast()'s answer: alone, with the triangle it found as the first guess, with any other one.
bool sameBlocked(const CollisionQuery& q, const Vec3& from, const Vec3& to, bool hit) {
    uint32_t by = ~0u, other = uint32_t(std::fabs(from.x) * 977.0f);
    const bool found = q.blocked(from, to, CollisionFilter(), &by);
    return found == hit && (by != ~0u) == hit && q.blocked(from, to, CollisionFilter(), &by) == hit &&
           q.blocked(from, to, CollisionFilter(), &other) == hit && q.blocked(from, to, CollisionFilter()) == hit;
}
// The same of rayBlocked(), which is asked with raycast()'s own arguments.
bool sameRayBlocked(const CollisionQuery& q, const Vec3& from, const Vec3& dir, float distance, bool hit) {
    uint32_t by = ~0u, other = uint32_t(std::fabs(from.z) * 977.0f);
    const bool found = q.rayBlocked(from, dir, distance, CollisionFilter(), &by);
    return found == hit && (by != ~0u) == hit && q.rayBlocked(from, dir, distance, CollisionFilter(), &by) == hit &&
           q.rayBlocked(from, dir, distance, CollisionFilter(), &other) == hit && q.rayBlocked(from, dir, distance, CollisionFilter()) == hit;
}

const int kQueryKinds = 6;
const char* const kKindNames[kQueryKinds] = {"raycast", "raycastAll", "ground", "sweep", "overlap", "depenetration"};

QueryResult runCase(const CollisionQuery& q, const QueryCase& c) {
    QueryResult r;
    CollisionFilter f;
    f.backfaces = c.backfaces;
    CollisionHit h;
    switch (c.kind) {
        case 0:
            r.hit = q.raycast(c.a, c.d, length(c.d), f, &h);
            break;
        case 1: {
            CollisionHit hs[16];
            uint32_t total = 0;
            r.n = q.raycastAll(c.a, c.d, length(c.d), f, hs, 16, &total);
            r.hit = total > 0;
            r.tri = total;
            for (uint32_t i = 0; i < r.n; i++) {
                r.tris[i] = hs[i].surface.triangle;
                r.depths[i] = hs[i].distance;
            }
            return r;
        }
        case 2: {
            GroundHit g;
            r.hit = q.groundQuery(c.a, 0.5f, 2.5f, c.r, &g);
            if (r.hit) {
                r.tri = g.surface.triangle;
                r.dist = g.height;
                r.normal = g.normal;
            }
            return r;
        }
        case 3:
            r.hit = q.sweepCapsule(c.a, c.b, c.r, c.d, f, &h);
            break;
        case 4: {
            OverlapContact oc[16];
            uint32_t total = 0;
            r.n = q.overlapCapsule(c.a, c.b, c.r, f, oc, 16, &total);
            r.hit = total > 0;
            r.tri = total;
            for (uint32_t i = 0; i < r.n; i++) {
                r.tris[i] = oc[i].surface.triangle;
                r.depths[i] = oc[i].depth;
            }
            return r;
        }
        case 5:
            r.n = q.computePenetration(c.a, c.b, c.r, f, &r.off, 4);
            r.hit = r.n > 0;
            return r;
    }
    if (r.hit) {
        r.tri = h.surface.triangle;
        r.dist = h.distance;
        r.normal = h.normal;
        r.start = h.start_penetrating;
        r.pen = h.penetration;
    }
    return r;
}

// Same answer within `tol` metres; *exact: bit for bit (same triangle, same floats).
bool sameResult(const QueryResult& x, const QueryResult& y, float tol, bool* exact) {
    *exact = x.hit == y.hit && x.tri == y.tri && x.n == y.n && x.dist == y.dist && x.pen == y.pen &&
             x.start == y.start && x.normal.x == y.normal.x && x.normal.y == y.normal.y && x.normal.z == y.normal.z &&
             x.off.x == y.off.x && x.off.y == y.off.y && x.off.z == y.off.z;
    for (uint32_t i = 0; *exact && i < x.n && i < 16; i++) *exact = x.tris[i] == y.tris[i] && x.depths[i] == y.depths[i];
    if (*exact) return true;
    if (x.hit != y.hit || x.start != y.start || x.n != y.n) return false;
    if (std::fabs(x.dist - y.dist) > tol || std::fabs(x.pen - y.pen) > tol || length(x.off - y.off) > tol) return false;
    if (x.tri != y.tri && x.n == 0 && length(x.normal - y.normal) > 1e-3f) return false;  // a tie must still agree
    for (uint32_t i = 0; i < x.n && i < 16; i++)
        if (std::fabs(x.depths[i] - y.depths[i]) > tol) return false;
    return true;
}

struct PhaseVariant {
    const char* name;
    CollisionQueryConfig cfg;
};

// Runs `cases` through each variant and compares with variant 0 (the reference). Prints the mean
// candidates / exact tests / nodes per query type for each variant.
int compareBroadPhases(const char* label, const CollisionWorld& world, const PhaseVariant* v, int nv,
                       const std::vector<QueryCase>& cases, float tol) {
    std::vector<QueryResult> ref(cases.size());
    int bad = 0;
    for (int k = 0; k < nv; k++) {
        CollisionQuery q;
        bool ok = q.init(&world, v[k].cfg);
        CCHECK(ok);
        if (!ok) {
            fprintf(stderr, "%s: %s init failed: %s\n", label, v[k].name, q.lastError());
            continue;
        }
        double cand[kQueryKinds] = {}, exact_tests[kQueryKinds] = {}, nodes[kQueryKinds] = {};
        int count[kQueryKinds] = {}, inexact = 0, wrong = 0, inexact_kind[kQueryKinds] = {};
        for (size_t i = 0; i < cases.size(); i++) {
            QueryResult r = runCase(q, cases[i]);
            const CollisionQueryStats& st = q.lastStats();
            int kd = cases[i].kind;
            cand[kd] += st.triangles;
            exact_tests[kd] += st.exact;
            nodes[kd] += st.cells;
            count[kd]++;
            if (k == 0) {
                ref[i] = r;
                continue;
            }
            bool exact;
            if (!sameResult(ref[i], r, tol, &exact)) {
                if (wrong < 5)
                    fprintf(stderr, "%s %s case %zu (%s): ref hit %d tri %u d %.6f / got hit %d tri %u d %.6f\n", label,
                            v[k].name, i, kKindNames[kd], ref[i].hit, ref[i].tri, ref[i].dist, r.hit, r.tri, r.dist);
                wrong++;
            } else if (!exact) {
                inexact++;
                inexact_kind[kd]++;
                if (getenv("DS_DEBUG_INEXACT"))
                    fprintf(stderr, "inexact %s: ref tri %u d %.9g n %.6f %.6f %.6f / got tri %u d %.9g n %.6f %.6f %.6f\n", v[k].name,
                            ref[i].tri, ref[i].dist, ref[i].normal.x, ref[i].normal.y, ref[i].normal.z, r.tri, r.dist,
                            r.normal.x, r.normal.y, r.normal.z);
            }
        }
        printf("%s %-9s index %7u B:", label, v[k].name, q.indexBytes());
        for (int kd = 0; kd < kQueryKinds; kd++)
            if (count[kd])
                printf(" %s %.0f/%.0f/%.0f", kKindNames[kd], cand[kd] / count[kd], exact_tests[kd] / count[kd],
                       nodes[kd] / count[kd]);
        if (k) printf(" | %d differ, %d within tolerance only", wrong, inexact);
        for (int kd = 0; kd < kQueryKinds; kd++)
            if (inexact_kind[kd]) printf(" (%s %d)", kKindNames[kd], inexact_kind[kd]);
        printf("\n");
        bad += wrong;
    }
    return bad;
}

// Random queries around the scene; special classes: starts inside the box, cell corners, the thin
// board, the stairs, long motions, contacts exactly at the radius.
std::vector<QueryCase> syntheticCases(int n) {
    std::vector<QueryCase> cs;
    for (int i = 0; i < n; i++) {
        QueryCase c;
        c.kind = i % kQueryKinds;
        c.backfaces = (i / kQueryKinds) % 4 != 0;
        c.r = rnd(0.1f, 0.6f);
        int cls = (i / kQueryKinds) % 7;
        if (cls == 0) c.a = Vec3(rnd(6.05f, 7.95f), rnd(0.05f, 1.95f), rnd(1.05f, 2.95f));  // inside the box
        else if (cls == 1) c.a = Vec3(float(int(rnd(0, 13))) * 2.0f, rnd(0.2f, 2.0f), float(int(rnd(-4, 12))) * 2.0f);
        else if (cls == 2) c.a = Vec3(rnd(4, 10), rnd(0.3f, 1.8f), rnd(14.5f, 17.5f));      // around the board
        else if (cls == 3) c.a = Vec3(rnd(16, 20), rnd(0.2f, 2.0f), rnd(19, 23));           // stairs
        else if (cls == 4) c.a = Vec3(rnd(1, 23), c.r, rnd(-7, 23));                         // touching the floor
        else c.a = Vec3(rnd(-2, 60), rnd(0.1f, 6.0f), rnd(-10, 32));
        c.b = c.a + Vec3(0, (i % 3) ? rnd(0, 1.5f) : 0.0f, 0);
        if (c.kind == 0 || c.kind == 1) c.d = normalize(rndv(-1, 1)) * ((i % 5 == 0) ? rnd(20, 90) : rnd(0.5f, 10));
        else if (cls == 4) c.d = Vec3(rnd(-3, 3), 0, rnd(-3, 3));                            // sliding on the floor
        else c.d = (i % 5 == 0) ? rndv(-80, 80) : rndv(-3, 3);
        if (c.kind == 2) c.r = (i % 2) ? 0.0f : c.r * 0.5f;
        cs.push_back(c);
    }
    return cs;
}

void fixCrc(std::vector<uint8_t>* f) {
    dsf::FileHeader h;
    memcpy(&h, f->data(), sizeof(h));
    h.meta_crc32 = crc32(f->data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
    memcpy(f->data(), &h, sizeof(h));
}

LoadError parseCopy(std::vector<uint8_t> f, const CollisionData& d) {
    CollisionBvh b;
    return parseCollisionBvh(f.data(), uint32_t(f.size()), d, &b);
}

void test_bvh_file(const TestWorld& w, const coltest::TestBvh& tb) {
    CCHECK(tb.error == LoadError::None && tb.bvh.node_count > 1 && tb.bvh.triangle_count == w.data.triangle_count);
    const std::vector<uint8_t>& f = tb.file;
    // any flipped bit is rejected (CRC over everything but the header; header fields are checked),
    // except in the unused header flags word
    int accepted = 0;
    for (int i = 0; i < 400; i++) {
        uint32_t pos = uint32_t(rnd(0, float(f.size()) - 0.01f));
        if (pos >= 28 && pos < 32) continue;
        std::vector<uint8_t> c = f;
        c[pos] ^= uint8_t(1u << (i & 7));
        accepted += parseCopy(c, w.data) == LoadError::None;
    }
    CCHECK(accepted == 0);
    CCHECK(parseCopy(std::vector<uint8_t>(f.begin(), f.end() - 4), w.data) != LoadError::None);
    // structurally wrong files with a valid CRC
    auto sec = [&](const std::vector<uint8_t>& c, uint32_t type) {
        for (uint32_t i = 0; i < 3; i++) {
            dsf::SectionEntry e;
            memcpy(&e, &c[sizeof(dsf::FileHeader) + i * sizeof(e)], sizeof(e));
            if (e.type == type) return e.offset;
        }
        return 0u;
    };
    auto mutate = [&](auto&& fn) {
        std::vector<uint8_t> c = f;
        fn(&c);
        fixCrc(&c);
        return parseCopy(c, w.data);
    };
    const uint32_t ho = sec(f, dsf::kSecBvhHeader), no = sec(f, dsf::kSecBvhNodes), to = sec(f, dsf::kSecBvhTriangles);
    CCHECK(ho && no && to);
    CCHECK(mutate([&](std::vector<uint8_t>* c) { (*c)[ho + offsetof(dsf::BvhHeader, collision_meta_crc)] ^= 1; }) ==
           LoadError::BadReference);  // built for another collision.dsc
    CCHECK(mutate([&](std::vector<uint8_t>* c) { memcpy(&(*c)[to + 4], &(*c)[to], 4); }) == LoadError::BadReference);
    CCHECK(mutate([&](std::vector<uint8_t>* c) {  // inner node pointing at itself
               dsf::BvhNode n;
               memcpy(&n, &(*c)[no], sizeof(n));
               n.data = 0;
               memcpy(&(*c)[no], &n, sizeof(n));
           }) == LoadError::BadReference);
    // first leaf: empty, shrunk bounds, overlapping range
    uint32_t leaf = 0;
    for (uint32_t i = 0; i < tb.bvh.node_count; i++)
        if (tb.bvh.nodes[i].data & dsf::kBvhLeafBit) {
            leaf = i;
            break;
        }
    auto leafEdit = [&](auto&& fn) {
        return mutate([&](std::vector<uint8_t>* c) {
            dsf::BvhNode n;
            memcpy(&n, &(*c)[no + leaf * sizeof(n)], sizeof(n));
            fn(&n);
            memcpy(&(*c)[no + leaf * sizeof(n)], &n, sizeof(n));
        });
    };
    CCHECK(leafEdit([](dsf::BvhNode* n) { n->data &= ~(0x7Fu << 24); }) == LoadError::BadReference);
    CCHECK(leafEdit([](dsf::BvhNode* n) { n->mx[0] = n->mn[0]; n->mx[1] = n->mn[1]; }) == LoadError::BadReference);
    CCHECK(leafEdit([](dsf::BvhNode* n) { n->data += 1; }) == LoadError::BadReference);
    CCHECK(mutate([&](std::vector<uint8_t>* c) { (*c)[4] = 2; }) == LoadError::BadVersion);  // future version
    // a BVH of another scene
    TestWorld other;
    other.box(Vec3(0, 0, 0), Vec3(1, 1, 1));
    other.finish();
    CCHECK(parseCopy(f, other.data) == LoadError::BadReference);
    // configuration errors
    CollisionWorld world;
    world.init(&w.data);
    CollisionQuery q;
    CollisionQueryConfig cfg;
    cfg.broad_phase = CollisionBroadPhase::Bvh;
    CCHECK(!q.init(&world, cfg) && std::strlen(q.lastError()) > 0);
    coltest::TestBvh ob(other);
    cfg.bvh = &ob.bvh;
    CCHECK(!q.init(&world, cfg));  // BVH of another collision
    cfg = CollisionQueryConfig();
    cfg.bvh = &tb.bvh;
    CCHECK(q.init(&world, cfg) && q.broadPhase() == CollisionBroadPhase::Bvh && q.indexBytes() == tb.bvh.size);
    cfg.bvh = nullptr;
    CCHECK(q.init(&world, cfg) && q.broadPhase() == CollisionBroadPhase::FileGrid && q.ownedBytes() > 0);
    cfg.broad_phase = CollisionBroadPhase::Grid;
    cfg.grid_cell = 0.1f;
    CCHECK(!q.init(&world, cfg));
    cfg.grid_cell = 2.0f;
    CCHECK(q.init(&world, cfg) && q.broadPhase() == CollisionBroadPhase::Grid);
    world.shutdown();
}

// Windows over the tree (collision_window.h) give the whole tree's answers to the last bit: every kind of query around
// boxes at random places, inside them, across their edges and beyond.
void test_windows(const char* label, const CollisionWorld& world, const CollisionBvh& bvh, int places) {
    CollisionQueryConfig cfg;
    cfg.broad_phase = CollisionBroadPhase::Bvh;
    cfg.bvh = &bvh;
    CollisionQuery whole, close;
    CollisionWindow windows[CollisionQuery::kWindows];
    CCHECK(whole.init(&world, cfg) && close.init(&world, cfg));
    CCHECK(windows[0].init(bvh, 256) && windows[1].init(bvh, 48));
    for (uint32_t i = 0; i < CollisionQuery::kWindows; i++) close.setWindow(i, &windows[i]);
    const CollisionData& d = *world.data();
    int asked = 0, differ = 0, covered = 0, full = 0;
    double cells[2] = {};
    for (int p = 0; p < places; p++) {
        const auto& t = d.triangles[uint32_t(rnd(0, float(d.triangle_count - 1)))];
        const Vec3 at = (vec3(d.vertices + 3 * t.v[0]) + vec3(d.vertices + 3 * t.v[1]) + vec3(d.vertices + 3 * t.v[2])) * (1.0f / 3.0f) + rndv(-1, 1);
        const Vec3 half(rnd(0.1f, 1.2f), rnd(0.1f, 1.6f), rnd(0.1f, 1.2f));
        CollisionWindow& w = windows[p % 2];
        w.keep(at - half, at + half, (p % 3) * 0.4f);
        const bool fits = w.covers(at - half, at + half);
        full += fits ? 0 : 1;
        const float reach = p % 5 ? 1.0f : 2.0f;  // now and then across the edges
        for (int i = 0; i < 48; i++) {
            QueryCase c;
            c.kind = i % kQueryKinds;
            c.backfaces = i % 4 != 0;
            c.r = rnd(0.02f, 0.45f);
            const Vec3 in = Vec3(half.x * rnd(-1, 1), half.y * rnd(-1, 1), half.z * rnd(-1, 1)) * reach;
            const Vec3 to = Vec3(half.x * rnd(-1, 1), half.y * rnd(-1, 1), half.z * rnd(-1, 1)) * reach;
            c.a = at + in;
            c.b = c.a + Vec3(0, i % 3 ? rnd(0, 1.3f) : 0.0f, 0);
            c.d = to - in;
            if (c.kind == 2) c.r = (i % 2) ? 0.0f : c.r * 0.5f;
            const QueryResult x = runCase(whole, c);
            cells[0] += whole.lastStats().cells;
            const QueryResult y = runCase(close, c);
            cells[1] += close.lastStats().cells;
            bool exact;
            sameResult(x, y, 0.0f, &exact);
            asked++;
            covered += w.covers(vmin(vmin(c.a, c.b), c.a + c.d) - Vec3(c.r, c.r, c.r), vmax(vmax(c.a, c.b), c.a + c.d) + Vec3(c.r, c.r, c.r)) ? 1 : 0;
            differ += exact && sameBlocked(close, c.a, c.a + c.d, whole.blocked(c.a, c.a + c.d, CollisionFilter())) ? 0 : 1;
        }
    }
    printf("%s windows: %d queries (%d inside), %d differ, %d of %d boxes did not fit, nodes per query %.1f -> %.1f\n", label, asked,
           covered, differ, full, places, cells[0] / asked, cells[1] / asked);
    CCHECK(differ == 0 && covered > asked / 8 && cells[1] < cells[0]);
    // A window without room, or without a tree, leaves the queries with the whole tree.
    CollisionWindow none;
    none.keep(Vec3(0, 0, 0), Vec3(1, 1, 1), 1);
    CCHECK(!none.covers(Vec3(0, 0, 0), Vec3(1, 1, 1)) && !none.init(CollisionBvh(), 256) && !none.init(bvh, 1));
    for (uint32_t i = 0; i < CollisionQuery::kWindows; i++) close.setWindow(i, nullptr);
}

void test_broad_phases(const CollisionWorld& world, const TestWorld& w, const coltest::TestBvh& tb) {
    (void)w;
    PhaseVariant v[6];
    v[0].name = "brute";  // one 64 m cell covers the whole scene: every query sees every triangle
    v[0].cfg.broad_phase = CollisionBroadPhase::Grid;
    v[0].cfg.grid_cell = 64.0f;
    v[1].name = "file 4m";
    v[1].cfg.broad_phase = CollisionBroadPhase::FileGrid;
    v[2].name = "grid 2m";
    v[2].cfg.broad_phase = CollisionBroadPhase::Grid;
    v[2].cfg.grid_cell = 2.0f;
    v[3].name = "grid 1m";
    v[3].cfg.broad_phase = CollisionBroadPhase::Grid;
    v[3].cfg.grid_cell = 1.0f;
    v[4].name = "bvh";
    v[4].cfg.broad_phase = CollisionBroadPhase::Bvh;
    v[4].cfg.bvh = &tb.bvh;
    coltest::TestBvh tb8(w, 8);
    CCHECK(tb8.error == LoadError::None);
    v[5].name = "bvh leaf8";
    v[5].cfg.broad_phase = CollisionBroadPhase::Bvh;
    v[5].cfg.bvh = &tb8.bvh;
    {
        CollisionQuery one;
        CCHECK(one.init(&world, v[0].cfg) && one.indexBytes() == (2 + w.data.triangle_count) * 4);  // really one cell
    }
    std::vector<QueryCase> cases = syntheticCases(12000);
    int bad = compareBroadPhases("synthetic", world, v, 6, cases, 1e-4f);
    CCHECK(bad == 0);
    // the BVH query against references that share no code with it: brute-force sweeps (exact
    // primitive on every triangle), overlaps (closest distance to every triangle), CollisionWorld rays
    CollisionQuery q;
    CCHECK(q.init(&world, v[4].cfg));
    const CollisionData& d = w.data;
    int sweeps = 0, sweep_bad = 0, overlaps = 0, overlap_bad = 0, rays = 0, ray_bad = 0;
    for (const QueryCase& c : cases) {
        if (c.kind == 3 && c.backfaces) {
            CollisionHit h;
            bool g = q.sweepCapsule(c.a, c.b, c.r, c.d, CollisionFilter(), &h);
            float bf = coltest::bruteSweep(d, c.a, c.b, c.r, c.d, nullptr);
            sweeps++;
            if (g != (bf >= 0) || (g && std::fabs(h.fraction - bf) * length(c.d) > 1e-4f)) sweep_bad++;
        } else if (c.kind == 4) {
            OverlapContact oc[16];
            uint32_t total = 0, n = q.overlapCapsule(c.a, c.b, c.r, CollisionFilter(), oc, 16, &total), ref = 0;
            bool ok = true;
            for (uint32_t t = 0; t < d.triangle_count; t++) {
                Vec3 va = vec3(d.vertices + 3 * d.triangles[t].v[0]), vb = vec3(d.vertices + 3 * d.triangles[t].v[1]),
                     vc = vec3(d.vertices + 3 * d.triangles[t].v[2]), sp, tp;
                if (!(length(cross(vb - va, vc - va)) > 1e-12f)) continue;
                float d2 = geom::closestSegTri(c.a, c.b, va, vb, vc, &sp, &tp);
                if (d2 >= c.r * c.r) continue;
                if (ref < n && oc[ref].surface.triangle != t) ok = false;
                ref++;
            }
            overlaps++;
            if (!ok || ref != total) overlap_bad++;
        } else if (c.kind == 0 && c.backfaces) {
            RayHit rh;
            CollisionHit ch;
            float len = length(c.d);
            bool r1 = world.raycast(c.a, c.d * (1.0f / len), len, &rh), r2 = q.raycast(c.a, c.d, len, CollisionFilter(), &ch);
            rays++;
            if (r1 != r2 || (r1 && std::fabs(rh.t - ch.distance) > 1e-4f)) ray_bad++;
            if (!sameBlocked(q, c.a, c.a + c.d, r2) || !sameRayBlocked(q, c.a, c.d, len, r2)) ray_bad++;
        }
    }
    printf("synthetic bvh vs independent references: %d sweeps (%d bad), %d overlaps (%d bad), %d rays (%d bad)\n", sweeps,
           sweep_bad, overlaps, overlap_bad, rays, ray_bad);
    CCHECK(sweep_bad == 0 && overlap_bad == 0 && ray_bad == 0);
    test_windows("synthetic", world, tb.bvh, 1500);
}

void test_real_map_phases(const std::string& real, const CollisionData& c, const CollisionWorld& world) {
    CollisionBvh bvh;
    LoadError e = loadCollisionBvh((real + "/collision.bvh").c_str(), c, &bvh);
    if (e != LoadError::None) {
        printf("collision real bvh: skipped (%s)\n", loadErrorString(e));
        return;
    }
    // the converter (Python) and the test builder (C++) produce the same bytes
    const uint32_t meta_crc = reinterpret_cast<const dsf::FileHeader*>(c.data)->meta_crc32;
    std::vector<uint8_t> mine = coltest::buildBvhFile(c, meta_crc, bvh.header->leaf_size);
    bool same = mine.size() == bvh.size && memcmp(mine.data(), bvh.data, bvh.size) == 0;
    if (!same) {  // a bundle converted before the leaf-aligned split
        mine = coltest::buildBvhFile(c, meta_crc, bvh.header->leaf_size, true);
        same = mine.size() == bvh.size && memcmp(mine.data(), bvh.data, bvh.size) == 0;
        if (same) printf("collision real bvh: legacy median split (rebuild the bundle for the leaf-aligned one)\n");
    }
    CCHECK(same);
    PhaseVariant v[4];
    v[0].name = "file 4m";
    v[0].cfg.broad_phase = CollisionBroadPhase::FileGrid;
    v[1].name = "grid 2m";
    v[1].cfg.broad_phase = CollisionBroadPhase::Grid;
    v[1].cfg.grid_cell = 2.0f;
    v[2].name = "grid 1m";
    v[2].cfg.broad_phase = CollisionBroadPhase::Grid;
    v[2].cfg.grid_cell = 1.0f;
    v[3].name = "bvh";
    v[3].cfg.broad_phase = CollisionBroadPhase::Bvh;
    v[3].cfg.bvh = &bvh;
    // queries around real geometry (random triangles) and run13-like movement queries
    std::vector<QueryCase> cases;
    for (int i = 0; i < 6000; i++) {
        const auto& t = c.triangles[uint32_t(rnd(0, float(c.triangle_count - 1)))];
        QueryCase q;
        q.kind = i % kQueryKinds;
        q.backfaces = (i / kQueryKinds) % 4 != 0;
        q.a = (vec3(c.vertices + 3 * t.v[0]) + vec3(c.vertices + 3 * t.v[1]) + vec3(c.vertices + 3 * t.v[2])) * (1.0f / 3.0f) +
              rndv(-1.5f, 1.5f);
        q.r = 0.4f;
        q.b = q.a + Vec3(0, 1.1f, 0);
        if (q.kind <= 1) q.d = normalize(rndv(-1, 1)) * ((i % 5 == 0) ? 60.0f : 10.0f);
        else q.d = (i % 5 == 0) ? rndv(-40, 40) : rndv(-0.5f, 0.5f);
        if (q.kind == 2) q.r = (i % 2) ? 0.0f : 0.2f;
        cases.push_back(q);
    }
    int bad = compareBroadPhases("real", world, v, 4, cases, 1e-3f);
    CCHECK(bad == 0);
    // BVH sweeps against brute force directly
    CollisionQuery q;
    CCHECK(q.init(&world, v[3].cfg));
    int mismatch = 0;
    for (int i = 0; i < 300; i++) {
        const QueryCase& k = cases[size_t(i) * kQueryKinds + 3];
        CollisionHit gh;
        bool g = q.sweepCapsule(k.a, k.b, k.r, k.d, CollisionFilter(), &gh);
        float bf = coltest::bruteSweep(c, k.a, k.b, k.r, k.d, nullptr);
        if (g != (bf >= 0) || (g && std::fabs(gh.fraction - bf) * length(k.d) > 1e-3f)) mismatch++;
    }
    printf("collision real bvh: 300 sweeps vs brute force, %d mismatches; file %u B, %u nodes\n", mismatch, bvh.size,
           bvh.node_count);
    CCHECK(mismatch == 0);
    test_windows("real", world, bvh, 2000);
    freeCollisionBvh(&bvh);
}

// The physical runs of 2026-11-03 (asylum-boss-acceptance 01 and 02) logged "collision.bvh: does not
// match collision.dsc" and used the file grid. The file was not stale: main.cpp disabled h0550B1_0000
// (EMEVD event 0) before loading collision.bvh, and CollisionWorld::setPartEnabled moves a disabled
// part's vertices in the loaded buffer the BVH is validated against. Validated first, the same BVH stays
// in use and agrees with the file grid with the part off and on again; without a BVH the file grid
// remains the fallback.
void test_real_map_disabled_part(const std::string& real, const CollisionData& c, CollisionWorld& world) {
    uint32_t part = c.part_count;
    for (uint32_t p = 0; p < c.part_count; p++)
        if (!strcmp(c.parts[p].name, "h0550B1_0000")) part = p;
    const std::string path = real + "/collision.bvh";
    CollisionBvh bvh;
    if (part == c.part_count || loadCollisionBvh(path.c_str(), c, &bvh) != LoadError::None) {
        printf("collision real disabled part: skipped (no h0550B1_0000 or no valid collision.bvh)\n");
        return;
    }
    // queries through the panel (built while it is in place) and around random triangles
    std::vector<QueryCase> cases;
    std::vector<uint32_t> panel;
    for (uint32_t t = 0; t < c.triangle_count; t++)
        if (c.triangles[t].part == part) panel.push_back(t);
    CCHECK(!panel.empty());
    for (int i = 0; i < 3000 && !panel.empty(); i++) {
        const bool near_panel = i % 2 == 0;
        const auto& t = c.triangles[near_panel ? panel[size_t(rnd(0, float(panel.size() - 1)))]
                                               : uint32_t(rnd(0, float(c.triangle_count - 1)))];
        const Vec3 centre =
            (vec3(c.vertices + 3 * t.v[0]) + vec3(c.vertices + 3 * t.v[1]) + vec3(c.vertices + 3 * t.v[2])) * (1.0f / 3.0f);
        QueryCase q;
        q.kind = i % kQueryKinds;
        q.backfaces = (i / kQueryKinds) % 2 != 0;
        q.r = q.kind == 2 ? 0.2f : 0.4f;
        const Vec3 side = rndv(-1, 1);
        q.a = centre + side * 1.5f;
        q.b = q.a + Vec3(0, 1.1f, 0);
        // rays and sweeps aimed back through the panel's triangle, overlaps and ground on top of it
        q.d = q.kind <= 1 ? normalize(centre - q.a) * 4.0f : (q.kind == 3 ? (centre - q.a) * 2.0f : rndv(-0.5f, 0.5f));
        cases.push_back(q);
    }
    PhaseVariant v[2];
    v[0].name = "file 4m";
    v[0].cfg.broad_phase = CollisionBroadPhase::FileGrid;
    v[1].name = "bvh";
    v[1].cfg.broad_phase = CollisionBroadPhase::Bvh;
    v[1].cfg.bvh = &bvh;
    CollisionQuery qb;
    CCHECK(qb.init(&world, v[1].cfg) && qb.broadPhase() == CollisionBroadPhase::Bvh);
    auto panelHits = [&]() {
        int n = 0;
        for (const QueryCase& k : cases) {
            const QueryResult r = runCase(qb, k);
            n += r.hit && r.tri < c.triangle_count && c.triangles[r.tri].part == part;
        }
        return n;
    };
    const int hits_on = panelHits();
    CCHECK(compareBroadPhases("real panel on ", world, v, 2, cases, 1e-3f) == 0);
    // the console's order: the part switched off, then collision.bvh validated -> rejected as stale
    CCHECK(world.setPartEnabled(part, false) && !world.partEnabled(part));
    CollisionBvh late;
    CCHECK(loadCollisionBvh(path.c_str(), c, &late) == LoadError::BadReference);
    freeCollisionBvh(&late);
    // the BVH validated before keeps working: same results as the file grid, the panel never hit
    const int hits_off = panelHits();
    CCHECK(hits_off == 0);
    CCHECK(compareBroadPhases("real panel off", world, v, 2, cases, 1e-3f) == 0);
    // no BVH (missing or rejected): Auto falls back to the file grid
    CollisionQuery fallback;
    CCHECK(fallback.init(&world, CollisionQueryConfig()) && fallback.broadPhase() == CollisionBroadPhase::FileGrid);
    // back on: bit-identical data, valid again, the panel hit as before
    CCHECK(world.setPartEnabled(part, true) && world.partEnabled(part));
    CCHECK(loadCollisionBvh(path.c_str(), c, &late) == LoadError::None);
    freeCollisionBvh(&late);
    CCHECK(panelHits() == hits_on && hits_on > 0);
    printf("collision real disabled part: h0550B1_0000 (%zu triangles) off before collision.bvh -> rejected; BVH "
           "validated first agrees with the file grid off and on (%zu queries, %d hit the panel when on, 0 off)\n",
           panel.size(), cases.size(), hits_on);
    freeCollisionBvh(&bvh);
}

void test_real_map(const std::string& real) {
    CollisionData c;
    if (loadCollision((real + "/collision.dsc").c_str(), &c) != LoadError::None) {
        printf("collision real: skipped\n");
        return;
    }
    CollisionWorld world;
    world.init(&c);
    CollisionQuery q;
    CCHECK(q.init(&world));
    CollisionFilter all;
    // random sweeps across the map vs brute force (grid traversal on real data)
    float cx = 0.5f * (c.info->bounds_min[0] + c.info->bounds_max[0]), cz = 0.5f * (c.info->bounds_min[2] + c.info->bounds_max[2]);
    float cy = 0.5f * (c.info->bounds_min[1] + c.info->bounds_max[1]);
    int mismatch = 0, hits = 0;
    for (int i = 0; i < 500; i++) {
        Vec3 s0(cx + rnd(-60, 60), cy + rnd(-15, 15), cz + rnd(-60, 60));
        if (i % 2) {  // near real geometry: around a random triangle
            const auto& t = c.triangles[uint32_t(rnd(0, float(c.triangle_count - 1)))];
            s0 = (vec3(c.vertices + 3 * t.v[0]) + vec3(c.vertices + 3 * t.v[1]) + vec3(c.vertices + 3 * t.v[2])) * (1.0f / 3.0f) +
                 rndv(-1.5f, 1.5f);
        }
        Vec3 s1 = s0 + Vec3(0, 1.2f, 0);
        Vec3 dlt = i % 5 == 0 ? rndv(-60, 60) : rndv(-3, 3);
        CollisionHit gh;
        bool g = q.sweepCapsule(s0, s1, 0.4f, dlt, all, &gh);
        float bf = coltest::bruteSweep(c, s0, s1, 0.4f, dlt, nullptr);
        if (g != (bf >= 0) || (g && std::fabs(gh.fraction - bf) * length(dlt) > 1e-3f)) {
            if (mismatch < 5) {
                uint32_t bt = 0;
                coltest::bruteSweep(c, s0, s1, 0.4f, dlt, &bt);
                fprintf(stderr, "real sweep %d: grid %d %.6f brute %.6f (tri %u) len %.2f s0 %.9g %.9g %.9g d %.9g %.9g %.9g\n", i, g,
                        g ? gh.fraction : -1.0f, bf, bt, length(dlt), s0.x, s0.y, s0.z, dlt.x, dlt.y, dlt.z);
            }
            mismatch++;
        }
        hits += g;
        // raycast agrees with the existing CollisionWorld::raycast
        RayHit rh;
        CollisionHit ch;
        Vec3 dir = normalize(rndv(-1, 1));
        bool r1 = world.raycast(s0, dir, 40, &rh), r2 = q.raycast(s0, dir, 40, all, &ch);
        if (r1 != r2 || (r1 && std::fabs(rh.t - ch.distance) > 1e-3f)) {
            if (mismatch < 5) fprintf(stderr, "real ray %d: world %d %.5f query %d %.5f\n", i, r1, r1 ? rh.t : -1.0f, r2, r2 ? ch.distance : -1.0f);
            mismatch++;
        }
        if (!sameBlocked(q, s0, s0 + dir * 40.0f, r2) || !sameRayBlocked(q, s0, dir, 40, r2)) mismatch++;
    }
    printf("collision real: 500 sweeps + 500 rays vs brute force / CollisionWorld, %d sweep hits, %d mismatches\n", hits, mismatch);
    CCHECK(mismatch == 0);
    test_real_map_phases(real, c, world);
    test_real_map_disabled_part(real, c, world);
    world.shutdown();
    freeCollision(&c);
}


// Object collision parts (converter --object-collision): a door blocks until switched off, and the
// switch applies to CollisionWorld and CollisionQuery alike (any broad phase), then restores exactly.
void test_object_parts() {
    TestWorld w;
    w.quad(Vec3(0, 0, 0), Vec3(0, 0, 10), Vec3(10, 0, 10), Vec3(10, 0, 0), 0);  // floor, part 0
    w.quad(Vec3(5, 0, 2), Vec3(5, 2.2f, 2), Vec3(5, 2.2f, 4), Vec3(5, 0, 4), 1); // door, part 1
    w.box(Vec3(7, 0, 7), Vec3(8, 1, 8), 2);                                      // static prop, part 2
    // part 3 shares a vertex with the floor (cannot be moved on its own)
    w.tri(Vec3(1, 0, 9), Vec3(1, 1, 9), Vec3(2, 1, 9), 3);
    w.tris.back().v[0] = w.tris[0].v[0];
    w.part_flags = {0, dsf::kCollPartObject | dsf::kCollPartDoor, dsf::kCollPartObject, 0};
    w.finish(4.0f);
    coltest::TestBvh tb(w);  // built while every part is in place
    CCHECK(tb.error == LoadError::None);
    CollisionWorld world;
    CCHECK(world.init(&w.data) && world.partCount() == 4);
    CCHECK(world.partFlags(1) == (dsf::kCollPartObject | dsf::kCollPartDoor) && world.partFlags(2) == dsf::kCollPartObject &&
           world.partFlags(0) == 0 && world.partFlags(99) == 0);
    CollisionQuery qf, qg, qb;
    CollisionQueryConfig gc, bc;
    gc.broad_phase = CollisionBroadPhase::Grid;
    gc.grid_cell = 1.0f;
    bc.bvh = &tb.bvh;
    CCHECK(qf.init(&world) && qg.init(&world, gc) && qb.init(&world, bc));
    const std::vector<float> original = w.verts;
    auto blocked = [&](const CollisionQuery& q) {
        CollisionHit h;
        return q.raycast(Vec3(2, 1, 3), Vec3(1, 0, 0), 10, CollisionFilter(), &h) && std::fabs(h.distance - 3) < 1e-5f &&
               h.surface.part == 1;
    };
    auto sweepBlocked = [&](const CollisionQuery& q) {
        CollisionHit h;
        return q.sweepCapsule(Vec3(2, 0.5f, 3), Vec3(2, 1.6f, 3), 0.3f, Vec3(6, 0, 0), CollisionFilter(), &h) && h.surface.part == 1;
    };
    RayHit rh;
    CCHECK(world.raycast(Vec3(2, 1, 3), Vec3(1, 0, 0), 10, &rh) && rh.part == 1);
    CCHECK(blocked(qf) && blocked(qg) && blocked(qb) && sweepBlocked(qf) && sweepBlocked(qb));
    // switched off: every path walks through, the floor and the prop stay
    CCHECK(world.setPartEnabled(1, false) && !world.partEnabled(1) && world.partEnabled(0));
    CCHECK(!world.raycast(Vec3(2, 1, 3), Vec3(1, 0, 0), 10, &rh));
    CCHECK(!blocked(qf) && !blocked(qg) && !blocked(qb) && !sweepBlocked(qf) && !sweepBlocked(qg) && !sweepBlocked(qb));
    CollisionHit h;
    CCHECK(qb.raycast(Vec3(7.5f, 3, 7.5f), Vec3(0, -1, 0), 5, CollisionFilter(), &h) && h.surface.part == 2);
    OverlapContact oc[8];
    CCHECK(qb.overlapCapsule(Vec3(5, 0.5f, 3), Vec3(5, 1.5f, 3), 0.3f, CollisionFilter(), oc, 8) == 0);
    CCHECK(world.setPartEnabled(1, false));  // already off: no change
    // back on: bit-identical vertices, blocking again
    CCHECK(world.setPartEnabled(1, true) && world.partEnabled(1));
    CCHECK(w.verts == original && blocked(qf) && blocked(qb) && sweepBlocked(qg));
    // parts that share vertices are refused, data untouched
    CCHECK(!world.setPartEnabled(3, false) && !world.setPartEnabled(0, false) && world.partEnabled(3) && w.verts == original);
    CCHECK(!world.setPartEnabled(17, false));
    // shutdown restores what is still switched off
    CCHECK(world.setPartEnabled(1, false) && w.verts != original);
    world.shutdown();
    CCHECK(w.verts == original);
    printf("collision object parts: door blocks, switched off for CollisionWorld + file grid + grid + BVH, restored exactly\n");
}

// collision.bvh written by the converter (Python) for the fixture: the runtime accepts it, the C++
// test builder produces the same bytes, and queries through it match the file grid.
void test_fixture_bvh(const std::string& fixture) {
    CollisionData c;
    if (fixture.empty() || loadCollision((fixture + "/collision.dsc").c_str(), &c) != LoadError::None) {
        printf("collision fixture bvh: skipped\n");
        return;
    }
    {  // part flags: known combinations load, unknown bits or a door that is not an object do not
        FILE* f = fopen((fixture + "/collision.dsc").c_str(), "rb");
        std::vector<uint8_t> blob;
        if (f) {
            fseek(f, 0, SEEK_END);
            blob.resize(size_t(ftell(f)));
            fseek(f, 0, SEEK_SET);
            if (fread(blob.data(), 1, blob.size(), f) != blob.size()) blob.clear();
            fclose(f);
        }
        CCHECK(!blob.empty() && c.part_count > 0);
        const uint32_t flags_at = uint32_t(reinterpret_cast<const uint8_t*>(&c.parts[0].flags) - c.data);
        auto withFlags = [&](uint32_t flags) {
            std::vector<uint8_t> b = blob;
            memcpy(&b[flags_at], &flags, 4);
            fixCrc(&b);
            CollisionData cd;
            return parseCollision(b.data(), uint32_t(b.size()), &cd);
        };
        CCHECK(withFlags(0) == LoadError::None && withFlags(dsf::kCollPartObject) == LoadError::None &&
               withFlags(dsf::kCollPartObject | dsf::kCollPartDoor) == LoadError::None);
        CCHECK(withFlags(dsf::kCollPartDoor) == LoadError::BadReference && withFlags(1u << 16) == LoadError::BadReference);
        {  // zone-only (GroupSwitch plane): valid only with a source filter of 17
            const uint32_t src17 = dsf::kCollPartSourceFilter | (17u << dsf::kCollPartFilterShift);
            const uint32_t src8 = dsf::kCollPartSourceFilter | (8u << dsf::kCollPartFilterShift);
            CCHECK(withFlags(src17 | dsf::kCollPartZoneOnly) == LoadError::None);
            CCHECK(withFlags(src8 | dsf::kCollPartZoneOnly) == LoadError::BadReference);
            CCHECK(withFlags(dsf::kCollPartObject | dsf::kCollPartZoneOnly) == LoadError::BadReference);
            CCHECK(withFlags(dsf::kCollPartZoneOnly) == LoadError::BadReference);
            CCHECK(withFlags(1u << 16) == LoadError::BadReference);  // no such flag
        }
    }
    CollisionBvh bvh;
    LoadError e = loadCollisionBvh((fixture + "/collision.bvh").c_str(), c, &bvh);
    CCHECK(e == LoadError::None);
    if (e == LoadError::None) {
        std::vector<uint8_t> mine =
            coltest::buildBvhFile(c, reinterpret_cast<const dsf::FileHeader*>(c.data)->meta_crc32, bvh.header->leaf_size);
        CCHECK(mine.size() == bvh.size && memcmp(mine.data(), bvh.data, bvh.size) == 0);
        CollisionWorld world;
        world.init(&c);
        CollisionQuery qf, qb;
        CollisionQueryConfig cfg;
        cfg.bvh = &bvh;
        CCHECK(qf.init(&world) && qb.init(&world, cfg) && qb.broadPhase() == CollisionBroadPhase::Bvh);
        int bad = 0;
        for (int i = 0; i < 2000; i++) {
            QueryCase k;
            k.kind = i % kQueryKinds;
            k.backfaces = true;
            k.a = Vec3(rnd(c.info->bounds_min[0] - 2, c.info->bounds_max[0] + 2), rnd(c.info->bounds_min[1] - 1, c.info->bounds_max[1] + 1),
                       rnd(c.info->bounds_min[2] - 2, c.info->bounds_max[2] + 2));
            k.b = k.a + Vec3(0, 1, 0);
            k.r = rnd(0.1f, 0.8f);
            k.d = rndv(-6, 6);
            bool exact;
            if (!sameResult(runCase(qf, k), runCase(qb, k), 0.0f, &exact) || !exact) bad++;
        }
        printf("collision fixture bvh: converter file accepted, matches the C++ builder; 2000 queries, %d differ\n", bad);
        CCHECK(bad == 0);
        world.shutdown();
        freeCollisionBvh(&bvh);
    }
    freeCollision(&c);
}

}  // namespace

void runCollisionQueryTests(const std::string& fixture, const std::string& real, int* checks, int* failures) {
    test_fixture_bvh(fixture);
    test_primitives();
    TestWorld w;
    buildScene(&w);
    CollisionWorld world;
    world.init(&w.data);
    CollisionQuery none;
    CollisionHit h;
    CCHECK(!none.init(nullptr) && !none.raycast(Vec3(0, 1, 0), Vec3(0, -1, 0), 2, CollisionFilter(), &h));
    coltest::TestBvh tb(w);
    // the scenario tests through every broad phase
    for (int phase = 0; phase < 4; phase++) {
        CollisionQueryConfig cfg;
        cfg.broad_phase = phase == 0 ? CollisionBroadPhase::FileGrid
                                     : (phase == 3 ? CollisionBroadPhase::Bvh : CollisionBroadPhase::Grid);
        cfg.grid_cell = phase == 1 ? 2.0f : 1.0f;
        cfg.bvh = &tb.bvh;
        CollisionQuery q;
        CCHECK(phase ? q.init(&world, cfg) : q.init(&world));
        CCHECK(q.broadPhase() == cfg.broad_phase);
        int before = g_failures;
        test_rays_and_ground(q, w);
        test_overlaps(q);
        test_sweeps(q, w);
        if (g_failures != before) fprintf(stderr, "(failures above: broad phase %s)\n", collisionBroadPhaseString(cfg.broad_phase));
    }
    test_bvh_file(w, tb);
    test_broad_phases(world, w, tb);
    test_object_parts();
    if (!real.empty()) test_real_map(real);
    world.shutdown();
    *checks += g_checks;
    *failures += g_failures;
}
