// HOST only. Check converted geometry, broad-phase binding and a fresh player session at every
// source entry point the code knows for the map: the SceneInfo player start (the runtime default,
// runtime_player_startup.cpp), every bonfire SpawnPointEvent of the map (world_maps::bonfires),
// and the audited crow/homeward destinations (runtime::findMapSpawn). No fallback to arbitrary
// coordinates: an entry the scene lacks is reported as missing, not replaced.
// Ported from the 2026-11-22 roadmap probe to main 14dd15d; ticks at 1/30 s only.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sys/resource.h>
#include <vector>

#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/core/finite.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/crow_return_source.h"
#include "gameplay/progression/homeward_source_tables.h"
#include "runtime/map_paths.h"
#include "runtime/player_session.h"

namespace {
using namespace ds;
using Clock = std::chrono::steady_clock;
constexpr float kDt = 1.0f / 30.0f;
constexpr int kTicks = 6;
constexpr unsigned kMaxEntries = 8;

struct Entry {
    const char* kind = "";
    uint32_t id = 0;          // 0 = SceneInfo player start
    bool required = false;    // the runtime cannot start the map without it
    const char* error = nullptr;
    Vec3 spawn{}, ground{}, moved{};
    float yaw = 0;
};

struct Pass {
    double scene_ms, geometry_ms, collision_ms, movement_ms, release_ms;
    uint32_t cells, triangles, blobs = 0;
    uint32_t map_id = 0, excluded_parts = 0;
    const char* phase = "scene";
    uint64_t geometry_bytes = 0;
    Entry entries[kMaxEntries];
    unsigned entry_count = 0;
};

struct Map {
    SceneData scene;
    CollisionData collision;
    CollisionBvh bvh;
    CollisionWorld world;
    CollisionQuery query;
    ~Map() {
        query.shutdown();
        world.shutdown();
        freeCollisionBvh(&bvh);
        freeCollision(&collision);
        freeScene(&scene);
    }
};

double lap(Clock::time_point& start) {
    const auto now = Clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - start).count();
    start = now;
    return ms;
}

LoadError geometry(const SceneData& scene, const char* path, Pass& pass) {
    FILE* file = std::fopen(path, "rb");
    if (!file) return LoadError::FileNotFound;
    std::vector<uint8_t> buffer;
    LoadError error = LoadError::None;
    for (uint32_t i = 0; i < scene.cell_count && error == LoadError::None; ++i) {
        const auto& cell = scene.cells[i];
        for (int lod = 0; lod < 2; ++lod) {
            const uint32_t size = cell.blob_size[lod];
            if (!size) continue; // optional LOD (a cell may ship one level only)
            buffer.resize(size);
            error = readAt(file, cell.blob_offset[lod], buffer.data(), size);
            if (error != LoadError::None) break;
            error = validateCellBlob(scene, i, lod, buffer.data(), size, true);
            if (error != LoadError::None) break;
            ++pass.blobs;
            pass.geometry_bytes += size;
        }
    }
    std::fclose(file);
    return error;
}

void addEntry(Pass& pass, const char* kind, uint32_t id, bool required) {
    if (pass.entry_count >= kMaxEntries) return;
    auto& e = pass.entries[pass.entry_count++];
    e.kind = kind;
    e.id = id;
    e.required = required;
}

