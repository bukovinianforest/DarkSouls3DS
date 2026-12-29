#include "game_app.h"
#include "engine/platform/writer_stop_report.h"
#include "engine/platform/writer_exit_3ds.h"
#include "runtime/game_runtime.h"
#include "app/linear_phase_log.h"
#include "runtime/map_paths.h"
#include <new>
#include "app_platform.h"
#include "session_logs.h"
#include "gameplay/progression/item_catalog.h"
#include "gameplay/testing/route_resume_test.h"
#include "gameplay/testing/recovery_input_test.h"
#include "ui/title_screen_3ds.h"
#include "ui/credits_3ds.h"
#include "ui/donation_exit_3ds.h"
#include "ui/ui_gameplay_adapter.h"
#include <cstdio>
#include <cstring>
#include <malloc.h>
using namespace ds::gameplay;
namespace ds::app {
bool GameApp::initialize() {
    if (lifecycle_.platform()) return lifecycle_.renderer();
    cfg = Config{};
    title_action = ds::ui::TitleAction::None;
    exit_code_ = 1;
    gfxInitDefault();
    lifecycle_.acquiredPlatform();
    // Owner-requested HOME -> normal save/shutdown -> support screen. libctru
    // reports the rejected jump as an edge; sleep/power/OS-close remain with APT.
    aptSetHomeAllowed(false);
    input_devices_.initialize();
    consoleInit(GFX_BOTTOM, &bottom);
    lifecycle_.acquiredRomfs(R_SUCCEEDED(romfsInit()));
    printf("DarkSouls3DS\n\nstarting...\n");

    loadConfig(&cfg);
    const bool focused_taurus=TaurusTowerInput::enabled(cfg.dev_burg_input) || cfg.dev_burg_input==BurgInputTest::kTaurusVictory;
    const bool tower_requested_crow=focused_taurus && cfg.dev_crow_input;
    const bool world_requested_crow=(cfg.dev_burg_input==BurgInputTest::kWorldToTaurus || BurgInputTest::worldVictory(cfg.dev_burg_input)) && cfg.dev_crow_input;
    const bool critical_requested_crow=(BurgInputTest::combatFixture(cfg.dev_burg_input) || BurgInputTest::movesetFixture(cfg.dev_burg_input)) && cfg.dev_crow_input;
    if(cfg.dev_crow_input && (!CrowReturnInput::fixture(cfg.dev_crow_input,cfg.data_root,cfg.save_dir) ||
       (cfg.dev_crow_input==6 && (cfg.has_start || cfg.dev_start_cell || cfg.dev_recovery_autoplay)) ||
       cfg.dev_burg_input || cfg.dev_firelink_input || !cfg.game || cfg.title_screen || cfg.bench ||
       cfg.dev_route_autoplay || cfg.dev_opening || cfg.dev_boss_arena || cfg.dev_cutscene)) {
        logf("dev_crow_input rejected: requires explicitly isolated ordinary-HID scenario");cfg.dev_crow_input=0;
    }
    const bool burg_world_rejected=(cfg.dev_burg_input==BurgInputTest::kWorldToTaurus || BurgInputTest::worldVictory(cfg.dev_burg_input)) &&
       (!world_maps::is(cfg.map,world_maps::Burg) || !cfg.original_ai || cfg.dev_burg_no_npcs ||
        cfg.has_start || cfg.dev_start_cell || cfg.dev_opening || cfg.dev_cutscene || cfg.dev_ai_autoplay || cfg.dev_crow_input || world_requested_crow);
    const bool tower_rejected=focused_taurus &&
       (!world_maps::is(cfg.map,world_maps::Burg) || !cfg.original_ai || cfg.dev_burg_no_npcs || !cfg.has_start ||
        cfg.dev_start_cell || cfg.dev_opening || cfg.dev_cutscene || cfg.dev_cutscene_actor || cfg.dev_ai_autoplay ||
        cfg.dev_crow_input || tower_requested_crow || cfg.dev_free_camera || cfg.dev_burg_encounter || cfg.dev_pressure_npcs || cfg.dev_route_resume);
    const bool critical_rejected=(BurgInputTest::combatFixture(cfg.dev_burg_input) || BurgInputTest::movesetFixture(cfg.dev_burg_input)) &&
       ((!world_maps::is(cfg.map,world_maps::Burg) && !world_maps::is(cfg.map,world_maps::Asylum)) ||
        !cfg.original_ai || cfg.dev_burg_no_npcs || !cfg.has_start || cfg.dev_start_cell || cfg.dev_opening ||
        cfg.dev_cutscene || cfg.dev_cutscene_actor || cfg.dev_ai_autoplay || cfg.dev_crow_input || critical_requested_crow ||
        cfg.dev_free_camera || cfg.dev_burg_encounter || cfg.dev_pressure_npcs || cfg.dev_route_resume);
    const bool seam_rejected=cfg.dev_burg_input==BurgInputTest::kSeamResidency &&
       ((!world_maps::is(cfg.map,world_maps::Burg) && !world_maps::is(cfg.map,world_maps::Firelink)) || !cfg.has_start ||
        !cfg.original_ai || cfg.dev_burg_no_npcs || cfg.dev_start_cell || cfg.dev_opening || cfg.dev_cutscene ||
        cfg.dev_cutscene_actor || cfg.dev_ai_autoplay || cfg.dev_crow_input || world_requested_crow ||
        cfg.dev_free_camera || cfg.dev_burg_encounter || cfg.dev_pressure_npcs || cfg.dev_route_resume);
    const bool humanity_rejected=BurgInputTest::humanityFixture(cfg.dev_burg_input) &&
       ((!world_maps::is(cfg.map,world_maps::Burg) && !world_maps::is(cfg.map,world_maps::Firelink) && !world_maps::is(cfg.map,world_maps::Asylum)) ||
        !cfg.original_ai || cfg.dev_burg_no_npcs || cfg.dev_start_cell || cfg.dev_opening || cfg.dev_cutscene ||
        cfg.dev_cutscene_actor || cfg.dev_ai_autoplay || cfg.dev_crow_input || cfg.dev_free_camera ||
        cfg.dev_burg_encounter || cfg.dev_pressure_npcs || cfg.dev_route_resume ||
        (BurgInputTest::deathHumanityFixture(cfg.dev_burg_input) && !world_maps::is(cfg.map,cfg.dev_burg_input==74?world_maps::Burg:world_maps::Firelink)));
    const bool equipment_rejected=BurgInputTest::equipmentFixture(cfg.dev_burg_input) &&
       ((!world_maps::is(cfg.map,world_maps::Burg) && !world_maps::is(cfg.map,world_maps::Firelink)) || !cfg.has_start ||
        !cfg.ui || !cfg.original_ai || cfg.dev_burg_no_npcs || cfg.dev_start_cell || cfg.dev_opening || cfg.dev_cutscene ||
        cfg.dev_cutscene_actor || cfg.dev_ai_autoplay || cfg.dev_crow_input || cfg.dev_free_camera || cfg.dev_burg_encounter || cfg.dev_pressure_npcs || cfg.dev_route_resume);
    const bool interaction_rejected=BurgInputTest::worldInteractionFixture(cfg.dev_burg_input) &&
       ((!world_maps::is(cfg.map,world_maps::Burg) && !world_maps::is(cfg.map,world_maps::Firelink) && !world_maps::is(cfg.map,world_maps::Asylum)) || !cfg.has_start ||
        !cfg.ui || !cfg.original_ai || cfg.dev_burg_no_npcs || cfg.dev_start_cell || cfg.dev_opening || cfg.dev_cutscene ||
        cfg.dev_cutscene_actor || cfg.dev_ai_autoplay || cfg.dev_crow_input || cfg.dev_free_camera || cfg.dev_burg_encounter || cfg.dev_pressure_npcs || cfg.dev_route_resume);
    const bool burg_input_rejected=cfg.dev_burg_input && (burg_world_rejected || tower_rejected || critical_rejected || seam_rejected || humanity_rejected || equipment_rejected || interaction_rejected || !BurgInputTest::supported(cfg.dev_burg_input) ||
       !BurgInputTest::isolated(cfg.data_root,cfg.save_dir) || !cfg.game || cfg.title_screen || cfg.bench ||
       cfg.dev_firelink_input || cfg.dev_route_autoplay || cfg.dev_recovery_autoplay || cfg.dev_boss_arena);
    const int requested_burg_input=cfg.dev_burg_input;
    if(burg_input_rejected) {
        logf("dev_burg_input rejected: requires isolated M7.1 normal-input scenario");cfg.dev_burg_input=0;
    }
    if(cfg.dev_firelink_input && (cfg.dev_firelink_input<1 || cfg.dev_firelink_input>5 || !FirelinkInputTest::isolated(cfg.data_root,cfg.save_dir) ||
       (cfg.dev_firelink_input==5 && !world_maps::is(cfg.map,world_maps::Firelink)) ||
       !cfg.game || (cfg.has_start && cfg.dev_firelink_input!=5) || cfg.title_screen || cfg.bench || cfg.dev_opening ||
       cfg.dev_route_resume || cfg.dev_recovery_autoplay || cfg.dev_route_autoplay || cfg.dev_oscar_autoplay ||
       cfg.dev_ai_autoplay || cfg.dev_start_cell || cfg.dev_boss_arena || cfg.dev_cutscene || cfg.dev_cutscene_actor)) {
        logf("dev_firelink_input rejected: requires isolated luna map/save and ordinary input path");
        cfg.dev_firelink_input=false;
    }
    if (cfg.dev_route_resume) {
        if (cfg.dev_route_resume<1 || cfg.dev_route_resume>2 ||
            !RouteResumeTest::isolated(cfg.data_root,cfg.save_dir) || !world_maps::is(cfg.map,world_maps::Asylum) ||
            !cfg.game || cfg.has_start || cfg.dev_start_cell || cfg.dev_boss_arena || cfg.dev_cutscene ||
            cfg.dev_cutscene_actor || cfg.dev_opening || cfg.dev_ai_autoplay || cfg.dev_recovery_autoplay) {
            logf("dev_route_resume rejected: requires isolated luna route save and ordinary checkpoint gameplay");
            cfg.dev_route_resume=0;
        } else {
            cfg.dev_route_autoplay=cfg.dev_oscar_autoplay=cfg.dev_ball_oscar_autoplay=true;
            cfg.dev_bonfire_ball_autoplay=cfg.dev_oscar_f2_autoplay=true;
            cfg.dev_oscar_fog_autoplay=cfg.dev_boss_combat_autoplay=true;
        }
    }
    if (cfg.dev_route_autoplay && (!world_maps::is(cfg.map,world_maps::Asylum) || (!cfg.has_start && !cfg.dev_route_resume))) {
        logf("dev_route_autoplay ignored: requires m18_01_00_00 and explicit start= (no progression saves)");
        cfg.dev_route_autoplay = false;
    }
    if (cfg.dev_oscar_autoplay && (!world_maps::is(cfg.map,world_maps::Asylum) || (!cfg.has_start && !cfg.dev_route_resume))) {
        logf("dev_oscar_autoplay ignored: requires m18_01_00_00 and explicit start= to avoid progression saves");
        cfg.dev_oscar_autoplay = false;
    }
    if (cfg.dev_oscar_f2_autoplay && !cfg.dev_oscar_autoplay) {
        logf("dev_oscar_f2_autoplay ignored: requires the isolated Oscar UI input test");
        cfg.dev_oscar_f2_autoplay = false;
    }
    if (cfg.dev_ball_oscar_autoplay && !cfg.dev_oscar_autoplay) {
        logf("dev_ball_oscar_autoplay ignored: requires the isolated Oscar UI input test");
        cfg.dev_ball_oscar_autoplay = false;
    }
    if (cfg.dev_bonfire_ball_autoplay && (!cfg.dev_route_autoplay || !cfg.dev_ball_oscar_autoplay)) {
        logf("dev_bonfire_ball_autoplay ignored: requires first-encounter and ball-to-Oscar input tests");
        cfg.dev_bonfire_ball_autoplay = false;
    }
    if (cfg.dev_oscar_fog_autoplay && !cfg.dev_oscar_f2_autoplay) {
        logf("dev_oscar_fog_autoplay ignored: requires the isolated F2 door input test");
        cfg.dev_oscar_fog_autoplay = false;
    }
    if (cfg.dev_boss_combat_autoplay && !cfg.dev_oscar_fog_autoplay) {
        logf("dev_boss_combat_autoplay ignored: requires the input-driven route through Oscar and fog");
        cfg.dev_boss_combat_autoplay = false;
    }
    if (cfg.dev_recovery_autoplay &&
        (cfg.dev_recovery_autoplay<1 || cfg.dev_recovery_autoplay>3 ||
         !RecoveryInputTest::isolated(cfg.data_root,cfg.save_dir) || !world_maps::is(cfg.map,world_maps::Asylum) ||
         !cfg.game || cfg.has_start || cfg.dev_start_cell || cfg.dev_boss_arena || cfg.dev_cutscene ||
         cfg.dev_opening || cfg.dev_ai_autoplay || cfg.dev_route_autoplay || cfg.dev_oscar_autoplay)) {
        logf("dev_recovery_autoplay rejected: requires isolated luna assets/save and ordinary checkpoint gameplay");
        cfg.dev_recovery_autoplay=false;
    }
    if(cfg.log_dir[0])makeDirs(cfg.log_dir);
    char session_dir[sizeof(cfg.log_dir)]{};
    const bool session_ready=SessionLogs::begin(cfg.log_dir,uint32_t(ticks()),session_dir,sizeof(session_dir));
    char path_buf[192];
    if(session_ready) {
        std::snprintf(cfg.log_dir,sizeof(cfg.log_dir),"%s",session_dir);
        snprintf(path_buf,sizeof(path_buf),"%s/ds3ds.log",cfg.log_dir);
    } else {
        printf("Diagnostic session unavailable; continuing without diagnostic files.\n");
        cfg.log_dir[0]=0;cfg.csv=false;cfg.screenshot_after=0;cfg.log_bench=0;
    }
    log_.startSession(session_ready?path_buf:nullptr);
    logf("diagnostic session root=%s retained=%u bulk_limit=67108864 critical_limit=8388608 config=%s data_root=%s save_root=%s",
         cfg.log_dir,SessionLogs::kRetained,cfg.source,cfg.data_root,cfg.save_dir);
    // The early boot message precedes logger creation. Persist an explicit
    // rejection too, so an unarmed/manual run cannot masquerade as its driver.
    if(burg_input_rejected)logf("dev_burg_input rejected: requested=%d requires a registered mode and isolation/source-world guards; effective=0",requested_burg_input);
    if (!renderer.init(cfg.color565,cfg.source_tone,&cfg.upscale)) {
        fatalScreen(&renderer, false, cfg, "GPU initialisation failed.", "citro3d could not create the render target.");
        shutdown();
        return false;
    }
    lifecycle_.acquiredRenderer();
    {
        const auto& ps=renderer.picaScale();const auto& pc=renderer.picaScaleConfig();
        if(ps.configured)
            logf("[PicaScale] init: active=%u mode=%s resolution_mode=%s render_scale=%.2f range=%.2f-%.2f sharpness=%.2f axis=%s cycle_frames=%lu vram_bytes=%lu fallback=%s",
                 unsigned(ps.active),ds::picascale::modeName(pc.mode),ds::picascale::resolutionModeName(pc.resolutionMode),
                 pc.renderScale,pc.minScale,pc.maxScale,pc.sharpness,ds::picascale::axisName(pc.sharpenAxis),
                 (unsigned long)pc.cycleFrames,(unsigned long)ps.vram_bytes,ps.init_error[0]?ps.init_error:"none");
    }
    const bool catch_up = renderer.setFrameRate(cfg.fps, cfg.catch_up);
    logf("frame pacing: fps=%.0f late frames %s", cfg.fps, catch_up ? "start at once" : "wait for the next slot");
    if (cfg.return_title) aptSetChainloader(cfg.return_title, MEDIATYPE_SD);
    const bool show_title=cfg.title_screen && cfg.game && !cfg.has_start && !cfg.bench &&
        !cfg.dev_start_cell && !cfg.dev_boss_arena && !cfg.dev_cutscene && !cfg.dev_cutscene_actor &&
        !cfg.dev_opening && !cfg.dev_ai_autoplay && !cfg.dev_route_autoplay && !cfg.dev_oscar_autoplay &&
        !cfg.dev_recovery_autoplay && !cfg.demo_api && !cfg.demo_nav && !cfg.demo_char;
    if(show_title){
        ds::ui::TitleOptions options{cfg.sound,cfg.ambience_gain};
        char title_error[192]{};
        title_action=ds::ui::runTitleScreen3ds(renderer,ui_renderer,cfg.data_root,cfg.save_dir,
                                              &options,cfg.autoexit,title_error,sizeof(title_error),&character_draft_,&input_devices_);
        // After every title/creator stack owner has run its destructor, before
        // New Game preflight or Continue can load the selected player.
        logf("title owners released: ui_ready=%u skin_pages=%lu skin_linear=%lu heap_used=%lu linear_free=%lu",
             unsigned(ui_renderer.ready()),(unsigned long)ui_renderer.stats().skin_pages,
             (unsigned long)ui_renderer.stats().skin_linear_bytes,
             (unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
        cfg.sound=options.sound;cfg.ambience_gain=options.ambience_gain;
        if(title_error[0])logf("title: %s",title_error);
        logf("title: action=%u sound=%u ambience=%.2f",unsigned(title_action),unsigned(cfg.sound),cfg.ambience_gain);
        if(title_action==ds::ui::TitleAction::Error){
            fatalScreen(&renderer,true,cfg,"Title menu failed.",title_error);shutdown();return false;
        }
        if(title_action==ds::ui::TitleAction::Quit){exit_code_ = 0; shutdown(); return false;}
    }
    exit_code_ = 0;
    return true;
}
void GameApp::initializeUi(const ds::gameplay::ProgressionState& progression) {
    if(ui_ready)return;
    const bool ui_requested = cfg.ui && (cfg.game || cfg.dev_opening) &&
                              (cfg.dev_cutscene == 0 || cfg.dev_opening);
    char items[192];
    if (std::snprintf(items, sizeof(items), "%s/items", cfg.data_root) < int(sizeof(items))) {
        const ds::LoadError err = ds::gameplay::item_catalog::load(items);
        const auto* known = ds::gameplay::item_catalog::active();
        logf("item catalogue: %s, %lu items, %lu lots", ds::loadErrorString(err), (unsigned long)(known ? known->count : 0),
             (unsigned long)(known ? known->lot_count : 0));
    }
    if (ui_requested) {
        const bool renderer_ok = ui_renderer.initialize(1024);
        ds::ui::UiConfig ui_config;
        // Eight projected arrows can use 200 tiny line rectangles. Reserve room
        // for the original HUD, four enemy bars and notices without frame allocation.
        ui_config.upper_cmds=384;ui_config.upper_text=512;
        ui_ready = renderer_ok && ui.initialize(ui_config);
        if (ui_ready) {
            ui.setEquipment(ds::ui::equipmentFromProgression(progression));
            logf("dual-screen UI: ready (Citro2D, on-change lower screen)");
            const bool classic = !strcmp(cfg.ui_style, "classic"), adapted = !strcmp(cfg.ui_style, "adapted");
            if (classic || adapted) {
                char resolved_ui_skin[192];
                const char* skin_path = cfg.ui_skin;
                if (!skin_path[0]) {
                    const int path_len = std::snprintf(resolved_ui_skin, sizeof(resolved_ui_skin),
                                                       "%s/ui/ui_original.dsu", cfg.data_root);
                    skin_path = path_len > 0 && size_t(path_len) < sizeof(resolved_ui_skin)
                                    ? resolved_ui_skin : "";
                }
                const ds::ui::SkinError err = skin_path[0] ? ui_skin.loadFile(skin_path)
                                                           : ds::ui::SkinError::OpenFailed;
                if (err == ds::ui::SkinError::None && ui_renderer.setSkin(&ui_skin)) {
                    ui_skin.releasePageData();  // the pages are on the GPU side now
                    ui.setPresentation(&ui_skin, adapted ? ds::ui::HudLayout::Adapted : ds::ui::HudLayout::Classic);
                    const ds::ui::UiRenderStats& urs = ui_renderer.stats();
                    logf("dual-screen UI: original style %s, skin %s (%lu B, %lu pages, linear %lu KiB, missing "
                         "%lu/%lu/%lu)", cfg.ui_style, skin_path, (unsigned long)ui_skin.fileBytes(),
                         (unsigned long)urs.skin_pages, (unsigned long)(urs.skin_linear_bytes / 1024),
                         (unsigned long)ui_skin.missingSprites(), (unsigned long)ui_skin.missingPlaces(),
                         (unsigned long)ui_skin.missingColors());
                } else {
                    logf("dual-screen UI: skin %s: %s; the generic style stays", skin_path,
                         err == ds::ui::SkinError::None ? "texture upload failed" : ds::ui::skinErrorName(err));
                    ui_renderer.setSkin(nullptr);
                    ui_skin.reset();
                }
            }
        } else {
            ui.shutdown();
            ui_renderer.shutdown();
            logf("dual-screen UI: initialization failed; using diagnostic console HUD");
        }
    }
}
void GameApp::shutdown() { input_devices_.shutdown(); lifecycle_.shutdown(*this); }
void GameApp::waitForGpu() { renderer.waitIdle(); }
void GameApp::closeUi() {
    ui.shutdown(); ui_renderer.shutdown(); ui_skin.reset(); ui_ready = false;
}
void GameApp::closeRenderer() {
    renderer.shutdown();
    // UI and renderer owners are already released; logger/platform remain alive.
    // Compare actual allocator state, not only zero map-resource counters.
    const auto memory=observeLinearMemory();const auto aligned=observeLinearMemory(128);
    const auto allocations=observeLinearAllocationStats();const auto heap=mallinfo();
    logf("app memory: stage=after-ui-renderer linear_free=%lu largest16=%lu largest128=%lu complete=%u live_bytes=%lu allocations=%lu errors=%lu heap=%lu arena_free=%lu VRAM_free=%lu scope=logger-and-platform-still-owned",
        (unsigned long)memory.free,(unsigned long)memory.largest,(unsigned long)aligned.largest,
        unsigned(memory.complete && aligned.complete),(unsigned long)memory.live_bytes,(unsigned long)memory.live_allocations,
        (unsigned long)memory.errors,(unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)vramSpaceFree());
    logf("linear allocation envelope: attempts=%lu failures=%lu min_free=%lu largest16_at_min=%lu largest128_at_min=%lu complete_at_min=%u min_request=%lu min_alignment=%lu min_caller=%lx failed_request=%lu failed_alignment=%lu failed_caller=%lx source=public-allocator-calls-no-probes",
        (unsigned long)allocations.attempts,(unsigned long)allocations.failures,(unsigned long)allocations.min_free,
        (unsigned long)allocations.largest16_at_min,(unsigned long)allocations.largest128_at_min,unsigned(allocations.complete_at_min),
        (unsigned long)allocations.min_request,(unsigned long)allocations.min_alignment,(unsigned long)allocations.min_caller,
        (unsigned long)allocations.failed_request,(unsigned long)allocations.failed_alignment,(unsigned long)allocations.failed_caller);
    logLinearPhase(LinearPhase::AppEnd,"",true);
    if(credits_)ds::ui::showCredits3ds(cfg.data_root,cfg.sound);   // the screens are free and RomFS is still open
}
void GameApp::closeLog() {
    log_.stop();
    const auto status=log_.stopStatus();
    if(status.attempted && !status.complete)exit_code_=1; // joined/drained/closed evidence, not a pre-drain sample
    const bool handoff_requested=ds::writerStopSubmit(status,log_.path(),cfg.shutdown_run_id,cfg.return_title);
    ds::exitWithOutstandingWriter(status,handoff_requested);

}
void GameApp::closeRomfs() { romfsExit(); }
void GameApp::closePlatform() { ds::ui::showDonationExit3ds();aptSetHomeAllowed(true);gfxExit(); }

} // namespace ds::app


namespace ds::app {
namespace {
class AppMapHost final : public ds::runtime::MapHost {
public:
    AppMapHost(GameApp& app, ds::runtime::PersistentSession& persistent)
        : app_(app), persistent_(persistent), base_config_(app.config()) {}
    bool available(const ds::runtime::MapRequest& request) override {
        if(next_generation_==~0u || !ds::gameplay::world_maps::id(request.id) ||
           !ds::runtime::mapInData(base_config_.data_root,request.id))return false;
        char path[192];
        if(!ds::runtime::mapFile(path,sizeof(path),base_config_.data_root,request.id,"scene.dsm"))return false;
        FILE* file=std::fopen(path,"rb");
        if(!file)return false;
        std::fclose(file);
        // An adjacent transition needs collision before the old map is released.
        // Other startup paths retain their existing diagnostic-viewer policy.
        if(request.has_position || request.requires_collision) {
            char collision[192];
            if(!ds::runtime::mapFile(collision,sizeof(collision),base_config_.data_root,request.id,"collision.dsc"))return false;
            FILE* coll=std::fopen(collision,"rb");
            if(!coll)return false;
            std::fclose(coll);
        }
        if(!request.spawn_entity)return true;
        SceneData metadata;
        const auto loaded=loadScene(path,&metadata);
        Vec3 spawn;float yaw=0;
        bool found=loaded==LoadError::None &&
            ds::runtime::findMapSpawn(metadata,request.spawn_entity,&spawn,&yaw);
        const bool report_spawn_failure=!spawn_failure_reported_;
        if(!found && report_spawn_failure) {
            const auto heap=mallinfo();
            logf("map availability: map=%s spawn=%lu metadata=%s found=%u heap_used=%lu heap_arena_free=%lu",
                 request.id,(unsigned long)request.spawn_entity,loadErrorString(loaded),unsigned(found),
                 (unsigned long)heap.uordblks,(unsigned long)heap.fordblks);
            spawn_failure_reported_=true;
        }
        if(loaded==LoadError::OutOfMemory) {
            SceneSpawnProbe probe;
            const auto checked=readSceneSpawn(path,int32_t(request.spawn_entity),&probe);
            found=checked==LoadError::None && ds::runtime::findMapSpawn(probe,request.spawn_entity,&spawn,&yaw);
            if(report_spawn_failure)logf("map availability bounded probe: map=%s spawn=%lu result=%s found=%u full_validation=on-load",
                 request.id,(unsigned long)request.spawn_entity,loadErrorString(checked),unsigned(found));
        }
        if(found)spawn_failure_reported_=false;
        freeScene(&metadata);return found;
    }
    void suspend() override { if(runtime_ && !final_shutdown)runtime_->suspend(); }
    void unload() override {
        if (!runtime_) return;
        memoryCheckpoint("before-unload");
        runtime_->shutdown(final_shutdown);delete runtime_;runtime_=nullptr;
        memoryCheckpoint("after-unload");
    }
    bool load(const ds::runtime::MapRequest& request) override {
        app_.config()=base_config_;
        if(!ds::runtime::mapLogDirectory(base_config_.log_dir,next_generation_++,
            app_.config().log_dir,sizeof(app_.config().log_dir))) {
            app_.config().log_dir[0]=0;app_.config().csv=false;app_.config().screenshot_after=0;
            setDefaultWriter(nullptr); // session policy forbids plain-stdio fallback
        }
        if(next_generation_>1 && app_.config().log_dir[0])makeDirs(app_.config().log_dir);
        std::snprintf(app_.config().map,sizeof(app_.config().map),"%s",request.id);
        logf("map session: begin generation=%u map=%s",next_generation_-1,request.id);
        memoryCheckpoint("before-load");
        runtime_=new(std::nothrow)ds::runtime::GameRuntime(app_,persistent_);
        if (!runtime_) {
            fatalScreen(&app_.graphics(),true,app_.config(),"Out of memory (runtime owner).","");
            return false;
        }
        runtime_->setEntryAnchor(request);
        const bool loaded=runtime_->initialize();
        memoryCheckpoint(loaded?"after-load":"load-failed");return loaded;
    }
    bool activate(const ds::runtime::MapRequest& request) override {
        return runtime_ && runtime_->activate(request.spawn_entity);
    }
    void run(ds::runtime::MapManager& maps) { if(runtime_)runtime_->run(maps); }
    bool final_shutdown=false;
private:
    bool spawn_failure_reported_=false;
    void memoryCheckpoint(const char* stage) const {
        const auto heap=mallinfo();const auto& ui=app_.uiRenderer().stats();
        logf("map memory: stage=%s generation=%u map=%s heap_used=%lu heap_arena_free=%lu linear_free=%lu vram_free=%lu "
             "world_geometry=%lu texture_bytes=%lu texture_count=%lu ui_linear=%lu ui_skin=%lu ui_vram=%lu",
             stage,next_generation_?next_generation_-1:0,app_.config().map,(unsigned long)heap.uordblks,
             (unsigned long)heap.fordblks,(unsigned long)linearSpaceFree(),(unsigned long)vramSpaceFree(),
             (unsigned long)app_.graphics().geometryBytes(),(unsigned long)app_.graphics().textures().residentBytes(),
             (unsigned long)app_.graphics().textures().residentCount(),(unsigned long)ui.linear_bytes,
             (unsigned long)ui.skin_linear_bytes,(unsigned long)ui.vram_bytes);
    }
    GameApp& app_;
    ds::runtime::PersistentSession& persistent_;
    Config base_config_;
    ds::runtime::GameRuntime* runtime_=nullptr;
    unsigned next_generation_=0;
};
}
int GameApp::run() {
    if (!initialize()) return exitCode();
    auto* persistent=new(std::nothrow)ds::runtime::PersistentSession;
    if (!persistent) {
        fatalScreen(&renderer,true,cfg,"Out of memory (persistent owner).","");
        shutdown();return 1;
    }
    if(!persistent->prepare(*this)){delete persistent;shutdown();return 1;}
    const char* initial_map=persistent->initialMap(cfg.map);
    if(initial_map!=cfg.map)std::snprintf(cfg.map,sizeof(cfg.map),"%s",initial_map);
    ds::runtime::MapManager maps;
    AppMapHost host(*this,*persistent);
    bool ready=maps.request(cfg.map);
    if (ready) {
        const auto changed=maps.process(host);
        ready=changed==ds::runtime::MapChange::Ready;
        if(changed==ds::runtime::MapChange::Unavailable)
            fatalScreen(&renderer,true,cfg,"Map assets unavailable.","The requested scene.dsm could not be opened.");
    } else fatalScreen(&renderer,true,cfg,"Invalid Map ID.",cfg.map);
    while(ready && maps.active()) {
        host.run(maps);
        if(!maps.pending())break;
        const auto changed=maps.process(host);
        if(changed!=ds::runtime::MapChange::Ready) {
            logf("map transition failed: status=%u current=%s",unsigned(changed),maps.current());
            if(maps.active() && ui_ready)ui.postMessage("Next area unavailable",5.0f,true);
            if(!maps.active()){ready=false;break;}
        }
    }
    // After an ending the title comes back. Started from a launcher (.3dsx), the player is in the launcher again.
    credits_=persistent->storyEnded();
    if(credits_ && !cfg.return_title && !envIsHomebrew())aptSetChainloaderToSelf();
    input_devices_.stop(); // No reconnect or accessory IPC during final save.
    host.final_shutdown=true;
    maps.shutdown(host);
    // A failed partial load can have a save worker even though no map was activated.
    host.unload();delete persistent;
    shutdown();return ready?exit_code_:1;
}
} // namespace ds::app
