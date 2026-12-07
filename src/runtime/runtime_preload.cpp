#include "game_runtime.h"
#include "gameplay/cutscene/crow_transfer_source.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::preloadMap() {
    streaming_witnesses=0;
    // GPU-only world texels use the existing SDK VRAM owner, with its unchanged
    // linear fallback. Asylum also measured a tight linear heap while VRAM was
    // free; keep texture bytes/mips, cache budget and geometry policy unchanged.
    const bool supported_map=world_maps::is(cfg.map,world_maps::Burg) ||
        world_maps::is(cfg.map,world_maps::Firelink) || world_maps::is(cfg.map,world_maps::Asylum);
    const bool prefer_vram=supported_map && cfg.render_style.style==RenderStyle::Standard;
    renderer.textures().preferVram(prefer_vram);
    if (cfg.lod1_distance < 0) cfg.lod1_distance = map_.scene.data().info->lod1_distance;

    stream_preview_refresh= -1.0f;
    stream_preview_cut= ~0u;
    stream_preview_ready= false;
    map_.scfg.load_radius = cfg.draw_distance;
    map_.scfg.load_background = !map_.rset.fog_wall;  // the fog wall's clear colour replaces sky and far scenery
    map_.scfg.lod0_radius = cfg.lod1_distance + 16.0f;
    gameplay_geometry_budget= uint32_t(cfg.budget_mb) << 20;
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
        // Residency units that wake during play take their keys and meshes from linear memory too.
        const uint64_t residency = burg_resident_ambush ? residencyLinearReserve(&map_.actors) : 0;
        const uint64_t reserve = linear_textures + (2u << 20) + residency;
        const uint64_t available = linearSpaceFree();
        const uint32_t budget = available > reserve ? uint32_t(available - reserve) : 0;
        map_.scfg.geometry_budget = std::min(map_.scfg.geometry_budget, budget);
        if(burg_resident_ambush)gameplay_geometry_budget=map_.scfg.geometry_budget;
        logf("%s memory: geometry budget %lu KiB (gameplay %lu), all textures %lu KiB, linear free %lu KiB, residency reserve %lu KiB",
             burg_resident_ambush?"Burg resident source":"REMO",
             (unsigned long)(map_.scfg.geometry_budget / 1024), (unsigned long)(gameplay_geometry_budget / 1024),
             (unsigned long)(texture_bytes / 1024), (unsigned long)(available / 1024), (unsigned long)(residency / 1024));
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

    preload_view.eye = game_mode ? follow.position() : cam.position();
    preload_view.draw_distance = cfg.draw_distance;
    preload_view.lod1_distance = cfg.lod1_distance;
    preload_view.category_mask = game_mode ? (0xF & ~(1u << dsf::kCatMarker)) : 0xF;
    preload_camera= map_.cameras.active();
    if (preload_camera) {
        CameraBasis basis{};
        map_.cameras.position(preload_camera, &preload_view.eye);
        map_.cameras.basis(preload_camera, &basis);
        preload_view.frustum.buildBasis(preload_view.eye, basis.forward, basis.right, basis.up,
            map_.cameras.fov(preload_camera), 400.0f / 240.0f, map_.rset.znear, cfg.draw_distance);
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
    if(map_.crow_transfer.active())for(const auto& v:crow_source::kVisibility)
        if(v.scene==map_.crow_transfer.scene() && v.cut==map_.crow_transfer.cut()) {
            preload_view.use_draw_groups=use_groups;memcpy(preload_view.draw_groups,v.groups,sizeof(v.groups));break;
        }
    pre= map_.scfg;
    if (!diagnostic_mode) pre.lod0_radius = std::min(map_.scfg.lod0_radius, 16.0f);
    pre.visibility = &preload_view;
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
