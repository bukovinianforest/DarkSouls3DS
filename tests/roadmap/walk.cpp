// HOST only. Floods a converted map with the production character controller: from every reached spot of
// a 0.3 m grid it walks one step in eight directions at 1/30 s, starting at the map's player start.
// Then every navmesh polygon connected to the start must have a reached spot on it. Doors are open
// (doors_open=1) and breakable props are removed, so the result is about the map itself: collision that
// is missing, misplaced or solid where it should not be. It proves neither events, enemies nor ladders.
// With an output file it only picks points for the in-game tour (src/runtime/map_tour.h), without the flood: each is
// the place farthest from the earlier ones among all navmesh polygons a character can stand on, so that parts behind
// ladders, lifts and events are measured too.
// usage: roadmap_walk <map dir> [<tour file> <point count>]
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/nav/navmesh.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/world_maps.h"
#include "runtime/map_tour.h"
#include "runtime/player_session.h"

using namespace ds;
using namespace ds::gameplay;

namespace {
constexpr float kDt = 1.0f / 30.0f;
constexpr float kGrid = 0.3f, kLayer = 1.0f;  // one visited spot per cell; layers keep storeys apart

struct Map {
    SceneData scene;
    CollisionData collision;
    CollisionBvh bvh;
    CollisionWorld world;
    CollisionQuery query;
    NavMesh nav;
    MapFallTriggers falls;
    PlayerCollisionLayers layers;
    EngineWorldCollision surface;
    ~Map() {
        nav.shutdown();
        query.shutdown();
        world.shutdown();
        freeCollisionBvh(&bvh);
        freeCollision(&collision);
        freeScene(&scene);
    }
    const char* load(const std::string& dir) {
        if (loadScene((dir + "/scene.dsm").c_str(), &scene) != LoadError::None) return "scene";
        if (loadCollision((dir + "/collision.dsc").c_str(), &collision) != LoadError::None) return "collision";
        if (loadCollisionBvh((dir + "/collision.bvh").c_str(), collision, &bvh) != LoadError::None) return "bvh";
        if (!world.init(&collision) || !query.init(&world, CollisionQueryConfig{CollisionBroadPhase::Bvh, &bvh}))
            return "collision world";
        for (uint32_t p = 0; p < collision.part_count; ++p) {
            const uint32_t f = collision.parts[p].flags;
            if (f & dsf::kCollPartDoor) world.setPartEnabled(p, false);
            if (f & dsf::kCollPartBreakable) world.removePart(p);
        }
        if (!falls.bindSourceFilters(world)) return "fall surfaces";
        if (!surface.bind(&query) || !layers.bindSourceFilters(&collision) ||
            !surface.setTriangleFilter(PlayerCollisionLayers::accept, &layers)) return "player layers";
        if (!nav.init(&collision)) return "navmesh";
        return nullptr;
    }
};

uint64_t spotKey(const Vec3& p) {
    const auto part = [](float v, float size) { return uint64_t(int64_t(std::floor(v / size)) & 0x1fffff); };
    return part(p.x, kGrid) | part(p.y, kLayer) << 21 | part(p.z, kGrid) << 42;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 4) return std::puts("usage: roadmap_walk <map dir> [<tour file> <point count>]"), 2;
    Map map;
    if (const char* error = map.load(argv[1])) return std::printf("load failed: %s\n", error), 1;
    const Vec3 start = vec3(map.scene.info->start_pos) - Vec3(0, 1.7f, 0);
    float bottom = start.y;  // of the solid parts: an open door's vertices are moved far below the map
    for (uint32_t t = 0; t < map.collision.triangle_count; ++t) {
        const auto& triangle = map.collision.triangles[t];
        if (!map.world.partEnabled(triangle.part) || map.world.partRemoved(triangle.part)) continue;
        for (uint32_t v : triangle.v) bottom = std::fmin(bottom, map.collision.vertices[v * 3 + 1]);
    }
    const auto stand = [&](runtime::PlayerSession& session, const Vec3& at) {
        if (!session.place(at, 0, map.surface)) return false;
        // On the lip of a stair the support is found by the first ticks, not by the placement itself.
        for (int i = 0; i < 5 && !session.controller().grounded(); ++i)
            session.controller().update(PlayerInput(), 0, kDt, &map.surface);
        return session.controller().grounded();
    };
    std::vector<Vec3> spots;
    std::unordered_map<uint64_t, uint32_t> visited;
    unsigned lethal = 0, fell_out = 0;
    std::vector<Vec3> holes;
    {
        runtime::PlayerSession session;
        if (!stand(session, start)) return std::puts("start is not on a floor"), 1;
        spots.push_back(session.controller().position());
        if (std::fabs(spots[0].y - start.y) > 0.3f)
            std::printf("start: the floor is %.2f m away from the source start height\n", start.y - spots[0].y);
        visited.emplace(spotKey(spots[0]), 0);
    }
    if (argc == 4) {
        std::vector<Vec3> places = spots;
        for (uint32_t poly = 0; poly < map.nav.polyCount(); ++poly) {
            NavPolyInfo info;
            runtime::PlayerSession session;
            if (!map.nav.polyInfo(int(poly), &info) || !stand(session, info.centroid)) continue;
            const Vec3 at = session.controller().position();
            bool floor = length(at - info.centroid) < 1;  // and not the lip of a ledge: the character slides off it
            {   // Nor the neighbour's floor behind a border: the game sends whoever stands there into that map.
                SurfaceHit under;
                floor = floor && map.surface.ground(at + Vec3(0, 0.5f, 0), 1.0f, &under) && under.part >= 0 &&
                        !(map.collision.parts[under.part].flags & (dsf::kCollPartNeighbour | dsf::kCollPartOtherZone));
            }
            for (const Vec3& side : {Vec3(0, 0, 0), Vec3(0.5f, 0, 0), Vec3(-0.5f, 0, 0), Vec3(0, 0, 0.5f), Vec3(0, 0, -0.5f)}) {
                SurfaceHit hit;
                floor = floor && map.surface.ground(at + side + Vec3(0, 0.5f, 0), 1.0f, &hit);
            }
            if (floor) places.push_back(at);
        }
        std::vector<float> far(places.size(), 1e30f);
        std::vector<size_t> chosen{0};
        float radius = 0;
        for (const size_t limit = std::min<size_t>(std::strtoul(argv[3], nullptr, 10), runtime::MapTour::kMaxPoints);;) {
            size_t next = 0;
            for (size_t i = 0; i < places.size(); ++i) {
                far[i] = std::fmin(far[i], length(places[i] - places[chosen.back()]));
                if (far[i] > far[next]) next = i;
            }
            radius = far[next];
            if (chosen.size() >= limit || radius < 5) break;
            chosen.push_back(next);
        }
        // Visit the nearest unvisited point next: the streamer moves as it does for a walking player.
        for (size_t i = 0; i + 2 < chosen.size(); ++i) {
            size_t best = i + 1;
            for (size_t k = i + 2; k < chosen.size(); ++k)
                if (length(places[chosen[k]] - places[chosen[i]]) < length(places[chosen[best]] - places[chosen[i]])) best = k;
            std::swap(chosen[i + 1], chosen[best]);
        }
        FILE* f = std::fopen(argv[2], "w");
        if (!f) return std::puts("tour file cannot be written"), 2;
        for (size_t i : chosen) std::fprintf(f, "%.3f %.3f %.3f\n", places[i].x, places[i].y, places[i].z);
        std::fclose(f);
        std::printf("tour points=%zu every_place_within=%.1f m\n", chosen.size(), radius);
        return 0;
    }
    for (size_t i = 0; i < spots.size(); ++i) {
        for (int direction = 0; direction < 8; ++direction) {
            runtime::PlayerSession session;
            if (!stand(session, spots[i])) break;
            auto& player = session.controller();
            PlayerInput input;
            input.move_z = 1;
            const Vec3 from = player.position();
            Vec3 last = from;
            bool stopped = false;
            // One step is a grid cell and a bit (the controller accelerates and turns first); a step off a
            // ledge continues until it lands.
            for (int tick = 0; tick < 300 && !stopped; ++tick) {
                const float dx = last.x - from.x, dz = last.z - from.z;
                if (tick >= 30 || dx * dx + dz * dz > 1.5f * kGrid * kGrid) {
                    if (player.grounded()) break;
                    input.move_z = 0;
                }
                player.update(input, float(direction) * 0.7853982f, kDt, &map.surface);
                if (map.falls.crossing(last, player.position()).part >= 0) { ++lethal; stopped = true; }
                last = player.position();
                if (last.y < bottom - 5) {
                    ++fell_out;
                    stopped = true;
                    bool fresh = true;
                    for (const Vec3& at : holes) fresh = fresh && length(at - spots[i]) > 4;
                    if (fresh) holes.push_back(spots[i]);
                }
            }
            if (stopped || !player.grounded()) continue;
            if (visited.emplace(spotKey(last), uint32_t(spots.size())).second) spots.push_back(last);
        }
    }

