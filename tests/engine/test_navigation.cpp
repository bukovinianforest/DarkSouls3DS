// Host tests of the public Navigation API (NavMesh + NavQuery) on synthetic navmeshes and on the
// converted Undead Asylum data.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <tuple>
#include <string>
#include <vector>

#include "anim_test_util.h"
#include "collision_test_util.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/scene/character_world.h"
#include "engine/camera/camera.h"
#include "examples/integration_demo.h"
#include "examples/navigation_demo.h"
#include "engine/nav/ladders.h"
#include "engine/nav/nav_query.h"
#include "engine/nav/navmesh.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define NCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

// Grid navmesh builder: cell (x, z) of size 1 m -> two triangles, with per-cell flags, navmesh part
// and height. Adjacency is built from shared vertex indices inside one part only (like NVM files);
// parts touching each other are joined only by NavMesh's stitching.
struct NavGrid {
    struct Cell {
        bool on = false;
        uint16_t flags = 0, part = 0;
        float y = 0;
    };
    int nx, nz;
    std::vector<Cell> cells;
    coltest::TestWorld w;
    std::map<std::tuple<int, int, int, int>, uint16_t> vmap;  // (x, z, part, level) -> vertex

    NavGrid(int x, int z) : nx(x), nz(z), cells(size_t(x * z)) {}
    Cell& at(int x, int z) { return cells[size_t(z * nx + x)]; }
    void fill(int x0, int z0, int x1, int z1, uint16_t flags = 0, uint16_t part = 0, float y = 0) {
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) at(x, z) = Cell{true, flags, part, y};
    }
    uint16_t vtx(int x, int z, uint16_t part, float y) {
        auto key = std::make_tuple(x, z, int(part), int(std::lround(y * 100)));
        auto it = vmap.find(key);
        if (it != vmap.end()) return it->second;
        w.nav_verts.push_back(float(x));
        w.nav_verts.push_back(y);
        w.nav_verts.push_back(float(z));
        uint16_t i = uint16_t(w.nav_verts.size() / 3 - 1);
        vmap[key] = i;
        return i;
    }
    // Returns the triangle index of cell (x, z) half 0 (its second half is +1); -1 if off.
    std::vector<int> first;
    void build() {
        first.assign(cells.size(), -1);
        for (int z = 0; z < nz; z++)
            for (int x = 0; x < nx; x++) {
                Cell& c = at(x, z);
                if (!c.on) continue;
                uint16_t a = vtx(x, z, c.part, c.y), b = vtx(x + 1, z, c.part, c.y), d = vtx(x + 1, z + 1, c.part, c.y),
                         e = vtx(x, z + 1, c.part, c.y);
                first[size_t(z * nx + x)] = int(w.nav_tris.size());
                dsf::NavTriangle t1{}, t2{};
                t1.v[0] = a; t1.v[1] = b; t1.v[2] = d;
                t2.v[0] = a; t2.v[1] = d; t2.v[2] = e;
                t1.flags = t2.flags = c.flags;
                t1.navmesh = t2.navmesh = c.part;
                for (int k = 0; k < 3; k++) t1.adjacent[k] = t2.adjacent[k] = -1;
                w.nav_tris.push_back(t1);
                w.nav_tris.push_back(t2);
            }
        // adjacency by shared vertex pairs
        std::map<std::pair<int, int>, std::pair<int, int>> edges;
        for (int t = 0; t < int(w.nav_tris.size()); t++)
            for (int k = 0; k < 3; k++) {
                int a = w.nav_tris[size_t(t)].v[k], b = w.nav_tris[size_t(t)].v[(k + 1) % 3];
                auto key = std::make_pair(std::min(a, b), std::max(a, b));
                auto it = edges.find(key);
                if (it == edges.end()) {
                    edges[key] = {t, k};
                } else {
                    w.nav_tris[size_t(t)].adjacent[k] = int16_t(it->second.first);
                    w.nav_tris[size_t(it->second.first)].adjacent[it->second.second] = int16_t(t);
                }
            }
        // collision triangles are not needed by NavMesh; add one so the data is well-formed
        w.tri(Vec3(0, -5, 0), Vec3(0, -5, 1), Vec3(1, -5, 0));
        w.finish();
    }
    int tri(int x, int z) const { return first[size_t(z * nx + x)]; }
    NavPoint point(const NavMesh& m, float x, float z, float y = 0) const {
        NavPoint p;
        m.projectPoint(Vec3(x, y + 0.5f, z), 1.0f, 2.0f, NavFilter(), &p);
        return p;
    }
};

float polyline(const NavPath& p) {
    float l = 0;
    for (uint32_t i = 1; i < p.point_count; i++) l += length(p.points[i] - p.points[i - 1]);
    return l;
}

void test_basic_paths() {
    // L-shaped corridor: x 0..9 at z 0..1, then z 0..9 at x 8..9
    NavGrid g(10, 10);
    g.fill(0, 0, 9, 1);
    g.fill(8, 0, 9, 9);
    g.build();
    NavMesh m;
    NCHECK(m.init(&g.w.data));
    NCHECK(m.componentCount() == 1 && m.stitchedLinkCount() == 0);
    NavQuery q;
    NCHECK(q.init(&m));
    NavFilter f;
    NavPath path;
    // straight along the corridor: 2 waypoints, exact length
    NavPoint a = g.point(m, 0.5f, 1.0f), b = g.point(m, 6.5f, 1.0f);
    NCHECK(a.poly >= 0 && b.poly >= 0);
    NCHECK(q.findPath(a, b, f, &path) == NavStatus::Success && !path.partial && path.point_count == 2 &&
           std::fabs(path.length - 6.0f) < 1e-4f);
    // around the corner: bends exactly at the inner corner vertex (8, 2)
    NavPoint c = g.point(m, 8.5f, 8.5f), s = g.point(m, 0.5f, 0.5f);
    NCHECK(q.findPath(s, c, f, &path) == NavStatus::Success && path.point_count == 3);
    NCHECK(std::fabs(path.points[1].x - 8) < 1e-4f && std::fabs(path.points[1].z - 2) < 1e-4f);
    float ideal = length(Vec3(8, 0, 2) - s.pos) + length(c.pos - Vec3(8, 0, 2));
    NCHECK(std::fabs(path.length - ideal) < 1e-3f && std::fabs(polyline(path) - path.length) < 1e-5f);
    NCHECK(q.pathValid(path, f, true));
    // reverse direction gives the mirrored path
    NavPath back;
    NCHECK(q.findPath(c, s, f, &back) == NavStatus::Success && back.point_count == 3 && std::fabs(back.length - path.length) < 1e-3f);
    // same polygon
    NavPoint s2 = g.point(m, 0.6f, 0.4f);
    NCHECK(q.findPath(s, s2, f, &path) == NavStatus::Success && path.poly_count == 1 && path.point_count == 2);
    // determinism
    NavPath p1, p2;
    q.findPath(s, c, f, &p1);
    q.findPath(a, b, f, &p2);
    q.findPath(s, c, f, &p2);
    NCHECK(p1.poly_count == p2.poly_count && p1.point_count == p2.point_count && p1.length == p2.length);
    for (uint32_t i = 0; i < p1.poly_count && i < p2.poly_count; i++) NCHECK(p1.polys[i] == p2.polys[i]);
    // invalid input
    NavPoint bad;
    NCHECK(q.findPath(bad, c, f, &path) == NavStatus::InvalidStart && path.point_count == 0);
    NCHECK(q.findPath(s, bad, f, &path) == NavStatus::InvalidGoal);
    NavPoint nanp = s;
    nanp.pos.x = NAN;
    NCHECK(q.findPath(nanp, c, f, &path) == NavStatus::InvalidStart);
    NavQuery none;
    NCHECK(none.findPath(s, c, f, &path) == NavStatus::InvalidMesh && !none.init(nullptr));
}

