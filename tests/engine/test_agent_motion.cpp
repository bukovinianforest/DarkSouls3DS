// Host tests of the agent motion API (engine/nav/agent_motion: stepAlongPath, locateOnNavmesh) on a
// synthetic corridor and on the converted Undead Asylum gameplay map, the data the console runs.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "collision_test_util.h"
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/nav/agent_motion.h"
#include "gameplay/ai/hollow_ai_navigation.h"
#include "gameplay/ai/hollow_ai.h"
#include "gameplay/core/world_collision.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define MCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

constexpr float kDt = 1.0f / 30.0f;
constexpr float kRun = 2.9f;  // the Hollow AI's run speed

NavPath makePath(std::initializer_list<Vec3> points, NavTransition type = NavTransition::Walk) {
    NavPath p;
    for (const Vec3& v : points) p.points[p.point_count++] = v;
    for (uint32_t i = 0; i + 1 < p.point_count; i++) p.segments[i].type = type;
    return p;
}

float distXZ(const Vec3& a, const Vec3& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

struct Walker {
    Vec3 feet;
    NavPath path;
    uint32_t waypoint = 1;
    float speed = kRun;
    int32_t id = 0;
    NavMoveOutput last;
    bool done = false;
    int steps = 0, blocked = 0, separated = 0, off_mesh = 0;
};

// One step of `a` (nothing once it has arrived); false on invalid arguments.
bool step(const NavMesh& nav, const CollisionQuery& col, Walker& a, const NavFilter& f, const NavAgentBody* bodies = nullptr,
          int count = 0, const NavAgentSettings& s = NavAgentSettings()) {
    if (a.done) return true;
    const bool ok = stepAlongPath(nav, col, a.path, a.waypoint, a.feet, a.speed, kDt, f, bodies, count, s, &a.last);
    a.steps++;
    a.done = a.last.result == NavMoveResult::Reached;
    a.blocked += a.last.result == NavMoveResult::Blocked;
    a.separated += a.last.result == NavMoveResult::Separated;
    a.off_mesh += a.last.result == NavMoveResult::OffMesh;
    a.feet = a.last.feet;
    a.waypoint = a.last.waypoint;
    return ok;
}

NavAgentBody body(const Walker& a) {
    NavAgentBody b;
    b.feet = a.feet;
    b.id = a.id;
    return b;
}

// Two walkers stepping in turn, each against the other's body (as the AI updates agents in order).
// Returns the smallest XZ distance between them.
float walkPair(const NavMesh& nav, const CollisionQuery& col, Walker& a, Walker& b, const NavFilter& f, int frames,
               uint64_t* hash = nullptr) {
    float closest = 1e30f;
    for (int i = 0; i < frames && !(a.done && b.done); i++) {
        NavAgentBody bb = body(b);
        step(nav, col, a, f, &bb, 1);
        NavAgentBody ba = body(a);
        step(nav, col, b, f, &ba, 1);
        closest = std::fmin(closest, distXZ(a.feet, b.feet));
        if (hash)
            for (const Vec3* v : {&a.feet, &b.feet}) {
                uint32_t bits[3];
                memcpy(bits, v, sizeof(bits));
                for (uint32_t x : bits) *hash = (*hash ^ x) * 1099511628211ull;
            }
    }
    return closest;
}

// Corridor x 0..12, z 0..4: collision floor at y 0 with the navmesh 0.2 m below it (as on the real
// map), a 0.3 m riser at x 10 the navmesh ignores, a door (part 1) across the corridor at x 8, and a
// wall along z 4 for x < 8. The navmesh's z 0 edge is open. `yard`: more floor without a navmesh outside that edge,
// 5 m of it for x < 4, behind a gap of 1.5 m for x 4..8, and a roof 3 m up for x > 8.
struct Corridor {
    coltest::TestWorld w;
    CollisionWorld world;
    CollisionQuery col;
    NavMesh nav;
    bool ok = false;

    explicit Corridor(bool yard = false) {
        w.quad(Vec3(-1, 0, -1), Vec3(-1, 0, 5), Vec3(13, 0, 5), Vec3(13, 0, -1), 0);  // floor
        if (yard) {
            w.quad(Vec3(-1, 0, -6), Vec3(-1, 0, -1), Vec3(4, 0, -1), Vec3(4, 0, -6), 0);
            w.quad(Vec3(4, 0, -6), Vec3(4, 0, -2.5f), Vec3(8, 0, -2.5f), Vec3(8, 0, -6), 0);
            w.quad(Vec3(8, 3, -6), Vec3(8, 3, 0), Vec3(13, 3, 0), Vec3(13, 3, -6), 0);
        }
        w.box(Vec3(10, 0, -1), Vec3(13, 0.3f, 5), 0);                                 // riser
        w.box(Vec3(0, 0, 4), Vec3(8, 2.5f, 4.2f), 0);                                 // wall
        w.box(Vec3(8, 0, -1), Vec3(8.1f, 2.2f, 5), 1);                                // door
        w.part_flags = {0, dsf::kCollPartObject | dsf::kCollPartDoor};
        std::map<std::pair<int, int>, uint16_t> vmap;
        auto vtx = [&](int x, int z) {
            auto it = vmap.find({x, z});
            if (it != vmap.end()) return it->second;
            w.nav_verts.insert(w.nav_verts.end(), {float(x), -0.2f, float(z)});
            return vmap[{x, z}] = uint16_t(w.nav_verts.size() / 3 - 1);
        };
        for (int z = 0; z < 4; z++)
            for (int x = 0; x < 12; x++) {
                const uint16_t a = vtx(x, z), b = vtx(x + 1, z), d = vtx(x + 1, z + 1), e = vtx(x, z + 1);
                dsf::NavTriangle t1{}, t2{};
                t1.v[0] = a, t1.v[1] = b, t1.v[2] = d;
                t2.v[0] = a, t2.v[1] = d, t2.v[2] = e;
                for (int k = 0; k < 3; k++) t1.adjacent[k] = t2.adjacent[k] = -1;
                w.nav_tris.push_back(t1);
                w.nav_tris.push_back(t2);
            }
        std::map<std::pair<int, int>, std::pair<int, int>> edges;
        for (int t = 0; t < int(w.nav_tris.size()); t++)
            for (int k = 0; k < 3; k++) {
                const int a = w.nav_tris[size_t(t)].v[k], b = w.nav_tris[size_t(t)].v[(k + 1) % 3];
                const auto key = std::make_pair(std::min(a, b), std::max(a, b));
                auto it = edges.find(key);
                if (it == edges.end()) {
                    edges[key] = {t, k};
                } else {
                    w.nav_tris[size_t(t)].adjacent[k] = int16_t(it->second.first);
                    w.nav_tris[size_t(it->second.first)].adjacent[it->second.second] = int16_t(t);
                }
            }
        w.finish();
        ok = world.init(&w.data) && col.init(&world) && nav.init(&w.data);
    }
};

void test_arguments_and_locate(Corridor& c) {
    const NavFilter f;
    const NavAgentSettings s;
    NavMoveOutput o;
    const NavPath p = makePath({{1, -0.2f, 2}, {5, -0.2f, 2}});
    MCHECK(!stepAlongPath(c.nav, c.col, NavPath(), 1, Vec3(1, 0, 2), kRun, kDt, f, nullptr, 0, s, &o) &&
           o.result == NavMoveResult::Invalid);
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(NAN, 0, 2), kRun, kDt, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(INFINITY, 0, 2), kRun, kDt, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(-INFINITY, 0, 2), kRun, kDt, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), kRun, NAN, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), kRun, INFINITY, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), kRun, -INFINITY, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), INFINITY, kDt, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), kRun, 0, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), -1, kDt, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), kRun, kDt, f, nullptr, 0, s, nullptr));
    NavMesh no_nav;
    CollisionQuery no_col;
    MCHECK(!stepAlongPath(no_nav, c.col, p, 1, Vec3(1, 0, 2), kRun, kDt, f, nullptr, 0, s, &o));
    MCHECK(!stepAlongPath(c.nav, no_col, p, 1, Vec3(1, 0, 2), kRun, kDt, f, nullptr, 0, s, &o));
    NavAgentSettings low = s;
    low.height = 0.3f;  // below the step height
    MCHECK(!stepAlongPath(c.nav, c.col, p, 1, Vec3(1, 0, 2), kRun, kDt, f, nullptr, 0, low, &o));
    // the last waypoint within `arrive`: Reached, nothing moves
    MCHECK(stepAlongPath(c.nav, c.col, p, 1, Vec3(4.7f, 0, 2.1f), kRun, kDt, f, nullptr, 0, s, &o) &&
           o.result == NavMoveResult::Reached && o.waypoint == 2 && o.feet.x == 4.7f);
    // 3 mm before a corner: a 3 mm step onto it, then the next waypoint (console run 59 dropped such steps)
    const NavPath bend = makePath({{1, -0.2f, 2}, {3, -0.2f, 2}, {3, -0.2f, 3.5f}});
    MCHECK(stepAlongPath(c.nav, c.col, bend, 1, Vec3(2.997f, 0, 2), kRun, kDt, f, nullptr, 0, s, &o) &&
           o.result == NavMoveResult::Moved && o.waypoint == 1 && std::fabs(o.moved - 0.003f) < 1e-4f &&
           distXZ(o.feet, Vec3(3, 0, 2)) < 1e-4f);
    MCHECK(stepAlongPath(c.nav, c.col, bend, o.waypoint, o.feet, kRun, kDt, f, nullptr, 0, s, &o) &&
           o.result == NavMoveResult::Moved && o.waypoint == 2 && o.moved > 0.09f);

    { // Burg source Approach loses LOS at the street corner; do not discard its valid ring.
      ds::gameplay::HollowAiOutput output;output.move=true;output.state=ds::gameplay::HollowAiState::Tactic;
      output.source_approach=true;output.target_visible=false;Vec3 anchor;
      MCHECK(ds::gameplay::useHollowApproachGoal(output,false,{1,2,3},{900,800,700},&anchor));
      MCHECK(anchor.x==1 && anchor.y==2 && anchor.z==3);
      output.target_visible=true;MCHECK(ds::gameplay::useHollowApproachGoal(output,false,{1,2,3},{4,5,6},&anchor));
      MCHECK(anchor.x==4 && anchor.y==5 && anchor.z==6);
      output.source_approach=false;output.target_visible=false;MCHECK(!ds::gameplay::useHollowApproachGoal(output,false,{1,2,3},{4,5,6},&anchor));
      output.source_retreat=true;MCHECK(ds::gameplay::useHollowApproachGoal(output,false,{1,2,3},{4,5,6},&anchor));
      output.move=false;MCHECK(!ds::gameplay::useHollowApproachGoal(output,false,{1,2,3},{4,5,6},&anchor));
    }
    NavLocateResult r;
    MCHECK(locateOnNavmesh(c.nav, Vec3(3, 0, 2), 1, 1.5f, 0.5f, f, &r) == NavLocate::Below && r.how == NavLocate::Below &&
           std::fabs(r.point.pos.y + 0.2f) < 1e-4f && std::fabs(r.distance - 0.2f) < 1e-4f && r.tested > 0);
    MCHECK(locateOnNavmesh(c.nav, Vec3(3, 0, -0.3f), 1, 1.5f, 0.5f, f, &r) == NavLocate::Nearest &&
           std::fabs(r.point.pos.z) < 1e-4f && r.distance < 0.5f && r.point.poly >= 0);
    MCHECK(locateOnNavmesh(c.nav, Vec3(3, 0, -0.3f), 1, 1.5f, 0, f, &r) == NavLocate::None && r.point.poly == -1);
    MCHECK(locateOnNavmesh(c.nav, Vec3(3, 0, -2), 1, 1.5f, 0.5f, f, &r) == NavLocate::None);
    // Floor is y=-0.2. A nearby edge0.64 m below remains admissible, but a
    // different level or an excessive horizontal/total correction must not be.
    MCHECK(locateOnNavmesh(c.nav,Vec3(3,0.44f,-0.1f),2,4,0.5f,f,&r)==NavLocate::None);
    MCHECK(ds::gameplay::locateHollowGoal(c.nav,Vec3(3,0.44f,-0.1f),f,&r));
    MCHECK(r.how==NavLocate::Nearest && std::fabs(r.point.pos.y+0.2f)<1e-4f);
    MCHECK(!ds::gameplay::locateHollowGoal(c.nav,Vec3(3,0.46f,-0.1f),f,&r));
    MCHECK(!ds::gameplay::locateHollowGoal(c.nav,Vec3(3,1.1f,2),f,&r));
    MCHECK(!ds::gameplay::locateHollowGoal(c.nav,Vec3(3,-0.2f,-0.51f),f,&r));
    MCHECK(!ds::gameplay::locateHollowGoal(c.nav,Vec3(3,0.44f,-0.49f),f,&r));
    MCHECK(!ds::gameplay::locateHollowGoal(c.nav,Vec3(NAN,0,0),f,&r));
    MCHECK(!ds::gameplay::locateHollowGoal(no_nav,Vec3(3,0,2),f,&r));
    // A point of a script beside the floor: the nearest place on it, but none too far away.
    MCHECK(!ds::gameplay::locateHollowGoal(c.nav,Vec3(3,1,-5),f,&r) && !ds::gameplay::locateHollowGoal(c.nav,Vec3(3,1,-5),f,&r,3));
    MCHECK(ds::gameplay::locateHollowGoal(c.nav,Vec3(3,1,-5),f,&r,16) && std::fabs(r.point.pos.z)<.01f && std::fabs(r.point.pos.x-3)<.01f);
    MCHECK(strcmp(navLocateString(NavLocate::Nearest), "nearest") == 0 &&
           strcmp(navMoveResultString(NavMoveResult::OffMesh), "off-mesh") == 0);
}