    NavFilter filter;
    filter.allow_drop = filter.allow_ladder = false;
    NavPoint here;
    if (!map.nav.nearestPoly(spots[0], 3, filter, &here)) return std::puts("start is off the navmesh"), 1;
    std::vector<int> queue{here.poly};
    std::vector<char> seen(map.nav.polyCount());
    seen[here.poly] = 1;
    for (size_t i = 0; i < queue.size(); ++i)
        for (uint32_t l = map.nav.linkBegin(queue[i]); l < map.nav.linkEnd(queue[i]); ++l) {
            const NavLink& link = map.nav.link(l);
            if (link.to < 0 || seen[link.to] || !map.nav.canTraverse(queue[i], link, filter)) continue;
            seen[link.to] = 1;
            queue.push_back(link.to);
        }
    std::vector<char> touched(map.nav.polyCount());
    for (const Vec3& spot : spots) {
        NavPoint on;
        if (map.nav.projectPoint(spot, 1, 1, NavFilter(), &on)) touched[on.poly] = 1;
    }
    // A polygon counts as reached when a spot lies on it or within a metre of its centre: many are smaller
    // than a grid cell, and the navmesh also runs under walls and pillars, where a capsule cannot stand.
    float area = 0, missed_area = 0;
    unsigned missed = 0;
    std::vector<Vec3> reported;
    for (int poly : queue) {
        NavPolyInfo info;
        map.nav.polyInfo(poly, &info);
        const float size = 0.5f * length(cross(info.v[1] - info.v[0], info.v[2] - info.v[0]));
        area += size;
        bool near = touched[poly];
        for (size_t i = 0; i < spots.size() && !near; ++i) near = length(spots[i] - info.centroid) < 1.5f;
        if (near) continue;
        ++missed;
        missed_area += size;
        bool fresh = true;
        for (const Vec3& at : reported) fresh = fresh && length(at - info.centroid) > 5;
        if (!fresh) continue;
        reported.push_back(info.centroid);
        std::printf("  not reached: %.2f %.2f %.2f\n", info.centroid.x, info.centroid.y, info.centroid.z);
    }
    for (const Vec3& at : holes) std::printf("  can fall out of the map near %.2f %.2f %.2f\n", at.x, at.y, at.z);
    std::printf("map=%u spots=%zu navmesh polygons=%u connected=%zu area=%.0f m2 not_reached=%u (%.0f m2) "
                "steps_into_lethal=%u steps_out_of_map=%u player_passes=%u parts\n",
                world_maps::id(map.scene.info->map_id), spots.size(), map.nav.polyCount(), queue.size(), area, missed,
                missed_area, lethal, fell_out, map.layers.count());
    return missed || fell_out;
}
