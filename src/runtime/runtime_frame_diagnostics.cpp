#include "game_runtime.h"
#include "app/linear_phase_log.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::finishFrame(Frame& frame_state) {
    // Bounded read-only coverage witness; no debug state or per-frame allocation.
    if(map_.scene.data().context_count && frame<1800 && (frame<2 || frame%120==0)) {
        unsigned adjacent=0;
        for(uint32_t i=0;i<map_.dl.count;++i)
            adjacent+=map_.scene.chunkContext(map_.dl.items[i].chunk,map_.dl.display_groups,map_.dl.use_draw_groups)>=0;
        const Vec3 feet=player.position(),focus=follow.focus();
        logf("visual coverage: map=%s frame=%lu zone=%s eye=%.5f,%.5f,%.5f focus=%.5f,%.5f,%.5f feet=%.5f,%.5f,%.5f ready=%u required=%lu adjacent_draws=%u missing=%lu geometry=%lu textures=%lu linear_free=%lu",
            cfg.map,(unsigned long)frame,frame_state.part>=0?map_.coll.parts[frame_state.part].name:"UNKNOWN",
            frame_state.eye.x,frame_state.eye.y,frame_state.eye.z,focus.x,focus.y,focus.z,feet.x,feet.y,feet.z,
            unsigned(map_.scene.requiredCoverageReady()),(unsigned long)map_.scene.requiredCoverageBytes(),adjacent,
            (unsigned long)map_.dl.not_loaded,(unsigned long)map_.scene.geometryBytes(),
            (unsigned long)renderer.textures().residentBytes(),(unsigned long)linearSpaceFree());
    }
    // Pending texture imports (refused for linear memory): one bounded line per 300 frames.
    if(frame%300==0 && renderer.textures().refusedCount()) {
        const auto st=renderer.textures().importStats();
        logf("texture import pending: map=%s frame=%lu pending=%lu oldest_frames=%lu required_refs=%lu refusals_observed=%lu refusals_attempted=%lu retries=%lu recovered=%lu max_recovery_frames=%lu terminal=%lu",
            cfg.map,(unsigned long)frame,(unsigned long)st.pending,(unsigned long)st.oldest_pending,
            (unsigned long)map_.scene.requiredTexturesPending(),(unsigned long)st.refusals_observed,
            (unsigned long)st.refusals_attempted,(unsigned long)st.retries,(unsigned long)st.recovered,
            (unsigned long)st.max_recovery,(unsigned long)st.terminal);
    }
    // --- profiling ------------------------------------------------------------------------
    FrameSample fs{};
    fs.frame = frame;
    fs.frame_ms = frame_state.frame_ms;
    fs.update_ms = frame_state.update_ms;
    fs.stream_ms = map_.sstats.load_ms;
    fs.cull_ms = frame_state.cull_ms;
    fs.submit_ms = frame_state.submit_ms;
    fs.wait_ms = frame_state.wait_ms;
    fs.gpu_ms = C3D_GetDrawingTime();
    fs.cmdbuf = frame_state.cmdbuf;
    fs.draw_calls = rstats.draw_calls;
    fs.triangles = rstats.triangles;
    fs.vertices = rstats.vertices;
    fs.visible_chunks = map_.dl.visible_chunks;
    fs.loaded_cells = map_.sstats.loaded_blobs[0] + map_.sstats.loaded_blobs[1];
    fs.visible_cells = map_.sstats.visible_cells;
    fs.resident_cells = map_.sstats.resident_visible_cells;
    fs.coverage_kb = uint32_t(map_.sstats.visible_coverage_bytes / 1024);
    fs.budget_kb = map_.scfg.geometry_budget / 1024;
    fs.textures = renderer.textures().residentCount();
    fs.linear_free_kb = linearSpaceFree() / 1024;
    fs.vram_free_kb = vramSpaceFree() / 1024;
    fs.geometry_kb = renderer.geometryBytes() / 1024;
    fs.texture_kb = renderer.textures().residentBytes() / 1024;
    fs.flush_ms = last_flush_ms;
    fs.anim_ms = frame_state.anim_ms;
    fs.chars_visible = map_.actors.visible + (game_mode ? 1 : 0);
    fs.anim_sampled = map_.actors.anim.initialized() ? map_.actors.anim.stats().sampled : 0;
    fs.char_triangles = rstats.char_triangles;
    fs.overlay_ms = last_overlay_ms;
    Vec3 p = frame_state.eye;
    fs.x = p.x; fs.y = p.y; fs.z = p.z;
    fs.phase = bench.active ? uint32_t(bench.phase) : uint32_t(tour_.phase());
    fs.point = bench.active ? uint32_t(bench.point + 1) : tour_.number();
    if (renderer.fastSubmit() == 2 && frame % 300 == 0) {  // comparison mode: progress, rarely
        const Renderer::FastSubmitStats& fss = renderer.fastSubmitStats();
        logf("fast submit%s: draws=%llu shortcut=%llu checked_passes=%lu checked_words=%llu mismatched_passes=%lu "
             "first_bad pass=%lu draw=%lu word=%lu citro3d=0x%08lx shortcut=0x%08lx state_mismatched_passes=%lu "
             "first_state pass=%lu offset=0x%lx", " check",
             (unsigned long long)fss.draws, (unsigned long long)fss.fast_draws,
             (unsigned long)fss.checked_passes, (unsigned long long)fss.checked_words, (unsigned long)fss.mismatched_passes,
             (unsigned long)fss.first_bad_pass, (unsigned long)fss.first_bad_draw, (unsigned long)fss.first_bad_word,
             (unsigned long)fss.first_bad_value[0], (unsigned long)fss.first_bad_value[1],
             (unsigned long)fss.state_mismatched_passes, (unsigned long)fss.first_state_pass,
             (unsigned long)fss.first_state_offset);
    }
    if (app.log().open()) {
        fs.writer_queue_kb = float(app.log().queuedBytes()) / 1024.0f;
        fs.writer_fs_ms = app.log().fsCallAgeMs();
    }
    if (map_.amb.initialized()) fs.amb_read_ms = map_.streamer.readAgeMs();
    fs.ai_ms = frame_state.ai_ms;
    fs.boss_ms = frame_state.boss_ms;
    fs.character_ms = frame_state.character_ms;
    fs.combat_ms = frame_state.combat_ms;
    fs.audio_ms = frame_state.audio_ms;
    fs.ambience_ms = frame_state.ambience_ms;
    fs.ui_update_ms = frame_state.ui_update_ms;
    fs.ui_upper_ms = frame_state.ui_upper_ms;
    fs.ui_lower_ms = frame_state.ui_lower_ms;
    fs.ui_lower_drawn = frame_state.ui_lower_drawn;
    {
        const auto& brk = map_.breakables;
        fs.brk_broken = brk.on ? brk.broken : 0;
        fs.debris_piles = 0;
        fs.debris_pieces_awake = 0;  // pieces of piles not yet asleep
        if (brk.debris)
            for (uint32_t p = 0; p < DebrisPool::kPiles; ++p) {
                if (!brk.piles.active(int(p))) continue;
                ++fs.debris_piles;
                if (!brk.piles.sleeping(int(p))) fs.debris_pieces_awake += brk.piles.pieces(int(p));
            }
        fs.debris_ms = frame_state.debris_ms;
    }
    if (map_.actors.asylum_boss_spawned) {
        fs.boss_hp = map_.actors.asylum_boss_controller.hp();
        fs.boss_state = static_cast<uint32_t>(map_.actors.asylum_boss_controller.state());
        fs.boss_clip = map_.actors.asylum_boss.clipState().anim_id;
    }
    if(map_.actors.taurus_boss.active()) {
        fs.boss_hp=map_.actors.taurus_controller.hp();
        fs.boss_state=static_cast<uint32_t>(map_.actors.taurus_controller.state());
        fs.boss_clip=map_.actors.taurus_boss.clipState().anim_id;
    }
    if ((frame % 30) == 0) fs.heap_used_kb = uint32_t(mallinfo().uordblks / 1024);
    observePicaScale(fs);
    if((frame%300)==0){const auto s=observeLinearMemory();
        logf("linear sample: frame=%lu complete=%u free=%lu largest16=%lu live_bytes=%lu allocations=%lu errors=%lu",
            (unsigned long)frame,unsigned(s.complete),(unsigned long)s.free,(unsigned long)s.largest,
            (unsigned long)s.live_bytes,(unsigned long)s.live_allocations,(unsigned long)s.errors);
        if(frame==300)logLinearPhase(LinearPhase::Steady,cfg.map,true);}
    map_.prof.record(fs);
    GameplayFrame game_frame;
    game_frame.frame = frame;
    game_frame.frame_ms = frame_state.frame_ms;
    game_frame.controller_ms = frame_state.controller_ms;
    game_frame.camera_ms = frame_state.camera_ms;
    game_frame.collision_ms =
        float(double(legacy_collision.queryTicks() + api_collision.queryTicks() + camera_collision.queryTicks()) / kTicksPerMs);
    game_frame.animation_ms = frame_state.anim_ms;
    game_frame.steps = frame_state.simulation_steps;
    game_frame.dropped_ms = game_mode && !paused ? float(fixed_clock.droppedSeconds() * 1000.0) : 0;
    if (game_mode) {
        game_frame.camera_mode = follow.mode() == CameraMode::LockOn ? 1 : 0;
        game_frame.target = lock.target();
        game_frame.target_distance = lock.locked() ? lock.distance() : 0.0f;
        float want = player.yaw();  // where the camera turns to: behind the character, or towards the target
        const Vec3 d = lock.targetFeet() - player.position();
        if (lock.locked() && d.x * d.x + d.z * d.z > 1e-4f) want = std::atan2(-d.x, -d.z);
        game_frame.camera_yaw_diff = std::remainder(want - follow.orbitYaw(), 6.2831853f) * 57.29578f;
        game_frame.camera_distance = follow.collisionDistance();
        game_frame.camera_rays = paused ? 0 : follow.raysLastUpdate() + frame_state.lock_rays;
        game_frame.lock_loss = lockLossName(lock.lastLoss());
        game_frame.hit = map_.actors.last_hit;
        game_frame.attackers = map_.actors.npc_attacks.attackers();
    }
    // Read-only, bounded source support evidence; no controller/AI/flag mutation.
    // At most one footprint query per30 frames and1024 records per map. Keep
    // support at a bounded1Hz (30FPS) /0.67Hz (20FPS), including stationary
    // combat waits. No extra query: the same footprint was already probed here.
    if(game_mode && cfg.combat_log && cfg.log_dir[0] && frame%30==0 && support_reports_<1024) {
        const Vec3 feet=player.position();SurfaceHit support;
        const bool hit=gameplayCollision().groundSupport(feet+Vec3(0,.1f,0),.4f,player.settings().radius,&support);
        const int part=hit?support.part:-1;
        if(part!=support_observed_part_){support_observed_part_=part;support_part_samples_=0;}
        {
            ++support_part_samples_;++support_reports_;
            logf("player support frame=%lu feet=(%.7f %.7f %.7f) grounded=%u hit=%u part=%s Y=%.7f normal_y=%.7f sample=%u yaw=%.6f camera=%.6f HP=%.4f SP=%.4f",
                (unsigned long)frame,feet.x,feet.y,feet.z,unsigned(player.grounded()),unsigned(hit),
                part>=0 && uint32_t(part)<map_.coll.part_count?map_.coll.parts[part].name:"none",
                hit?support.point.y:0.f,hit?support.normal.y:0.f,support_reports_,player.yaw(),follow.orbitYaw(),player.health(),player.stamina());
        }
    }
    const uint64_t t_trace = ticks();
    if (game_mode) game_trace.record(game_frame, player, paused);
    const float trace_ms = msSince(t_trace);  // the gameplay CSV's own SD writes, counted in flush_ms
    // Exclude frames that absorbed a real SD write of the CSV buffer (row formatting is ~0.3 ms).
    if (bench.active && bench.phase == 2 && frame_state.frame_ms > 0 && fs.flush_ms < 5.0f) {
        bench.add(bench.cur, fs);
        bench.add(bench.total, fs);
    }
    last_flush_ms = map_.prof.maybeFlush(ticks, kTicksPerMs) + trace_ms;
    {
        uint64_t t_ov = ticks();
        if (frame_state.console_hud_active) {
            for (int k = 0; k < 2; k++) {
                int line = int((frame * 2 + uint32_t(k)) % kOverlayLines);
                printOverlayLine(line, map_.prof, map_.scene.data(), cfg, cam, map_.dl, map_.sstats, rstats, renderer, map_.coll, frame_state.part, frame_state.env, use_groups,
                                 fog, markers, entity_cursor >= 0 ? map_.scene.data().entities[entity_cursor].name : "start", bench,
                                 map_.actors, frame_state.anim_ms, game_mode ? &player : nullptr, game_frame, paused, avatar_ready);
            }
        }
        if (frame_state.console_hud_active && diagnostic_mode) {
            const Vec3 p = map_.cutscene_diagnostic.position();
            const float* mn = map_.scene.data().info->bounds_min;
            const float* mx = map_.scene.data().info->bounds_max;
            const bool in_bounds = p.x >= mn[0] && p.x <= mx[0] && p.y >= mn[1] && p.y <= mx[1] &&
                                   p.z >= mn[2] && p.z <= mx[2];
            if (map_.cutscene_diagnostic.sequenceActive() || map_.cutscene_diagnostic.sequenceTime() > 0.0f) {
                printf("\x1b[22;1HCut %04lu   local %6.2f / %6.2f s   total %6.2f / %6.2f s %s\x1b[K",
                       (unsigned long)map_.cutscene_diagnostic.trackId(), map_.cutscene_diagnostic.time(),
                       map_.cutscene_diagnostic.duration(), map_.cutscene_diagnostic.sequenceTime(),
                       map_.cutscene_diagnostic.sequenceDuration(), paused ? "PAUSED" : "PLAYING");
            } else {
                printf("\x1b[22;1HCut %04lu   local %6.2f / %6.2f s     %s\x1b[K",
                       (unsigned long)map_.cutscene_diagnostic.trackId(), map_.cutscene_diagnostic.time(),
                       map_.cutscene_diagnostic.duration(), paused ? "PAUSED" : "PLAYING");
            }
            printf("\x1b[23;1HCamera %7.2f %7.2f %7.2f  yaw %6.1f pitch %6.1f FOV %5.1f deg\x1b[K",
                   p.x, p.y, p.z, map_.cutscene_diagnostic.yaw() * 57.29578f,
                   map_.cutscene_diagnostic.pitch() * 57.29578f, map_.cutscene_diagnostic.fov() * 57.29578f);
            printf("\x1b[24;1HPosition hypothesis %u / 3   Orientation hypothesis %u / 4\x1b[K",
                   static_cast<unsigned>(map_.cutscene_diagnostic.positionHypothesis()),
                   static_cast<unsigned>(map_.cutscene_diagnostic.orientationHypothesis()));
            printf("\x1b[25;1HBounds %s   collision %s\x1b[K", in_bounds ? "inside" : "OUTSIDE",
                   frame_state.part >= 0 ? map_.coll.parts[frame_state.part].name : "no ground hit");
            if (map_.diagnostic_actor_ready) {
                CharTransform actor_xf{};
                map_.actors.world.getTransform(map_.remo_actor_handle, &actor_xf);
                printf("\x1b[26;1HREMO 1810105 %s/%s at %6.2f %6.2f %6.2f\x1b[K",
                       map_.actors.world.visible(map_.remo_actor_handle) ? "VISIBLE" : "hidden",
                       map_.actors.world.onScreen(map_.remo_actor_handle) ? "ON-SCREEN" : "CULLED",
                       actor_xf.position.x, actor_xf.position.y, actor_xf.position.z);
            }
        } else if (frame_state.console_hud_active && game_mode) {
            if (map_.actors.asylum_boss_controller.healthBarVisible() && map_.asylum_events.bossHudVisible()) {
                const float ratio = std::fmax(0.0f, std::fmin(1.0f, map_.actors.asylum_boss_controller.hp() /
                                                                      map_.actors.asylum_boss_controller.maxHp()));
                const int filled = int(ratio * 24.0f + 0.5f);
                printf("\x1b[18;1HAsylum Demon [");
                for (int k = 0; k < 24; ++k) putchar(k < filled ? '#' : '-');
                printf("] %3.0f/813 HP\x1b[K", map_.actors.asylum_boss_controller.hp());
            } else {
                printf("\x1b[18;1H\x1b[K");
            }
            const char* prompt = gameplayContextPrompt(map_.actors, player, persistent_.progression, map_.oscar_controller.awaitingChoice(),
                                                       map_.starting_treasure_pos);
            printf("\x1b[19;1H%-34s\x1b[K\n\x1b[20;1HInventory: %-24s\x1b[K",
                   prompt, persistent_.progression.has(kDungeonCellKey) ? "Dungeon Cell Key x1" : "(empty)");
        }
        if (frame_state.console_hud_active) last_overlay_ms = msSince(t_ov);
        else last_overlay_ms = 0.0f;
    }
    saveProgression(false);
    frame++;}