void test_flags_and_components() {
    // 12 x 7 room; a wall of Hole cells at x = 5 for z 0..5 leaves a gap at z = 6
    NavGrid g(12, 7);
    g.fill(0, 0, 11, 6);
    g.fill(5, 0, 5, 5, kNavFlagHole);
    g.build();
    NavMesh m;
    NCHECK(m.init(&g.w.data));
    NavQuery q;
    q.init(&m);
    NavFilter f;
    NavPath path;
    NavPoint s = g.point(m, 1.5f, 1.5f), t = g.point(m, 10.5f, 1.5f);
    NCHECK(q.findPath(s, t, f, &path) == NavStatus::Success);
    bool through_gap = false;
    for (uint32_t i = 0; i < path.point_count; i++) through_gap |= path.points[i].z >= 6.0f - 1e-4f;
    float detour = length(Vec3(5, 0, 6) - s.pos) + 1.0f + length(t.pos - Vec3(6, 0, 6));
    NCHECK(through_gap && path.length >= detour - 1e-3f && path.length < detour + 0.5f);  // around the wall end
    for (uint32_t i = 0; i < path.poly_count; i++) NCHECK(!(m.flags(path.polys[i]) & kNavFlagHole));
    NCHECK(q.pathValid(path, f, true));
    // ignoring holes (custom filter) goes straight
    NavFilter loose = f;
    loose.exclude = 0;
    NavPath straight;
    NCHECK(q.findPath(s, t, loose, &straight) == NavStatus::Success && straight.point_count == 2 &&
           std::fabs(straight.length - 9.0f) < 1e-3f);
    NCHECK(!q.pathValid(straight, f, false));  // crosses holes under the default filter
    // close the gap at runtime (door): unreachable, partial path ends next to the wall
    for (int x = 5; x <= 5; x++)
        for (int k = 0; k < 2; k++) m.setFlags(g.tri(x, 6) + k, kNavFlagClosedDoor | kNavFlagDoor);
    NCHECK(!q.pathValid(path, f, false));
    NCHECK(q.findPath(s, t, f, &path) == NavStatus::Unreachable && path.partial && path.point_count >= 2);
    NCHECK(path.points[path.point_count - 1].x <= 5.0f + 1e-3f && path.points[path.point_count - 1].x > 4.0f);
    // open the door again
    for (int k = 0; k < 2; k++) m.setFlags(g.tri(5, 6) + k, kNavFlagDoor);
    NCHECK(q.findPath(s, t, f, &path) == NavStatus::Success);
    // costly polygons are avoided when a cheap detour exists
    NavGrid g2(9, 3);
    g2.fill(0, 0, 8, 2);
    g2.fill(4, 0, 4, 1, kNavFlagObstacle);
    g2.build();
    NavMesh m2;
    m2.init(&g2.w.data);
    NavQuery q2;
    q2.init(&m2);
    NCHECK(q2.findPath(g2.point(m2, 0.5f, 0.5f), g2.point(m2, 8.5f, 0.5f), f, &path) == NavStatus::Success);
    bool through_obstacle = false;
    for (uint32_t i = 0; i < path.poly_count; i++) through_obstacle |= (m2.flags(path.polys[i]) & kNavFlagObstacle) != 0;
    NCHECK(!through_obstacle);
}

void test_one_way_walls() {
    // floor (FloorBeneathWall) at z 0..1, wall polygons at z 2..3, floor again at z 4..5 (strip x 0..2)
    NavGrid g(3, 6);
    g.fill(0, 0, 2, 1, kNavFlagFloorBeneathWall);
    g.fill(0, 2, 2, 3, kNavFlagWall);
    g.fill(0, 4, 2, 5);
    g.build();
    NavMesh m;
    m.init(&g.w.data);
    NavQuery q;
    q.init(&m);
    NavFilter f;
    NavPath path;
    NavPoint low = g.point(m, 1.5f, 0.5f), high = g.point(m, 1.5f, 5.5f);
    NCHECK(q.findPath(high, low, f, &path) == NavStatus::Success);      // dropping down from the wall: allowed
    NCHECK(q.findPath(low, high, f, &path) == NavStatus::Unreachable);  // climbing from FloorBeneathWall: not
    NavFilter both = f;
    both.one_way_walls = false;
    NCHECK(q.findPath(low, high, both, &path) == NavStatus::Success);
}

void test_stitching_and_islands() {
    // two parts touching along x = 4 (different vertices, no NVM adjacency) + an island far away
    NavGrid g(14, 4);
    g.fill(0, 0, 3, 3, 0, 0);
    g.fill(4, 0, 7, 3, 0, 1);
    g.fill(11, 0, 13, 3, 0, 2);
    g.build();
    NavMesh m;
    NCHECK(m.init(&g.w.data));
    NCHECK(m.stitchedLinkCount() == 4 && m.componentCount() == 2);  // one boundary edge per cell row on the seam
    NavQuery q;
    q.init(&m);
    NavFilter f;
    NavPath path;
    NavPoint a = g.point(m, 0.5f, 0.5f), b = g.point(m, 7.5f, 3.5f), island = g.point(m, 12.5f, 1.5f);
    NCHECK(q.findPath(a, b, f, &path) == NavStatus::Success && path.point_count == 2 && q.pathValid(path, f, true));
    NCHECK(q.findPath(a, island, f, &path) == NavStatus::Unreachable && path.iterations == 0 && path.partial);
    // without stitching the parts are separate
    NavMesh raw;
    NavBuildConfig cfg;
    cfg.stitch_distance = -1;
    NCHECK(raw.init(&g.w.data, cfg) && raw.stitchedLinkCount() == 0 && raw.componentCount() == 3);
    // links expose the stitched portal
    NavLink links[8];
    uint32_t n = m.links(g.tri(3, 0), links, 8);
    bool seam = false;
    for (uint32_t i = 0; i < n; i++) seam |= links[i].stitched && std::fabs(links[i].a.x - 4) < 1e-4f && std::fabs(links[i].b.x - 4) < 1e-4f;
    NCHECK(seam);
}