// One entry: place a fresh session, then walk forward for kTicks at 1/30 s.
void walk(const SceneData& scene, const gameplay::EngineWorldCollision& surface, Entry& e) {
    if (e.id) {
        if (!runtime::findMapSpawn(scene, e.id, &e.spawn, &e.yaw)) { e.error = "missing spawn entity"; return; }
    } else {
        // Same default as runtime_player_startup.cpp before overrides: SceneInfo eye - 1.7 m.
        e.spawn = vec3(scene.info->start_pos) - Vec3(0, 1.7f, 0);
        e.yaw = scene.info->start_yaw;
        const dsf::Entity* player = nullptr;
        for (uint32_t i = 0; i < scene.entity_count; ++i)
            if (scene.entities[i].kind == dsf::kEntPlayerStart) { player = &scene.entities[i]; break; }
        if (!player) { e.error = "no MSB player start (SceneInfo start is a bounds centre)"; return; }
        if (!allFinite(player->pos, 3) || length(e.spawn - vec3(player->pos)) > 0.001f || e.yaw != player->yaw) {
            e.error = "SceneInfo start differs from the MSB player start";
            return;
        }
    }
    if (!isFinite(e.spawn) || !isFinite(e.yaw)) { e.error = "non-finite start"; return; }
    runtime::PlayerSession session;
    auto& controller = session.controller();
    if (!session.place(e.spawn, e.yaw, surface) || !controller.grounded()) { e.error = "unsupported start"; return; }
    e.ground = controller.position();
    gameplay::PlayerInput input;
    input.move_z = 1;
    for (int i = 0; i < kTicks; ++i) {
        controller.update(input, e.yaw, kDt, &surface);
        if (!controller.grounded() || !isFinite(controller.position())) { e.error = "lost support"; return; }
    }
    e.moved = controller.position();
    const Vec3 delta = e.moved - e.ground;
    if (!isFinite(e.ground) || !(delta.x * delta.x + delta.z * delta.z > 0.0001f)) e.error = "no horizontal movement";
}

const char* probe(char** args, Pass& pass) {
    auto start = Clock::now();
    {
        Map map;
        SceneData& scene = map.scene;
        auto error = loadScene(args[1], &scene);
        if (error != LoadError::None) return loadErrorString(error);
        pass.scene_ms = lap(start);
        pass.cells = scene.cell_count;
        pass.triangles = scene.info->total_triangles;
        pass.phase = "geometry";
        if (!pass.cells || !pass.triangles) return "empty geometry";
        error = geometry(scene, args[1], pass);
        if (error != LoadError::None) return loadErrorString(error);
        pass.geometry_ms = lap(start);

        pass.phase = "collision";
        error = loadCollision(args[2], &map.collision);
        if (error != LoadError::None) return loadErrorString(error);
        pass.phase = "bvh";
        error = loadCollisionBvh(args[3], map.collision, &map.bvh);
        if (error != LoadError::None) return loadErrorString(error);
        pass.phase = "player_collision";
        if (!std::memchr(scene.info->map_id, 0, sizeof(scene.info->map_id))) return "invalid map name";
        for (uint32_t i = 0; i < map.collision.part_count; ++i) {
            const auto& part = map.collision.parts[i];
            if (!std::memchr(part.name, 0, sizeof(part.name))) return "invalid part name";
            if (part.env_index >= int32_t(scene.env_count)) return "collision environment out of range";
        }
        namespace maps = gameplay::world_maps;
        pass.map_id = maps::id(scene.info->map_id);
        if (!pass.map_id) return "unknown map id";
        gameplay::PlayerCollisionLayers layers;
        gameplay::EngineWorldCollision surface;
        const CollisionQueryConfig cfg{CollisionBroadPhase::Bvh, &map.bvh};
        if (!map.world.init(&map.collision) || !map.query.init(&map.world, cfg) ||
            !surface.bind(&map.query)) return "collision initialization failed";
        if (!layers.bind(&map.collision, pass.map_id) ||
            (layers.count() && !surface.setTriangleFilter(gameplay::PlayerCollisionLayers::accept, &layers)))
            return "incomplete player collision layers";
        pass.excluded_parts = layers.count();
        pass.collision_ms = lap(start);

        pass.phase = "entries";
        // Firelink always starts at its checkpoint (runtime_player_startup.cpp); the others start
        // at the SceneInfo/MSB player start unless a save or a transition names a spawn entity.
        addEntry(pass, "player_start", 0, pass.map_id != maps::Firelink);
        for (const auto& bonfire : maps::bonfires)
            if (bonfire.map == pass.map_id) addEntry(pass, "bonfire_spawn", bonfire.spawn, true);
        for (const auto& region : gameplay::crow_return_source::kDestinations)
            if (region.map == pass.map_id) addEntry(pass, "crow_destination", region.entity, false);
        if (gameplay::homeward_source::kFallbackMap == pass.map_id)
            addEntry(pass, "homeward_fallback", gameplay::homeward_source::kFallbackSpawn, false);
        for (unsigned i = 0; i < pass.entry_count; ++i) walk(scene, surface, pass.entries[i]);
        pass.movement_ms = lap(start);
    }
    pass.release_ms = lap(start);
    return nullptr;
}

