#pragma once
#include "visuals/local_player_visibility.h"
#include "player_death.h"
#include "gameplay/character/combat_chords.h"
#include "gameplay/camera/lock_switch_input.h"
#include "app/game_app.h"
#include "actor_integration.h"
#include "map_session.h"
#include "persistent_session.h"
#include "map_manager.h"
#include "development_input_state.h"
#include "map_module.h"
namespace ds::runtime {
struct RenderLabState;
// Per-frame working record shared by the runtime stages and map module hooks.
struct RuntimeFrame {
    visuals::FogGateFrame fog_gates{};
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
    bool initializeRenderLab();
    void warnRenderMaterials();
    void pollRenderLab(Frame& frame_state);
    void prepareRenderLabCamera(Frame& frame_state);
    void captureRenderLab();
    void drawRenderLab(Frame& frame_state);
    void finishRenderLabFrame();
    void shutdownRenderLab();
    bool renderLabOpen()const;
    bool renderLabFrozen()const;
    RenderLabState* renderlab_=nullptr;
    bool updatePlayer(Frame& frame_state);
    void decodeEvadeInput(u32 down,u32 held,u32 up,float dt);
    void updateLockAndInteractions(Frame& frame_state);
    bool applyDevelopmentInput(Frame& frame_state);
    void prepareView(Frame& frame_state);
    void updateCombat(Frame& frame_state);
    void flushBurgWorldTrace();
    void updateSourceObjectAction(float dt);
    void updateChestEvent(float dt);
    void updateAudio(Frame& frame_state);
    void updateUi(Frame& frame_state);
    void render(Frame& frame_state);
    void renderEye(Frame& frame_state,bool draw_local_player,bool primary);
    void finishFrame(Frame& frame_state);
    bool prepareSession();
    bool loadScene();
    void initializeActors();
    bool nearBonfire(uint32_t entity) const;
    void initializeCinematic();
    bool beginCrowTransfer(bool arrival);
    bool beginCrowScene(uint32_t scene);
    void updateCrowNest(Frame& frame_state);
    void finishCrowTransfer();
    void drawCrowTransfer(Frame& frame_state);
    void initializeResidentSound();
    void initializeAudio();
    void initializeDemos();
    bool initializePlayer();
    void preloadMap();
    bool initializeSessionDiagnostics();
    bool initializeLighting();
    using ExtraRemoActor = MapSession::ExtraRemoActor;
    bool device_context_blocked_=true;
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
    const WorldCollision& gameplayCollision() const {
        return use_api_collision ? static_cast<const WorldCollision&>(api_collision) : legacy_collision;
    }
    const WorldCollision& cameraCollision() { return map_.adjacent_camera.view(gameplayCollision()); }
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
    bool beginConsumable(uint32_t goods,bool confirmed=false);
    bool commitHomeward(uint32_t destination);
    void recoverHomeward();
    bool homeward_confirmation_=false;
    visuals::CoatingFrame playerCoatingFrame();
    void releaseLock(LockLoss reason);
    void applyAsylumEffects();
    void respawn(const char* why);
    bool knight_equipment_ready{};
    bool standard_opening{};
    bool diagnostic_mode{};
    bool is_new3ds{};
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
    FreeCamera cam{};
    CharacterController& player;
    StaticWorldCollision legacy_collision{};
    EngineWorldCollision api_collision{};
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
    BowUse bow_use{};
    bool player_equipment_masks{};
    Vec3 last_safe_soul_position{};
    bool recovery_hint{};
    ThirdPersonCamera follow{};
    ds::visuals::LocalPlayerVisibility local_player_visibility;
    AnimationState player_animation{};
    CombatChords combat_chords{};
    bool configurePlayerHands();
    bool startPlayerHandSwitch();
    void advancePlayerHands(float dt,uint32_t previous_clip,float previous_time,bool source_cancel);
    void applyPlayerHandMode();
    bool avatar_ready{};
    bool player_appearance_logged{};
    bool rendered_player_human{};
    bool game_mode{};
    VisParams stream_preview{};
    float stream_preview_refresh{};
    uint32_t stream_preview_cut{};
    bool stream_preview_ready{};
    uint32_t gameplay_geometry_budget{};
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
inline ds::ui::DualScreenUI& MapModule::dualScreen(GameRuntime& rt) { return rt.ui; }
inline bool MapModule::uiReady(const GameRuntime& rt) { return rt.ui_ready; }
inline const WorldCollision& MapModule::collision(const GameRuntime& rt) { return rt.gameplayCollision(); }
inline CombatInputBuffer& MapModule::combatInput(GameRuntime& rt) { return rt.combat_input; }
inline bool MapModule::playerUsingItem(const GameRuntime& rt) { return rt.estus_use.active() || rt.soul_item_use.active() || rt.bomb_use.active() || rt.effect_item_use.active(); }
inline uint32_t MapModule::frameNumber(const GameRuntime& rt) { return rt.frame; }
inline MapManager* MapModule::mapManager(GameRuntime& rt) { return rt.maps_; }
inline uint32_t MapModule::respawnEntity(const GameRuntime& rt) { return rt.active_respawn_entity; }
inline void MapModule::saveProgression(GameRuntime& rt, bool force) { rt.saveProgression(force); }
inline bool MapModule::beginCrowTransfer(GameRuntime& rt, bool arrival) { return rt.beginCrowTransfer(arrival); }
}