void test_budget_and_slicing() {
    NavGrid g(24, 24);
    g.fill(0, 0, 23, 23);
    for (int row = 2, j = 0; row < 24; row += 4, j++)  // serpentine walls, gap alternating left / right
        g.fill(j % 2 ? 0 : 1, row, j % 2 ? 22 : 23, row, kNavFlagDisable);
    g.build();
    NavMesh m;
    m.init(&g.w.data);
    NavFilter f;
    NavPoint s = g.point(m, 0.5f, 0.5f), t = g.point(m, 23.5f, 23.5f);
    NavQuery q;
    q.init(&m, 4096);
    NavPath full, cut, sliced;
    NCHECK(q.findPath(s, t, f, &full, 100000) == NavStatus::Success && !full.truncated && full.length > 6 * 20.0f);
    NCHECK(q.pathValid(full, f, true));
    // tiny budget: partial path towards the best node, within budget
    NCHECK(q.findPath(s, t, f, &cut, 50) == NavStatus::BudgetExceeded && cut.partial && cut.iterations == 50);
    NCHECK(length(cut.points[cut.point_count - 1] - t.pos) < length(s.pos - t.pos));
    // sliced: same result as blocking, in many small steps
    NCHECK(q.beginPath(s, t, f) == NavStatus::InProgress);
    uint32_t frames = 0, done = 0, total = 0;
    NavStatus st;
    while ((st = q.stepPath(64, &done)) == NavStatus::InProgress) {
        total += done;
        frames++;
        NCHECK(done == 64);
    }
    total += done;
    NCHECK(st == NavStatus::Success && frames > 3 && q.finishPath(&sliced) == NavStatus::Success);
    NCHECK(sliced.iterations == total && sliced.poly_count == full.poly_count && sliced.length == full.length);
    // finishing early yields a partial path
    q.beginPath(s, t, f);
    q.stepPath(10);
    NavPath early;
    NCHECK(q.finishPath(&early) == NavStatus::BudgetExceeded && early.partial && early.point_count >= 2);
    // node pool too small
    NavQuery tiny;
    tiny.init(&m, 16);
    NavPath p;
    NCHECK(tiny.findPath(s, t, f, &p, 100000) == NavStatus::BudgetExceeded && p.partial);
    printf("nav budget: serpentine 24x24, full path %u polys %.1f m in %u iterations, sliced in %u steps of 64\n",
           full.poly_count, full.length, full.iterations, frames + 1);
}

void test_projection_and_raycast() {
    // two floors: ground 0..9 x 0..9 at y 0 (part 0), balcony 2..5 x 2..5 at y 3 (part 1)
    NavGrid g(10, 10);
    g.fill(0, 0, 9, 9, 0, 0, 0);
    g.build();
    // balcony triangles (another part, 3 m above) appended by hand
    auto& w = g.w;
    uint16_t base = uint16_t(w.nav_verts.size() / 3);
    float bv[4][3] = {{2, 3, 2}, {5, 3, 2}, {5, 3, 5}, {2, 3, 5}};
    for (auto& v : bv) w.nav_verts.insert(w.nav_verts.end(), v, v + 3);
    dsf::NavTriangle t1{}, t2{};
    t1.v[0] = base; t1.v[1] = uint16_t(base + 1); t1.v[2] = uint16_t(base + 2);
    t2.v[0] = base; t2.v[1] = uint16_t(base + 2); t2.v[2] = uint16_t(base + 3);
    t1.adjacent[0] = t1.adjacent[1] = -1; t1.adjacent[2] = int16_t(w.nav_tris.size() + 1);
    t2.adjacent[0] = int16_t(w.nav_tris.size()); t2.adjacent[1] = t2.adjacent[2] = -1;
    t1.navmesh = t2.navmesh = 1;
    w.nav_tris.push_back(t1);
    w.nav_tris.push_back(t2);
    w.finish();
    NavMesh m;
    NCHECK(m.init(&w.data));
    NavFilter f;
    NavPoint p;
    NCHECK(m.projectPoint(Vec3(3, 3.5f, 3), 1, 5, f, &p) && std::fabs(p.pos.y - 3) < 1e-5f);
    NCHECK(m.flags(p.poly) == 0);
    NavPolyInfo info;
    NCHECK(m.polyInfo(p.poly, &info) && info.navmesh == 1);
    NCHECK(m.projectPoint(Vec3(3, 1.0f, 3), 0.5f, 5, f, &p) && std::fabs(p.pos.y) < 1e-5f);  // below the balcony
    NCHECK(m.projectPoint(Vec3(3, 2.0f, 3), 1.5f, 5, f, &p) && std::fabs(p.pos.y - 3) < 1e-5f);  // 1 up beats 2 down
    NCHECK(!m.projectPoint(Vec3(30, 0, 3), 1, 1, f, &p) && !m.projectPoint(Vec3(3, 10, 3), 1, 1, f, &p));
    NCHECK(!m.projectPoint(Vec3(NAN, 0, 3), 1, 1, f, &p));
    // nearest polygon off the mesh
    NCHECK(m.nearestPoly(Vec3(11, 0.2f, 4), 2.0f, f, &p) && std::fabs(p.pos.x - 10) < 1e-5f && std::fabs(p.pos.z - 4) < 1e-5f);
    NCHECK(!m.nearestPoly(Vec3(15, 0, 4), 2.0f, f, &p));
    // surface raycast: open floor reaches, the mesh border stops with an outward normal
    NavPoint s;
    m.projectPoint(Vec3(1, 0.5f, 1), 1, 1, f, &s);
    NavRaycastHit h;
    NCHECK(m.raycast(s, Vec3(8, 0, 7), f, &h) && h.reached && h.fraction == 1 && h.polys_visited > 5);
    NCHECK(m.raycast(s, Vec3(15, 0, 1), f, &h) && !h.reached && std::fabs(h.point.x - 10) < 1e-3f && h.normal.x > 0.99f);
    // through disabled polygons: blocked at their border
    for (int z = 0; z < 10; z++)
        for (int k = 0; k < 2; k++) m.setFlags(g.tri(6, z) + k, kNavFlagDisable);
    NCHECK(m.raycast(s, Vec3(9, 0, 1), f, &h) && !h.reached && std::fabs(h.point.x - 6) < 1e-3f);
    NavPoint bad;
    NCHECK(!m.raycast(bad, Vec3(9, 0, 1), f, &h));
}