void printVec(const char* name, const Vec3& v) { std::printf("\"%s\":[%.9g,%.9g,%.9g]", name, v.x, v.y, v.z); }
}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::puts(R"({"ok":false,"error":"expected scene.dsm collision.dsc collision.bvh"})");
        return 2;
    }
    static Pass runs[2]{};
    for (auto& pass : runs) {
        if (const char* reason = probe(argv, pass)) {
            std::printf("{\"ok\":false,\"phase\":\"%s\",\"error\":\"%s\"}\n", pass.phase, reason);
            return 1;
        }
    }
    const auto& p = runs[0];
    bool ok = true, reload_same = p.entry_count == runs[1].entry_count;
    unsigned passed = 0, required_failed = 0, optional_failed = 0;
    for (unsigned i = 0; i < p.entry_count && reload_same; ++i) {
        const auto& a = p.entries[i];
        const auto& b = runs[1].entries[i];
        if ((a.error != b.error) || length(a.ground - b.ground) != 0 || length(a.moved - b.moved) != 0) reload_same = false;
    }
    for (unsigned i = 0; i < p.entry_count; ++i) {
        if (!p.entries[i].error) ++passed;
        else if (p.entries[i].required) ++required_failed;
        else ++optional_failed;
    }
    ok = reload_same && !required_failed;
    rusage usage{};
    std::printf("{\"ok\":%s,\"reload_identical\":%s,\"map_id\":%u,\"cells\":%u,\"triangles\":%u,"
                "\"excluded_parts\":%u,\"blobs\":%u,\"geometry_bytes\":%llu,\"dt\":%.9g,\"ticks\":%d,"
                "\"entries_passed\":%u,\"required_failed\":%u,\"optional_failed\":%u,\"peak_rss_kib\":",
                ok ? "true" : "false", reload_same ? "true" : "false", p.map_id, p.cells, p.triangles,
                p.excluded_parts, p.blobs, static_cast<unsigned long long>(p.geometry_bytes), kDt, kTicks,
                passed, required_failed, optional_failed);
    if (!getrusage(RUSAGE_SELF, &usage)) std::printf("%ld", usage.ru_maxrss);
    else std::printf("null");
    std::printf(",\"entries\":[");
    for (unsigned i = 0; i < p.entry_count; ++i) {
        const auto& e = p.entries[i];
        std::printf("%s{\"kind\":\"%s\",\"id\":%u,\"required\":%s,\"ok\":%s,\"error\":\"%s\",", i ? "," : "",
                    e.kind, e.id, e.required ? "true" : "false", e.error ? "false" : "true", e.error ? e.error : "");
        printVec("spawn", e.spawn); std::printf(",\"yaw\":%.9g,", e.yaw);
        printVec("ground", e.ground); std::printf(",");
        printVec("moved", e.moved); std::printf("}");
    }
    std::printf("],\"passes\":[");
    for (int i = 0; i < 2; ++i) {
        const auto& r = runs[i];
        std::printf("%s{\"scene_ms\":%.6f,\"geometry_ms\":%.6f,\"collision_ms\":%.6f,"
                    "\"movement_ms\":%.6f,\"release_ms\":%.6f}", i ? "," : "",
                    r.scene_ms, r.geometry_ms, r.collision_ms, r.movement_ms, r.release_ms);
    }
    std::puts("]}");
    return ok ? 0 : 1;
}