// An enemy that stands off the navmesh finds its way onto it over its own floor, and only over that.
void test_far_start() {
    using namespace ds::gameplay;
    Corridor c(true);
    MCHECK(c.ok);
    EngineWorldCollision world;
    MCHECK(world.bind(&c.col));
    const NavFilter f;
    NavLocateResult r;
    // Near the mesh: what locateOnNavmesh says, as before.
    MCHECK(locateHollowStart(c.nav, world, Vec3(3, 0, 2), f, &r) && r.how == NavLocate::Below && std::fabs(r.distance - 0.2f) < 1e-4f);
    MCHECK(locateHollowStart(c.nav, world, Vec3(3, 0, -0.5f), f, &r) && r.how == NavLocate::Nearest);
    // Farther off: the nearest triangle, up to the reach.
    for (const float z : {-0.9f, -3.0f, -5.5f}) {
        MCHECK(locateHollowStart(c.nav, world, Vec3(3, 0, z), f, &r));
        MCHECK(r.how == NavLocate::Nearest && std::fabs(r.point.pos.x - 3) < 0.01f && std::fabs(r.point.pos.z) < 0.01f);
    }
    MCHECK(!locateHollowStart(c.nav, world, Vec3(-0.9f, 0, -5.99f), f, &r));  // out of reach
    MCHECK(!locateHollowStart(c.nav, world, Vec3(3, 0, 4.9f), f, &r));        // the wall lies between
    MCHECK(!locateHollowStart(c.nav, world, Vec3(6, 0, -3), f, &r));          // no floor on the way
    MCHECK(!locateHollowStart(c.nav, world, Vec3(11, 3, -1), f, &r));         // another storey: its floor ends above
    MCHECK(!locateHollowStart(c.nav, world, Vec3(11, 3, 0), f, &r));          // and straight above the mesh
    MCHECK(!locateHollowStart(c.nav, world, Vec3(3, 1.6f, -3), f, &r));       // in the air
    MCHECK(!locateHollowStart(c.nav, world, Vec3(NAN, 0, 0), f, &r));

    // The way leads to that point first, also when its next corner lies elsewhere, and then on.
    MCHECK(locateHollowStart(c.nav, world, Vec3(3, 0, -3), f, &r));
    Walker a;
    a.feet = Vec3(3, 0, -3);
    a.path = makePath({r.point.pos, Vec3(6, -0.2f, 1), Vec3(6, -0.2f, 3)});
    NavPath near = a.path;
    beginHollowPathAt(a.feet, &a.path);
    MCHECK(a.path.point_count == 4 && a.path.points[0].z == -3 && distXZ(a.path.points[1], r.point.pos) < 1e-6f &&
           a.path.points[3].z == 3 && a.path.segments[0].type == NavTransition::Walk);
    float side = 0;
    for (int i = 0; i < 200 && !a.done; i++) {
        MCHECK(step(c.nav, c.col, a, f));
        if (a.feet.z < -0.05f) side = std::fmax(side, std::fabs(a.feet.x - 3));
        MCHECK(std::fabs(a.feet.y) < 0.02f);
    }
    MCHECK(a.done && a.off_mesh == 0 && a.blocked == 0 && side < 0.05f && distXZ(a.feet, Vec3(6, 0, 3)) <= 0.46f);
    beginHollowPathAt(near.points[0] + Vec3(0.5f, 0, 0), &near);  // a near start stays as it was
    MCHECK(near.point_count == 3);
    {  // off a ledge: over the roof to its very edge, then the fall is its owner's business
        NavAgentSettings falling;
        falling.falls = true;
        for (const bool falls : {true, false}) {
            Walker b;
            b.feet = Vec3(11, 3, -4);
            b.path = makePath({{11, 2.8f, -4}, {8.05f, 2.8f, -4}, {7.5f, -0.2f, -4}, {5, -0.2f, -4}});
            b.path.segments[1].type = NavTransition::Drop;
            float lowest = 3;
            for (int i = 0; i < 100 && b.last.result != NavMoveResult::Falls && !b.done; i++) {
                MCHECK(step(c.nav, c.col, b, f, nullptr, 0, falls ? falling : NavAgentSettings()));
                if (b.feet.x > 8) lowest = std::fmin(lowest, b.feet.y);
            }
            MCHECK(falls == (b.last.result == NavMoveResult::Falls));
            if (falls) MCHECK(b.feet.x < 8 && b.feet.x > 7.7f && std::fabs(b.feet.y - 3) < 1e-3f && lowest > 2.99f && !b.last.on_ground);
            else MCHECK(b.done && std::fabs(b.feet.y) < 0.02f);  // as before: down along the path
        }
        // A drop whose floor goes on down without a break is walked, and so is a kerb.
        Walker b;
        b.feet = Vec3(10.6f, 0.3f, 2);
        b.path = makePath({{10.6f, -0.2f, 2}, {9.8f, -0.2f, 2}, {9.2f, -0.2f, 2}});
        b.path.segments[0].type = NavTransition::Drop;
        for (int i = 0; i < 60 && !b.done; i++) {
            step(c.nav, c.col, b, f, nullptr, 0, falling);
            MCHECK(b.last.result != NavMoveResult::Falls);
        }
        MCHECK(b.done && std::fabs(b.feet.y) < 1e-3f);
    }
    NavPath full;
    full.point_count = NavPath::kMaxPoints;
    beginHollowPathAt(Vec3(5, 0, 5), &full);
    beginHollowPathAt(Vec3(5, 0, 5), nullptr);
    MCHECK(full.point_count == NavPath::kMaxPoints);
    c.world.shutdown();
}