// Generic builder: quads with explicit corners in one navmesh part; adjacency from shared corners.
struct NavBuilder {
    coltest::TestWorld w;
    std::map<std::tuple<long, long, long>, uint16_t> vmap;
    uint16_t vtx(const Vec3& p) {
        auto key = std::make_tuple(std::lround(p.x * 1000), std::lround(p.y * 1000), std::lround(p.z * 1000));
        auto it = vmap.find(key);
        if (it != vmap.end()) return it->second;
        w.nav_verts.insert(w.nav_verts.end(), {p.x, p.y, p.z});
        uint16_t i = uint16_t(w.nav_verts.size() / 3 - 1);
        vmap[key] = i;
        return i;
    }
    int quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, uint16_t flags = 0) {
        int first = int(w.nav_tris.size());
        uint16_t va = vtx(a), vb = vtx(b), vc = vtx(c), vd = vtx(d);
        dsf::NavTriangle t1{}, t2{};
        t1.v[0] = va; t1.v[1] = vb; t1.v[2] = vc;
        t2.v[0] = va; t2.v[1] = vc; t2.v[2] = vd;
        t1.flags = t2.flags = flags;
        for (int k = 0; k < 3; k++) t1.adjacent[k] = t2.adjacent[k] = -1;
        w.nav_tris.push_back(t1);
        w.nav_tris.push_back(t2);
        return first;
    }
    void floor(int x0, int z0, int x1, int z1, float y, uint16_t flags = 0) {  // cells x0..x1, z0..z1 (inclusive)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++)
                quad(Vec3(float(x), y, float(z)), Vec3(float(x + 1), y, float(z)), Vec3(float(x + 1), y, float(z + 1)),
                     Vec3(float(x), y, float(z + 1)), flags);
    }
    void finish() {
        std::map<std::pair<int, int>, std::pair<int, int>> edges;
        for (int t = 0; t < int(w.nav_tris.size()); t++)
            for (int k = 0; k < 3; k++) {
                int a = w.nav_tris[size_t(t)].v[k], b = w.nav_tris[size_t(t)].v[(k + 1) % 3];
                auto key = std::make_pair(std::min(a, b), std::max(a, b));
                auto it = edges.find(key);
                if (it == edges.end()) {
                    edges[key] = {t, k};
                } else {
                    w.nav_tris[size_t(t)].adjacent[k] = int16_t(it->second.first);
                    w.nav_tris[size_t(it->second.first)].adjacent[it->second.second] = int16_t(t);
                }
            }
        w.tri(Vec3(0, -5, 0), Vec3(0, -5, 1), Vec3(1, -5, 0));
        w.finish();
    }
};

// Multi-level regression scene: floor A (y 0, x 0..5), a ladder (vertical quad at x = 5, z 3..4)
// up to a balcony (y 3, x 5..7, z 2..5) that overlaps floor B (y 0) in XZ, and a Wall slope from the
// balcony's east edge down to floor B (x 8). Floor B joins floor A along z 5..8.
void test_multilevel_transitions() {
    NavBuilder b;
    b.floor(0, 0, 4, 7, 0);                          // floor A
    b.floor(4, 3, 4, 3, 0);                          // (overwritten flags below: ladder bottom cell)
    b.w.nav_tris.resize(b.w.nav_tris.size() - 2);    // keep a single copy of cell (4,3)
    for (auto& t : b.w.nav_tris) {                   // ladder flag on the floor cell at the ladder foot
        float x = b.w.nav_verts[3 * t.v[0]], z = b.w.nav_verts[3 * t.v[0] + 2];
        if (std::lround(x) == 4 && std::lround(z) == 3) t.flags = kNavFlagLadder;
    }
    b.quad(Vec3(5, 0, 3), Vec3(5, 3, 3), Vec3(5, 3, 4), Vec3(5, 0, 4));  // ladder (vertical)
    b.floor(5, 2, 6, 4, 3);                          // balcony
    for (size_t i = b.w.nav_tris.size() - 12; i < b.w.nav_tris.size(); i++) {
        float x = b.w.nav_verts[3 * b.w.nav_tris[i].v[0]], z = b.w.nav_verts[3 * b.w.nav_tris[i].v[0] + 2];
        if (std::lround(x) == 5 && std::lround(z) == 3) b.w.nav_tris[i].flags = kNavFlagLadder;  // ladder top
    }
    for (int z = 2; z < 5; z++)  // drop slope, one quad per 1 m so its edges meet the cells' edges
        b.quad(Vec3(7, 3, float(z)), Vec3(8, 0, float(z)), Vec3(8, 0, float(z + 1)), Vec3(7, 3, float(z + 1)), kNavFlagWall);
    b.floor(6, 0, 6, 4, 0);                          // floor B under the balcony
    b.floor(7, 0, 7, 1, 0);
    b.floor(8, 2, 9, 4, 0, kNavFlagFloorBeneathWall);
    b.floor(8, 0, 9, 1, 0);
    b.floor(5, 5, 9, 7, 0);                          // strip joining floor B and floor A (x = 5 edge, z 5..8)
    b.finish();
    NavMesh m;
    NCHECK(m.init(&b.w.data));
    NCHECK(m.componentCount() == 1);
    int ladder = 0, drop = 0, unknown = 0;
    for (uint32_t i = 0; i < m.polyCount(); i++) {
        ladder += m.polyTransition(int(i)) == NavTransition::Ladder;
        drop += m.polyTransition(int(i)) == NavTransition::Drop;
        unknown += m.polyTransition(int(i)) == NavTransition::Unknown;
    }
    NCHECK(ladder == 2 && drop == 6 && unknown == 0);  // the vertical ladder quad, the Wall slope
    NavQuery q;
    q.init(&m);
    NavFilter f;
    NavPoint floor_a, balcony, floor_b, under;
    NCHECK(m.projectPoint(Vec3(1.5f, 0.3f, 1.5f), 1, 1, f, &floor_a));
    NCHECK(m.projectPoint(Vec3(6.5f, 3.2f, 3.5f), 1, 1, f, &balcony) && std::fabs(balcony.pos.y - 3) < 1e-4f);
    NCHECK(m.projectPoint(Vec3(6.5f, 0.2f, 3.5f), 1, 1, f, &under) && std::fabs(under.pos.y) < 1e-4f);  // same XZ, lower level
    NCHECK(m.projectPoint(Vec3(9.5f, 0.3f, 3.5f), 1, 1, f, &floor_b));
    auto has = [](const NavPath& p, NavTransition t) {
        for (uint32_t i = 0; i + 1 < p.point_count; i++)
            if (p.segments[i].type == t) return true;
        return false;
    };
    NavPath p;
    // floor A -> balcony: only by the ladder
    NCHECK(q.findPath(floor_a, balcony, f, &p) == NavStatus::Success && has(p, NavTransition::Ladder) && q.pathValid(p, f, true));
    for (uint32_t i = 0; i + 1 < p.point_count; i++) {
        const NavSegment& sg = p.segments[i];
        NCHECK(sg.from_poly >= 0 && sg.to_poly >= 0);
        if (sg.type == NavTransition::Ladder) NCHECK(m.polyTransition(sg.from_poly) == NavTransition::Ladder);
    }
    NavFilter no_ladder = f;
    no_ladder.allow_ladder = false;
    NCHECK(q.findPath(floor_a, balcony, no_ladder, &p) == NavStatus::Unreachable);
    // balcony -> floor B: down the Wall slope (Drop); without drops via the ladder and around
    NCHECK(q.findPath(balcony, floor_b, f, &p) == NavStatus::Success && has(p, NavTransition::Drop) &&
           !has(p, NavTransition::Ladder) && q.pathValid(p, f, true));
    NavFilter no_drop = f;
    no_drop.allow_drop = false;
    NCHECK(q.findPath(balcony, floor_b, no_drop, &p) == NavStatus::Success && has(p, NavTransition::Ladder) &&
           !has(p, NavTransition::Drop) && q.pathValid(p, no_drop, true));
    NavFilter neither = no_drop;
    neither.allow_ladder = false;
    NCHECK(q.findPath(balcony, floor_b, neither, &p) == NavStatus::Unreachable);
    // floor B -> balcony: the Wall cannot be climbed (one-way), so the ladder it is
    NCHECK(q.findPath(floor_b, balcony, f, &p) == NavStatus::Success && has(p, NavTransition::Ladder) && !has(p, NavTransition::Drop));
    // the lower floor under the balcony stays on its level
    NCHECK(q.findPath(under, floor_b, f, &p) == NavStatus::Success && !has(p, NavTransition::Ladder) &&
           !has(p, NavTransition::Drop) && q.pathValid(p, f, true));
    for (uint32_t i = 0; i < p.point_count; i++) NCHECK(p.points[i].y < 0.01f);
    // LadderSet: the strip at x = 5, its foot on floor A's side (facing +x), the balcony's floor on top
    LadderSet ladders;
    NCHECK(ladders.build(m) == 1);
    const Ladder& l = ladders.ladder(0);
    NCHECK(length(l.foot - Vec3(5, 0, 3.5f)) < 1e-4f && length(l.facing - Vec3(1, 0, 0)) < 1e-4f &&
           std::fabs(l.top - 3) < 1e-4f && std::fabs(l.width - 1) < 1e-4f);
    bool from_top = true;
    NCHECK(ladders.findStart(Vec3(4.4f, 0, 3.7f), Vec3(1, 0, 0), &from_top) == 0 && !from_top);   // below, facing it
    NCHECK(ladders.findStart(Vec3(4.4f, 0, 3.7f), Vec3(0.6f, 0, 0.8f), &from_top) == 0);          // 53 degrees off
    NCHECK(ladders.findStart(Vec3(4.4f, 0, 3.7f), Vec3(0, 0, 1), &from_top) == -1);               // looking past it
    NCHECK(ladders.findStart(Vec3(4.4f, 0, 3.7f), Vec3(-1, 0, 0), &from_top) == -1);              // back to it
    NCHECK(ladders.findStart(Vec3(3.8f, 0, 3.5f), Vec3(1, 0, 0), &from_top) == -1);               // out of reach
    NCHECK(ladders.findStart(Vec3(4.4f, 0, 4.9f), Vec3(1, 0, 0), &from_top) == -1);               // beside it
    NCHECK(ladders.findStart(Vec3(5.6f, 3, 3.4f), Vec3(-1, 0, 0), &from_top) == 0 && from_top);   // above, facing the drop
    NCHECK(ladders.findStart(Vec3(5.6f, 3, 3.4f), Vec3(1, 0, 0), &from_top) == -1);
    NCHECK(ladders.findStart(Vec3(5.6f, 0, 3.4f), Vec3(-1, 0, 0), &from_top) == -1);              // under the balcony
    NCHECK(ladders.findStart(Vec3(4.4f, 1.5f, 3.5f), Vec3(1, 0, 0), &from_top) == -1);            // halfway up
    printf("nav multilevel: ladder/balcony/drop scene, transitions and filters ok\n");
}

