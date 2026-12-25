// HOST-only transition probe. Real reader validation, scene streaming, BVH, map manager
// and player. The backend counts requested geometry and texture references, not GPU RAM.
// Ported from the 2026-11-22 roadmap probe to main 14dd15d: all maps of the bundle
// (Asylum m18_01, Firelink m10_02, Burg and Undead Parish in m10_01), source spawn entities only.
#include "engine/scene/scene.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/burg_source_tables.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "runtime/map_manager.h"
#include "runtime/map_paths.h"
#include "runtime/player_session.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <map>
#include <string>

namespace {
using namespace ds;
using namespace ds::runtime;
using namespace ds::gameplay;

struct Backend final : SceneBackend {
    std::map<void*, uint32_t> blocks;
    std::map<uint32_t, unsigned> refs;
    uint32_t live = 0, peak = 0, ready = 0, cancelled = 0;
    bool deny = false;
    void* borrowed = nullptr;
    void* allocGeometry(uint32_t bytes) override {
        if (deny) return nullptr;
        auto* p = std::aligned_alloc(16, (bytes + 15u) & ~15u);
        assert(p && blocks.emplace(p, bytes).second);
        live += bytes;
        peak = std::max(peak, live);
        return p;
    }
    void freeGeometry(void* p) override {
        assert(p != borrowed && blocks.count(p));
        live -= blocks.at(p);
        blocks.erase(p);
        std::free(p);
    }
    void geometryEvent(ResourceOp op, uint32_t, int, void* p, uint32_t) override {
        if (op == ResourceOp::Ready) {
            assert(p != borrowed && blocks.count(p));
            ++ready;
        }
        if (op == ResourceOp::Cancelled) ++cancelled;
    }
    bool acquireTexture(uint32_t i) override { ++refs[i]; return true; }
    void releaseTexture(uint32_t i) override {
        assert(refs.count(i) && refs.at(i) > 0);
        if (--refs.at(i) == 0) refs.erase(i);
    }
    void empty() const { assert(!borrowed && live == 0 && blocks.empty() && refs.empty()); }
};

// Finish only on explicit signal. A late poll must return the buffer before Scene retires it.
struct HeldRead final : BlobReader {
    Backend& backend;
    FILE* file;
    uint32_t cell = 0, waits = 0;
    int lod = 0;
    const SceneData* data = nullptr;
    bool complete = false, flip = false;
    LoadError err = LoadError::None;
    HeldRead(Backend& b, const char* path) : backend(b), file(std::fopen(path, "rb")) { assert(file); }
    ~HeldRead() override { assert(!backend.borrowed); std::fclose(file); }
    bool submit(const SceneData* s, uint32_t c, int l, uint8_t* dst, bool crc) override {
        assert(!backend.borrowed && crc);
        backend.borrowed = dst;
        data = s;
        cell = c;
        lod = l;
        complete = false;
        return true;
    }
    void wait() override {
        assert(backend.borrowed && !complete);
        ++waits;
        const auto& c = data->cells[cell];
        auto* dst = static_cast<uint8_t*>(backend.borrowed);
        assert(readAt(file, c.blob_offset[lod], dst, c.blob_size[lod]) == LoadError::None);
        if (flip) dst[0] ^= 1; // memory only
        flip = false;
        err = validateCellBlob(*data, cell, lod, dst, c.blob_size[lod], true);
        complete = true;
    }
    int poll() override {
        assert(backend.borrowed);
        if (!complete) return 0;
        backend.borrowed = nullptr;
        return err == LoadError::None ? 1 : -1;
    }
    LoadError error() const override { return err; }
};

void faultCases(const char* fixture) {
    Backend backend;
    HeldRead reader(backend, fixture);
    Scene scene;
    assert(scene.open(fixture, &backend, &reader) == LoadError::None);
    const Vec3 near(0, 2, 0), far(1000, 0, 1000);
    StreamConfig cfg;
    StreamStats stats;
    cfg.geometry_budget = 1;
    scene.preload(near, cfg, &stats);
    backend.empty();
    cfg.geometry_budget = 1u << 20;
    backend.deny = true;
    scene.updateStreaming(near, cfg, &stats);
    assert(scene.lastBlobError() == LoadError::OutOfMemory && !stats.failed_blobs);
    backend.deny = false;
    scene.preload(far, cfg, &stats);
    assert(backend.live && !stats.failed_blobs);
    const auto saved = backend.live, ready = backend.ready;
    scene.updateStreaming(near, cfg, &stats);
    auto* pending = backend.borrowed;
    assert(pending && backend.live > saved);
    for (int i = 0; i < 20; ++i) {
        scene.updateStreaming(far, cfg, &stats);
        assert(backend.borrowed == pending && !backend.cancelled);
    }
    reader.wait();
    scene.updateStreaming(far, cfg, &stats);
    assert(!backend.borrowed && backend.cancelled == 1 && backend.ready == ready && backend.live == saved);
    reader.flip = true;
    scene.updateStreaming(near, cfg, &stats);
    const auto victim = reader.cell;
    const int lod = reader.lod;
    scene.preload(near, cfg, &stats);
    assert(stats.failed_blobs == 1 && scene.lastBlobError() == LoadError::CrcMismatch);
    assert(!scene.blobLoaded(victim, lod));
    scene.close();
    backend.empty();
    assert(scene.open(fixture, &backend, &reader) == LoadError::None);
    scene.preload(near, cfg, &stats);
    assert(!stats.failed_blobs && scene.blobLoaded(victim, lod));
    scene.unloadAll();
    scene.updateStreaming(near, cfg, &stats);
    assert(backend.borrowed);
    const auto waits = reader.waits;
    scene.close();
    assert(reader.waits == waits + 1 && backend.cancelled == 3);
    backend.empty();
    std::puts("fixture: one-byte geometry limit, OOM recovery, 20 late polls, CRC rejection, reload and close drain PASS");
}

struct Host final : MapHost {
    std::string root; // bundle root with maps/<id>/
    PlayerSession player;
    Backend backend;
    Scene scene;
    CollisionData data;
    CollisionBvh tree;
    CollisionWorld world;
    CollisionQuery query;
    EngineWorldCollision collision;
    PlayerCollisionLayers layers;
    MapFallTriggers falls;
    bool reject_after_open = false;
    unsigned activated = 0, unloaded = 0;