void test_walking(Corridor& c) {
    const NavFilter f;
    {  // round a corner (walked to exactly), up the riser the navmesh ignores, through the open door
        MCHECK(c.world.setPartEnabled(1, false));
        Walker a;
        a.feet = Vec3(1, 0, 2);
        const Vec3 corner(5, -0.2f, 1);
        a.path = makePath({{1, -0.2f, 2}, corner, {11.5f, -0.2f, 2}});
        bool at_corner = false, on_floor = true, short_steps = true;
        for (int i = 0; i < 300 && !a.done; i++) {
            const Vec3 before = a.feet;
            step(c.nav, c.col, a, f);
            if (a.done) break;
            at_corner |= distXZ(a.feet, corner) < 1e-3f;
            short_steps &= distXZ(a.feet, before) <= kRun * kDt + 1e-4f && a.last.moved <= kRun * kDt + 1e-4f;
            const float want = a.feet.x > 10.0f ? 0.3f : 0.0f;
            if (std::fabs(a.feet.x - 10.0f) > 0.01f) on_floor &= std::fabs(a.feet.y - want) < 1e-4f && a.last.on_ground;
        }
        printf("motion: corridor walk %d steps, at (%.2f %.2f %.2f)\n", a.steps, a.feet.x, a.feet.y, a.feet.z);
        MCHECK(a.done && a.blocked == 0 && a.off_mesh == 0 && at_corner && on_floor && short_steps);
        MCHECK(a.feet.x > 11.0f && std::fabs(a.feet.y - 0.3f) < 1e-4f && a.waypoint == 3);
        MCHECK(c.world.setPartEnabled(1, true));
    }
    {  // the closed door blocks; a repeated step does not move
        Walker b;
        b.feet = Vec3(6, 0, 2);
        b.path = makePath({{6, -0.2f, 2}, {11, -0.2f, 2}});
        for (int i = 0; i < 100; i++) step(c.nav, c.col, b, f);
        MCHECK(!b.done && b.blocked > 50 && b.last.result == NavMoveResult::Blocked && b.last.block.surface.part == 1);
        MCHECK(b.feet.x > 7.7f && b.feet.x < 7.9f && b.last.moved == 0);
        const Vec3 held = b.feet;
        step(c.nav, c.col, b, f);
        MCHECK(b.feet.x == held.x && b.feet.z == held.z);
        MCHECK(c.world.setPartEnabled(1, false));
        for (int i = 0; i < 100 && !b.done; i++) step(c.nav, c.col, b, f);
        MCHECK(b.done && b.feet.x > 10.5f);
        MCHECK(c.world.setPartEnabled(1, true));
    }
    {  // a wall met at a shallow angle does not block; one met head-on stops the agent before it
        Walker a;
        a.feet = Vec3(1, 0, 3.5f);
        a.path = makePath({{1, -0.2f, 3.5f}, {7, -0.2f, 3.95f}});
        for (int i = 0; i < 200 && !a.done; i++) step(c.nav, c.col, a, f);
        MCHECK(a.done && a.blocked == 0 && a.off_mesh == 0);
        Walker b;
        b.feet = Vec3(4, 0, 2);
        b.path = makePath({{4, -0.2f, 2}, {4, -0.2f, 6}});
        float furthest = 0;
        for (int i = 0; i < 100; i++) {
            step(c.nav, c.col, b, f);
            furthest = std::fmax(furthest, b.feet.z);
        }
        MCHECK(!b.done && furthest <= 3.9f + 1e-3f &&
               (b.last.result == NavMoveResult::Blocked || b.last.result == NavMoveResult::OffMesh));
    }
    {  // along_walls finds no way where none leads on: before the closed door and before the corridor's side it stays
        for (const bool door : {true, false}) {
            NavAgentSettings settings;
            settings.along_walls = true;
            const Vec3 from = door ? Vec3(7.7f, 0, 2) : Vec3(4, 0, 3.7f), to = door ? Vec3(11, -0.2f, 2) : Vec3(4, -0.2f, 6);
            const NavPath path = makePath({{from.x, -0.2f, from.z}, {to.x, to.y, to.z}});
            Vec3 feet = from;
            for (int i = 0; i < 100; i++) {
                NavMoveOutput out;
                MCHECK(stepAlongPath(c.nav, c.col, path, 1, feet, kRun, kDt, f, nullptr, 0, settings, &out));
                feet = out.feet;
            }
            MCHECK(door ? feet.x < 7.9f : feet.z < 3.95f);
            MCHECK(distXZ(feet, from) < 0.5f);
        }
    }
    {  // the open edge: the agent stops on it (OffMesh), not beyond nav_slack
        Walker a;
        a.feet = Vec3(5, 0, 2);
        a.path = makePath({{5, -0.2f, 2}, {5, -0.2f, -1.5f}});
        for (int i = 0; i < 100; i++) step(c.nav, c.col, a, f);
        MCHECK(!a.done && a.last.result == NavMoveResult::OffMesh && a.feet.z > -0.1f - 1e-3f && a.feet.z < 0.1f);
        // an agent already off the navmesh walks back onto it
        Walker b;
        b.feet = Vec3(5, 0, -0.6f);
        b.path = makePath({{5, -0.2f, -0.6f}, {5, -0.2f, 2}});
        for (int i = 0; i < 100 && !b.done; i++) step(c.nav, c.col, b, f);
        MCHECK(b.done && b.off_mesh == 0);
    }
    {  // a drop follows the path height (no floor snap, no blocking), the walk after it the floor
        Walker a;
        a.feet = Vec3(2, 1, 1);
        a.path = makePath({{2, 1, 1}, {3, -0.2f, 1}, {5, -0.2f, 1}});
        a.path.segments[0].type = NavTransition::Drop;
        bool followed = false, snapped = false;
        for (int i = 0; i < 100 && !a.done; i++) {
            step(c.nav, c.col, a, f);
            if (a.waypoint == 1 && a.feet.x > 2.3f && a.feet.x < 2.7f)
                followed = !a.last.on_ground && std::fabs(a.feet.y - (1.0f - 1.2f * (a.feet.x - 2.0f))) < 1e-3f;
            if (a.waypoint == 2 && a.feet.x > 3.5f) snapped = a.last.on_ground && std::fabs(a.feet.y) < 1e-4f;
        }
        MCHECK(a.done && followed && snapped);
    }
}