void test_real_stitches(const NavMesh& m_in, const CollisionData& c) {
    // MCP of m18_01_00_00 (read with soulstruct): navmesh part pairs the original data connects
    const int mcp[][2] = {{0, 1},   {1, 2},   {1, 14},  {2, 3},   {3, 4},   {3, 10},  {4, 5},   {4, 12},
                          {4, 14},  {4, 15},  {5, 6},   {6, 7},   {7, 8},   {7, 9},   {9, 10},  {10, 11},
                          {10, 12}, {10, 13}, {12, 13}, {15, 16}, {16, 17}, {17, 18}, {18, 19}};
    std::set<std::pair<int, int>> want, got;
    for (auto& pr : mcp) want.insert({pr[0], pr[1]});
    int compatible = 0, both_ways = 0;
    for (uint32_t i = 0; i < m_in.stitchCount(); i++) {
        NavStitch st;
        NCHECK(m_in.stitch(i, &st));
        got.insert({std::min(st.navmesh_a, st.navmesh_b), std::max(st.navmesh_a, st.navmesh_b)});
        compatible += st.compatible;
        both_ways += st.a_to_b && st.b_to_a;
        NCHECK(st.enabled && st.reason && st.reason[0] && st.navmesh_a != st.navmesh_b);
        NCHECK((m_in.flags(st.poly_a) & kNavFlagExit) && (m_in.flags(st.poly_b) & kNavFlagExit));
    }
    NCHECK(got == want);
    NCHECK(compatible == int(m_in.stitchCount()) && both_ways == int(m_in.stitchCount()));
    printf("nav stitches: %u joins = the %zu MCP part pairs, all geometrically compatible and two-way\n", m_in.stitchCount(), want.size());
    // switching one join off cuts its part off (0-1 joins the dead-end part 0), on restores it
    NavMesh m;
    m.init(&c);
    uint32_t s01 = 0;
    for (uint32_t i = 0; i < m.stitchCount(); i++) {
        NavStitch st;
        m.stitch(i, &st);
        if ((st.navmesh_a == 0 && st.navmesh_b == 1) || (st.navmesh_a == 1 && st.navmesh_b == 0)) s01 = i;
    }
    NavStitch st;
    m.stitch(s01, &st);
    NavQuery q;
    q.init(&m, 4096);
    NavFilter f;
    NavPoint a{m.centroid(st.poly_a), st.poly_a}, bpt;
    int far = -1;
    for (uint32_t i = 0; i < m.polyCount(); i++)
        if (m.flags(int(i)) == 0 && c.nav_triangles[i].navmesh == 10) far = int(i);
    bpt.poly = far;
    bpt.pos = m.centroid(far);
    NavPath p;
    NCHECK(q.findPath(a, bpt, f, &p, 8192) == NavStatus::Success);
    NCHECK(m.setStitchEnabled(s01, false) && m.componentCount() == 2);
    NavPoint in0 = a;
    if (c.nav_triangles[st.poly_a].navmesh != 0) in0 = NavPoint{m.centroid(st.poly_b), st.poly_b};
    NCHECK(q.findPath(in0, bpt, f, &p, 8192) == NavStatus::Unreachable && p.iterations == 0);
    NCHECK(m.setStitchEnabled(s01, true) && m.componentCount() == 1);
    NCHECK(q.findPath(in0, bpt, f, &p, 8192) == NavStatus::Success);
    NCHECK(!m.setStitchEnabled(9999, false));
    // transition classes and real paths through the ladder (part 2) and the Wall drops
    int cls[4] = {};
    for (uint32_t i = 0; i < m.polyCount(); i++) cls[int(m.polyTransition(int(i)))]++;
    NCHECK(cls[1] == 12 && cls[2] == 10);  // all 12 Wall polygons; two ladders (8 + 2 vertical polygons)
    int ladder_paths = 0, drop_paths = 0, rerouted = 0;
    uint32_t rng = 99;
    auto rnd = [&]() { rng = rng * 1664525u + 1013904223u; return rng >> 8; };
    for (int i = 0; i < 300; i++) {
        int pa = int(rnd() % m.polyCount()), pb = int(rnd() % m.polyCount());
        if (!m.passable(pa, f) || !m.passable(pb, f)) continue;
        NavPoint x{m.centroid(pa), pa}, y{m.centroid(pb), pb};
        if (q.findPath(x, y, f, &p, 8192) != NavStatus::Success) continue;
        bool l = false, d = false;
        for (uint32_t k = 0; k + 1 < p.point_count; k++) {
            l |= p.segments[k].type == NavTransition::Ladder;
            d |= p.segments[k].type == NavTransition::Drop;
        }
        ladder_paths += l;
        drop_paths += d;
        if (l) {  // the same trip without ladders: another route or unreachable, never through a ladder
            NavFilter nl = f;
            nl.allow_ladder = false;
            NavPath p2;
            NavStatus s2 = q.findPath(x, y, nl, &p2, 8192);
            if (s2 == NavStatus::Success) {
                rerouted++;
                for (uint32_t k = 0; k + 1 < p2.point_count; k++) NCHECK(p2.segments[k].type != NavTransition::Ladder);
                NCHECK(q.pathValid(p2, nl, true));
            }
        }
    }
    printf("nav transitions: of 272 real paths %d use a ladder (%d have a ladder-free route), %d a drop\n", ladder_paths,
           rerouted, drop_paths);
    NCHECK(ladder_paths > 0 && drop_paths > 0);
}


