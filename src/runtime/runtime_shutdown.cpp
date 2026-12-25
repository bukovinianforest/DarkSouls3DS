#include "game_runtime.h"
#include "app/linear_phase_log.h"
#include "save_shutdown.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::flushBurgWorldTrace() {
    auto& owner=development_.burg_world_trace;if(!owner)return;const auto& trace=*owner;
    logf("Burg world trace tail retained=%u overwritten=%u bytes=%u contact_semantics=read-only-next-displacement-probe",trace.count(),trace.total-trace.count(),unsigned(sizeof(BurgWorldTrace)));
    const auto name=[&](bool hit,uint16_t part){return hit&&part<map_.coll.part_count?map_.coll.parts[part].name:"none";};
    for(unsigned i=0;i<trace.count();++i) {
        const auto& t=trace.at(i);
        logf("Burg world trace frame=%lu step=%llu steps=%d ms=%.5f waypoint=%u before=(%.7f %.7f %.7f) after=(%.7f %.7f %.7f) direction=(%.5f %.5f %.5f) yaw=%.5f grounded=%u HP=%.4f SP=%.4f HID=%lx/%lx/%lx ground=%u/%.7f/%lu/%s/%u/%u sweep=%u/%lu/%s normal=(%.6f %.6f %.6f) penetrating=%u nav=%d",
            (unsigned long)t.frame,(unsigned long long)t.step,t.steps,t.ms,t.waypoint,t.before.x,t.before.y,t.before.z,t.after.x,t.after.y,t.after.z,
            t.direction.x,t.direction.y,t.direction.z,t.yaw,unsigned(t.grounded),t.hp,t.sp,(unsigned long)t.down,(unsigned long)t.held,(unsigned long)t.up,
            unsigned(t.ground_hit),t.ground_y,(unsigned long)t.ground.triangle,name(t.ground_hit,t.ground.part),unsigned(t.ground.material),unsigned(t.ground.flags),
            unsigned(t.sweep_hit),(unsigned long)t.sweep.triangle,name(t.sweep_hit,t.sweep.part),t.normal.x,t.normal.y,t.normal.z,unsigned(t.penetrating),t.nav);
    }
    owner.reset();
}
void GameRuntime::shutdown(bool final) {
    if (shutting_down_) return;
    shutting_down_ = true;
    logLinearPhase(LinearPhase::Teardown,cfg.map,true);
    if(player.cancelClimb())logf("ladder owner released before map unload; state=%u clip=%lu sliding=%u",
        unsigned(player.state()),(unsigned long)player.climbClipId(),unsigned(player.ladderSliding()));
    flushBurgWorldTrace();
    map_module_.get().shutdown(*this);
    if(final)persistent_.finite_audio.shutdown();
    else persistent_.finite_audio.detachMap();
    logf("finite audio detach: final=%u retained_death=%u joined=%u result=%ld",unsigned(final),
         unsigned(persistent_.finite_audio.deathPlaying()),unsigned(persistent_.finite_audio.streamer.workerJoined()),
         (long)persistent_.finite_audio.streamer.lastJoinResult());
    if (!initialized_ || !activated_) {
        if (final) persistent_.save_worker.stop();
        game_trace.stop();
        ui.clearDialogue();ui.setLevelUp({}); map_.shutdown();
        return;
    }
    // --- shutdown (reverse order of ownership) -------------------------------------------------
    // A safe-exit input or autoexit can break before the next frame's deferred-event flush.
    // Hand the last combat/lock records to the accepted async writer before draining it.
    lock_log.flush();
    combat_log.flush();
    // End audible/active intervals before screenshots, durable save join and log drain.
    // No gameplay is running here; repeated map teardown stops remain idempotent.
    map_.boss_music.shutdown();
    map_.sound_places.shutdown();
    map_.amb.shutdown();
    if (screenshot_saved && app.log().admitSnapshotPair()) {
        char top_path[192], bottom_path[192];
        snprintf(top_path, sizeof(top_path), "%s/screenshot_top.ppm", cfg.log_dir);
        snprintf(bottom_path, sizeof(bottom_path), "%s/screenshot_bottom.ppm", cfg.log_dir);
        const bool top_ok = writeSnapshotPpm(top_path, screenshot.top, screenshot.top_width,
                                              screenshot.top_height, screenshot.top_format);
        const bool bottom_ok = writeSnapshotPpm(bottom_path, screenshot.bottom, screenshot.bottom_width,
                                                 screenshot.bottom_height, screenshot.bottom_format);
        logf("screenshot files: top=%s bottom=%s (written after gameplay loop)",
             top_ok ? "saved" : "failed", bottom_ok ? "saved" : "failed");
    }
    releaseSnapshotScreens(&screenshot);
    saveProgression(true);
    const auto save_result = final ? finishSave(persistent_.progression_save_enabled,
        persistent_.save_worker,persistent_.save_data,persistent_.progression.revision(),[]() {
            return aptMainLoop();
        }) : SaveShutdownResult{false,!persistent_.progression_save_enabled};
    if (final) logf("progression save shutdown: joined=%u final=%s revision=%lu failures=%lu stage=%s errno=%d",
         unsigned(save_result.joined),!persistent_.progression_save_enabled ? "disabled" :
             save_result.stored ? "stored" : save_result.joined ? "FAILED" : "INCOMPLETE",
         (unsigned long)persistent_.progression.revision(),(unsigned long)persistent_.save_worker.failures(),
         AsylumSaveCodec::stageName(persistent_.save_worker.lastStage()),persistent_.save_worker.lastError());
    logf("exit after %lu frames; failed blobs %lu (last error: %s), failed textures %lu, geometry alloc failures %lu",
         (unsigned long)frame, (unsigned long)map_.sstats.failed_blobs, loadErrorString(map_.scene.lastBlobError()),
         (unsigned long)renderer.textures().failedCount(), (unsigned long)renderer.geometryAllocFailures());
    const auto& allocation_trace=renderer.geometryFailures();
    logf("geometry allocation trace: retained=%lu overwritten=%lu classes=%lu classes_overflow=%lu",
        (unsigned long)allocation_trace.count(),(unsigned long)allocation_trace.overwritten(),
        (unsigned long)allocation_trace.classesCount(),(unsigned long)allocation_trace.classOverflow());
    for(uint32_t i=0;i<allocation_trace.count();++i) {
        const auto& e=allocation_trace.at(i);
        logf("geometry allocation failure: sequence=%lu renderer_frame=%lu request=%lu linear_free=%lu heap=%lu arena_free=%lu resident=%lu deferred=%lu allocator=linearMemAlign16 cell=%lu lod=%ld largest16=%lu complete=%u",
            (unsigned long)e.sequence,(unsigned long)e.frame,(unsigned long)e.requested,(unsigned long)e.linear_free,
            (unsigned long)e.heap_used,(unsigned long)e.arena_free,(unsigned long)e.resident,(unsigned long)e.deferred,
            (unsigned long)e.cell,(long)e.lod,(unsigned long)e.largest,unsigned(e.complete));
    }
    for(uint32_t i=0;i<allocation_trace.classesCount();++i){const auto& c=allocation_trace.failureClass(i);const auto& e=c.first;const auto& last=c.last;
        logf("geometry failure class: cell=%lu lod=%ld count=%lu first_frame=%lu last_frame=%lu request=%lu free=%lu largest16=%lu complete=%u heap=%lu arena_free=%lu last_free=%lu last_largest16=%lu last_complete=%u",
            (unsigned long)e.cell,(long)e.lod,(unsigned long)c.count,(unsigned long)e.frame,(unsigned long)last.frame,
            (unsigned long)e.requested,(unsigned long)e.linear_free,(unsigned long)e.largest,unsigned(e.complete),
            (unsigned long)e.heap_used,(unsigned long)e.arena_free,(unsigned long)last.linear_free,(unsigned long)last.largest,unsigned(last.complete));}
    logf("renderer detail fallback summary: frames=%lu peak_chunks=%lu (visible requested LOD0 with only LOD1 resident)",
         (unsigned long)detail_fallback_frames,(unsigned long)detail_fallback_peak);
    if (cfg.log_bench > 0)
        logf("log bench: %lu lines in %lu calls, main thread %.1f ms in logf (%.3f ms per line), slowest call %.1f ms",
             (unsigned long)log_bench.lines, (unsigned long)log_bench.calls, log_bench.total_ms,
             log_bench.lines ? log_bench.total_ms / float(log_bench.lines) : 0.0f, log_bench.max_ms);
    if (bench.out) fclose(bench.out);
    game_trace.stop();
    map_.lifecycle_.quiesce(map_);
    if (renderer.fastSubmit()) {
        const Renderer::FastSubmitStats& fss = renderer.fastSubmitStats();
        logf("fast submit%s: draws=%llu shortcut=%llu checked_passes=%lu checked_words=%llu mismatched_passes=%lu "
             "first_bad pass=%lu draw=%lu word=%lu citro3d=0x%08lx shortcut=0x%08lx state_mismatched_passes=%lu "
             "first_state pass=%lu offset=0x%lx", " summary",
             (unsigned long long)fss.draws, (unsigned long long)fss.fast_draws,
             (unsigned long)fss.checked_passes, (unsigned long long)fss.checked_words, (unsigned long)fss.mismatched_passes,
             (unsigned long)fss.first_bad_pass, (unsigned long)fss.first_bad_draw, (unsigned long)fss.first_bad_word,
             (unsigned long)fss.first_bad_value[0], (unsigned long)fss.first_bad_value[1],
             (unsigned long)fss.state_mismatched_passes, (unsigned long)fss.first_state_pass,
             (unsigned long)fss.first_state_offset);
    }
    if (ui_ready) {
        const ds::ui::UiStats& us = ui.stats();
        const ds::ui::UiRenderStats& urs = ui_renderer.stats();
        logf("UI summary: updates=%lu lower_builds=%lu upper_builds=%lu touches=%lu ignored=%lu actions_drop=%lu "
             "lower_draws=%lu lower_skips=%lu overflow=%lu alloc=%lu/%lu linear=%lu KiB vram=%lu KiB "
             "last_render_cpu_ms upper=%.3f lower=%.3f",
             (unsigned long)us.updates, (unsigned long)us.lower_builds, (unsigned long)us.upper_builds,
             (unsigned long)us.touches, (unsigned long)us.touches_ignored, (unsigned long)us.actions_dropped,
             (unsigned long)urs.lower_renders, (unsigned long)urs.lower_skipped, (unsigned long)us.overflows,
             (unsigned long)us.allocations, (unsigned long)us.allocated_bytes,
             (unsigned long)(urs.linear_bytes / 1024), (unsigned long)(urs.vram_bytes / 1024),
             urs.upper_submit_ms, urs.lower_submit_ms);
        if (ui.originalStyle())
            logf("UI original style: %s, skin pages %lu (linear %lu KiB, uploads %lu), last batches upper=%lu "
                 "lower=%lu, last quads upper=%lu lower=%lu", cfg.ui_style, (unsigned long)urs.skin_pages,
                 (unsigned long)(urs.skin_linear_bytes / 1024), (unsigned long)urs.skin_uploads,
                 (unsigned long)urs.upper_batches, (unsigned long)urs.lower_batches, (unsigned long)urs.upper_quads,
                 (unsigned long)urs.lower_quads);
    }
    if (cfg.demo_api)
        logf("api demo: steps 0x%03lx, %lu paths, %.1f m walked, %lu frames in the camera view",
             (unsigned long)map_.actors.api_demo.stepsDone(), (unsigned long)map_.actors.api_demo.paths(), map_.actors.api_demo.walked(),
             (unsigned long)map_.actors.api_demo.visibleFrames());
    if (map_.actors.nav_demo.active()) {
        const auto& ns = map_.actors.nav_demo.stats();
        logf("navigation demo: %lu paths planned (%lu failed), %lu arrived, %lu blocked, %.1f m walked, last %s",
             (unsigned long)ns.planned, (unsigned long)ns.failed, (unsigned long)ns.arrived, (unsigned long)ns.blocked,
             ns.walked, navStatusString(ns.last));
    }
    if (map_.audio.initialized()) {
        const AudioStats& as = map_.audio.stats();
        logf("sound: %lu played, %lu missing, %lu culled, %lu stolen", (unsigned long)as.played, (unsigned long)as.missing,
             (unsigned long)as.culled, (unsigned long)as.stolen);
        if (map_.sound_backend.cache().active()) {
            const auto& cs = map_.sound_backend.cache().stats();
            const auto rs = map_.sound_backend.readStats();
            logf("sound samples: reads=%lu failed=%lu evicted=%lu refused=%lu held=%lu KiB; waited=%lu late=%lu; read max %.1f ms, mean %.1f ms",
                 (unsigned long)cs.reads, (unsigned long)cs.failed, (unsigned long)cs.evicted, (unsigned long)cs.refused,
                 (unsigned long)(cs.bytes / 1024), (unsigned long)as.waited, (unsigned long)as.late, rs.max_ms,
                 rs.reads ? rs.total_ms / float(rs.reads) : 0.f);
        }
        logf("sound cues: tae128=%lu tae129=%lu tae130=%lu dummy_resolved=%lu origin_fallback=%lu queue_dropped=%lu",
             (unsigned long)map_.actors.sound_cues[0],(unsigned long)map_.actors.sound_cues[1],(unsigned long)map_.actors.sound_cues[2],
             (unsigned long)map_.actors.sound_dummy_resolved,(unsigned long)map_.actors.sound_dummy_fallback,
             (unsigned long)map_.actors.sound_queue_dropped);
        logf("sound visit filter: absent_actor_cues_suppressed=%lu",
             (unsigned long)map_.actors.sound_absent_suppressed);
        for (uint32_t k = 0; k < map_.actors.missing_sound_kinds; ++k) {
            const MissingSound& m = map_.actors.missing_sounds[k];
            logf("sound missing summary: type=%u id=%lu material=%u count=%lu first_emitter=%s first_clip=%lu",
                 unsigned(m.type), (unsigned long)m.id, unsigned(m.material), (unsigned long)m.count,
                 m.emitter ? m.emitter : "unknown", (unsigned long)m.clip);
        }
        if (map_.actors.missing_sound_overflow)
            logf("sound missing summary: untracked=%lu (16 distinct keys retained)",
                 (unsigned long)map_.actors.missing_sound_overflow);
    }
    logf("combat: %lu hits, %lu kills", (unsigned long)map_.actors.hits, (unsigned long)map_.actors.kills);
    logf("combat contacts: melee_world_blocked=%lu invalid=%lu",(unsigned long)map_.actors.melee_occluded,(unsigned long)map_.actors.melee_invalid);
    auto omitted=[](uint32_t count,uint32_t capacity){return count>capacity?count-capacity:0u;};
    logf("moveset trace summary source_volumes=%lu omitted_volumes=%lu admissions=%lu omitted_admissions=%lu player_contacts=%lu omitted_contacts=%lu fixed_records=%lu omitted_fixed=%lu",
        (unsigned long)map_.actors.moveset_volume_records,(unsigned long)omitted(map_.actors.moveset_volume_records,128),
        (unsigned long)map_.actors.moveset_admission_records,(unsigned long)omitted(map_.actors.moveset_admission_records,96),
        (unsigned long)map_.actors.moveset_contact_records,(unsigned long)omitted(map_.actors.moveset_contact_records,96),
        (unsigned long)development_.moveset_trace_records,(unsigned long)omitted(development_.moveset_trace_records,512));
    logf("projectile blasts: detonations=%lu occluded_contacts=%lu",
         (unsigned long)map_.actors.projectiles.detonations(),(unsigned long)map_.actors.projectiles.occludedBlastContacts());
    logf("projectiles: spawned=%lu world_hits=%lu body_hits=%lu rejected=%lu active=%u suppressed_contacts=%lu invalid_hit_batches=%lu combat_events_dropped=%lu",
         (unsigned long)map_.actors.projectiles.spawned(),(unsigned long)map_.actors.projectiles.worldHits(),
         (unsigned long)map_.actors.projectiles.bodyHits(),(unsigned long)map_.actors.projectiles.rejected(),map_.actors.projectiles.activeCount(),
         (unsigned long)map_.actors.projectiles.suppressedContacts(),(unsigned long)map_.actors.projectiles.invalidHitBatches(),
         (unsigned long)map_.actors.combat.dropped());
    uint32_t ai_attacks = 0, ai_hits = 0, ai_blocks = 0, ai_guard_breaks = 0;
    float ai_damage = 0.0f;
    for (int n = 0; n < map_.actors.enemy_ai_count; n++) {
        const EnemyAiRuntime& ai = map_.actors.enemy_ai[n];
        const int actor = ai.actor;
        const int32_t entity = actor >= 0 && actor < map_.actors.actor_count ? map_.actors.actors[actor].entity_id : -1;
        logf("AI summary entity=%ld state=%s nav=%lu failed=%lu canceled=%lu attacks=%lu player_hits=%lu blocks=%lu guard_breaks=%lu damage=%.1f",
             (long)entity, hollowAiStateName(ai.controller.state()), (unsigned long)ai.nav_requests,
             (unsigned long)ai.nav_failures, (unsigned long)ai.path_cancels,
             (unsigned long)ai.attack_starts, (unsigned long)ai.player_hits,
             (unsigned long)ai.player_blocks, (unsigned long)ai.player_guard_breaks, ai.player_damage);
        if(ai.goal_retry_skips)
            logf("AI goal cache entity=%ld identical_invalid_queries_skipped=%lu",(long)entity,
                 (unsigned long)ai.goal_retry_skips);
        ai_attacks += ai.attack_starts;
        ai_hits += ai.player_hits;
        ai_blocks += ai.player_blocks;
        ai_guard_breaks += ai.player_guard_breaks;
        ai_damage += ai.player_damage;
    }
    logf("attack source summary: AI starts=%lu hits=%lu blocks=%lu guard_breaks=%lu damage=%.1f; legacy starts=%lu hits=%lu blocks=%lu guard_breaks=%lu damage=%.1f",
         (unsigned long)ai_attacks, (unsigned long)ai_hits, (unsigned long)ai_blocks,
         (unsigned long)ai_guard_breaks, ai_damage, (unsigned long)map_.actors.legacy_attack_starts,
         (unsigned long)map_.actors.legacy_player_hits, (unsigned long)map_.actors.legacy_player_blocks,
         (unsigned long)map_.actors.legacy_player_guard_breaks, map_.actors.legacy_player_damage);
    if (map_.amb.initialized()) {
        logf("ambience: %lu stream starts, %lu blocks read (worker thread, slowest %.1f ms), %lu read failures",
             (unsigned long)map_.amb.starts(), (unsigned long)map_.streamer.readBlocks(), map_.streamer.maxReadMs(),
             (unsigned long)map_.streamer.readFailures());
        const StreamReadStats rs = map_.streamer.readStats();
        auto mean = [&rs](int k) { return rs.count[k] ? rs.total_ms[k] / float(rs.count[k]) : 0.0f; };
        logf("ambience reads: %lu underruns (starved %.0f ms); alone %lu (max %.1f ms, mean %.1f), during log writes "
             "%lu (max %.1f ms, mean %.1f), during geometry reads %lu (max %.1f ms, mean %.1f); %lu over 100 ms, %lu "
             "over 250 ms",
             (unsigned long)map_.streamer.underruns(), map_.streamer.starvedMs(), (unsigned long)rs.count[0], rs.max_ms[0],
             mean(0), (unsigned long)rs.count[1], rs.max_ms[1], mean(1), (unsigned long)rs.count[2], rs.max_ms[2],
             mean(2), (unsigned long)rs.over_100ms, (unsigned long)rs.over_250ms);
    }
    if (map_.async) {
        const ThreadedBlobReader::ReadStats gs = map_.reader.readStats();
        const uint32_t alone = gs.reads - gs.with_writer;
        logf("geometry reads: %lu (max %.1f ms), alone %lu (mean %.1f ms), during log writes %lu (max %.1f ms, mean %.1f)",
             (unsigned long)gs.reads, gs.max_ms, (unsigned long)alone,
             alone ? (gs.total_ms - gs.total_with_writer_ms) / float(alone) : 0.0f, (unsigned long)gs.with_writer,
             gs.max_with_writer_ms, gs.with_writer ? gs.total_with_writer_ms / float(gs.with_writer) : 0.0f);
        const ThreadedBlobReader::FileStats files = map_.reader.fileStats();
        const TextureCache::LoadStats& loads = renderer.textures().loadStats();
        logf("texture loads: background=%lu direct=%lu; reader files=%lu failed=%lu max %.1f ms total %.0f ms; "
             "main-thread import max %.1f ms total %.0f ms",
             (unsigned long)loads.background, (unsigned long)loads.direct, (unsigned long)files.reads,
             (unsigned long)files.failed, files.max_ms, files.total_ms, loads.import_max_ms, loads.import_total_ms);
    }
    if (map_.actors.original_ai.records())
        logf("original AI garbage: source calls=%lu full collections=%lu budget %lu KiB (ai_garbage_kb=%d), lua %lu KiB",
             (unsigned long)map_.actors.original_ai.sourceCalls(), (unsigned long)map_.actors.original_ai.collections(),
             (unsigned long)(map_.actors.original_ai.garbageBudget() / 1024), cfg.ai_garbage_kb,
             (unsigned long)(map_.actors.original_ai.memoryBytes() / 1024));
    logf("source music %s: starts=%lu stops=%lu failures=%lu blocks=%lu read_failures=%lu underruns=%lu",cfg.map,
         (unsigned long)map_.boss_music.starts(), (unsigned long)map_.boss_music.stops(), (unsigned long)map_.boss_music.failures(),
         (unsigned long)map_.music_streamer.readBlocks(), (unsigned long)map_.music_streamer.readFailures(),
         (unsigned long)map_.music_streamer.underruns());
    logf("Firelink voices: starts=%lu stops=%lu finished=%lu failures=%lu missing=%lu blocks=%lu read_failures=%lu",
         (unsigned long)persistent_.finite_audio.starts(),(unsigned long)persistent_.finite_audio.stops(),
         (unsigned long)persistent_.finite_audio.finished(),(unsigned long)persistent_.finite_audio.failures(),
         (unsigned long)persistent_.finite_audio.missing(),(unsigned long)persistent_.finite_audio.streamer.readBlocks(),
         (unsigned long)persistent_.finite_audio.streamer.readFailures());
    for(unsigned i=0;i<3;++i) {
        const auto& stream=i==2?persistent_.finite_audio.streamer:i?map_.music_streamer:map_.streamer;
        const char* label=i==2?"voice":i?"music":"ambience";
        const auto evidence=stream.playbackStats();
        logf("audio cache %s: failures=%lu last_result=%ld",label,
             (unsigned long)stream.cacheFailures(),(long)stream.lastCacheError());
        logf("audio depletion tail %s: total=%lu capacity=%u (bounded main-thread observations)",
             label,(unsigned long)stream.underruns(),Ndsp3dsStreamer::kDepletionEvents);
        for(unsigned j=0;j<Ndsp3dsStreamer::kDepletionEvents;++j) {
            Ndsp3dsStreamer::DepletionEvent e;if(!stream.depletionEvent(j,&e))continue;
            logf("audio depletion interval %s: serial=%lu slot=%lu requested_stream=%lu start_ms=%lu end_ms=%lu "
                 "end_reason=%lu dsp_playing=%u sample_pos=%lu",label,(unsigned long)e.serial,
                 (unsigned long)e.slot,(unsigned long)e.requested_stream,(unsigned long)e.start_ms,(unsigned long)e.end_ms,
                 (unsigned long)e.end_reason,unsigned(e.dsp_playing),(unsigned long)e.sample_pos);
        }
        logf("audio depletion %s: observations=%lu dsp_not_playing=%lu dsp_still_playing=%lu submissions=%lu "
             "startup_max_ms=%.3f submit_gap_max_ms=%.3f active_starved_ms=%.3f (not audible duration)",
             label,(unsigned long)stream.underruns(),(unsigned long)evidence.depleted_not_playing,
             (unsigned long)evidence.depleted_still_playing,(unsigned long)evidence.submitted,evidence.startup_max_ms,
             evidence.refill_gap_max_ms,stream.starvedMs());
    }
    ui.clearDialogue();ui.setLevelUp({});
    map_.shutdown();
    logf(final ? "clean shutdown" : "map session unloaded");
}
}