    std::map<std::string, std::pair<uint32_t, std::map<uint32_t, unsigned>>> first; // per map+spawn
    unsigned steady_checks = 0, collision_without_geometry = 0;
    std::string dir(const MapRequest& r) const { return root + "/maps/" + r.id + "/"; }
    bool available(const MapRequest& r) override {
        SceneSpawnProbe probe;
        Vec3 p;
        float yaw;
        const auto err = readSceneSpawn((dir(r) + "scene.dsm").c_str(), r.spawn_entity, &probe);
        if (err != LoadError::None) std::fprintf(stderr, "%s preflight: %s\n", r.id, loadErrorString(err));
        return err == LoadError::None && !std::strcmp(probe.info.map_id, r.id)
            && (r.has_position || findMapSpawn(probe, r.spawn_entity, &p, &yaw));
    }
    void suspend() override { assert(scene.isOpen()); }
    void unload() override {
        scene.close();
        backend.empty();
        collision.bind(nullptr);
        query.shutdown();
        layers.clear();
        freeCollisionBvh(&tree);
        world.shutdown();
        freeCollision(&data);
        assert(!scene.data().meta && !data.data && !tree.data && !world.valid() && !collision.valid());
        ++unloaded;
    }
    bool load(const MapRequest& r) override {
        assert(!scene.isOpen() && !data.data && !tree.data);
        backend.empty();
        const auto path = dir(r);
        if (scene.open((path + "scene.dsm").c_str(), &backend) != LoadError::None) return false;
        if (reject_after_open) {
            reject_after_open = false;
            return false;
        }
        const auto err = loadCollision((path + "collision.dsc").c_str(), &data);
        if (err != LoadError::None) std::fprintf(stderr, "%s collision: %s\n", r.id, loadErrorString(err));
        if (err != LoadError::None ||
            loadCollisionBvh((path + "collision.bvh").c_str(), data, &tree) != LoadError::None) return false;
        CollisionQueryConfig qc;
        qc.bvh = &tree;
        if (!world.init(&data) || !query.init(&world, qc) || !collision.bind(&query)) return false;
        if (world_maps::is(r.id, world_maps::Firelink) && !falls.bind(world, firelink_source::kFallParts))
            return false;
        if (world_maps::is(r.id, world_maps::Burg) && !falls.bind(world, burg_source::kFallParts))
            return false; // as map_loading.cpp: Burg refuses to load without its fall surfaces
        return layers.bind(&data, world_maps::id(r.id)) && collision.setTriangleFilter(PlayerCollisionLayers::accept, &layers);
    }
    bool activate(const MapRequest& r) override {
        Vec3 p = r.position;
        float yaw = r.yaw;
        if (!r.has_position && !findMapSpawn(scene.data(), r.spawn_entity, &p, &yaw)) return false;
        if (!player.place(p, yaw, collision)) return false;
        const auto& pc = player.controller();
        const auto feet = pc.position();
        SurfaceHit support;
        assert(pc.grounded() && collision.ground(feet + Vec3(0,.5f,0), 1, &support));
        assert(support.normal.y >= .65f && std::fabs(support.point.y - feet.y) < .1f);
        StreamConfig cfg;
        cfg.geometry_budget = 8u << 20;
        StreamStats st;
        scene.preload(feet, cfg, &st);
        assert(!st.failed_blobs && st.geometry_bytes && st.geometry_bytes == backend.live);
        assert(st.geometry_bytes <= cfg.geometry_budget && !backend.refs.empty());
        // No accumulation: the same entry reaches the same resident set after every reload.
        const std::string key = std::string(r.id) + ":" + std::to_string(r.has_position ? 0u : r.spawn_entity);
        const auto seen = first.find(key);
        if (seen == first.end()) first.emplace(key, std::make_pair(backend.live, backend.refs));
        else {
            assert(seen->second.first == backend.live && seen->second.second == backend.refs);
            ++steady_checks;
        }
        // Visibility boundary: with every geometry blob of the map released (as when it all leaves
        // the view/stream radius), the player's support still comes from collision.dsc, which the
        // streamer never owns. Then stream back to the same resident set.
        const uint32_t resident = backend.live;
        const auto resident_refs = backend.refs;
        scene.unloadAll();
        assert(backend.live == 0 && backend.refs.empty());
        SurfaceHit unstreamed;
        assert(collision.ground(feet + Vec3(0,.5f,0), 1, &unstreamed) && unstreamed.point.y == support.point.y);
        scene.preload(feet, cfg, &st);
        assert(!st.failed_blobs && backend.live == resident && backend.refs == resident_refs);
        ++collision_without_geometry;
        std::printf("map=%s n=%u spawn=%u feet=%.6f,%.6f,%.6f yaw=%.6f support=%.6f geometry=%u textures=%zu meta=%u dsc=%u bvh=%u\n",
                    r.id, ++activated, r.spawn_entity, feet.x, feet.y, feet.z, pc.yaw(), support.point.y,
                    backend.live, backend.refs.size(), scene.data().meta_size, data.size, tree.size);
        return true;
    }
};
} // namespace