void test_bodies(Corridor& c) {
    const NavFilter f;
    {  // a standing agent on the line is passed on the right (+Z walking +X)
        Walker a;
        a.feet = Vec3(1, 0, 2);
        a.path = makePath({{1, -0.2f, 2}, {7, -0.2f, 2}});
        NavAgentBody standing;
        standing.feet = Vec3(4, 0, 2);
        standing.id = 7;
        float closest = 1e30f, side = 0;
        bool reported = false;
        for (int i = 0; i < 200 && !a.done; i++) {
            step(c.nav, c.col, a, f, &standing, 1);
            closest = std::fmin(closest, distXZ(a.feet, standing.feet));
            side = std::fmax(side, a.feet.z - 2.0f);
            reported |= a.last.separated_by == 7;
        }
        MCHECK(a.done && a.blocked == 0 && a.off_mesh == 0 && reported && closest >= 0.6f && side > 0.3f);
        // a body above the agent's height is not in the way
        Walker b;
        b.feet = Vec3(1, 0, 2);
        b.path = a.path;
        NavAgentBody above = standing;
        above.feet.y = 2.0f;
        for (int i = 0; i < 200 && !b.done; i++) step(c.nav, c.col, b, f, &above, 1);
        MCHECK(b.done && b.separated == 0 && std::fabs(b.feet.z - 2.0f) < 1e-4f);
    }
    {  // head-on: both turn right and pass; the same run twice gives the same positions bit for bit
        uint64_t hash[2] = {1469598103934665603ull, 1469598103934665603ull};
        float closest[2];
        Walker end[2];
        for (int run = 0; run < 2; run++) {
            Walker a, b;
            a.id = 1, b.id = 2;
            a.feet = Vec3(1, 0, 2);
            a.path = makePath({{1, -0.2f, 2}, {7, -0.2f, 2}});
            b.feet = Vec3(7, 0, 2);
            b.path = makePath({{7, -0.2f, 2}, {1, -0.2f, 2}});
            closest[run] = walkPair(c.nav, c.col, a, b, f, 300, &hash[run]);
            MCHECK(a.done && b.done && a.blocked + b.blocked == 0 && a.off_mesh + b.off_mesh == 0);
            end[run] = b;
        }
        printf("motion: head-on pair closest %.3f m\n", closest[0]);
        MCHECK(closest[0] >= 0.6f && hash[0] == hash[1] && end[0].feet.x == end[1].feet.x && end[0].steps == end[1].steps);
    }
    {  // a faster agent catching up with a slower one overtakes it on its right
        Walker leader, follower;
        leader.id = 1, follower.id = 2;
        leader.speed = 2.0f;
        leader.feet = Vec3(3, 0, 2);
        leader.path = makePath({{3, -0.2f, 2}, {6, -0.2f, 2}});
        follower.feet = Vec3(2.2f, 0, 2);
        follower.path = makePath({{2.2f, -0.2f, 2}, {7.5f, -0.2f, 2}});
        float closest = 1e30f, side = 0;
        for (int i = 0; i < 300 && !(leader.done && follower.done); i++) {
            closest = std::fmin(closest, walkPair(c.nav, c.col, leader, follower, f, 1));
            side = std::fmax(side, follower.feet.z - 2.0f);
        }
        printf("motion: overtaking closest %.3f m, %.2f m to the side\n", closest, side);
        MCHECK(leader.done && follower.done && follower.feet.x > leader.feet.x + 0.7f && closest >= 0.6f && side > 0.3f &&
               follower.blocked == 0);
    }
}

void test_multi_group_approach_goals(Corridor& c) {
    // Deterministic 4/8/12-agent grouping around the same target. Every assignment must project
    // onto the walk-only navmesh and remain separated from goals already reserved by the group.
    for (int count : {4, 8, 12}) {
        Vec3 assigned[12];
        int made = 0;
        const Vec3 player(6.0f, 0.0f, 2.0f);
        for (int actor = 0; actor < count; actor++) {
            NavPoint point;
            uint8_t slot = 0;
            MCHECK(ds::gameplay::findHollowApproachGoal(c.nav, player, 1.45f, actor, 0, 0, assigned, made, &point, &slot));
            if (point.poly < 0) continue;
            for (int previous = 0; previous < made; previous++) MCHECK(distXZ(point.pos, assigned[previous]) >= 0.59f);
            assigned[made++] = point.pos;
            MCHECK(c.nav.passable(point.poly, NavFilter()));
        }
        MCHECK(made == count);
        printf("motion: %d Hollow approach slots: %d unique walkable goals\n", count, made);
    }

    // A target far beyond this map has no valid slot. The caller's rejection mask can also exhaust
    // all slots without issuing another path query for the same unchanged target.
    NavPoint point;
    uint8_t slot = 0;
    const Vec3 unreachable(40.0f, 0.0f, 40.0f);
    MCHECK(!ds::gameplay::findHollowApproachGoal(c.nav, unreachable, 1.45f, 0, 0, 0, nullptr, 0, &point, &slot));
    MCHECK(!ds::gameplay::findHollowApproachGoal(c.nav, Vec3(6, 0, 2), 1.45f, 0, 0, 0x0fffu, nullptr, 0,
                                                  &point, &slot));
}

