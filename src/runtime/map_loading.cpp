#include "game_runtime.h"
#include "map_paths.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::loadScene() {
    snprintf(map_.map_dir, sizeof(map_.map_dir), "%s/maps/%s", cfg.data_root, cfg.map);
    mapFile(map_.scene_path, sizeof(map_.scene_path), cfg.data_root, cfg.map, "scene.dsm");
    mapFile(map_.coll_path, sizeof(map_.coll_path), cfg.data_root, cfg.map, "collision.dsc");
    mapFile(map_.tex_dir, sizeof(map_.tex_dir), cfg.data_root, cfg.map, "textures");
    snprintf(csv_path, sizeof(csv_path), "%s/profile_%s.csv", cfg.log_dir, cfg.map);
    snprintf(bench_path, sizeof(bench_path), "%s/bench_%s.csv", cfg.log_dir, cfg.map);

    if (diagnostic_mode) {
        const int transform = cfg.dev_cutscene_transform >= 0 && cfg.dev_cutscene_transform <= 3
                                  ? cfg.dev_cutscene_transform : 0;
        const int orientation = cfg.dev_cutscene_orientation >= 0 && cfg.dev_cutscene_orientation <= 4
                                    ? cfg.dev_cutscene_orientation : 0;
        char dcc_path[224];
        snprintf(dcc_path, sizeof(dcc_path), "%s/cutscene_180101.dcc", map_.map_dir);
        if (!map_.cutscene_diagnostic.load(dcc_path, static_cast<CameraPositionHypothesis>(transform),
                                      static_cast<CameraOrientationHypothesis>(orientation))) {
            fatalScreen(&renderer, false, cfg, "Camera diagnostic data is invalid.", dcc_path);

            return false;
        }
        logf("REMO camera diagnostic: %lu independent tracks, DCC=%s transform hypothesis=%d orientation=%d",
             (unsigned long)map_.cutscene_diagnostic.trackCount(), dcc_path, transform, orientation);
    }

    printf("loading %s\n", map_.scene_path);
    t_load= ticks();

    map_.async= cfg.async && map_.reader.start(map_.scene_path);

    err= map_.scene.open(map_.scene_path, &renderer, map_.async ? &map_.reader : nullptr);
    if (err != LoadError::None) {
        char detail[256];
        snprintf(detail, sizeof(detail), "%s\n-> %s", map_.scene_path, loadErrorString(err));
        fatalScreen(&renderer, true, cfg, "Scene could not be loaded.", detail);

        return false;
    }

    {
        char clusters_path[192];
        snprintf(clusters_path, sizeof(clusters_path), "%s/clusters.dct", map_.map_dir);
        const char* why = map_.scene.loadClusters(clusters_path);
        logf("clusters.dct: %s, %lu B", why ? why : "ok", (unsigned long)map_.scene.clusterBytes());
    }
    logf("streaming: %s", map_.async ? "background reader thread" : "main thread, sliced reads");
    logf("scene: %s quality=%s cells=%lu chunks=%lu batches=%lu materials=%lu textures=%lu tris=%lu (%.0f ms)",
         map_.scene.data().info->map_id, map_.scene.data().info->quality, (unsigned long)map_.scene.data().cell_count, (unsigned long)map_.scene.data().chunk_count,
         (unsigned long)map_.scene.data().batch_count, (unsigned long)map_.scene.data().material_count, (unsigned long)map_.scene.data().texture_count,
         (unsigned long)map_.scene.data().info->total_triangles, msSince(t_load));

    map_.rset.fovy_deg = cfg.fov;
    map_.rset.zfar = cfg.draw_distance + 20.0f;
    map_.rset.fog_far = cfg.draw_distance;
    map_.rset.fog_near = cfg.draw_distance * 0.3f;
    // The distance profile keeps the foreground clear.
    // Atmospheric fog is independent of interactive fog gates and progression.
    map_.rset.fog = cfg.atmospheric_fog;
    map_.rset.distance_fog = true;
    map_.rset.fog_depth = cfg.atmospheric_fog ? FogDepthMode::Linear : FogDepthMode::Perspective;
    // World pieces and characters appear by distance from the camera, fog thickens by view depth:
    // the wall is complete where a screen corner reaches the draw distance.
    map_.rset.fog_wall = cfg.atmospheric_fog && cfg.fog_wall;
    if (map_.rset.fog_wall) map_.rset.fog_far = cfg.draw_distance * fogEdgeDepthFactor(cfg.fov, 400.0f / 240.0f);
    if (!renderer.bindScene(&map_.scene.data(), map_.tex_dir, map_.rset)) {
        fatalScreen(&renderer, true, cfg, "Out of memory while preparing textures.", "");

        return false;
    }
    renderer.textures().setTrilinear(cfg.texture_trilinear);
    renderer.textures().setCharacterVram(cfg.character_vram);
    logf("render textures: trilinear=%u character_vram=%u",unsigned(cfg.texture_trilinear),unsigned(cfg.character_vram));
    logf("atmospheric fog=%u distance_profile=%u linear_depth=%u fog_range=%.1f m draw=%.1f m opaque_tail=%u fog_wall=%u",
         unsigned(map_.rset.fog),unsigned(map_.rset.distance_fog),unsigned(map_.rset.fog_depth==FogDepthMode::Linear),
         map_.rset.fog_far,cfg.draw_distance,unsigned(map_.rset.fog && (!map_.rset.distance_fog || map_.rset.fog_wall)),
         unsigned(map_.rset.fog_wall));
    if (cfg.submit_split > 0) {
        const bool early = renderer.setSubmitSplit(uint32_t(cfg.submit_split));
        logf("render submit split: every %d opaque world draws, at most %u splits, early GPU start=%s",
             cfg.submit_split, unsigned(Renderer::kMaxSubmitSplits), early ? "on" : "unavailable");
    }
    logf("render fast submit: requested=%d active=%d (0 off, 1 on, 2 on with citro3d comparison)%s", cfg.fast_submit,
         renderer.setFastSubmit(cfg.fast_submit), cfg.submit_split > 0 ? ", split opaque passes not compared" : "");
    // The comparison mode records every pass twice: with the overlap the first frame in 3D never ended (Azahar).
    const bool stereo_overlap = cfg.stereo_overlap && renderer.fastSubmit() != 2;
    renderer.setStereoOverlap(stereo_overlap);
    logf("render stereo overlap: %u (right eye submitted while the GPU draws the left eye)",unsigned(stereo_overlap));
    render_diagnostics=renderer.setDiagnostics(cfg.render_debug);
    logf("renderer diagnostics: compiled=%u mode=%u no_cull=%u no_fog=%u no_lightmap=%u",
         unsigned(render_diagnostics),unsigned(cfg.render_debug.mode),unsigned(cfg.render_debug.no_cull),
         unsigned(cfg.render_debug.no_fog),unsigned(cfg.render_debug.no_lightmap));

    map_.oscar_wall_collision_part= -1;
    map_.cp1_collision_part= -1;
    cerr= loadCollision(map_.coll_path, &map_.coll);
    if (cerr == LoadError::None) map_.world.init(&map_.coll);
    else printf("collision: %s (walk mode off)\n", loadErrorString(cerr));
    logf("collision: %s, %lu triangles, %lu parts", loadErrorString(cerr), (unsigned long)map_.coll.triangle_count,
         (unsigned long)map_.coll.part_count);
    // Public spatial APIs (engine side owns them; gameplay code gets references)
    // collision.bvh: optional broad phase sidecar, loaded when selected or for the benchmark

    bvh_err= LoadError::FileNotFound;
    bvh_load_ms= 0; bvh_check_ms= 0;
    if (cerr == LoadError::None && (cfg.collision_broad >= 3 || cfg.bench_spatial)) {
        char bvh_path[192];
        snprintf(bvh_path, sizeof(bvh_path), "%s/collision.bvh", map_.map_dir);
        uint64_t bt0 = ticks();
        bvh_err = loadCollisionBvh(bvh_path, map_.coll, &map_.coll_bvh);
        bvh_load_ms = msSince(bt0);
        if (bvh_err == LoadError::None) {  // validation alone (the loader reads + validates)
            CollisionBvh again;
            bt0 = ticks();
            parseCollisionBvh(map_.coll_bvh.data, map_.coll_bvh.size, map_.coll, &again);
            bvh_check_ms = msSince(bt0);
            logf("collision.bvh: %lu nodes, %lu KiB, load %.1f ms (validation %.1f ms)", (unsigned long)map_.coll_bvh.node_count,
                 (unsigned long)(map_.coll_bvh.size / 1024), bvh_load_ms, bvh_check_ms);
        } else if (bvh_err == LoadError::BadReference) {
            logf("collision.bvh: does not match collision.dsc (stale or damaged: re-run the converter); file grid used");
        } else if (bvh_err == LoadError::BadVersion) {
            logf("collision.bvh: unsupported version (re-run the converter); file grid used");
        } else {
            logf("collision.bvh: %s; file grid used", loadErrorString(bvh_err));
        }
        // With the tree nothing reads the grid of collision.dsc: on the largest maps it is 2.7 MB of the tight normal heap.
        if (bvh_err == LoadError::None && !cfg.bench_spatial && !cfg.legacy_player_collision && map_.world.useBvh(&map_.coll_bvh))
            logf("collision: %lu KiB of its grid dropped", (unsigned long)(dropCollisionGrid(&map_.coll) / 1024));
    }

    if (cerr == LoadError::None) {
        char sight_path[192];
        snprintf(sight_path, sizeof(sight_path), "%s/sight.dss", map_.map_dir);
        const char* why = map_.sight.load(sight_path, map_.coll);
        logf("sight.dss: %s, %lu B", why ? why : "ok", (unsigned long)map_.sight.bytes());
        map_.actors.sight = &map_.sight;
    }

      // from the navmesh: the player climbs them (A)
      // public camera API; while one is active the view comes from it
    map_.cameras.init();
    map_.bow_camera=map_.cameras.create();

    if (diagnostic_mode) {
        map_.diagnostic_camera = map_.cameras.create();
        if (!map_.diagnostic_camera || !map_.cutscene_diagnostic.startSequence()) {
            logf("REMO camera diagnostic: camera allocation or first track failed");
            diagnostic_mode = false;
            cfg.game = false;
        }
        if (cfg.dev_opening) map_.handoff_target_camera = map_.cameras.create();
        if (diagnostic_mode) map_.stream_preview_camera = map_.cameras.create();
    }
    if (cerr == LoadError::None) {
        CollisionQueryConfig qc;
        static const CollisionBroadPhase kBroad[5] = {CollisionBroadPhase::FileGrid, CollisionBroadPhase::Grid,
                                                      CollisionBroadPhase::Grid, CollisionBroadPhase::Bvh,
                                                      CollisionBroadPhase::Auto};
        qc.broad_phase = kBroad[cfg.collision_broad];
        qc.grid_cell = cfg.collision_broad == 2 ? 1.0f : 2.0f;
        qc.bvh = bvh_err == LoadError::None ? &map_.coll_bvh : nullptr;
        uint64_t qt0 = ticks();
        if (!map_.col_query.init(&map_.world, qc)) {
            logf("collision query: %s; file grid used", map_.col_query.lastError());
            map_.col_query.init(&map_.world);
        }
        map_.floor_effects = map_.floor_burns = false;
        for (uint32_t i = 0; i < map_.coll.triangle_count && !map_.floor_burns; i++) {
            const uint32_t material = map_.coll.triangles[i].material;
            map_.floor_burns = gameplay::ailment_source::burns(material);
            map_.floor_effects |= map_.floor_burns || gameplay::ailment_source::floor(material) != nullptr;
        }
        uint32_t objects = 0, doors = 0, switched = 0;
        for (uint32_t p = 0; p < map_.world.partCount(); p++) {
            const uint32_t f = map_.world.partFlags(p);
            objects += (f & dsf::kCollPartObject) ? 1 : 0;
            doors += (f & dsf::kCollPartDoor) ? 1 : 0;
            if ((f & dsf::kCollPartDoor) && cfg.doors_open) switched += map_.world.setPartEnabled(p, false) ? 1 : 0;
        }
        // Runtime collision state, like the doors above: only after collision.bvh was validated against
        // the collision as loaded (setPartEnabled moves a part's vertices in that buffer; switched off
        // before, the BVH is rejected as stale and the file grid is used, runs asylum-boss-acceptance 01/02).
        if (world_maps::is(cfg.map,world_maps::Firelink)) {
            if(!map_.fall_triggers.bind(map_.world,firelink_source::kFallParts,[&](const auto& part) {
                return !part.disable_flag || !persistent_.progression.flag(part.disable_flag);
            })) {
                logf("Firelink source fall surfaces could not be bound; refusing unsafe map load");
                return false;
            }
            logf("Firelink source fall surfaces: 13 camera-only, 14/15 lethal; %u trigger triangles, no solid support",
                 map_.fall_triggers.triangleCount());
        }
        if (world_maps::is(cfg.map,world_maps::Burg) && !map_.fall_triggers.bind(map_.world,burg_source::kFallParts)) {
            logf("Burg source fall surfaces could not be bound");return false;
        }
        if (!world_maps::hasModule(world_maps::id(cfg.map)) || world_maps::is(cfg.map,world_maps::Asylum)) {
            if(!map_.fall_triggers.bindSourceFilters(map_.world)) {
                logf("source fall surfaces could not be bound; refusing unsafe map load");return false;
            }
            logf("source fall surfaces from hit filters: %u lethal triangles",map_.fall_triggers.triangleCount());
        }
        {
            char path[200];
            snprintf(path,sizeof(path),"%s/seams.dsw",map_.map_dir);
            const LoadError e=map_.seams.load(path);
            if(e!=LoadError::None && e!=LoadError::FileNotFound)logf("map seams: %s rejected: %s",path,loadErrorString(e));
            map_.seams.close(persistent_.absent_maps_);map_.bonfire_menu.setAbsentMaps(persistent_.absent_maps_);
            logf("map seams: %lu borders, %lu neighbour floor triangles",(unsigned long)map_.seams.count(),(unsigned long)map_.seams.triangleCount());
        }
        if (world_maps::is(map_.scene.data().info->map_id,world_maps::Asylum)) {
            // EMEVD event 0 calls DisableMapCollision(1813121). The converted MSB name retains the
            // source part identity; this one h0550 panel overlaps the dynamic courtyard gate 1811115.
            for (uint32_t p = 0; p < map_.world.partCount(); ++p) {
                if (strcmp(map_.coll.parts[p].name, "h0550B1_0000")) continue;
                if (map_.world.setPartEnabled(p, false))
                    logf("source collision state: h0550B1_0000 entity 1813121 disabled by EMEVD event 0");
            }
            // o8952_0000 is the source physics box behind ActionButton 11810090. It must stay
            // solid until the player performs that action; EMEVD then disables entity 1811700.
            for (uint32_t p = 0; p < map_.world.partCount(); ++p) {
                if (strcmp(map_.coll.parts[p].name, "o8952_0000")) continue;
                map_.cp1_collision_part = int(p);
                if (persistent_.progression.flag(11810090)) {
                    if (map_.world.setPartEnabled(p, false))
                        logf("source object state: CP1 barrier 1811700 disabled by saved flag 11810090");
                } else {
                    logf("CP1 collision bound: o8952_0000 part %lu; action 11810090 required",
                         (unsigned long)p);
                }
                break;
            }
            // The breakable MSB object is 1811210 (o8520_0000); its converted object collision is
            // the independently authored o8521_0000 part. Restore its persisted destroyed state.
            for (uint32_t p = 0; p < map_.world.partCount(); ++p) {
                if (strcmp(map_.coll.parts[p].name, "o8521_0000")) continue;
                map_.oscar_wall_collision_part = int(p);
                if (persistent_.progression.flag(11810201) && map_.world.setPartEnabled(p, false))
                    logf("source object state: wall 1811210 already destroyed; collision o8521_0000 disabled from saved flag 11810201");
                else
                    logf("breakable wall collision bound: o8521_0000 part %lu; wall entity 1811210, ObjectParam[8520].hp=1",
                         (unsigned long)p);
                break;
            }
        }
        if (objects)
            logf("collision objects: %lu parts, %lu doors %s", (unsigned long)objects, (unsigned long)doors,
                 cfg.doors_open ? (switched == doors ? "open" : "partly open (shared vertices)") : "closed");
        logf("collision query: broad phase %s, index %lu KiB, owned %lu KiB (%.1f ms)",
             collisionBroadPhaseString(map_.col_query.broadPhase()), (unsigned long)(map_.col_query.indexBytes() / 1024),
             (unsigned long)(map_.col_query.ownedBytes() / 1024), msSince(qt0));
        uint64_t nt0 = ticks();
        if (map_.navmesh.init(&map_.coll) && map_.nav_query.init(&map_.navmesh, 4096)) {
            logf("navmesh: %lu polygons, %lu components, %lu stitched links (%.1f ms)", (unsigned long)map_.navmesh.polyCount(),
                 (unsigned long)map_.navmesh.componentCount(), (unsigned long)map_.navmesh.stitchedLinkCount(), msSince(nt0));
            for (uint32_t i = 0; i < map_.navmesh.stitchCount(); i++) {  // join log: parts, portal, checks
                NavStitch st;
                map_.navmesh.stitch(i, &st);
                logf("  join %lu: parts %u-%u polys %ld-%ld portal (%.2f %.2f %.2f)-(%.2f %.2f %.2f) overlap %.2f gap %.3f "
                     "step %.3f %s %s%s",
                     (unsigned long)i, st.navmesh_a, st.navmesh_b, (long)st.poly_a, (long)st.poly_b, st.a0.x, st.a0.y, st.a0.z,
                     st.a1.x, st.a1.y, st.a1.z, st.overlap, st.gap, st.height_step, st.compatible ? "compatible" : "INCOMPATIBLE",
                     st.a_to_b && st.b_to_a ? "two-way" : "ONE-WAY", st.enabled ? "" : " disabled");
            }
            map_.ladders.build(map_.navmesh);
            logf("ladders: %lu", (unsigned long)map_.ladders.count());
            for (uint32_t i = 0; i < map_.ladders.count(); i++) {
                const Ladder& l = map_.ladders.ladder(i);
                logf("  ladder %lu: foot (%.2f %.2f %.2f) facing (%.2f %.2f) top %.2f width %.2f", (unsigned long)i, l.foot.x,
                     l.foot.y, l.foot.z, l.facing.x, l.facing.z, l.top, l.width);
            }
        } else {
            logf("navmesh: none");
        }
    }
    loadBreakables();  // needs the scene and the collision; before preloadMap (debris reserve)

    return true;
}
}
