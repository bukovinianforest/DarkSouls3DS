#pragma once
#include "visuals/local_player_visibility.h"
#include "player_death.h"
#include "gameplay/character/combat_chords.h"
#include "gameplay/camera/lock_switch_input.h"
#include "app/game_app.h"
#include "actor_integration.h"
#include "map_tour.h"
#include "map_session.h"
#include "persistent_session.h"
#include "map_manager.h"
#include "development_input_state.h"
#include "map_module.h"
namespace ds::gameplay {class CinematicVideo;}
namespace ds::runtime {
struct CinematicVideoPlayer;  // cinematic_video_player.h
// Per-frame working record shared by the runtime stages and map module hooks.
struct RuntimeFrame {
    visuals::FogGateFrame fog_gates{};
    visuals::TreasureFrame treasures{}; // of a map without a table of its own
    float frame_ms{};
    float dt{};
    uint64_t t0{};
    float controller_ms{};
    float camera_ms{};
    float lock_ms{};
    float ai_ms{};
    float boss_ms{};
    float character_ms{};
    float combat_ms{};
    float audio_ms{};
    float ambience_ms{};
    uint32_t lock_rays{};
    float ui_update_ms{};
    float ui_upper_ms{};
    float ui_lower_ms{};
    uint32_t ui_lower_drawn{};
    int simulation_steps{};
    u32 raw_down{}, raw_held{}, raw_up{}; // unmodified physical HID, diagnostic provenance
    u32 down{};
    u32 held{};
    u32 up{};
    ds::app::Stick camera_stick{};
    circlePosition cp{};
    CameraInput in{};
    bool console_hud_active{};
    Vec3 eye{};
    float view_yaw{};
    float view_pitch{};
    float view_fov{};
    CameraHandle active_camera{};
    Mat4 camera_view{};
    CameraBasis camera_basis{};
    int part{};
    int env{};
    VisParams vp{};
    float update_ms{};
    float cull_ms{};
    float combat_dt{};
    float anim_ms{};
    float wait_ms{};
    float cmdbuf{};
    float submit_ms{};
    float debris_ms{};  // updateBreakables: player sources, break events, debris piles and model cache
};
class GameRuntime {
public:
    GameRuntime(ds::app::GameApp& owner, PersistentSession& persistent);
    ~GameRuntime() { shutdown(); }
    bool initialize();
    void run(MapManager& maps);
    bool requestMap(const char* id, uint32_t spawn_entity=0);
    void suspend();
    bool activate(uint32_t spawn_entity);
    void setEntryAnchor(const MapRequest& request) { entry_request_=request; }
    void shutdown(bool final = true);
private:
#ifdef DS_RUNTIME_INPUT_HOST
    friend class RuntimeInputHarness;
#endif
    friend class MapModule; // its protected accessors are the map module services
    using Frame = RuntimeFrame;
    bool pollInput(Frame& frame_state);
    // dev_prerender (Azahar only): the cutscene clock steps 1/30 s once the shown frame has
    // settled, and render() writes that frame (the previously presented buffer) to the SD card.
    struct Prerender {
        uint32_t settled=0;     // consecutive frames whose streaming update left nothing to load
        uint32_t holds=0;       // frames rendered at the current cutscene time
        uint32_t captured=0, failed=0, unsettled=0;
        bool capture=false;     // render() writes the presented frame of (cut, index)
        uint32_t cut=0, index=0;
    } prerender_;
    float prerenderStep();
    void capturePrerender();
    bool updatePlayer(Frame& frame_state);
    void updateSeams();                      // walking into a neighbouring map (seams.dsw)
    void updateZoneSide();                   // standing on a floor of the map's other zone away from its border
    bool otherZoneFloor(const Vec3& feet);
    // The event script's own ways: to a place of this map or of another one, and where a death returns to.
    bool sendPlayer(uint32_t map,const Vec3& position,float yaw,uint32_t scene=0);   // `scene`: shown where they arrive
    void setRespawnPoint(uint32_t entity);
    bool updateTour(float dt);
    void decodeEvadeInput(u32 down,u32 held,u32 up,float dt);
    void updateLockAndInteractions(Frame& frame_state);
    bool applyDevelopmentInput(Frame& frame_state);
    void prepareView(Frame& frame_state);
    // Source cinematics film past the gameplay fog wall (owner 2026-12-09, cutscenes only): a cut whose
    // actors stand beyond the wall's clear foreground moves the wall behind the farthest of them for
    // that cut, and films only the island of map pieces around that actor ("tower in fog": its whole
    // view needs several times the console's geometry budget). The gameplay range otherwise, and
    // always outside a cinematic.
    // A cut that the cinematic video pack holds (openCinematicVideo) keeps the gameplay range.
    struct ViewRange { float draw=0, zfar=0, fog_far=0, clear=0, island=0; Vec3 focus{}; };
    ViewRange viewRange(unsigned cut_index) const;
    void applyViewRange(const ViewRange& range);
    float viewFar(const ViewRange& range) const;
    // The map pieces with a chunk within `radius` of the focus and an extent the island can hold whole (a tower, its
    // bell and ladders; not the church and terrain meshes that reach across the map), their chunks, and
    // the cells those chunks live in.
    struct CinematicIsland {
        Vec3 focus{}; float radius=0;
        uint32_t chunks[32]{}; unsigned chunk_count=0;
        uint32_t cells[8]{}; unsigned count=0;
    };
    void updateIsland(const ViewRange& range, const VisParams& view);
    void islandView(const VisParams& view, const Vec3& focus, float radius, VisParams* out) const;  // keeps island cells resident
    void filterIsland(DrawList* list) const;
    bool islandHolds(const Vec3& point) const;
    void updateCombat(Frame& frame_state);
    // After gameplay: the active hands' pack requests and one step of a pending pack load
    // (kWeaponPackStepBytes of keys). commitWeaponPacks: at the frame boundary of the deferred
    // texture import (render, before beginFrame), the view rebuild and the release of dropped packs.
    static constexpr uint32_t kWeaponPackStepBytes=32u<<10;
    void streamWeaponPacks();
    void commitWeaponPacks();
    // After updateActorResidency: the map module poses object units placed in it; with `budget`
    // (gameplay updates, after preloadMap) the geometry budget follows the object units' claim.
    void afterActorResidency(bool budget);
    void flushBurgWorldTrace();
    void updateSourceObjectAction(float dt);
    void updateChestEvent(float dt);
    void updateAudio(Frame& frame_state);
    void updateUi(Frame& frame_state);
    void render(Frame& frame_state);
    void renderEye(Frame& frame_state,bool draw_local_player,bool primary);
    void finishFrame(Frame& frame_state);
    // PicaScale: feeds the finished frame to dynamic resolution, fills the CSV columns, logs periodically.
    void observePicaScale(FrameSample& fs);
    bool prepareSession();
    bool loadScene();
    void initializeActors();
    bool nearBonfire(uint32_t entity) const;
    void initializeCinematic();
    bool beginCrowTransfer(bool arrival);
    bool beginCrowScene(uint32_t scene);
    // A scene of a converted map (cutscene_<id>.dst). False: the map has none by that name, and the game goes on.
    bool beginStoryScene(uint32_t scene);
    const CharacterData* storyModel(const char* name);
    const CharacterGpu* storyGpu(const CharacterData* model) const;
    static void storyPropModel(const char* part,char (&name)[8]);
    void poseStoryProps();
    void strikeStory();
    void drawStoryScene(Frame& frame_state);
    void drawStoryLine();
    void updateCrowNest(Frame& frame_state);
    void finishCrowTransfer();
    void drawCrowTransfer(Frame& frame_state);
    // Pre-rendered cuts (owner 2026-12-09): a DSV1 pack <map>/cinematics/s<scene>.dsv
    // (dsconv.cinematic_video) opened with the cutscene. A cut it holds shows its frames in place of
    // the world, with streaming paused; the pack's first frames are read while an earlier cut plays.
    // Without a pack (or memory for its eight 64 KiB textures) every cut renders the world as before.
    bool openCinematicVideo(uint32_t scene);
    void updateCinematicVideo();             // after the cutscene update: reads, and this frame's image
    bool cinematicVideoCovers(unsigned cut_index) const;
    bool cinematicVideoFrame() const { return video_playing_; }
    void drawCinematicVideo();               // renderEye, in place of the world
    void closeCinematicVideo();              // after the GPU is idle
    gameplay::CinematicVideo* video_=nullptr;
    CinematicVideoPlayer* video_player_=nullptr;
    int video_slot_=-1;
    bool video_playing_=false;
    uint32_t video_frames_=0, video_cut_=0, video_pending_=0;  // pending: slots read, not yet seen done
    void initializeResidentSound();
    void initializeAudio();
    // Burg music and roof wind (bell_gargoyles.cpp; gameplay::burg_music). loadBurgMusic: from initializeAudio,
    // reads boss_music.dsb and gargoyle_music.dsb and opens the Taurus track (a missing gargoyle file leaves
    // the Taurus behaviour alone). selectBurgMusic: each frame before the music update; switches the track
    // only while the music is silent. burgMusicEncounter: the update's demand for the resident track.
    // openMusicTrack (runtime_map_audio.cpp; HOST: runtime_burg_platform.cpp): re-opens the music streamer
    // on `data` (channels 22/23) and BossMusic on it with `sound`; false leaves the music shut down.
    // bindRoofWind: after the ambience loads, finds MSB sound 1013801's emitter; gateRoofWind: before each
    // ambience update, the emitter is on exactly while flag 3 is set (EMEVD 11015395, event 0).
    bool loadBurgMusic();
    bool openMusicTrack(const AmbienceData& data, uint32_t sound);
    void selectBurgMusic();
    // The same for the tracks an event script switches (scripted_module.cpp): selectScriptMusic opens the wanted one
    // while the music is silent. openScriptMusic also runs from initializeAudio, for the first track of the map.
    void selectScriptMusic();
    bool openScriptMusic(int32_t entity);
    bool burgMusicEncounter() const;
    void bindRoofWind();
    void gateRoofWind();
    void initializeDemos();
    bool initializePlayer();
    void preloadMap();
    // Breakable props (runtime_breakables.cpp). loadBreakables: end of loadScene (after scene and
    // collision, before preloadMap); a missing or mismatched maps/<map>/breakables.dbk turns them off.
    // updateBreakables: once per gameplay frame after combat (roll and contact sources, then the break
    // events: collision, save, sound, debris, hidden treasure). flushBreakableHides: at the frame
    // boundary after beginFrame (meshes of this frame's breaks). drawBreakables: renderEye, debris piles.
    void loadBreakables();
    void updateBreakables(float dt);
    void flushBreakableHides();
    void drawBreakables(const Frame& frame_state);
    // EMEVD 11010400 slots 2/3/4: the corpse treasure inside a prop is enabled once the prop is broken.
    bool hiddenTreasureEnabled(unsigned row) const;
    void updateHiddenTreasures(Frame& frame_state, bool busy);
    bool initializeSessionDiagnostics();
    bool initializeLighting();
    bool loadMapLight();
    void switchMapLight();
    using ExtraRemoActor = MapSession::ExtraRemoActor;
    bool device_context_blocked_=true;
    bool world_button_layout_=false;
    float airborne_seconds_=0; // unsupported time of the living player (fall safety net)
    ds::app::GameApp& app;
    ds::app::Config& cfg;
    Renderer& renderer;
    ds::ui::UiRenderer3ds& ui_renderer;
    ds::ui::UiSkin& ui_skin;
    ds::ui::DualScreenUI& ui;
    ds::ui::UiInputMapper& ui_input;
    ds::ui::TitleAction title_action;
    PersistentSession& persistent_;
    MapSession map_;
    MapManager* maps_ = nullptr;
    MapModuleSlot map_module_; // gameplay of the current map; bound by initializeActors()
    MapRequest entry_request_{};
    bool initialized_ = false, activated_ = false, shutting_down_ = false;
    // Set by loadBreakables when the map's breakable table is on and its debris cache started:
    // preloadMap then reserves DebrisCache::kBudget of linear memory for the debris models.
    bool breakable_table_loaded_ = false;
    const WorldCollision& gameplayCollision() const {
        return use_api_collision ? static_cast<const WorldCollision&>(api_collision) : legacy_collision;
    }
    // The follow camera sees every part except props that do not block it (kCollPartNoCamera).
    const WorldCollision& cameraCollision() {
        return map_.adjacent_camera.view(use_api_collision ? static_cast<const WorldCollision&>(camera_collision)
                                                           : gameplayCollision());
    }
    const WorldCollision& playerMotionCollision() const {
        return map_.player_passage.exempt()?map_.player_passage.collision():gameplayCollision();
    }
    void synchronizePlayerPassage();
    void traceCamera();
    uint32_t camera_reports_=0, camera_last_report_=0;
    bool sceneSpawnPoint(uint32_t entity_id, Vec3* position, float* yaw);
    void saveProgression(bool force);
    void configurePlayerItems();
    void refreshPlayerStats(bool equipment_change=false);
    bool changePlayerEquipment(const ds::ui::UIAction&);
    void applyWear();           // the blows of the frame wear what is held and worn
    void equipmentImproved();   // an improved piece may be worn: its numbers change, its model and moves do not
    bool beginConsumable(uint32_t goods,bool confirmed=false);
    bool confirmConsumable(uint32_t goods,const char* text); // opens its Yes/No; Yes begins it confirmed
    void configurePlayerSpells();      // cast clips from the player view (the spell's and the catalyst pack)
    bool spell_clips_changed_=false;    // the view changed while a cast ran: configure after it
    bool rolls_changed_=false;          // ... or a roll: the ring's rolls are bound after it
    void applyPlayerBuffSettings();     // the player's timed effect over the combat settings and attack rate
    uint32_t player_buff_serial_=0;
    bool iron_feet_=false;                 // the rolls of Iron Flesh are bound
    bool player_warded_=false;             // the guard numbers hold Magic Shield's
    gameplay::PlayerEffects::Movement player_movement_{};  // of the bound movement clips (bindPlayerLocomotion)
    bool beginSpellCast(uint8_t hand,bool confirmed=false);
    unsigned playerRollClass()const;       // of the load, or the heaviest under Iron Flesh
    const char* prepareLauncher(bool left);
    void drawLauncher(bool left,float yaw);  // 0 left, 1 right catalyst; plays a failed cast with no uses left
    bool commitHomeward(uint32_t destination,uint32_t goods);
    bool commitWarp(uint32_t bonfire); // the warp clip has taken the player (warp_source_tables.h)
    void recoverHomeward();
    bool homeward_confirmation_=false;
    int8_t homeward_spell_=-1;             // the Yes/No is about the miracle Homeward, cast from this hand; -1: about goods
    static constexpr float kSpellReturn=.6f;  // SpEffectParam 580 lasts so long before 581 takes the player away
    float spell_return_=0;                 // seconds until then
    uint32_t homeward_confirmation_goods_=0; // goods awaiting Yes/No: Homeward Bone, Darksign, a boss or keeper soul
    visuals::CoatingFrame playerCoatingFrame();
    void releaseLock(LockLoss reason);
    void applyAsylumEffects();
    void respawn(const char* why);
    bool knight_equipment_ready{};
    bool standard_opening{};
    bool diagnostic_mode{};
    // New Game's opening film runs on the camera diagnostic; a player sees neither its console text nor the MSB markers.
    bool playersFilm() const { return diagnostic_mode && cfg.dev_opening && cfg.title_screen; }
    bool is_new3ds{};
    bool remastered_layout_=false; // the world reads the Remastered buttons (cfg.controls, System > Controls)
    bool ui_ready{};
    char csv_path[192]{};
    char bench_path[192]{};
    uint64_t t_load{};
    LoadError err{};
    bool render_diagnostics{};
    LoadError cerr{};
    LoadError bvh_err{};
    double bvh_load_ms{};
    double bvh_check_ms{};
    BowAim bow_aim{};
    bool looking_=false;    // through the Binoculars
    void useGuideItem(uint32_t goods);
    // An item used from the list. The clips of some lie in packs that are held only for the quick slots: such a pack is
    // fetched first and held until the use is over. False: it cannot be used now.
    uint32_t asked_goods_=0;
    float asked_wait_=0;
    bool asked_started_=false;
    bool useListedItem(uint32_t goods);
    void updateListedItem(float dt);
    bool updateBinoculars(Frame& frame_state);  // whether they are up; takes the buttons that lower them
    static BowAim::Settings lensView();
    FreeCamera cam{};
    CharacterController& player;
    StaticWorldCollision legacy_collision{};
    EngineWorldCollision api_collision{};
    EngineWorldCollision camera_collision{};  // api_collision's query, minus parts flagged kCollPartNoCamera
    bool use_api_collision{};
    Vec3 player_start{};
    float player_start_yaw{};
    float spawn_to_treasure_x{};
    float spawn_to_treasure_z{};
    Vec3 active_respawn_position{};
    float active_respawn_yaw{};
    uint32_t active_respawn_entity{};
    const char* active_respawn_source{};
    EstusUse estus_use{};
    SoulItemUse soul_item_use{};
    EffectItemUse effect_item_use{};
    BombUse bomb_use{};
    SpellUse spell_use{};
    BowUse bow_use{};
    bool player_equipment_masks{};
    // The weaponPackRefusalMessage ("Weapon not ready", "Not enough memory") posted for the current pack
    // refusal, null when none: posted again only when the refusal's message changes.
    const char* weapon_refusal_message{};
    Vec3 last_safe_soul_position{};
    bool recovery_hint{};
    ThirdPersonCamera follow{};
    ds::visuals::LocalPlayerVisibility local_player_visibility;
    AnimationState player_animation{};
    CombatChords combat_chords{};
    LeftHandChord left_chord{};  // L's left attack waiting for Y (parry) with a parry-capable left weapon
    bool configurePlayerHands();
    bool startPlayerHandSwitch();
    void cyclePlayerSpell();
    void swapPlayerHand(bool left);
    void advancePlayerHands(float dt,uint32_t previous_clip,float previous_time,bool source_cancel);
    void bindFallClips();
    void landPlayer(float height);          // the landing of a fall by height and load (fall_landing.h)
    void applyPlayerHandMode();
    bool bindPlayerLocomotion();        // movement clips of the load, the hands and deep water
    int playerFloor();                      // the material of the map's floor under the feet, -1: none, or the map has only plain ones
    void burnOnFloor(int material,float dt);
    void burnEnemiesOnFloor();
    struct FloorBurn { float left=0,wait=0; };
    FloorBurn floor_burn_[std::size(gameplay::ailment_source::kBurns)]; // of the player: how long the effect stays, until its next blow
    int burn_turn_=0;
    bool avatar_ready{};
    bool player_appearance_logged{};
    bool rendered_player_human{};
    bool game_mode{};
    VisParams stream_preview{};
    CinematicIsland island_{};
    float stream_preview_refresh{};
    uint32_t stream_preview_cut{};
    bool stream_preview_ready{};
    uint32_t gameplay_geometry_budget{};
    // Burg: the bytes of object residency units the gameplay budget leaves out at the moment
    // (residencyGeometryClaim, applied by afterActorResidency); 0 far from them and on other maps.
    uint32_t residency_claim_{};
    // The parts of the claim and the credit afterActorResidency logged last (the weapon pack part is logged
    // in 64 KiB steps while a pack streams).
    uint32_t claim_logged_others_{UINT32_MAX}, claim_logged_weapons_{}, claim_logged_credit_{UINT32_MAX};
    // The linear-memory part of Burg's gameplay budget (preloadMap); UINT32_MAX elsewhere.
    uint32_t gameplay_linear_budget_{UINT32_MAX};
    // Burg, while the Bell Gargoyle arena is sealed: the linear bytes of sleeping residency units the
    // gameplay budget may use (residencySealedCredit, applied by afterActorResidency); 0 otherwise.
    uint32_t residency_credit_{};
    // The budget_mb cap of the gameplay budget (preloadMap): the cap while a credit raises the linear part.
    uint32_t gameplay_budget_cap_{UINT32_MAX};
    // The seal state afterActorResidency logged last, its line still owed (after the sleeping units'
    // uploads are freed), and the gameplay budget before the seal.
    bool arena_sealed_{}, arena_seal_report_{};
    uint32_t arena_budget_before_{};
    // min(budget_mb cap, linear budget + credit - claim): the claim lowers only the linear part, so a
    // budget the budget_mb cap holds below it is not lowered. Without a credit the cap is
    // gameplay_geometry_budget (already min(cap, linear budget)), as before the credit existed.
    uint32_t gameplayGeometryBudget() const {
        const uint64_t room = uint64_t(gameplay_linear_budget_) + residency_credit_;
        const uint64_t linear = room > residency_claim_ ? room - residency_claim_ : 0;
        const uint64_t cap = residency_credit_ ? gameplay_budget_cap_ : gameplay_geometry_budget;
        return uint32_t(cap < linear ? cap : linear);
    }
    uint64_t t_pre{};
    VisParams preload_view{};
    CameraHandle preload_camera{};
    int preload_part{};
    StreamConfig pre{};
    GameplayTrace game_trace{};
    char gameplay_csv[192]{};
    int support_observed_part_=-2;
    unsigned support_part_samples_=0,support_reports_=0;
    bool draw_list_ready{};
    bool profiler_ready{};
    bool use_groups{};
    bool fog{};
    bool markers{};
    bool opening_handoff{};
    float opening_handoff_elapsed{};
    Vec3 opening_handoff_from_position{};
    float opening_handoff_from_rotation[4] = {0, 0, 0, 1};
    float opening_handoff_from_fov{};
    bool paused{};
    bool pending_roll{};
    bool b_tracking{};
    bool pending_jump{};
    bool b_jump_press{};
    float b_held_time{};
    float since_run_input=1.f; // no sprint history at application startup
    CombatInputBuffer combat_input{};
    float combat_stamina_spent{};
    float combat_stamina_regenerated{};
    int entity_cursor{};
    int last_part{};
    RenderStats rstats{};
    uint32_t last_invalid_draw_report{};
    Benchmark bench{};
    MapTour tour_{};
    bool tour_died_ = false;
    SpatialBenchResult spatial_bench_results_[64]{};
    struct { uint32_t lines = 0, calls = 0; float total_ms = 0, max_ms = 0; } log_bench;
    float last_flush_ms{};
    float last_overlay_ms{};
    FixedStep fixed_clock{};
    uint64_t frame_start{};
    uint64_t run_start{};
    bool screenshot_attempted{};
    bool screenshot_saved{};
    ds::app::ScreenSnapshot screenshot{};
    uint32_t frame{};
    static constexpr uint32_t kClosedWayNotice=150; // frames between two messages at a closed border
    uint32_t closed_way_notice_=0;
    uint32_t detail_fallback_frames{};
    uint8_t streaming_witnesses{};
    uint8_t fog_witnesses{};
    uint8_t treasure_witnesses{};
    uint32_t detail_fallback_peak{};
    DevelopmentInputState development_;
    using RouteWaypoint = DevelopmentInputState::RouteWaypoint;
    using OscarTestPhase = DevelopmentInputState::OscarTestPhase;
    TargetLock lock{};
    LockSwitchInput lock_switch_input{};
    DeferredLog lock_log{};
    DeferredLog combat_log{};
    uint32_t defense_humanity=UINT32_MAX;
    uint8_t applied_curse=0xFF; // the state of flag 751 the maximum HP was last built for
    float bonfire_menu_health{};
    uint32_t bonfire_menu_contacts{};
    float dead_time{};
    float fade_in{};
    DeathPresentation death_presentation{};
    static constexpr float kDeathHold = 0.5f, kDeathFade = 1.0f, kBlackHold = 0.3f, kFadeIn = 0.6f;
    float asylum_face_yaw{};
    bool asylum_face_valid{};
    bool ui_active{};
    bool ui_previous_active{};
    uint32_t oscar_notice_goods[3] {};
    uint32_t oscar_notice_counts[3] {};
    uint8_t oscar_notice_count{};
    uint8_t oscar_notice_next{};
};
inline ds::app::Config& MapModule::config(GameRuntime& rt) { return rt.cfg; }
inline MapSession& MapModule::session(GameRuntime& rt) { return rt.map_; }
inline PersistentSession& MapModule::persistentSession(GameRuntime& rt) { return rt.persistent_; }
inline CharacterController& MapModule::playerCharacter(GameRuntime& rt) { return rt.player; }
inline ThirdPersonCamera& MapModule::followCamera(GameRuntime& rt) { return rt.follow; }
inline ds::ui::DualScreenUI& MapModule::dualScreen(GameRuntime& rt) { return rt.ui; }
inline bool MapModule::uiReady(const GameRuntime& rt) { return rt.ui_ready; }
inline bool MapModule::gamePaused(const GameRuntime& rt) { return rt.paused; }
inline const WorldCollision& MapModule::collision(const GameRuntime& rt) { return rt.gameplayCollision(); }
inline CombatInputBuffer& MapModule::combatInput(GameRuntime& rt) { return rt.combat_input; }
inline bool MapModule::playerUsingItem(const GameRuntime& rt) { return rt.estus_use.active() || rt.soul_item_use.active() || rt.bomb_use.active() || rt.spell_use.active() || rt.effect_item_use.active(); }
inline uint32_t MapModule::frameNumber(const GameRuntime& rt) { return rt.frame; }
inline MapManager* MapModule::mapManager(GameRuntime& rt) { return rt.maps_; }
inline Renderer& MapModule::renderer(GameRuntime& rt) { return rt.renderer; }
inline uint32_t MapModule::respawnEntity(const GameRuntime& rt) { return rt.active_respawn_entity; }
inline void MapModule::saveProgression(GameRuntime& rt, bool force) { rt.saveProgression(force); }
inline void MapModule::improvedEquipment(GameRuntime& rt) { rt.equipmentImproved(); }
inline bool MapModule::sendPlayer(GameRuntime& rt, uint32_t map, const Vec3& position, float yaw, uint32_t scene) { return rt.sendPlayer(map, position, yaw, scene); }
inline void MapModule::setRespawnPoint(GameRuntime& rt, uint32_t entity) { rt.setRespawnPoint(entity); }
inline bool MapModule::beginCrowTransfer(GameRuntime& rt, bool arrival) { return rt.beginCrowTransfer(arrival); }
inline bool MapModule::beginCrowScene(GameRuntime& rt, uint32_t scene) { return rt.beginCrowScene(scene); }
inline bool MapModule::beginStoryScene(GameRuntime& rt, uint32_t scene) { return rt.beginStoryScene(scene); }
}