void test_hollow_move_recovery() {
    using ds::gameplay::HollowMoveProgress;
    using ds::gameplay::HollowMoveRecovery;
    using ds::gameplay::updateHollowMoveProgress;
    HollowMoveProgress progress;
    for (int frame = 0; frame < 7; frame++)
        MCHECK(updateHollowMoveProgress(NavMoveResult::Separated, 1810205, 0.0f, 0.125f, true,
                                       &progress) == HollowMoveRecovery::None);
    MCHECK(progress.body_hold_seconds == 0.875f);
    MCHECK(progress.no_progress_seconds == 0.0f);
    MCHECK(updateHollowMoveProgress(NavMoveResult::Separated, 1810205, 0.0f, 0.125f, true,
                                    &progress) == HollowMoveRecovery::ReassignGoal);
    MCHECK(progress.body_hold_seconds == 0.0f);

    for (int frame = 0; frame < 45; frame++)
        MCHECK(updateHollowMoveProgress(NavMoveResult::Blocked, -1, 0.0f, 1.0f / 60.0f, true,
                                       &progress) == HollowMoveRecovery::None);
    MCHECK(updateHollowMoveProgress(NavMoveResult::Blocked, -1, 0.0f, 1.0f / 60.0f, true,
                                    &progress) == HollowMoveRecovery::RetryPath);
    progress = {0.4f, 0.6f};
    MCHECK(updateHollowMoveProgress(NavMoveResult::Moved, -1, 0.01f, 1.0f / 60.0f, true,
                                    &progress) == HollowMoveRecovery::None);
    MCHECK(progress.no_progress_seconds == 0.0f && progress.body_hold_seconds == 0.0f);
    progress = {};
    for (int frame = 0; frame < 120; frame++)
        MCHECK(updateHollowMoveProgress(NavMoveResult::Separated, 1810205, 0.0f, 1.0f / 60.0f, false,
                                       &progress) == HollowMoveRecovery::None);
    MCHECK(progress.no_progress_seconds == 0.0f && progress.body_hold_seconds == 0.0f);
    printf("motion: Hollow body hold reassigns at 1.0 s; generic stalls retry at 0.75 s\n");
}

void test_corridor_groups(Corridor& c) {
    const NavFilter filter;
    for (int count : {4, 8, 12}) {
        Walker agents[12];
        for (int i = 0; i < count; i++) {
            const int lane = i / 4;
            const int column = i % 4;
            const float x = 0.8f + 0.85f * float(column);
            const float z = 1.0f + 1.0f * float(lane);
            agents[i].id = i + 1;
            agents[i].feet = Vec3(x, 0.0f, z);
            agents[i].path = makePath({{x, -0.2f, z}, {x + 4.2f, -0.2f, z}});
        }
        float closest = 1000.0f;
        for (int frame = 0; frame < 360; frame++) {
            bool complete = true;
            for (int i = 0; i < count; i++) {
                complete &= agents[i].done;
                if (agents[i].done) continue;
                NavAgentBody bodies[12];
                int body_count = 0;
                for (int j = 0; j < count; j++) {
                    if (j == i) continue;
                    bodies[body_count] = body(agents[j]);
                    body_count++;
                }
                step(c.nav, c.col, agents[i], filter, bodies, body_count);
                for (int j = 0; j < i; j++) closest = std::fmin(closest, distXZ(agents[i].feet, agents[j].feet));
            }
            if (complete) break;
        }
        int arrived = 0, off_mesh = 0;
        for (int i = 0; i < count; i++) {
            arrived += agents[i].done;
            off_mesh += agents[i].off_mesh;
        }
        printf("motion: corridor group %d: %d/%d arrived, closest %.3f m\n", count, arrived, count, closest);
        MCHECK(arrived == count && off_mesh == 0 && closest >= 0.6f);
    }
}

// --- the converted gameplay map ---------------------------------------------------------------

struct RealMap {
    CollisionData data;
    CollisionWorld world;
    CollisionQuery col;
    NavMesh nav;
    NavQuery query;
    NavFilter ai;  // the Hollow AI's filter: walking only
    bool ok = false;

    explicit RealMap(const std::string& dir) {
        if (loadCollision((dir + "/collision.dsc").c_str(), &data) != LoadError::None) return;
        ok = world.init(&data) && col.init(&world) && nav.init(&data) && query.init(&nav, 4096);
        ai.allow_ladder = ai.allow_drop = ai.allow_unknown = false;
    }
    ~RealMap() {
        world.shutdown();
        freeCollision(&data);
    }
    bool plan(const Vec3& from, const Vec3& to, NavPath* path) {
        NavLocateResult a, b;
        return locateOnNavmesh(nav, from, 1.0f, 1.5f, 0.5f, ai, &a) != NavLocate::None &&
               locateOnNavmesh(nav, to, 1.0f, 1.5f, 0.5f, ai, &b) != NavLocate::None &&
               query.findPath(a.point, b.point, ai, path, 4096) == NavStatus::Success;
    }
    // The walkable floor straight under the feet; where there is none (stairs whose risers are steep
    // slopes: the feet stand on the next tread's edge) any surface.
    float floorAt(const Vec3& feet, bool* found, bool* walkable = nullptr) const {
        GroundHit g;
        const bool w = col.groundQuery(feet, 0.3f, 0.5f, 0.0f, &g);
        if (walkable) *walkable = w;
        *found = w || col.groundQuery(feet, 0.3f, 0.5f, 0.0f, CollisionFilter(), &g);
        return g.height;
    }
};

// Physical Full 62a9575: passive 1810101 requested these two off-mesh LeaveTarget
// endpoints. Reuse the existing bounded retreat selector, keeping source reach=5,
// the same floor/component and the walk-only sliced query.
void test_real_passive_retreat(RealMap& m) {
    ds::gameplay::EngineWorldCollision world;MCHECK(world.bind(&m.col));
    const Vec3 actor(-14.67f,185.30f,23.22f);
    const Vec3 targets[]={{-13.68f,185.25f,22.46f},{-13.46f,185.25f,20.62f}};
    const Vec3 rejected[]={{-17.65f,185.30f,25.50f},{-15.56f,185.30f,25.16f}};
    for(int i=0;i<2;++i) {
        NavLocateResult bad;
        MCHECK(locateOnNavmesh(m.nav,rejected[i],2,4,0.5f,m.ai,&bad)==NavLocate::None);
        NavPoint goal;uint8_t slot=0;
        MCHECK(ds::gameplay::findHollowRangedGoal(m.nav,world,actor,targets[i],5,true,0,nullptr,0,&goal,&slot));
        MCHECK(distXZ(goal.pos,targets[i])>distXZ(actor,targets[i])+0.49f);
        MCHECK(std::fabs(goal.pos.y-actor.y)<=0.65f);
        Walker walker;walker.feet=actor;
        MCHECK(m.plan(actor,goal.pos,&walker.path));
        for(int frame=0;frame<240&&!walker.done;++frame)step(m.nav,m.col,walker,m.ai);
        MCHECK(walker.done&&walker.off_mesh==0&&walker.blocked==0);
        std::printf("motion: passive retreat case %d goal=(%.2f %.2f %.2f) walked=%u frames\n",i,goal.pos.x,goal.pos.y,goal.pos.z,unsigned(walker.steps));
    }
}

// Emulator Full/PSX roll scenes: 1810102 loses sight of a player whose last
// observed point was rejected by the old0.5 m 3D fallback. It is0.0965 m
// outside the polygon and0.6194 m above it, within the caller's XZ/Y limits.
// Six identical queries failed at frames90/105/121/137/153/169.
void test_real_failed_last_known_goal(RealMap& m) {
    using ds::gameplay::HollowGoalFailure;
    const Vec3 actor(-14.06f,189.07f,-22.80f),bad(-15.13f,189.69f,-24.23f);
    NavLocateResult start,goal;
    MCHECK(locateOnNavmesh(m.nav,actor,1.5f,2,0.75f,m.ai,&start)!=NavLocate::None);
    MCHECK(std::fabs(start.point.pos.y-actor.y)<=0.65f);
    MCHECK(locateOnNavmesh(m.nav,bad,2,4,0.5f,m.ai,&goal)==NavLocate::None);
    MCHECK(ds::gameplay::locateHollowGoal(m.nav,bad,m.ai,&goal));
    MCHECK(goal.point.poly==233 && goal.how==NavLocate::Nearest);
    MCHECK(std::fabs(goal.point.pos.y-bad.y)<0.65f && distXZ(goal.point.pos,bad)<0.1f);
    NavPath recovered;
    MCHECK(m.query.findPath(start.point,goal.point,m.ai,&recovered,4096)==NavStatus::Success);
    const Vec3 invalid(-9999,bad.y,bad.z);
    HollowGoalFailure cache,independent;
    unsigned queries=0;
    for(int retry=0;retry<6;++retry) {
        if(cache.blocks(invalid,m.nav.revision()))continue;
        ++queries;
        MCHECK(!ds::gameplay::locateHollowGoal(m.nav,invalid,m.ai,&goal));
        cache.remember(invalid,m.nav.revision());
    }
    MCHECK(queries==1 && cache.blocks(invalid,m.nav.revision()));
    MCHECK(!independent.blocks(invalid,m.nav.revision()));
    // No fuzzy movement threshold: even a one-ULP change gets a fresh query.
    auto changed=invalid;changed.x=std::nextafter(changed.x,INFINITY);
    MCHECK(!cache.blocks(changed,m.nav.revision()));
    MCHECK(!cache.blocks(invalid,m.nav.revision()+1)); // doors/mesh state changed
    const Vec3 observed(-14,189.69f,-21);
    MCHECK(!cache.blocks(observed,m.nav.revision()));
    MCHECK(locateOnNavmesh(m.nav,observed,2,4,0.5f,m.ai,&goal)!=NavLocate::None);
    NavPath path;
    MCHECK(m.query.findPath(start.point,goal.point,m.ai,&path,4096)==NavStatus::Success);
    cache.clear(); // respawn/success must not retain an old failure
    MCHECK(!cache.blocks(invalid,m.nav.revision()));
    cache.remember(Vec3(NAN,0,0),m.nav.revision());
    MCHECK(!cache.blocks(bad,m.nav.revision()));
    std::puts("motion: stair-edge goal recovered within XZ0.5/Y0.65/distance0.75; truly invalid goal6 retries ->1 projection; changed goal/revision/reset re-admitted; independent caches");
}