bool samePath(const NavPath& a, const NavPath& b) {
    if (a.status != b.status || a.partial != b.partial || a.truncated != b.truncated || a.iterations != b.iterations ||
        a.nodes != b.nodes || a.poly_count != b.poly_count || a.point_count != b.point_count ||
        memcmp(&a.length, &b.length, sizeof(float)) != 0)
        return false;
    if (memcmp(a.polys, b.polys, sizeof(int32_t) * a.poly_count) != 0 ||
        memcmp(a.points, b.points, sizeof(Vec3) * a.point_count) != 0)
        return false;
    for (uint32_t k = 0; k + 1 < a.point_count; k++)
        if (a.segments[k].type != b.segments[k].type || a.segments[k].from_poly != b.segments[k].from_poly ||
            a.segments[k].to_poly != b.segments[k].to_poly)
            return false;
    return true;
}

// Waypoint generation with a per-frame raycast budget gives exactly finishPath's result; the
// findPath cache returns identical paths and is invalidated by flag and stitch changes.
void test_sliced_finish_and_cache(NavMesh& m, const char* label, uint32_t seed, int paths) {
    uint32_t rng = seed;
    auto rnd = [&]() { rng = rng * 1664525u + 1013904223u; return rng >> 8; };
    NavQuery q;
    NCHECK(q.init(&m, 4096) && q.pathCacheSize() == 4);
    static NavPath ref, sl, other;
    const uint32_t budgets[5] = {1, 2, 3, 5, 8};
    int bad = 0, over = 0, multi = 0, tried = 0;
    uint32_t max_calls = 0;
    double calls_sum = 0;
    for (int i = 0; i < paths; i++) {
        NavFilter f;
        f.allow_ladder = i % 7 != 3;
        NavPoint a, b;
        a.poly = int(rnd() % m.polyCount());
        b.poly = int(rnd() % m.polyCount());
        a.pos = m.centroid(a.poly);
        b.pos = m.centroid(b.poly);
        if (q.beginPath(a, b, f) == NavStatus::InProgress) q.stepPath(i % 9 == 0 ? 40 : 8192);  // some partial
        q.finishPath(&ref);
        const uint32_t budget = budgets[i % 5];
        uint32_t calls = 0, used = 0;
        NavStatus st;
        while ((st = q.finishPathSliced(&sl, budget, &used)) == NavStatus::InProgress && calls < 100000) {
            calls++;
            over += used > budget;
            bad += sl.status != NavStatus::InProgress;
        }
        over += used > budget;
        calls++;
        tried++;
        if (st != ref.status || !samePath(ref, sl)) bad++;
        multi += calls > 1;
        calls_sum += calls;
        max_calls = calls > max_calls ? calls : max_calls;
        // finishing again restarts and gives the same path; an abandoned sliced finish is
        // restarted for the new search
        if (i % 25 == 0) {
            NCHECK(q.finishPath(&other) == ref.status && samePath(ref, other));
            if (q.beginPath(b, a, f) == NavStatus::InProgress) q.stepPath(8192);
            q.finishPathSliced(&sl, 1);
            if (q.beginPath(a, b, f) == NavStatus::InProgress) q.stepPath(i % 9 == 0 ? 40 : 8192);
            NCHECK(q.finishPathSliced(&sl, 1u << 30) == ref.status && samePath(ref, sl));
        }
    }
    printf("nav sliced finish %s: %d paths, budgets 1-8 raycasts/call, %d differ from finishPath, %d over budget, "
           "%d needed several calls (mean %.1f, max %u)\n",
           label, tried, bad, over, multi, calls_sum / tried, max_calls);
    NCHECK(bad == 0 && over == 0 && multi > 0);
    // cache
    NavFilter f;
    NavPoint a, b;
    NavStatus s0 = NavStatus::InvalidMesh;
    for (int tries = 0; tries < 200 && !(s0 == NavStatus::Success && ref.poly_count > 4); tries++) {
        a.poly = int(rnd() % m.polyCount());
        b.poly = int(rnd() % m.polyCount());
        a.pos = m.centroid(a.poly);
        b.pos = m.centroid(b.poly);
        s0 = q.findPath(a, b, f, &ref, 8192);
    }
    NCHECK(s0 == NavStatus::Success && ref.poly_count > 4);
    uint32_t hits = q.pathCacheHits();
    NCHECK(q.findPath(a, b, f, &sl, 8192) == s0 && samePath(ref, sl) && q.pathCacheHits() == hits + 1);
    NavFilter g = f;
    g.costly_factor = 5.0f;
    q.findPath(a, b, g, &sl, 8192);
    NCHECK(q.pathCacheHits() == hits + 1);  // other filter: searched
    q.findPath(a, b, f, &sl, 4096);
    NCHECK(q.pathCacheHits() == hits + 1);  // other budget: searched
    int mid = ref.polys[ref.poly_count / 2];
    uint16_t fl = m.flags(mid);
    uint32_t rev = m.revision();
    m.setFlags(mid, fl | kNavFlagDisable);
    NCHECK(m.revision() != rev);
    q.findPath(a, b, f, &sl, 8192);
    bool avoided = true;
    for (uint32_t i = 0; i < sl.poly_count; i++) avoided &= sl.polys[i] != mid;
    NCHECK(q.pathCacheHits() == hits + 1 && avoided);  // flags changed: searched again, around the polygon
    m.setFlags(mid, fl);
    NCHECK(q.findPath(a, b, f, &sl, 8192) == s0 && samePath(ref, sl) && q.pathCacheHits() == hits + 1);
    NCHECK(q.findPath(a, b, f, &sl, 8192) == s0 && q.pathCacheHits() == hits + 2);
    if (m.stitchCount()) {
        rev = m.revision();
        m.setStitchEnabled(0, false);
        NCHECK(m.revision() != rev);
        q.findPath(a, b, f, &sl, 8192);
        NCHECK(q.pathCacheHits() == hits + 2);
        m.setStitchEnabled(0, true);
    }
    NCHECK(q.setPathCache(0) && q.pathCacheSize() == 0);
    q.findPath(a, b, f, &sl, 8192);
    q.findPath(a, b, f, &other, 8192);
    NCHECK(q.pathCacheHits() == hits + 2 && samePath(sl, other) && samePath(ref, sl));
}