void GameRuntime::observePicaScale(FrameSample& fs) {
    const auto& ps=renderer.picaScale();
    if(!ps.configured)return;
    // Frames that must not steer the resolution: the first two seconds of a map, cutscene video and the
    // crow transfer, frames with streaming reads or CSV flushes (loading and I/O spikes). Steady CPU work
    // such as the console HUD overlay stays in: it is part of cpu_ms, which the controller compares with
    // the GPU time anyway (an Azahar Asylum run had the overlay at 3.3 ms on every frame, and excluding
    // it left dynamic resolution without a single sample).
    ds::picascale::FrameTiming t;
    t.frame_ms=fs.frame_ms;
    t.cpu_ms=fs.frame_ms>fs.wait_ms?fs.frame_ms-fs.wait_ms:0.0f;
    t.gpu_ms=fs.gpu_ms;
    t.representative=frame>=60 && !cinematicVideoFrame() && !map_.crow_transfer.active() &&
                     fs.stream_ms<4.0f && fs.flush_ms<2.0f;
    renderer.observePicaScale(t);
    fs.render_scale=ps.scale;
    fs.upscale_mode=ps.active?uint32_t(ps.mode):0u;
    fs.scale_changes=ps.scale_changes;
    fs.upscale_cpu_ms=ps.viewport.native()?0.0f:ps.last_present_cpu_ms;
    fs.drs_sample=t.representative?1u:0u;
    const uint32_t period=cfg.upscale.logFrames;
    if(period && frame%period==0) {
        const auto& d=renderer.dynamicResolution();
        logf("[PicaScale] frame=%lu mode=%s active=%u resolution=%ux%u render_scale=%.2f cpu_ms=%.2f gpu_ms=%.2f frame_ms=%.2f "
             "upscale_cpu_submit_ms=%.3f vram_used=%lu draw_calls=%lu scale_changes=%lu reason=%s bottleneck=%s "
             "gpu_median_ms=%.2f cpu_median_ms=%.2f drs_ignored=%lu drs_backoff=%lu presents=%lu native_frames=%lu "
             "tev_stages=%u sharpen_tone_fallbacks=%lu fallback_events=%lu cmdbuf=%.3f",
             (unsigned long)frame,ds::picascale::modeName(ps.mode),unsigned(ps.active),
             unsigned(ps.viewport.screenWidth()),unsigned(ps.viewport.screenHeight()),ps.scale,t.cpu_ms,t.gpu_ms,t.frame_ms,
             fs.upscale_cpu_ms,(unsigned long)ps.vram_bytes,(unsigned long)fs.draw_calls,(unsigned long)ps.scale_changes,
             ds::picascale::reasonName(ps.last_reason),ds::picascale::bottleneckName(ps.bottleneck),
             d.gpuMedian(),d.cpuMedian(),(unsigned long)d.ignoredFrames(),(unsigned long)d.backoff(),
             (unsigned long)ps.presents,(unsigned long)ps.native_frames,unsigned(ps.tev_stages),
             (unsigned long)ps.sharpen_tone_fallbacks,(unsigned long)ps.fallback_events,fs.cmdbuf);
    }
}
}