// Console runs 52-56: Hollow 1810201 stuck at (2.12 198.60 54.61) on the stairs against part 18
// triangle 31577 (a 0.27 m face 0.30 m above navmesh-height feet), and the goal 0.43 m off the navmesh.
void test_real_stairs_and_goal(RealMap& m) {
    const Vec3 bottom(2.12f, 198.60f, 54.61f), top(2.42f, 202.57f, 62.80f);
    for (int dir = 0; dir < 2; dir++) {
        Walker a;
        a.feet = dir == 0 ? bottom : top;
        MCHECK(m.plan(a.feet, dir == 0 ? top : bottom, &a.path));
        int floor_misses = 0, against_31577 = 0;
        float worst = 0;
        for (int i = 0; i < 200 && !a.done; i++) {
            step(m.nav, m.col, a, m.ai);
            against_31577 += a.last.result == NavMoveResult::Blocked && a.last.block.surface.triangle == 31577;
            if (a.done || a.last.result != NavMoveResult::Moved) continue;
            bool found = false, walkable = false;
            const float under = m.floorAt(a.feet, &found, &walkable);
            if (!walkable) floor_misses++;
            else worst = std::fmax(worst, std::fabs(under - a.feet.y));
        }
        printf("motion: stairs %s in %d steps, feet within %.4f m of the floor\n", dir == 0 ? "up" : "down", a.steps, worst);
        MCHECK(a.done && a.blocked == 0 && a.off_mesh == 0 && against_31577 == 0 && floor_misses == 0 && worst <= 0.02f);
        MCHECK(a.steps < 120);  // 9 m at 2.9 m/s
    }
    // goal of entity 1810202 at frame 303: the player stands where no polygon lies under the floor
    const Vec3 player(1.52f, 200.48f, 56.44f);
    NavPoint below;
    MCHECK(!m.nav.projectPoint(player, 2.0f, 4.0f, m.ai, &below));
    NavLocateResult goal;
    MCHECK(locateOnNavmesh(m.nav, player, 2.0f, 4.0f, 0.5f, m.ai, &goal) == NavLocate::Nearest && goal.point.poly == 2062 &&
           goal.distance <= 0.5f && goal.tested > 0);
    printf("motion: goal off the navmesh -> poly %d, %.3f m, %u polygons tested\n", goal.point.poly, goal.distance, goal.tested);

    // Run 61 reported this stair tread edge 0.55 m above navmesh feet. Keep global projection bounds unchanged.
    const Vec3 tread_edge(-0.59f, 198.47f, 52.98f);
    NavLocateResult tread;
    const NavLocate tread_status = locateOnNavmesh(m.nav, tread_edge, 1.5f, 2.0f, 0.75f, m.ai, &tread);
    printf("motion: run61 stair edge -> %s poly %d distance %.3f m vertical %.3f m\n",
           navLocateString(tread_status), tread.point.poly, tread.distance,
           tread_status == NavLocate::None ? 0.0f : std::fabs(tread.point.pos.y - tread_edge.y));
    MCHECK(tread_status != NavLocate::None && tread.distance <= 0.75f &&
           std::fabs(tread.point.pos.y - tread_edge.y) <= 0.65f);

    // Console run 60: entity 1810210 off-mesh 44 times at (0.82 198.68 54.18). The path's first segment
    // crosses a 0.1 m gap between polygons 1682 and 1600 that the NVM links. Starts on a 1 mm grid
    // round the logged point, to the goals it was given (the AI's locate radii).
    const Vec3 held(0.82f, 198.68f, 54.18f);
    const Vec3 goals[] = {{-0.35f, 197.71f, 52.67f}, {0.75f, 197.80f, 53.27f}, {0.51f, 197.85f, 53.18f}};
    int starts = 0, first_off = 0, arrived = 0, off_later = 0;
    for (const Vec3& to : goals)
        for (int ix = -5; ix <= 5; ix++)
            for (int iz = -5; iz <= 5; iz++) {
                Walker a;
                a.feet = held + Vec3(ix * 0.001f, 0, iz * 0.001f);
                NavLocateResult from, dest;
                if (locateOnNavmesh(m.nav, a.feet, 1.5f, 2.0f, 0.5f, m.ai, &from) == NavLocate::None ||
                    locateOnNavmesh(m.nav, to, 2.0f, 4.0f, 0.5f, m.ai, &dest) == NavLocate::None ||
                    m.query.findPath(from.point, dest.point, m.ai, &a.path, 4096) != NavStatus::Success)
                    continue;
                starts++;
                a.speed = 0.9f;  // walking (approach)
                step(m.nav, m.col, a, m.ai);
                first_off += a.last.result == NavMoveResult::OffMesh;
                for (int i = 0; i < 150 && !a.done && a.off_mesh == 0; i++) step(m.nav, m.col, a, m.ai);
                arrived += a.done;
                off_later += a.off_mesh > 0;
            }
    printf("motion: gap between polygons 1682/1600: %d starts, first step off-mesh %d, arrived %d, off-mesh later %d\n",
           starts, first_off, arrived, off_later);
    MCHECK(starts == 363 && first_off == 0 && off_later == 0 && arrived == starts);
}

