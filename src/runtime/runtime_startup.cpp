#include "game_runtime.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::prepareSession() {
    if (!map_.lifecycle_.begin()) return false;
    std::snprintf(map_.map_id_,sizeof(map_.map_id_),"%s",cfg.map);

    if(!persistent_.prepare(app))return false;
    knight_equipment_ready=persistent_.progression.initializeKnightEquipment();
    // Asylum boss-area and exit events. onMapLoad runs the constructor (including event 11810300's
    // one-time lot routing); its door states are applied once the doors exist.

    if (world_maps::is(cfg.map,world_maps::Asylum)) map_.asylum_events.onMapLoad(persistent_.progression, true);
    if (cfg.dev_boss_arena) {
        cfg.game = true;
        cfg.dev_start_cell = cfg.dev_opening = false;
        cfg.dev_cutscene = 0;
    }
    standard_opening= !cfg.dev_boss_arena && world_maps::is(cfg.map,world_maps::Asylum) && cfg.game &&
                                  !cfg.dev_start_cell && !cfg.dev_opening && cfg.dev_cutscene == 0 &&
                                  !cfg.has_start && !cfg.dev_ai_autoplay && !persistent_.progression.flag(11810002) && cfg.dev_tour<=0;
    if (standard_opening) {
        // Normal first entry follows the source cinematic path; successful completion is saved.
        cfg.dev_opening = true;
    }
    if (cfg.dev_opening && world_maps::is(cfg.map,world_maps::Asylum)) {
        cfg.dev_cutscene = 180101;
        cfg.dev_cutscene_actor = true;
        cfg.dev_start_cell = true;
    }
    diagnostic_mode= cfg.dev_cutscene == 180101 && world_maps::is(cfg.map,world_maps::Asylum);
    if (cfg.dev_cutscene != 0 && !diagnostic_mode)
        logf("dev_cutscene=%d ignored: only 180101 on m18_01_00_00 is supported", cfg.dev_cutscene);
    if (diagnostic_mode) {
        cfg.game = false;
        // Camera-only diagnostics can skip map characters, but the REMO actor vertical slice
        // needs the original c2500 model loaded into CharacterWorld.
        cfg.chars = cfg.dev_cutscene_actor;
        cfg.sound = cfg.dev_opening && cfg.sound;
        cfg.dev_start_cell = cfg.dev_opening;
        cfg.demo_char = cfg.demo_nav = cfg.demo_api = false;
        cfg.bench = 0.0f;
    }
    logf("Knight source equipment: initialized=%u weapon=%lu shield=%lu",unsigned(knight_equipment_ready),
         (unsigned long)persistent_.progression.weapon(),(unsigned long)persistent_.progression.shield());
    logf("save preparation: %s path=%s",saveMigrationName(persistent_.save_migration),persistent_.progression_save_path);
    if (persistent_.progression_save_enabled) {
        logf("progression save: %s (%s)", persistent_.progression_save_loaded ? "loaded" : "new game",
             persistent_.progression_save_path[0] ? persistent_.progression_save_path : "invalid path");
        logf("progression state: souls=%lu recoverable=%lu Estus=%lu/%lu keys2010/2012/2011=%lu/%lu/%lu selected=%lu",
             (unsigned long)persistent_.progression.souls(),(unsigned long)persistent_.progression.recovery().souls,
             (unsigned long)persistent_.progression.quantity(201),(unsigned long)persistent_.progression.estusCapacity(),
             (unsigned long)persistent_.progression.quantity(2010),(unsigned long)persistent_.progression.quantity(2012),
             (unsigned long)persistent_.progression.quantity(2011),(unsigned long)persistent_.progression.consumable());
        logf("progression Humanity: active=%lu recoverable=%lu save_writer_version=%u",
             (unsigned long)persistent_.progression.humanity(),(unsigned long)persistent_.progression.recovery().humanity,
             unsigned(AsylumSaveCodec::kVersion));
        logf("progression flags: 16=%u 11810001=%u 11810110=%u 11810000=%u checkpoint=%lu loaded=%u",
             unsigned(persistent_.progression.flag(16)),unsigned(persistent_.progression.flag(11810001)),
             unsigned(persistent_.progression.flag(11810110)),unsigned(persistent_.progression.flag(11810000)),
             (unsigned long)persistent_.save_data.checkpoint_entity,unsigned(persistent_.progression_save_loaded));
    } else {
        logf("progression save: disabled for development/diagnostic configuration");
    }
    is_new3ds=app.inputDevices().status().new_model;
    app.inputDevices().barrier();
    logf("DarkSouls3DS build %s %s", __DATE__, __TIME__);
    logf("log: %s", app.log().threaded() ? "async writer thread" : "no writer thread, lines queued until exit");
    logf("config: %s (romfs %s) map=%s data_root=%s draw=%.0f lod1=%.0f fps=%.0f color565=%d sort=%s bench=%.1f "
         "autoexit=%.0f return=%016llX dev_cutscene=%d ui=%d",
         cfg.source, app.romfsReady() ? "yes" : "no", cfg.map, cfg.data_root, cfg.draw_distance, cfg.lod1_distance, cfg.fps,
         int(cfg.color565), cfg.front_to_back ? "depth" : cfg.chunk_major ? "chunk" : "material", cfg.bench, cfg.autoexit,
         (unsigned long long)cfg.return_title, cfg.dev_cutscene, int(cfg.ui));
    logf("system: %s%s, app memory %lu KiB, linear heap %lu KiB (free %lu KiB), vram free %lu KiB",
         is_new3ds ? "New 3DS" : "Old 3DS", is_new3ds ? " (804 MHz + L2 cache)" : "", (unsigned long)(osGetMemRegionSize(MEMREGION_APPLICATION) / 1024),
         (unsigned long)(envGetLinearHeapSize() / 1024), (unsigned long)(linearSpaceFree() / 1024),
         (unsigned long)(vramSpaceFree() / 1024));
    if (cfg.return_title) aptSetChainloader(cfg.return_title, MEDIATYPE_SD);

    app.initializeUi(persistent_.progression);
    ui_ready= app.uiReady();

    return true;
}
}
