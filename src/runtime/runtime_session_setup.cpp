#include "game_runtime.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::initializeSessionDiagnostics() {
    snprintf(gameplay_csv, sizeof(gameplay_csv), "%s/gameplay_%s.csv", cfg.log_dir, cfg.map);
    const auto startup_heap = mallinfo();
    logf("startup memory: draw list %lu B, profiler %lu B; normal used %lu KiB, arena free %lu KiB, "
         "capacity %lu KiB, linear free %lu KiB",
         (unsigned long)(sizeof(DrawItem) * map_.scene.data().batch_count), (unsigned long)(sizeof(FrameSample) * 600),
         (unsigned long)(startup_heap.uordblks / 1024), (unsigned long)(startup_heap.fordblks / 1024),
         (unsigned long)(envGetHeapSize() / 1024), (unsigned long)(linearSpaceFree() / 1024));
    draw_list_ready= Scene::allocDrawList(&map_.dl, map_.scene.data().batch_count);
    if(!draw_list_ready && world_maps::is(cfg.map,world_maps::Burg)) {
        // Confirmed normal-heap failure with the tenth NPC, while the accepted
        // view retained>5 MiB linear. This CPU-only bounded array needs no GPU
        // synchronization and keeps the same draw capacity/order/geometry.
        const auto capacity=map_.scene.data().batch_count;
        map_.dl.items=static_cast<DrawItem*>(linearAlloc(sizeof(DrawItem)*(capacity?capacity:1)));
        if(map_.dl.items) {
            map_.dl.capacity=capacity;map_.draw_list_linear=true;draw_list_ready=true;
            logf("Burg draw list: normal allocation failed; map-owned linear fallback=%lu B free=%lu",
                (unsigned long)(sizeof(DrawItem)*capacity),(unsigned long)linearSpaceFree());
        }
    }
    profiler_ready= draw_list_ready && map_.prof.init(600);
    if(draw_list_ready && !profiler_ready && world_maps::is(cfg.map,world_maps::Burg)) {
        map_.profiler_linear=static_cast<FrameSample*>(linearAlloc(sizeof(FrameSample)*600));
        profiler_ready=map_.prof.initExternal(map_.profiler_linear,600);
        logf("Burg profiler: normal allocation failed; map-owned linear ring=%lu B ready=%u free=%lu",
            (unsigned long)(sizeof(FrameSample)*600),unsigned(profiler_ready),(unsigned long)linearSpaceFree());
    }
    logf("startup buffers: draw list %s, profiler %s; normal used %lu KiB, arena free %lu KiB",
         draw_list_ready ? "ready" : "FAILED", !draw_list_ready ? "not attempted" : profiler_ready ? "ready" : "FAILED",
         (unsigned long)(mallinfo().uordblks / 1024), (unsigned long)(mallinfo().fordblks / 1024));
    if (!draw_list_ready || !profiler_ready) {
        fatalScreen(&renderer, true, cfg, draw_list_ready ? "Out of memory (profiler)." : "Out of memory (draw list).", "");
        return false;
    }

    use_groups= true; fog= true; markers= !game_mode && !playersFilm();
    opening_handoff= false;
    opening_handoff_elapsed= 0.0f;

    opening_handoff_from_fov= 1.0f;
    paused= false; pending_roll= false; b_tracking= false;
    // B: tap = evade, hold = run; pressed again within 0.35 s of a run = running jump (held on, the
    // run continues after landing)
    pending_jump= false; b_jump_press= false;
    b_held_time= 0; since_run_input= 1e9f;
     // one edge, admitted on the controller clock
    combat_stamina_spent=0; combat_stamina_regenerated=0;
    entity_cursor= -1;
    last_part= preload_part;

    last_invalid_draw_report=~0u;

    if (cfg.bench > 0) {
        bench.begin(bench_path);
        map_.prof.startCsv(csv_path);
        logf("benchmark: %.1f s per point, %lu points", cfg.bench, (unsigned long)map_.scene.data().entity_count + 1);
    } else if (cfg.csv) {
        map_.prof.startCsv(csv_path);
        if (cfg.game && avatar_ready && !game_trace.start(gameplay_csv)) logf("gameplay CSV could not be opened");
    }
    if (cfg.dev_tour > 0 && cfg.bench <= 0 && game_mode) {
        char path[192];
        snprintf(path, sizeof(path), "%s/maps/%s/tour.txt", cfg.data_root, cfg.map);
        logf("map tour: %s points=%lu seconds=%.1f", tour_.load(path, cfg.dev_tour) ? "ready" : "no points",
             (unsigned long)tour_.count(), cfg.dev_tour);
    }
    // Logging benchmark (log_bench=N): the main thread's time spent in logf, reported at exit.

    last_flush_ms= 0; last_overlay_ms= 0;

    frame_start= ticks(); run_start= ticks();
    screenshot_attempted= false; screenshot_saved= false;

    frame= 0;
    detail_fallback_frames= 0; detail_fallback_peak= 0;
    development_.ai_autoplay_time= 0.0f; development_.ai_autoplay_attack= 0.0f;
    development_.ai_autoplay_phase= -1;

    development_.recovery_test_started=false;
    development_.recovery_test_log_time=0;

    development_.route_resume_started=false;
    development_.route_resume_log_time=0;
    // dev_route_autoplay: test-only closed-loop input for the boss-arena console segment. It steers the
    // stick toward fixed runtime XZ waypoints and presses A where the normal prompts appear (front gate,
    // bonfire 1811961). It never sets flags or items; the events fire from the player's position.

    // The bonfire room door is the gap at z 25.5 between the pillars at x 30-30.5 (collision probe).

    development_.route_phase= cfg.dev_route_resume ? 5 : 0; development_.route_waypoint= 0;
    development_.route_time= 0.0f; development_.route_phase_time= 0.0f; development_.route_a_cooldown= 0.0f; development_.route_log_time= 0.0f;
    development_.route_was_dead= false; development_.route_press_a= false;
    // Source NVM route from the east bonfire after 11810312. Two NVM corners in h0007B1/h0008B1
    // enter solid railings for a 0.32 m player capsule; the neighboring x=39 lane was checked
    // against the original collision and preserves the same walk-only route.

    development_.bonfire_ball_waypoint= 0;
    development_.bonfire_ball_time= 0.0f; development_.bonfire_ball_log_time= 0.0f; development_.bonfire_ball_a_cooldown= 0.0f;
    development_.bonfire_ball_done= false;

    development_.ball_oscar_waypoint= 0;
    development_.ball_oscar_time= 0.0f; development_.ball_oscar_log_time= 0.0f;
    development_.ball_oscar_done= false;
    // Source-map navmesh path from the isolated Oscar start to the near side of door 1811106.
    // These waypoints drive only diagnostic stick input; they do not open a path or alter flags.

    development_.oscar_f2_waypoint= 0;
    development_.oscar_f2_time= 0.0f; development_.oscar_f2_log_time= 0.0f; development_.oscar_f2_a_cooldown= 0.0f;
    development_.oscar_f2_done= false;

    development_.fog_waypoint= 0;
    development_.fog_route_time= 0.0f; development_.fog_route_log_time= 0.0f; development_.fog_a_cooldown= 0.0f;
    development_.fog_route_done= false;
    development_.boss_combat_time= 0.0f; development_.boss_combat_log_time= 0.0f; development_.boss_combat_attack_cooldown= 0.0f;
    development_.boss_combat_done= false;
    if (cfg.dev_route_autoplay)
        logf("dev route autoplay enabled: %s; input through normal stick/A paths",
             cfg.dev_route_resume ? "isolated checkpoint resume, normal save access" : "boss-arena segment from start=, no saves");
    // D-Pad up: lock onto the best target in view, again to release (TargetLock); the camera and the
    // player face it while locked

      // lock-on lines: written after the update timing, not inside camera_ms

    // Combat lines (hits on the player, its death, respawns): written after the update timing too.

    if(map_.actors.player_model>=0) {
        const auto& data=playerView(&map_.actors);
        CharacterController::ActionClip nest[3];
        const bool nest_ready=actionClip(data,7815,&nest[0]) && actionClip(data,7816,&nest[1]) &&
            actionClip(data,7817,&nest[2]) && map_.crow_nest.configure(nest);
        logf("crow nest source motions ready=%u; clips7815/7816/7817",unsigned(nest_ready));
        CharacterController::ActionClip reverse,seated,kindle,leave,enter;
        const int index=animationIndex(data,bonfire_source::kReverseClip);
        const int kindle_index=animationIndex(data,bonfire_source::kKindleClip);
        const int leave_index=animationIndex(data,bonfire_source::kLeaveClip);
        const bool ready=index>=0 && actionClip(data,bonfire_source::kReverseClip,&reverse) &&
            sourceActionWindows(data,unsigned(index),&reverse) &&
            actionClip(data,bonfire_source::kSeatedClip,&seated) &&
            kindle_index>=0 && actionClip(data,bonfire_source::kKindleClip,&kindle) &&
            sourceActionWindows(data,unsigned(kindle_index),&kindle) &&
            leave_index>=0 && actionClip(data,bonfire_source::kLeaveClip,&leave) &&
            sourceActionWindows(data,unsigned(leave_index),&leave) && map_.bonfire_menu.configure(reverse,seated,kindle,leave) &&
            actionClip(data,7700,&enter) && map_.bonfire_menu.configureEnter(enter);
        logf("bonfire ritual source ready=%u reverse=%lu commit=%.3f seated=%.3f kindle=%lu commit=%.3f leave=%lu",
             unsigned(ready),(unsigned long)bonfire_source::kReverseClip,bonfire_source::kReverseCommit,bonfire_source::kReverseSeated,
             (unsigned long)bonfire_source::kKindleClip,bonfire_source::kKindleCommit,(unsigned long)bonfire_source::kLeaveClip);
    }
    bonfire_menu_health=0;
    bonfire_menu_contacts=0;

    if (world_maps::is(cfg.map,world_maps::Asylum)) {
        char dialogue_path[192];
        const int n = std::snprintf(dialogue_path, sizeof(dialogue_path), "%s/dialogue/oscar.odlg", cfg.data_root);
        if (n > 0 && size_t(n) < sizeof(dialogue_path) && map_.oscar_dialogue_bank.loadFile(dialogue_path))
            logf("Oscar dialogue: loaded %u source FMG lines from ODLG v1", unsigned(map_.oscar_dialogue_bank.count()));
        else
            logf("Oscar dialogue: source asset unavailable or invalid at %s", n > 0 ? dialogue_path : "(path error)");
    }

    development_.oscar_test_phase= cfg.dev_oscar_autoplay ? OscarTestPhase::WaitInteract : OscarTestPhase::Done;
    development_.oscar_test_next_input= 1.8f;
    development_.oscar_test_open_retries= 0;
    development_.oscar_test_reward_estus= 0; development_.oscar_test_reward_key= 0;
    development_.oscar_test_passed= false;
    if (cfg.dev_oscar_autoplay)
        logf("dev Oscar UI input test enabled: %s; drives KEY_A through normal UI/HID",
             cfg.dev_route_resume ? "isolated checkpoint, normal saves" : "direct start, no saves");
    dead_time= -1.0f;   // s since the player died (-1: alive)
    fade_in= 0;         // s of the fade back in after a respawn left

    // Applies the Asylum event effects queued by AsylumEventCoordinator (doors, the boss actor, the
    // player, respawn point, save, messages), in order, then empties the queue.
    asylum_face_yaw= 0.0f;
    asylum_face_valid= false;

    // Back to the start with full health and stamina; every actor alive again on its MSB spot (also
    // the touch strip's reset).

    ui_active= ui_ready && game_mode && !diagnostic_mode;
    ui_previous_active= ui_active;
    if (!ui_active) {
        consoleClear();
        if (!playersFilm() && (!game_mode || (cfg.ui && !ui_ready))) printOverlayStatic(diagnostic_mode, map_.diagnostic_actor_ready);
    }

    return true;
}
}