// Every door object: closed it stops an agent walking a short path through it, open it lets it pass.
void test_real_doors(RealMap& m) {
    int doors = 0, stopped = 0, passed = 0;
    uint32_t source_disabled = 0;
    // MSB entity 1813121 h0550B1_0000 is disabled in EMEVD event 0. Its two triangles overlap
    // o8542_0000 (1811115); leaving them enabled masks whether the animated door itself opens.
    for (uint32_t part = 0; part < m.world.partCount(); ++part) {
        if (strcmp(m.data.parts[part].name, "h0550B1_0000")) continue;
        source_disabled += m.world.setPartEnabled(part, false) ? 1u : 0u;
    }
    MCHECK(source_disabled == 1);
    for (uint32_t part = 0; part < m.world.partCount(); part++) {
        if (!(m.world.partFlags(part) & dsf::kCollPartDoor)) continue;
        const dsf::CollPart& cp = m.data.parts[part];
        const Vec3 lo(cp.aabb_min[0], cp.aabb_min[1], cp.aabb_min[2]), hi(cp.aabb_max[0], cp.aabb_max[1], cp.aabb_max[2]);
        const Vec3 centre = (lo + hi) * 0.5f;
        const Vec3 across = hi.x - lo.x < hi.z - lo.z ? Vec3(1, 0, 0) : Vec3(0, 0, 1);  // the door's thin axis
        const Vec3 base(centre.x, lo.y, centre.z);
        Walker closed;
        NavLocateResult from;
        if (locateOnNavmesh(m.nav, base - across * 1.5f, 1.0f, 1.5f, 0.5f, m.ai, &from) == NavLocate::None ||
            !m.plan(base - across * 1.5f, base + across * 1.5f, &closed.path) || closed.path.length > 4.5f)
            continue;
        doors++;
        closed.feet = from.point.pos;
        for (int i = 0; i < 150; i++) step(m.nav, m.col, closed, m.ai);
        const bool held = !closed.done && closed.last.result == NavMoveResult::Blocked &&
                          closed.last.block.surface.part == part && dot(closed.feet - centre, across) < 0;
        stopped += held;
        MCHECK(m.world.setPartEnabled(part, false));
        for (int i = 0; i < 150 && !closed.done; i++) step(m.nav, m.col, closed, m.ai);
        MCHECK(m.world.setPartEnabled(part, true));
        passed += closed.done;
        if (!held || !closed.done)
            printf("motion: door part %u %.16s: closed %s, open %s (last %s part %u)\n", part, cp.name, held ? "held" : "NOT held",
                   closed.done ? "passed" : "stopped", navMoveResultString(closed.last.result), unsigned(closed.last.block.surface.part));
    }
    printf("motion: %d doors with a short path through: closed held %d, open passed %d\n", doors, stopped, passed);
    MCHECK(doors >= 8 && stopped == doors && passed == doors);
}

// Straight paths into walls standing from the floor up: never through one (each step's move is
// checked with rays at 0.6, 1.0 and 1.5 m), each ends stopped (Blocked, or OffMesh at the edge).
void test_real_walls(RealMap& m) {
    uint32_t rng = 7;
    auto rnd = [&]() { return (rng = rng * 1664525u + 1013904223u) >> 8; };
    CollisionFilter walls;
    walls.non_walkable_only = true;
    int tried = 0, through = 0, blocked = 0, off_mesh = 0, other = 0;
    for (int i = 0; i < 4000 && tried < 200; i++) {
        const int poly = int(rnd() % m.nav.polyCount());
        if (!m.nav.passable(poly, m.ai)) continue;
        Vec3 p = m.nav.centroid(poly);
        GroundHit g;
        if (!m.col.groundQuery(p, 0.6f, 1.0f, 0.0f, &g)) continue;
        p.y = g.height;
        const float angle = float(rnd() % 360) * 0.0174533f;
        const Vec3 d(std::sin(angle), 0, std::cos(angle));
        CollisionHit h[3];
        bool wall = true;
        for (int k = 0; k < 3; k++) wall &= m.col.raycast(p + Vec3(0, 0.6f + 0.45f * float(k), 0), d, 2.5f, walls, &h[k]);
        if (!wall || h[0].distance < 0.8f || std::fabs(h[0].normal.y) > 0.3f || dot(h[0].normal, d) > -0.95f ||
            std::fabs(h[1].distance - h[0].distance) > 0.1f || std::fabs(h[2].distance - h[0].distance) > 0.1f)
            continue;
        tried++;
        Walker a;
        a.feet = p;
        a.path = makePath({p, p + d * (h[0].distance + 1.5f)});
        bool crossed = false;
        for (int k = 0; k < 120; k++) {
            const Vec3 before = a.feet;
            step(m.nav, m.col, a, m.ai);
            const float moved = distXZ(before, a.feet);
            if (moved < 1e-6f) continue;
            const Vec3 md((a.feet.x - before.x) / moved, 0, (a.feet.z - before.z) / moved);
            for (float y : {0.6f, 1.0f, 1.5f}) {
                CollisionHit t;
                const bool hit = m.col.raycast(before + Vec3(0, y, 0), md, moved, walls, &t);
                if (hit && !crossed)
                    printf("motion crossing: sample=%d step=%d poly=%d from=(%.8f %.8f %.8f) "
                           "to=(%.8f %.8f %.8f) ray_height=%.2f part=%u %.16s tri=%lu "
                           "normal=(%.8f %.8f %.8f) result=%s\n", tried, k, a.last.poly,
                           before.x,before.y,before.z,a.feet.x,a.feet.y,a.feet.z,y,
                           unsigned(t.surface.part),m.data.parts[t.surface.part].name,
                           (unsigned long)t.surface.triangle,t.normal.x,t.normal.y,t.normal.z,
                           navMoveResultString(a.last.result));
                crossed |= hit;
            }
        }
        through += crossed;
        if (crossed || (a.last.result != NavMoveResult::Blocked && a.last.result != NavMoveResult::OffMesh))
            printf("motion: wall %d not held: from (%.8f %.8f %.8f) dir (%.8f %.8f), wall %.8f m (part %u tri %lu), %s at (%.8f %.8f %.8f)\n",
                   tried, p.x, p.y, p.z, d.x, d.z, h[0].distance, unsigned(h[0].surface.part),
                   (unsigned long)h[0].surface.triangle, navMoveResultString(a.last.result), a.feet.x, a.feet.y, a.feet.z);
        blocked += a.last.result == NavMoveResult::Blocked;
        off_mesh += a.last.result == NavMoveResult::OffMesh;
        other += a.last.result != NavMoveResult::Blocked && a.last.result != NavMoveResult::OffMesh;
    }
    printf("motion: %d head-on walls: %d walked through, %d blocked, %d stopped at the navmesh edge, %d other\n", tried, through,
           blocked, off_mesh, other);
    MCHECK(tried >= 150 && through == 0 && other == 0);
}

// Milestone5.1: two simultaneous start overlaps. The deeper side wall (+X) used to
// hide the frontal h0011B1 wall (-Z). Blocked must be atomic: no forbidden movement.
void test_leaving_wall_face(Corridor& c) {
    NavFilter filter;
    Walker a;a.feet=Vec3(2,0,4);a.path=makePath({a.feet,Vec3(2,0,1)});
    MCHECK(step(c.nav,c.col,a,filter));
    MCHECK(a.last.result==NavMoveResult::Moved && a.feet.z<4 && a.last.moved>0);
}

void test_real_masked_wall(RealMap& m) {
    const Vec3 p(5.93272829f,201.77699280f,-18.97504616f);
    const Vec3 end(5.90770960f,201.77699280f,-18.88167381f);
    CollisionHit first;
    MCHECK(m.col.sweepCapsule(p+Vec3(0,.5f,0),p+Vec3(0,1.6f,0),.1f,end-p,{},&first));
    MCHECK(first.surface.part==76 && first.start_penetrating && first.normal.x>.99f);
    int blocked=0,crossings=0;
    for(int degrees=-80;degrees<=80;degrees+=5) {
        const float angle=float(degrees)*.01745329252f;
        Vec3 d(std::sin(angle),0,std::cos(angle));
        if(degrees==-15)d=normalize(end-p); // exact reported direction and displacement
        Walker a;a.feet=p;a.path=makePath({p,p+d*2});
        if(degrees==-15)a.speed=length(end-p)/kDt;
        const Vec3 before=a.feet;
        MCHECK(step(m.nav,m.col,a,m.ai));
        if(a.last.result==NavMoveResult::Blocked) {
            blocked++;MCHECK(distXZ(a.feet,before)==0 && a.last.moved==0);
        }
        const float moved=distXZ(before,a.feet);
        if(moved>1e-6f) {
            CollisionFilter walls;walls.non_walkable_only=true;CollisionHit hit;
            crossings+=m.col.raycast(before+Vec3(0,.6f,0),(a.feet-before)*(1/moved),moved,walls,&hit);
        }
        // Repeated frames on the exact approach stay on the legal side, no latent displacement.
        if(degrees==-15)for(int frame=0;frame<120;++frame) {
            MCHECK(step(m.nav,m.col,a,m.ai));
            MCHECK(a.last.result==NavMoveResult::Blocked && distXZ(a.feet,p)==0 && a.last.moved==0);
        }
    }
    MCHECK(blocked>0 && crossings==0);
    // Original full approach: catches a false Blocked result after a prior illegal move too.
    Walker a;a.feet=Vec3(6.15789747f,201.7769928f,-19.81539726f);
    const Vec3 d(-.25881651f,0,.96592653f);a.path=makePath({a.feet,a.feet+d*2.45504069f});
    for(int frame=0;frame<120;++frame) {MCHECK(step(m.nav,m.col,a,m.ai));MCHECK(a.feet.z<-18.892897f);}
    printf("motion masked wall: 33 directions, %d blocked atomically, %d crossings; exact approach held120 frames\n",blocked,crossings);
}