void test_fuzz(const NavMesh& m, const char* label, uint32_t seed, int steps) {
    uint32_t rng = seed;
    auto rnd = [&]() { rng = rng * 1664525u + 1013904223u; return rng >> 8; };
    NavQuery q;
    q.init(&m, 512);
    NavFilter f;
    int bad = 0;
    NavPath p;
    for (int i = 0; i < steps; i++) {
        NavPoint a, b;
        a.poly = int(rnd() % (m.polyCount() + 2)) - 1;
        b.poly = int(rnd() % (m.polyCount() + 2)) - 1;
        NavPolyInfo ia, ib;
        if (m.polyInfo(a.poly, &ia)) a.pos = ia.centroid;
        if (m.polyInfo(b.poly, &ib)) b.pos = ib.centroid;
        switch (rnd() % 3) {
            case 0: q.findPath(a, b, f, &p, rnd() % 600); break;
            case 1: q.beginPath(a, b, f); q.stepPath(rnd() % 50); q.finishPath(&p); break;
            default: q.beginPath(a, b, f); q.finishPath(&p); break;
        }
        if (p.point_count > NavPath::kMaxPoints || p.poly_count > NavPath::kMaxPolys) bad++;
        if (p.status == NavStatus::Success && (p.point_count < 1 || (p.point_count < 2 && a.poly != b.poly) ||
                                               (p.partial && !p.truncated) || !std::isfinite(p.length)))
            bad++;
    }
    printf("nav fuzz %s: %d queries, %d bad\n", label, steps, bad);
    NCHECK(bad == 0);
}

