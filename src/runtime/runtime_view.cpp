#include "game_runtime.h"
#include "gameplay/cutscene/crow_transfer_source.h"
namespace ds::runtime {
void GameRuntime::traceCamera() {
    const auto& c=map_.adjacent_camera.contacts();
    if(!map_.adjacent_camera.loaded() || !c.adjacent_hits || camera_reports_>=24 ||
       (camera_reports_ && frame-camera_last_report_<30))return;
    camera_last_report_=frame;++camera_reports_;
    const Vec3 eye=follow.position(),focus=follow.focus();
    ds::app::logf("merchant camera contact: map=%s frame=%lu eye=%.5f,%.5f,%.5f focus=%.5f,%.5f,%.5f dist=%.5f rays=%lu adjacent_hits=%lu part=%s hit=%.5f normal_bytes=%lu linear_free=%lu",
        cfg.map,(unsigned long)frame,eye.x,eye.y,eye.z,focus.x,focus.y,focus.z,follow.collisionDistance(),
        (unsigned long)c.queries,(unsigned long)c.adjacent_hits,map_.adjacent_camera.data().parts[c.part].name,c.nearest,
        (unsigned long)map_.adjacent_camera.residentBytes(),(unsigned long)linearSpaceFree());
}

using namespace ds::app;
void GameRuntime::prepareView(Frame& frame_state) {
    if (map_.actors.starting_cell_corpse && !diagnostic_mode)
        map_.actors.world.setVisible(map_.actors.starting_cell_corpse,
                                !persistent_.progression.flag(kAsylumCompletionFlag));
    if (opening_handoff && game_mode && !paused) {
        constexpr float kHandoffDuration = 0.75f;
        opening_handoff_elapsed = std::fmin(kHandoffDuration, opening_handoff_elapsed + frame_state.dt);
        const float t = opening_handoff_elapsed / kHandoffDuration;
        map_.cameras.setPosition(map_.handoff_target_camera, follow.position());
        map_.cameras.setYawPitch(map_.handoff_target_camera, follow.yaw(), follow.pitch());
        map_.cameras.setFov(map_.handoff_target_camera, cfg.fov * float(M_PI) / 180.0f);
        float target_rotation[4];
        map_.cameras.rotation(map_.handoff_target_camera, target_rotation);
        float rotation[4];
        remo::slerp(opening_handoff_from_rotation, target_rotation, t, rotation);
        const Vec3 target = follow.position();
        map_.cameras.setPosition(map_.diagnostic_camera,
                            Vec3(opening_handoff_from_position.x + (target.x - opening_handoff_from_position.x) * t,
                                 opening_handoff_from_position.y + (target.y - opening_handoff_from_position.y) * t,
                                 opening_handoff_from_position.z + (target.z - opening_handoff_from_position.z) * t));
        map_.cameras.setRotation(map_.diagnostic_camera, rotation);
        map_.cameras.setFov(map_.diagnostic_camera, opening_handoff_from_fov +
            (cfg.fov * float(M_PI) / 180.0f - opening_handoff_from_fov) * t);
        if (opening_handoff_elapsed >= kHandoffDuration) {
            map_.cameras.destroy(map_.diagnostic_camera);
            map_.cameras.destroy(map_.handoff_target_camera);
            map_.diagnostic_camera = CameraHandle();
            map_.handoff_target_camera = CameraHandle();
            opening_handoff = false;
            logf("REMO camera handoff: ThirdPersonCamera active");
        }
    }
    // No renderer or ThirdPersonCamera changes: precision aim uses one public camera.
    if(bow_aim.active() && game_mode && !diagnostic_mode && !opening_handoff && !paused &&
       (!map_.cameras.active() || map_.cameras.active()==map_.bow_camera)) {
        map_.cameras.setPosition(map_.bow_camera,bow_aim.eye());
        map_.cameras.setYawPitch(map_.bow_camera,bow_aim.yaw(),bow_aim.pitch());
        map_.cameras.setFov(map_.bow_camera,bow_aim.settings.fov*float(M_PI)/180.0f);
        map_.cameras.setActive(map_.bow_camera);
    } else if(map_.cameras.active()==map_.bow_camera) {bow_aim.reset();map_.cameras.setActive({});}
    frame_state.eye= game_mode ? follow.position() : cam.position();
    frame_state.view_yaw= game_mode ? follow.yaw() : cam.yaw();
    frame_state.view_pitch= game_mode ? follow.pitch() : cam.pitch();
    frame_state.view_fov= cfg.fov;
    frame_state.active_camera= map_.cameras.active();
    frame_state.camera_view= viewMatrix(frame_state.eye, frame_state.view_yaw, frame_state.view_pitch);

    if (frame_state.active_camera) {
        map_.cameras.position(frame_state.active_camera, &frame_state.eye);
        map_.cameras.viewMatrix(frame_state.active_camera, &frame_state.camera_view);
        map_.cameras.basis(frame_state.active_camera, &frame_state.camera_basis);
        map_.cameras.yawPitch(frame_state.active_camera, &frame_state.view_yaw, &frame_state.view_pitch);  // telemetry/audio only
        frame_state.view_fov = map_.cameras.fov(frame_state.active_camera) * 180.0f / float(M_PI);
    }
    prepareRenderLabCamera(frame_state);
    renderer.setFov(frame_state.view_fov);
    const bool stereo_before=renderer.eyeCount()==2;
    renderer.setStereoSlider(renderLabOpen()?0:osGet3DSliderState());
    if(stereo_before!=(renderer.eyeCount()==2))
        logf("stereo: eyes=%u half_separation=%.5f convergence=%.2f shared_target=1",
             renderer.eyeCount(),renderer.stereoHalf(),kStereoConvergence);
    // Like the game, keep the last collision the camera was over (flying or inside walls keeps it).
    int probe = currentPart(map_.world, game_mode ? player.position() + Vec3(0, 1.6f, 0) : frame_state.eye, world_maps::is(cfg.map,world_maps::Asylum));
    if (probe >= 0) last_part = probe;
    frame_state.part= last_part;
    frame_state.env= int(map_.scene.data().info->default_env);

    frame_state.vp.eye = frame_state.eye;
    frame_state.vp.draw_distance = cfg.draw_distance;
    frame_state.vp.lod1_distance = cfg.lod1_distance;
    frame_state.vp.use_draw_groups = use_groups;
    std::memset(frame_state.vp.draw_groups,0,sizeof(frame_state.vp.draw_groups));
    if (frame_state.part >= 0) {
        memcpy(frame_state.vp.draw_groups, map_.coll.parts[frame_state.part].display_groups, sizeof(frame_state.vp.draw_groups));
        if (map_.coll.parts[frame_state.part].env_index >= 0 && uint32_t(map_.coll.parts[frame_state.part].env_index) < map_.scene.data().env_count)
            frame_state.env = map_.coll.parts[frame_state.part].env_index;
    }
    if(map_.crow_transfer.active())for(const auto& visibility:crow_source::kVisibility)
        if(visibility.scene==map_.crow_transfer.scene() && visibility.cut==map_.crow_transfer.cut()) {
            frame_state.vp.use_draw_groups=use_groups;
            memcpy(frame_state.vp.draw_groups,visibility.groups,sizeof(visibility.groups));break;
        }
    frame_state.vp.category_mask = markers ? 0xF : (0xF & ~(1u << dsf::kCatMarker));
    frame_state.vp.chunk_major = cfg.chunk_major;
    frame_state.vp.front_to_back = cfg.front_to_back && !renderer.style().enabled();
    frame_state.update_ms= msSince(frame_state.t0);
    lock_log.flush();
    combat_log.flush();
    if (cfg.log_bench > 0 && frame % uint32_t(cfg.log_bench) == 0) {
        const uint64_t t_log = ticks();
        const int lines = frame % (uint32_t(cfg.log_bench) * 10) == 0 ? 4 : 1;
        for (int k = 0; k < lines; k++)
            logf("log bench: frame %lu line %d/%d eye %.2f %.2f %.2f, %lu chars visible, update %.2f ms",
                 (unsigned long)frame, k + 1, lines, frame_state.eye.x, frame_state.eye.y, frame_state.eye.z, (unsigned long)map_.actors.visible, frame_state.update_ms);
        const float ms = msSince(t_log);
        log_bench.lines += uint32_t(lines);
        log_bench.calls++;
        log_bench.total_ms += ms;
        log_bench.max_ms = std::fmax(log_bench.max_ms, ms);
    }

    // Build once for streaming priority and drawing. Keep its cost in cull_ms
    // so moving it before streaming does not change the CSV column meaning.
    const uint64_t visibility_start = ticks();
    // Fog changes surface colour, not visibility. Even a fully fogged object
    // occludes the unfogged background; removing it changes the visible scene.
    // Behind a fog wall the backdrop is the fog colour, so the view ends where fog is complete.
    const float view_far = map_.rset.fog_wall
        ? std::min(cfg.draw_distance, fogCompleteDepth(map_.rset.fog_far, map_.rset.znear, map_.rset.zfar))
        : cfg.draw_distance;
    if (frame_state.active_camera || renderLabFrozen())
        frame_state.vp.frustum.buildBasis(frame_state.eye, frame_state.camera_basis.forward, frame_state.camera_basis.right, frame_state.camera_basis.up,
                              frame_state.view_fov * float(M_PI) / 180.0f, 400.0f / 240.0f, map_.rset.znear, view_far);
    else
        frame_state.vp.frustum.build(frame_state.eye, frame_state.view_yaw, frame_state.view_pitch, frame_state.view_fov * float(M_PI) / 180.0f, 400.0f / 240.0f,
                         map_.rset.znear, view_far);
    expandStereoFrustum(frame_state.vp.frustum,renderer.stereoHalf(),map_.rset.znear,view_far);
    if (diagnostic_mode && map_.stream_preview_camera) {
        // Reuse the source camera sampler at 10 Hz. This never advances the
        // actual sequence, actors, events, or active camera. Only nearby
        // future-view geometry is admitted, below every current-view request.
        const float clock = map_.cutscene_diagnostic.sequenceTime();
        const uint32_t cut = map_.cutscene_diagnostic.trackId();
        if (cut != stream_preview_cut || clock >= stream_preview_refresh) {
            CutsceneCameraPose ahead; float rotation[4]; CameraBasis basis{};
            stream_preview_ready = map_.cutscene_diagnostic.sampleAhead(.8f, &ahead, rotation) &&
                map_.cameras.setPosition(map_.stream_preview_camera, ahead.position) &&
                map_.cameras.setRotation(map_.stream_preview_camera, rotation) && map_.cameras.basis(map_.stream_preview_camera, &basis);
            if (stream_preview_ready) {
                stream_preview = frame_state.vp;
                stream_preview.eye = ahead.position;
                stream_preview.draw_distance = std::min(cfg.draw_distance, cfg.lod1_distance);
                stream_preview.frustum.buildBasis(ahead.position, basis.forward, basis.right, basis.up,
                    ahead.fov, 400.0f/240.0f, map_.rset.znear, stream_preview.draw_distance);
                const int future_part = currentPart(map_.world, ahead.position, world_maps::is(cfg.map,world_maps::Asylum));
                if (future_part >= 0) {
                    stream_preview.use_draw_groups = use_groups;
                    memcpy(stream_preview.draw_groups, map_.coll.parts[future_part].display_groups,
                           sizeof(stream_preview.draw_groups));
                }
            }
            stream_preview_cut = cut;
            stream_preview_refresh = clock + .1f;
        }
    } else stream_preview_ready = false;
    const float visibility_ms = msSince(visibility_start);
    // --- streaming ------------------------------------------------------------------------
    map_.scfg.visibility = &frame_state.vp;
    map_.scfg.prefetch_visibility = stream_preview_ready ? &stream_preview : nullptr;
    map_.scene.updateStreaming(frame_state.eye, map_.scfg, &map_.sstats, ticks, kTicksPerMs);
    map_.scfg.visibility = nullptr;
    map_.scfg.prefetch_visibility = nullptr;

    // --- scene preparation ----------------------------------------------------------------
    frame_state.t0 = ticks();
    map_.scene.buildDrawList(frame_state.vp, &map_.dl);
    if(cfg.combat_log && streaming_witnesses<16 && frame%120u==0) {
        ++streaming_witnesses;
        logf("stream coverage frame=%lu needed=%lu resident=%lu required_bytes=%llu budget_bytes=%lu budget_blocks=%lu pending_visible_read=%u draws=%lu geometry_bytes=%lu",
            (unsigned long)frame,(unsigned long)map_.sstats.visible_cells,(unsigned long)map_.sstats.resident_visible_cells,
            (unsigned long long)map_.sstats.visible_coverage_bytes,(unsigned long)map_.scfg.geometry_budget,
            (unsigned long)map_.sstats.visible_budget_blocks,unsigned(map_.sstats.visible_read_pending),
            (unsigned long)map_.dl.count,(unsigned long)map_.scene.geometryBytes());
    }
    if(map_.dl.detail_fallback_chunks) {
        ++detail_fallback_frames;
        detail_fallback_peak=std::max(detail_fallback_peak,map_.dl.detail_fallback_chunks);
        if(frame%120u==0u)
            logf("renderer detail fallback: frame=%lu chunks=%lu nearest=%.2f loaded=%lu/%lu bytes=%lu loading=%u",
                 (unsigned long)frame,(unsigned long)map_.dl.detail_fallback_chunks,map_.dl.nearest_detail_fallback,
                 (unsigned long)map_.sstats.loaded_blobs[0],(unsigned long)map_.sstats.loaded_blobs[1],
                 (unsigned long)map_.sstats.geometry_bytes,unsigned(map_.sstats.loading));
    }
    if (world_maps::is(cfg.map,world_maps::Asylum)) filterAsylumSceneObjects(map_.scene.data(), persistent_.progression, &map_.dl);
    map_.crow_transfer.filterWorldDraws(map_.scene.data(),&map_.dl);
    if(map_.actors.world.valid(map_.actors.source_shortcut_ladder)) {
        const auto& scene=map_.scene.data();uint32_t out=0;
        for(uint32_t i=0;i<map_.dl.count;++i){const auto item=map_.dl.items[i];
            if(item.chunk<scene.chunk_count){const auto part=scene.chunks[item.chunk].part;
                if(part<scene.part_count && scene.parts[part].kind==dsf::kPartObject && scene.parts[part].entity_id==1011149 && !std::strcmp(scene.parts[part].name,"o1208"))continue;}
            map_.dl.items[out++]=item;
        }
        map_.dl.count=out;
    }
    if (diagnostic_mode) {
        CharView char_view;
        char_view.eye = frame_state.vp.eye;
        char_view.frustum = frame_state.vp.frustum;
        char_view.draw_distance = frame_state.vp.draw_distance;
        char_view.px_per_unit = cfg.anim_lod ? 120.0f / std::tan(cfg.fov * float(M_PI) / 360.0f) : 1e9f;
        char_view.use_draw_groups = frame_state.vp.use_draw_groups;
        memcpy(char_view.draw_groups, frame_state.vp.draw_groups, sizeof(char_view.draw_groups));
        map_.actors.world.updateVisibility(char_view);
        // Normal actor updates are suspended during REMO. Evaluate retained map props at
        // their existing animation time so their closed poses have valid skin palettes.
        map_.actors.anim.evaluate();
    }
    frame_state.cull_ms= msSince(frame_state.t0) + visibility_ms;
    frame_state.t0 = ticks();
}
}