#ifdef NDEBUG
#error This probe requires active assertions.
#endif

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s fixture.dsm BUNDLE_ROOT\n", argv[0]);
        return 2;
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    faultCases(argv[1]);
    Host host;
    host.root = argv[2];
    const char* a = world_maps::name(world_maps::Asylum);
    const char* b = world_maps::name(world_maps::Firelink);
    const char* c = world_maps::name(world_maps::Burg);
    constexpr uint32_t kAsylum = 1812960, kFirelink = 1022960;
    MapManager manager;
    assert(manager.request(a, kAsylum));
    if (manager.process(host) != MapChange::Ready) return 1;
    const auto& pc = host.player.controller();
    const Vec3 initial = pc.position();
    const float yaw = pc.yaw();
    const uint32_t bytes = host.backend.live;
    const auto refs = host.backend.refs;
    // Negative cases: unknown destination (preflight), then a load failure after open (rollback).
    assert(manager.requestTransition(b, 0x7fffffffu, initial, yaw));
    assert(manager.process(host) == MapChange::Unavailable && manager.active() && !host.unloaded);
    host.reject_after_open = true;
    assert(manager.requestTransition(b, kFirelink, initial, yaw));
    if (manager.process(host) != MapChange::LoadFailed) {
        manager.shutdown(host);
        return 1;
    }
    assert(manager.active() && !std::strcmp(manager.current(), a) && length(pc.position() - initial) < .001f);
    std::printf("negative: unavailable destination kept %s, load failure rolled back to %s\n", a, a);
    // Test pair A -> B -> A, 20 cycles (40 transitions).
    for (int i = 0; i < 20; ++i) {
        assert(manager.requestTransition(b, kFirelink, pc.position(), pc.yaw()));
        assert(manager.process(host) == MapChange::Ready && !std::strcmp(manager.current(), b));
        assert(manager.requestTransition(a, kAsylum, pc.position(), pc.yaw()));
        assert(manager.process(host) == MapChange::Ready && !std::strcmp(manager.current(), a));
        assert(length(pc.position() - initial) < .001f && pc.yaw() == yaw);
        assert(host.backend.live == bytes && host.backend.refs == refs);
    }
    std::printf("pair: cycles=20 transitions=40 %s<->%s position and resident set restored\n", a, b);
    // Whole bundle tour: Asylum -> Firelink -> Burg bonfire -> Firelink -> Parish bonfire (same
    // m10_01 map, other source spawn) -> Asylum. 10 cycles (50 transitions).
    const struct { const char* id; uint32_t spawn; } tour[] = {
        {b, kFirelink}, {c, burg_source::kCheckpoint}, {b, kFirelink}, {c, burg_source::kParishCheckpoint}, {a, kAsylum}};
    unsigned tour_transitions = 0;
    for (int i = 0; i < 10; ++i) {
        for (const auto& step : tour) {
            assert(manager.requestTransition(step.id, step.spawn, pc.position(), pc.yaw()));
            assert(manager.process(host) == MapChange::Ready && !std::strcmp(manager.current(), step.id));
            ++tour_transitions;
        }
        assert(length(pc.position() - initial) < .001f && pc.yaw() == yaw);
        assert(host.backend.live == bytes && host.backend.refs == refs);
    }
    std::printf("tour: cycles=10 transitions=%u entries=%zu steady_checks=%u\n", tour_transitions,
                host.first.size(), host.steady_checks);
    // Adjacent seam (shared coordinates, MapManager::requestAdjacent as BurgSeamModule uses it):
    // Firelink -> Burg across HKX h0030B2/h1070B1 and back, 10 cycles (20 transitions). The points
    // are 0.5 m on either side of the source seam line, along the source into-Burg direction.
    const Vec3 seam = (Vec3(burg_source::kSeamA[0], burg_source::kSeamA[1], burg_source::kSeamA[2]) +
                       Vec3(burg_source::kSeamB[0], burg_source::kSeamB[1], burg_source::kSeamB[2])) * .5f;
    const Vec3 into(burg_source::kIntoBurg[0], burg_source::kIntoBurg[1], burg_source::kIntoBurg[2]);
    const Vec3 burg_side = seam + into * .5f, firelink_side = seam - into * .5f;
    const float seam_yaw = std::atan2(into.x, into.z);
    assert(manager.requestTransition(b, kFirelink, pc.position(), pc.yaw()));
    assert(manager.process(host) == MapChange::Ready && !std::strcmp(manager.current(), b));
    unsigned seam_transitions = 0;
    for (int i = 0; i < 10; ++i) {
        assert(manager.requestAdjacent(c, burg_side, seam_yaw, firelink_side));
        const auto to_burg = manager.process(host);
        if (to_burg != MapChange::Ready) { std::printf("seam Firelink->Burg failed: %d\n", int(to_burg)); return 1; }
        assert(!std::strcmp(manager.current(), c) && length(pc.position() - burg_side) < .6f);
        assert(manager.requestAdjacent(b, firelink_side, seam_yaw, burg_side));
        const auto to_firelink = manager.process(host);
        if (to_firelink != MapChange::Ready) { std::printf("seam Burg->Firelink failed: %d\n", int(to_firelink)); return 1; }
        assert(!std::strcmp(manager.current(), b) && length(pc.position() - firelink_side) < .6f);
        seam_transitions += 2;
    }
    std::printf("seam: cycles=10 transitions=%u burg_side=%.3f,%.3f,%.3f firelink_side=%.3f,%.3f,%.3f\n", seam_transitions,
                burg_side.x, burg_side.y, burg_side.z, firelink_side.x, firelink_side.y, firelink_side.z);
    tour_transitions += seam_transitions + 1;
    manager.shutdown(host);
    manager.shutdown(host);
    assert(!manager.active() && host.unloaded == host.activated + 1);
    host.backend.empty();
    std::printf("PASS transitions=%u rollback=1 activated=%u unloads=%u steady_checks=%u collision_without_geometry=%u "
                "peak_geometry=%u live_geometry=0 texture_refs=0\n", 40 + tour_transitions, host.activated, host.unloaded,
                host.steady_checks, host.collision_without_geometry, host.backend.peak);
}