// Random NavQuery paths (the AI's filter) walked to the end. Stops are allowed only against collision
// (doors are closed; a few original navmesh links cross static walls), never off the navmesh.
void test_real_random_walks(RealMap& m) {
    uint64_t hash[2] = {1469598103934665603ull, 1469598103934665603ull};
    for (int run = 0; run < 2; run++) {
        uint32_t rng = 11;
        auto rnd = [&]() { return (rng = rng * 1664525u + 1013904223u) >> 8; };
        int walks = 0, reached = 0, blocked_door = 0, blocked_other = 0, off_mesh = 0, timed_out = 0, floor_misses = 0;
        int on_risers = 0;
        long steps = 0;
        float sunk = 0, raised = 0;
        double seconds = 0;
        for (int i = 0; i < 3000 && walks < 200; i++) {
            const int pa = int(rnd() % m.nav.polyCount()), pb = int(rnd() % m.nav.polyCount());
            if (!m.nav.passable(pa, m.ai) || !m.nav.passable(pb, m.ai)) continue;
            NavPoint a, b;
            a.poly = pa, b.poly = pb;
            a.pos = m.nav.centroid(pa), b.pos = m.nav.centroid(pb);
            Walker w;
            if (m.query.findPath(a, b, m.ai, &w.path, 4096) != NavStatus::Success || w.path.length > 40) continue;
            walks++;
            w.feet = a.pos;
            GroundHit g;
            if (m.col.groundQuery(w.feet, 0.6f, 0.6f, 0.0f, &g)) w.feet.y = g.height;
            const int frames = int(w.path.length / (kRun * kDt)) * 2 + 60;
            int stalled = 0;
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < frames && !w.done; k++) {
                step(m.nav, m.col, w, m.ai);
                steps++;
                const bool stuck = w.last.result == NavMoveResult::Blocked || w.last.result == NavMoveResult::OffMesh;
                stalled = stuck ? stalled + 1 : 0;
                if (stalled > 30) break;
            }
            seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            for (const float* v = &w.feet.x; v <= &w.feet.z; v++) {
                uint32_t bits;
                memcpy(&bits, v, sizeof(bits));
                hash[run] = (hash[run] ^ bits) * 1099511628211ull;
            }
            bool found = false, walkable = false;
            const float under = m.floorAt(w.feet, &found, &walkable);
            if (!found) floor_misses++;
            on_risers += found && !walkable;
            if (found) sunk = std::fmax(sunk, under - w.feet.y), raised = std::fmax(raised, w.feet.y - under);
            if (w.done) reached++;
            else if (w.last.result == NavMoveResult::Blocked)
                (m.world.partFlags(w.last.block.surface.part) & dsf::kCollPartDoor ? blocked_door : blocked_other)++;
            else if (w.last.result == NavMoveResult::OffMesh) off_mesh++;
            else timed_out++;
            if (run == 0 && !w.done && w.last.result == NavMoveResult::Blocked && !(m.world.partFlags(w.last.block.surface.part)&dsf::kCollPartDoor))
                printf("motion stop: walk=%d feet=(%.8f %.8f %.8f) part=%u tri=%u normal=(%.5f %.5f %.5f) contact_y=%.5f pen=%d %.5f floor=%.5f\n",
                       walks,w.feet.x,w.feet.y,w.feet.z,unsigned(w.last.block.surface.part),w.last.block.surface.triangle,
                       w.last.block.normal.x,w.last.block.normal.y,w.last.block.normal.z,w.last.block.point.y,
                       w.last.block.start_penetrating,w.last.block.penetration,under);
        }
        if (run == 0)
            printf("motion: %d random walks: %d reached, stopped by a closed door %d, by other collision %d, off the navmesh %d, "
                   "out of time %d; %ld steps, %.2f us per step (host); final feet at most %.3f m below / %.3f m above the "
                   "floor (%d on a steep riser)\n",
                   walks, reached, blocked_door, blocked_other, off_mesh, timed_out, steps, seconds * 1e6 / double(steps), sunk,
                   raised, on_risers);
        // NavQuery's static path does not know the collision door state. Reaching a
        // closed door is a valid stop, not a navigation failure. Stricter wall admission
        // also stops paths whose final waypoint is within block_skip of a closed door;
        // they must not regain the old "reached" count by walking through that door.
        MCHECK(walks == 200 && reached + blocked_door >= 160 && off_mesh == 0 && timed_out == 0 && floor_misses == 0);
        MCHECK(sunk <= 0.05f && raised <= 0.3f);
    }
    MCHECK(hash[0] == hash[1]);
}

// Two agents on the stairs: head-on, a follower 0.8 m behind, an agent standing in the way.
void test_real_two_agents(RealMap& m) {
    const Vec3 bottom(2.12f, 198.75f, 54.61f), top(2.42f, 202.45f, 62.80f);
    for (int scenario = 0; scenario < 3; scenario++) {
        Walker a, b;
        a.id = 1, b.id = 2;
        if (scenario == 0) {
            a.feet = bottom, b.feet = top;
            MCHECK(m.plan(bottom, top, &a.path) && m.plan(top, bottom, &b.path));
        } else if (scenario == 1) {
            a.feet = bottom, b.feet = bottom - Vec3(0, 0, 0.8f);
            MCHECK(m.plan(bottom, top, &a.path) && m.plan(b.feet, top, &b.path));
        } else {
            a.feet = (bottom + top) * 0.5f;
            a.done = true;  // stands
            b.feet = bottom;
            MCHECK(m.plan(bottom, top, &b.path));
        }
        const float closest = walkPair(m.nav, m.col, a, b, m.ai, 400);
        if (!b.done) printf("motion stairs stop: feet=(%.8f %.8f %.8f) part=%u tri=%u normal=(%.5f %.5f %.5f) contact_y=%.5f pen=%d %.5f\n",
                       b.feet.x,b.feet.y,b.feet.z,unsigned(b.last.block.surface.part),b.last.block.surface.triangle,
                       b.last.block.normal.x,b.last.block.normal.y,b.last.block.normal.z,b.last.block.point.y,
                       b.last.block.start_penetrating,b.last.block.penetration);
        printf("motion: stairs, %s: %d steps, closest %.3f m, separated steps %d\n",
               scenario == 0 ? "head-on" : scenario == 1 ? "follower" : "agent standing in the way", b.steps, closest,
               a.separated + b.separated);
        MCHECK(a.done && b.done && closest >= 0.6f && a.off_mesh + b.off_mesh + a.blocked + b.blocked == 0);
    }
}

}  // namespace

void runAgentMotionTests(const char* gameplay_map, int* checks, int* failures) {
    {
        Corridor c;
        MCHECK(c.ok);
        if (c.ok) {
            test_arguments_and_locate(c);
            test_walking(c);
            test_leaving_wall_face(c);
            test_bodies(c);
            test_multi_group_approach_goals(c);
            test_hollow_move_recovery();
            test_corridor_groups(c);
        }
        c.world.shutdown();
        test_far_start();
    }
    if (gameplay_map) {
        RealMap m(gameplay_map);
        if (m.ok) {
            test_real_passive_retreat(m);
            test_real_failed_last_known_goal(m);
            test_real_stairs_and_goal(m);
            test_real_doors(m);
            test_real_walls(m);
            test_real_masked_wall(m);
            test_real_random_walks(m);
            test_real_two_agents(m);
        } else {
            printf("motion real: skipped\n");
        }
    }
    *checks += g_checks;
    *failures += g_failures;
}