void test_real(const std::string& real) {
    CollisionData c;
    if (loadCollision((real + "/collision.dsc").c_str(), &c) != LoadError::None) {
        printf("nav real: skipped\n");
        return;
    }
    NavMesh m;
    NCHECK(m.init(&c));
    NCHECK(m.polyCount() == c.nav_triangle_count && m.componentCount() == 1 && m.stitchedLinkCount() >= 20);
    {  // the asylum's two ladders: up from the courtyard path (diagonal) and down to the basement
        LadderSet ladders;
        NCHECK(ladders.build(m) == 2);
        int up = -1, basement = -1;
        for (uint32_t i = 0; i < ladders.count(); i++) {
            if (length(ladders.ladder(i).foot - Vec3(-0.16f, 189.52f, -22.01f)) < 0.1f) up = int(i);
            if (length(ladders.ladder(i).foot - Vec3(-7.43f, 182.26f, 6.38f)) < 0.1f) basement = int(i);
        }
        NCHECK(up >= 0 && basement >= 0);
        if (up >= 0 && basement >= 0) {
            const Ladder &a = ladders.ladder(uint32_t(up)), &b = ladders.ladder(uint32_t(basement));
            NCHECK(length(a.facing - Vec3(0.7071f, 0, 0.7071f)) < 0.01f && std::fabs(a.top - 195.99f) < 0.01f && a.width > 0.6f);
            NCHECK(length(b.facing - Vec3(0, 0, -1)) < 0.01f && std::fabs(b.top - 187.58f) < 0.01f && b.width > 0.6f);
            bool from_top = true;
            NCHECK(ladders.findStart(a.foot - a.facing * 0.6f, a.facing, &from_top) == up && !from_top);
            NCHECK(ladders.findStart(Vec3(b.foot.x, b.top, b.foot.z) + b.facing * 0.6f, b.facing * -1.0f, &from_top) == basement &&
                   from_top);
        }
        printf("nav real: %lu ladders found\n", (unsigned long)ladders.count());
    }
    NavQuery q;
    NCHECK(q.init(&m, 4096));  // pool >= polygon count: complete searches across the whole map
    NavFilter f;
    {  // source MSB spawn 1810201 is near the opening route, but reaching its raised floor from
       // region 1812011 requires an original non-walk transition; ordinary Hollow AI must not climb it.
        NavFilter walk_only = f;
        walk_only.allow_ladder = walk_only.allow_drop = walk_only.allow_unknown = false;
        NavPoint spawn, hollow;
        const bool spawn_ok = m.projectPoint(Vec3(-15.45f, 184.70f, 46.80f), 2.0f, 4.0f, walk_only, &spawn);
        const bool hollow_ok = m.projectPoint(Vec3(1.49f, 197.46f, 49.49f), 4.0f, 8.0f, walk_only, &hollow);
        NCHECK(spawn_ok && hollow_ok);
        if (spawn_ok && hollow_ok) {
            NavPath path;
            const NavStatus walk_status = q.findPath(spawn, hollow, walk_only, &path, 4096);
            NCHECK(walk_status != NavStatus::Success);
            NavPath original;
            const NavStatus full_status = q.findPath(spawn, hollow, f, &original, 4096);
            bool uses_nonwalk = false;
            for (uint32_t k = 0; k + 1 < original.point_count; k++)
                uses_nonwalk |= original.segments[k].type != NavTransition::Walk;
            NCHECK(full_status == NavStatus::Success && uses_nonwalk);
            printf("nav real: enemy 1810201 route from region 1812011 rejected by walk-only AI filter; original route uses ladder/drop/unknown transition\n");
        }
    }
    {  // Source-derived player-route checkpoints: spawn -> cell key -> corridor Hollow -> courtyard
       // -> ground encounter region. This validates map-nav connectivity, not interaction triggers
       // or static collision behind doors (those are separate systems/tests).
        struct Checkpoint { const char* name; Vec3 runtime; } route[] = {
            {"post-cutscene region 1812011", Vec3(-15.45f, 184.70f, 46.80f)},
            {"key object 1811600", Vec3(-13.60f, 184.74f, 45.24f)},
            {"corridor Hollow 1810101", Vec3(-14.67f, 185.30f, 23.07f)},
            {"courtyard Hollow 1810201", Vec3(1.49f, 197.46f, 49.49f)},
            {"ground encounter region 1812996", Vec3(3.10f, 197.0f, 23.0f)},
        };
        NavPoint previous{};
        bool previous_ok = m.projectPoint(route[0].runtime, 2.0f, 8.0f, f, &previous);
        NCHECK(previous_ok);
        uint32_t segments = 0;
        for (size_t i = 1; i < sizeof(route) / sizeof(route[0]); ++i) {
            NavPoint next{};
            const bool projected = m.projectPoint(route[i].runtime, 3.0f, 8.0f, f, &next);
            NCHECK(projected);
            if (!previous_ok || !projected) { previous_ok = projected; previous = next; continue; }
            NavPath path;
            const NavStatus status = q.findPath(previous, next, f, &path, 8192);
            NCHECK(status == NavStatus::Success && path.point_count >= 2);
            if (status == NavStatus::Success) {
                segments++;
                previous = next;
            } else {
                printf("nav route checkpoint failure: %s -> %s (%s)\n", route[i - 1].name,
                       route[i].name, navStatusString(status));
                previous_ok = false;
            }
        }
        printf("nav real: source route checkpoints %u/4 connected (navmesh only; doors/collision are separate)\n",
               segments);
        NCHECK(segments == 4);
    }
    uint32_t rng = 99;
    auto rnd = [&]() { rng = rng * 1664525u + 1013904223u; return rng >> 8; };
    int ok = 0, valid = 0, shorter = 0, tried = 0, unreachable = 0, unreachable_one_way = 0;
    uint32_t max_it = 0;
    float total_len = 0;
    for (int i = 0; i < 300; i++) {
        int pa = int(rnd() % m.polyCount()), pb = int(rnd() % m.polyCount());
        if (!m.passable(pa, f) || !m.passable(pb, f)) continue;
        tried++;
        NavPoint a, b;
        a.poly = pa;
        b.poly = pb;
        a.pos = m.centroid(pa);
        b.pos = m.centroid(pb);
        NavPath p;
        NavStatus st = q.findPath(a, b, f, &p, 8192);
        if (st == NavStatus::Unreachable) {  // one-way walls (FloorBeneathWall -> Wall): fine both ways without
            unreachable++;
            NavFilter both = f;
            both.one_way_walls = false;
            NavPath p2;
            if (q.findPath(a, b, both, &p2, 8192) == NavStatus::Success) unreachable_one_way++;
        }
        if (st != NavStatus::Success) continue;
        ok++;
        valid += q.pathValid(p, f, true) ? 1 : 0;
        shorter += p.length + 1e-3f < length(b.pos - a.pos) ? 1 : 0;
        max_it = p.iterations > max_it ? p.iterations : max_it;
        total_len += p.length;
    }
    printf("nav real: %u polys, %u components, %u stitched links; %d/%d random paths ok (%d unreachable, %d of them only through one-way walls), %d valid, max %u "
           "iterations, mean %.1f m\n",
           m.polyCount(), m.componentCount(), m.stitchedLinkCount(), ok, tried, unreachable, unreachable_one_way, valid, max_it,
           ok ? total_len / ok : 0.0f);
    NCHECK(ok + unreachable == tried && ok > tried * 8 / 10 && valid == ok && shorter == 0);
    NCHECK(unreachable_one_way == unreachable);  // every unreachable pair is due to the original one-way walls
    test_fuzz(m, "real", 5, 3000);
    test_sliced_finish_and_cache(m, "real", 11, 600);
    test_real_stitches(m, c);
    // the integration example walks the real map through the public APIs only
    {
        CollisionWorld cw;
        cw.init(&c);
        CollisionQuery col;
        col.init(&cw);
        animtest::SyntheticCharacter ch;  // stands in for c2500: the example never looks inside the model
        AnimationSystem anim;
        anim.init();
        CharacterWorld world;
        world.init(&anim);
        world.addModel(&ch.data, "c2500");
        NavQuery dq;
        dq.init(&m, 4096);
        examples::NavigationDemo demo;
        NavPolyInfo info;
        m.polyInfo(int(m.polyCount() / 2), &info);
        NCHECK(demo.start(&world, &anim, "c2500", &m, &dq, &col, info.centroid, 12.0f, 7));
        uint32_t off_mesh = 0;
        for (int frame = 0; frame < 3000; frame++) {  // 100 s at 30 fps
            demo.update(1.0f / 30.0f);
            anim.update(1.0f / 30.0f);
            anim.evaluate();
            CharTransform t;
            world.getTransform(demo.handle(), &t);
            NavPoint np;
            if (!m.nearestPoly(t.position, 0.75f, NavFilter(), &np)) off_mesh++;
        }
        const auto& st = demo.stats();
        printf("nav demo: %u paths planned (%u failed), %u arrived, %u blocked, %.1f m walked, %u frames off the navmesh\n",
               st.planned, st.failed, st.arrived, st.blocked, st.walked, off_mesh);
        NCHECK(st.arrived >= 3 && st.walked > 60.0f && off_mesh == 0);
        demo.stop();
        // the 8-step integration example (public APIs only), with the Camera API
        CameraSystem cams;
        cams.init();
        examples::EngineApis apis;
        apis.world = &world;
        apis.anim = &anim;
        apis.collision = &col;
        apis.nav = &m;
        apis.query = &dq;
        apis.cameras = &cams;
        examples::IntegrationDemo idemo;
        NCHECK(idemo.start(apis, "c2500", info.centroid));
        NCHECK(cams.active() == idemo.camera());
        uint32_t off = 0;
        for (int frame = 0; frame < 1800; frame++) {
            idemo.update(1.0f / 30.0f);
            anim.update(1.0f / 30.0f);
            anim.evaluate();
            CharTransform t;
            world.getTransform(idemo.character(), &t);
            NavPoint np;
            if (!m.nearestPoly(t.position, 0.75f, NavFilter(), &np)) off++;
        }
        printf("api demo: steps 0x%03x, %u paths, %.1f m walked, %u/1800 frames in the camera view, %u off the navmesh\n",
               idemo.stepsDone(), idemo.paths(), idemo.walked(), idemo.visibleFrames(), off);
        NCHECK(idemo.stepsDone() == 0x1FE && idemo.failedStep() == 0 && idemo.paths() >= 2 && idemo.walked() > 20.0f &&
               idemo.visibleFrames() > 0 && off == 0);
        idemo.stop();
        NCHECK(!cams.active() && !world.valid(idemo.character()));
        world.shutdown();
        anim.shutdown();
        cw.shutdown();
    }
    freeCollision(&c);
}

}  // namespace

void runNavigationTests(const std::string& real, int* checks, int* failures) {
    test_basic_paths();
    test_flags_and_components();
    test_one_way_walls();
    test_stitching_and_islands();
    test_budget_and_slicing();
    test_projection_and_raycast();
    test_multilevel_transitions();
    {
        NavGrid g(20, 20);
        g.fill(0, 0, 19, 19);
        g.fill(3, 3, 16, 3, kNavFlagHole);
        g.build();
        NavMesh m;
        m.init(&g.w.data);
        test_fuzz(m, "synthetic", 3, 5000);
        test_sliced_finish_and_cache(m, "synthetic", 7, 400);
    }
    if (!real.empty()) test_real(real);
    *checks += g_checks;
    *failures += g_failures;
}
