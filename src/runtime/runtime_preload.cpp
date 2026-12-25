#include "game_runtime.h"
#include "breakable_debris_cache.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::preloadMap() {
    streaming_witnesses=0;
    // GPU-only world texels use the existing SDK VRAM owner, with its unchanged
    // linear fallback. Asylum also measured a tight linear heap while VRAM was
    // free; keep texture bytes/mips, cache budget and geometry policy unchanged.
    const bool prefer_vram=world_maps::id(cfg.map)!=0;
    renderer.textures().preferVram(prefer_vram);
    if (cfg.lod1_distance < 0) cfg.lod1_distance = map_.scene.data().info->lod1_distance;

    stream_preview_refresh= -1.0f;
    stream_preview_cut= ~0u;
    stream_preview_ready= false;
    map_.scfg.load_radius = cfg.draw_distance;
    map_.scfg.load_background = !map_.rset.fog_wall;  // the fog wall's clear colour replaces sky and far scenery
    // Nothing past the draw distance is drawn, so neither level is read there; what the player leaves goes 6 m behind it.
    // Detail kept to 52 m filled any budget, and the walls that came into view had to wait for 4 blobs a frame to go.
    map_.scfg.lod0_radius = std::min(cfg.lod1_distance + 16.0f, map_.scfg.load_radius);
    map_.scfg.unload_margin = 6.0f;
    gameplay_geometry_budget= uint32_t(cfg.budget_mb) << 20;
    gameplay_budget_cap_= gameplay_geometry_budget;  // a seal's credit raises the budget up to this cap
    residency_claim_= 0;
    residency_credit_= 0;  // a load ends the sealed arena (ActorResidency::reset)
    claim_logged_others_= claim_logged_credit_= UINT32_MAX;  // afterActorResidency logs this map's first claim
    claim_logged_weapons_= 0;
    arena_sealed_= arena_seal_report_= false;
    gameplay_linear_budget_= UINT32_MAX;  // only Burg's resident-source budget is linear-bound here
    map_.scfg.geometry_budget = gameplay_geometry_budget;
    const bool burg_resident_ambush=map_.burg_ambush_ready;
    if ((diagnostic_mode && cfg.dev_cutscene_actor) || map_.crow_transfer.active() || burg_resident_ambush) {
        // Source DCA buffers share linear RAM only until the cinematic completes.
        // Burg's added source ambush keys remain resident. Its measured all-linear
        // and mixed candidates exhausted contiguous space under a fixed 20 MiB
        // cache. Reuse this existing texture/deferred-free reservation policy;
        // draw distance, mesh bytes, LOD thresholds and visible priority are unchanged.
        // Reserve the entire map texture footprint plus 2 MiB for deferred frees/stream
        // buffers, rather than letting the normal 20 MiB geometry cache exhaust it.
        uint64_t texture_bytes = 0;
        for (uint32_t i = 0; i < map_.scene.data().texture_count; ++i) texture_bytes += map_.scene.data().textures[i].gpu_bytes;
        uint64_t linear_textures = texture_bytes;
        if(burg_resident_ambush && prefer_vram) {
            // TextureCache places world textures in VRAM while they fit, so only the part
            // that cannot fit there can claim linear memory. Reserving all of it left the
            // full console roster a 2.6 MiB geometry budget with 5.5 MiB of linear never used.
            constexpr uint64_t kVramMargin = 512u << 10;  // allocator fragmentation
            const uint64_t vram = vramSpaceFree();
            const uint64_t fits = vram > kVramMargin ? vram - kVramMargin : 0;
            linear_textures = texture_bytes > fits ? texture_bytes - fits : 0;
        }
        if(burg_resident_ambush)settleResidencyKeys(&map_.actors);
        // Residency units that wake during play take their keys and meshes from linear memory too.
        const uint64_t residency = burg_resident_ambush ? residencyLinearReserve(&map_.actors) : 0;
        const uint64_t debris = breakable_table_loaded_ ? DebrisCache::kBudget : 0;  // LRU debris models (Task 10)
        const uint64_t reserve = linear_textures + (2u << 20) + residency + debris;
        // The budget caps all resident geometry, so geometry still resident counts as available:
        // after a same-map cinematic (Parish bell 100100) its cells stay loaded and the streamer
        // evicts them under this budget. Counting only free linear left 1185 KiB for the rest of
        // the session (console run 20261209-234915, 12 coverage holes).
        // Awake object residency units (the Parish lift copy) count as available: the claim takes their
        // bytes out of the linear budget only while they are awake or waking (afterActorResidency), so
        // the budget while they sleep is the same whichever state the load left them in.
        // The Bell Gargoyle sound bank's overlay block is claimed the same way (GargoyleSoundBank::claimBytes),
        // and so are the player's weapon pack keys (weaponPackGeometryClaim): the claim also takes what an
        // out-of-memory pack load needs, so a class swap during play gets its linear memory back.
        const uint64_t objects = burg_resident_ambush ?
            uint64_t(residencyObjectHeld(&map_.actors)) + map_.gargoyle_sounds.heldBytes() +
            weaponPackLinearHeld(&map_.actors) : 0;
        const uint64_t available = uint64_t(linearSpaceFree()) + map_.scene.geometryBytes() + objects;
        const uint32_t budget = available > reserve ? uint32_t(available - reserve) : 0;
        map_.scfg.geometry_budget = std::min(map_.scfg.geometry_budget, budget);
        if(burg_resident_ambush) {
            gameplay_geometry_budget=map_.scfg.geometry_budget;  // min(budget_mb cap, linear)
            gameplay_linear_budget_=budget;
            residency_claim_=residencyGeometryClaim(&map_.actors)+map_.gargoyle_sounds.claimBytes()+
                             weaponPackGeometryClaim(&map_.actors);
            map_.scfg.geometry_budget=gameplayGeometryBudget();
        }
        logf("%s memory: geometry budget %lu KiB (gameplay %lu), all textures %lu KiB, linear free %lu KiB, residency reserve %lu KiB, debris reserve %lu KiB, object claim %lu KiB",
             burg_resident_ambush?"Burg resident source":"REMO",
             (unsigned long)(map_.scfg.geometry_budget / 1024), (unsigned long)(gameplay_geometry_budget / 1024),
             (unsigned long)(texture_bytes / 1024), (unsigned long)(available / 1024), (unsigned long)(residency / 1024),
             (unsigned long)(debris / 1024), (unsigned long)(residency_claim_ / 1024));
    } else if (breakable_table_loaded_ || gameplay::map_encounter::loaded()) {
        // Every other map keeps the configured geometry budget, but the debris LRU still needs its linear
        // block: the budget may not claim it.
        const uint64_t available = uint64_t(linearSpaceFree()) + map_.scene.geometryBytes();
        const uint64_t debris = breakable_table_loaded_ ? DebrisCache::kBudget : 0;
        // As on Burg, 2 MiB for deferred frees and stream buffers: without them the Asylum's play ended at 2 KiB free.
        const uint64_t play = 2u << 20;
        // A roster map's enemy models wake during play: their linear bytes and the room a wake asks for.
        const uint64_t residency = gameplay::map_encounter::loaded() ?
            uint64_t(residencyLinearReserve(&map_.actors, gameplay::map_encounter::active() && map_.navmesh.valid() ? &map_.navmesh : nullptr)) + ActorResidency::kLinearReserve : 0;
        const uint64_t reserve = debris + play + residency;
        const uint32_t budget = available > reserve ? uint32_t(available - reserve) : 0;
        map_.scfg.geometry_budget = std::min(map_.scfg.geometry_budget, budget);
        logf("memory: geometry budget %lu KiB, linear free %lu KiB, debris reserve %lu KiB, residency reserve %lu KiB",
             (unsigned long)(map_.scfg.geometry_budget / 1024), (unsigned long)(available / 1024),
             (unsigned long)(debris / 1024), (unsigned long)((play + residency) / 1024));
    }
    map_.scfg.bytes_per_frame = uint32_t(cfg.stream_kb) << 10;
    map_.scfg.check_crc = cfg.crc;
    map_.scfg.background_textures = map_.async && cfg.background_textures;
    map_.scfg.defer_texture_imports = map_.scfg.background_textures;  // imported in render(), before beginFrame

    printf("preloading cells...\n");
    t_pre= ticks();
    // Preload the view actually about to render, including a REMO camera at source
    // time zero. The debug camera stays at the map spawn during the cinematic.
    if (diagnostic_mode && !map_.cutscene_diagnostic.update(0.0f, false, map_.cameras, map_.diagnostic_camera))
        logf("REMO preload: initial camera unavailable; fallback view retained");

    // A source cinematic preloads its first cut with that cut's range and island (gameplay otherwise).
    const ViewRange range=viewRange(map_.crow_transfer.active() ? map_.crow_transfer.cutIndex() : ~0u);
    applyViewRange(range);
    preload_view.eye = game_mode ? follow.position() : cam.position();
    preload_view.draw_distance = range.draw;
    preload_view.lod1_distance = cfg.lod1_distance;
    preload_view.category_mask = game_mode ? (0xF & ~(1u << dsf::kCatMarker)) : 0xF;
    preload_camera= map_.cameras.active();
    if (preload_camera) {
        CameraBasis basis{};
        map_.cameras.position(preload_camera, &preload_view.eye);
        map_.cameras.basis(preload_camera, &basis);
        preload_view.frustum.buildBasis(preload_view.eye, basis.forward, basis.right, basis.up,
            map_.cameras.fov(preload_camera), 400.0f / 240.0f, map_.rset.znear, viewFar(range));
    } else {
        preload_view.frustum.build(preload_view.eye, game_mode ? follow.yaw() : cam.yaw(),
            game_mode ? follow.pitch() : cam.pitch(), cfg.fov * float(M_PI) / 180.0f,
            400.0f / 240.0f, map_.rset.znear, cfg.draw_distance);
    }
    preload_part= currentPart(map_.world, game_mode ? player.position() + Vec3(0, 1.6f, 0) : preload_view.eye,
                                         world_maps::is(cfg.map,world_maps::Asylum));
    preload_view.use_draw_groups = true;
    std::memset(preload_view.draw_groups,0,sizeof(preload_view.draw_groups));
    if(preload_part<0)logf("visual zone: initial unknown; empty display mask until a valid source floor");
    if (preload_part >= 0)
        memcpy(preload_view.draw_groups, map_.coll.parts[preload_part].display_groups, sizeof(preload_view.draw_groups));
    if(map_.crow_transfer.active())
        if(const uint32_t* groups=CrowTransfer::sourceGroups(map_.crow_transfer.scene(),map_.crow_transfer.cut())) {
            preload_view.use_draw_groups=use_groups;memcpy(preload_view.draw_groups,groups,sizeof(preload_view.draw_groups));
        }
    pre= map_.scfg;
    if (!diagnostic_mode) pre.lod0_radius = std::min(map_.scfg.lod0_radius, 16.0f);
    pre.visibility = &preload_view;
    updateIsland(range, preload_view);
    if(island_.count && !diagnostic_mode) {
        islandView(preload_view,island_.focus,island_.radius,&stream_preview);pre.prefetch_visibility=&stream_preview;
    }
    logf("preload view: active=%u eye=(%.3f %.3f %.3f), detail radius %.1f, groups=%d part=%d",
         unsigned(bool(preload_camera)), preload_view.eye.x, preload_view.eye.y, preload_view.eye.z,
         pre.lod0_radius, int(preload_view.use_draw_groups), preload_part);
    map_.scene.preload(preload_view.eye, pre, &map_.sstats);
    logf("preload: %lu+%lu blobs, %.2f MiB geometry, %lu textures (%.2f MiB) in %.0f ms; linear free %lu KiB",
         (unsigned long)map_.sstats.loaded_blobs[0], (unsigned long)map_.sstats.loaded_blobs[1],
         map_.sstats.geometry_bytes / 1048576.0f, (unsigned long)renderer.textures().residentCount(),
         renderer.textures().residentBytes() / 1048576.0f, msSince(t_pre), (unsigned long)(linearSpaceFree() / 1024));

    if (cfg.bench_spatial && map_.col_query.valid() && map_.navmesh.valid()) {
        // After preload, before the render loop: no streaming requests, GPU idle. Every broad phase
        // runs the same samples (navigation once, with the first); the runtime grids are built here,
        // timed and freed again.
        SpatialBenchEnv env;
        env.nav = &map_.navmesh;
        env.query = &map_.nav_query;
        env.ticks = ticks;
        env.ticks_per_us = kTicksPerMs / 1000.0;
        env.heap_in_use = []() -> long { return long(mallinfo().uordblks); };
        SpatialBenchResult* res = spatial_bench_results_;
        uint32_t n = 0;
        uint64_t tb = ticks();
        const char* const names[4] = {"file4m", "grid2m", "grid1m", "bvh"};
        for (int v = 0; v < 4; v++) {
            CollisionQueryConfig qc;
            qc.broad_phase = v == 0 ? CollisionBroadPhase::FileGrid : (v == 3 ? CollisionBroadPhase::Bvh : CollisionBroadPhase::Grid);
            qc.grid_cell = v == 1 ? 2.0f : 1.0f;
            qc.bvh = bvh_err == LoadError::None ? &map_.coll_bvh : nullptr;
            long heap0 = env.heap_in_use();
            uint64_t it0 = ticks();
            CollisionQuery vq;
            bool ok = vq.init(&map_.world, qc);
            double init_ms = msSince(it0);
            if (!ok) {
                logf("spatial variant %s: %s", names[v], vq.lastError());
                continue;
            }
            logf("spatial variant %s: init %.1f ms, index %lu KiB (%s), owned %lu KiB, heap %+ld KiB", names[v], init_ms,
                 (unsigned long)(vq.indexBytes() / 1024), v == 0 ? "in collision.dsc" : (v == 3 ? "collision.bvh" : "built"),
                 (unsigned long)(vq.ownedBytes() / 1024), (env.heap_in_use() - heap0) / 1024);
            if (v == 3)
                logf("spatial variant bvh: file load %.1f ms (validation %.1f ms)", bvh_load_ms, bvh_check_ms);
            env.collision = &vq;
            SpatialBenchConfig bc;
            bc.label = names[v];
            bc.nav_tests = v == 0;
            n += runSpatialBenchmark(env, bc, res + n, 64 - n);
        }
        logf("spatial benchmark: %lu tests in %.0f ms (median / p95 / p99 / max us)", (unsigned long)n, msSince(tb));
        for (uint32_t i = 0; i < n; i++)
            logf("  %-6s %-23s %8.1f %8.1f %8.1f %8.1f  spread %4.1f%% tris %.1f cand %.0f nodes %.0f it %.0f found %lu/%lu heap %+ld",
                 res[i].label, res[i].name, res[i].median_us, res[i].p95_us, res[i].p99_us, res[i].max_us,
                 res[i].round_median_spread * 100.0, res[i].triangles, res[i].candidates, res[i].nav_nodes,
                 res[i].nav_iterations, (unsigned long)res[i].found, (unsigned long)res[i].count, res[i].heap_delta);
        char path[192];
        snprintf(path, sizeof(path), "%s/spatial_%s.csv", cfg.log_dir, cfg.map);
        if (FILE* f = cfg.log_dir[0]?fopen(path, "w"):nullptr) {
            writeSpatialBenchCsv(f, res, n);
            fclose(f);
        }
    }
    if (bvh_err == LoadError::None && map_.col_query.broadPhase() != CollisionBroadPhase::Bvh) {
        freeCollisionBvh(&map_.coll_bvh);  // loaded for the benchmark only
        bvh_err = LoadError::FileNotFound;
    }

}
}
