#pragma once
#include "actor_state.h"
#include "gameplay/progression/burg_alley_event.h"
#include "gameplay/progression/world_object_action.h"
#include "gameplay/progression/chest_lifecycle.h"
#include "gameplay/progression/firelink_events.h"
#include "gameplay/progression/female_merchant.h"
#include "gameplay/progression/merchant_text.h"
#include "gameplay/progression/dialogue_voice.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/core/object_barriers.h"
#include "gameplay/core/grounded_action_passage.h"
#include "map_lifecycle.h"
#include "gameplay/camera/adjacent_camera_collision.h"
#include "gameplay/cutscene/crow_transfer.h"
#include "gameplay/progression/crow_nest.h"
#include "lighting/lighting_system.h"
namespace ds::runtime {
class GameRuntime;
class MapSession {
public:
    explicit MapSession(Renderer& renderer) : renderer_(renderer) {}
    ~MapSession() { shutdown(); }
    MapSession(const MapSession&) = delete;
    MapSession& operator=(const MapSession&) = delete;
    void shutdown();
    const char* id() const { return map_id_; }
private:
#ifdef DS_RUNTIME_INPUT_HOST
    friend class RuntimeInputHarness;
#endif
    friend class GameRuntime;
    // Map modules (runtime/maps) are runtime implementation with the same access as GameRuntime.
    friend class AsylumModule;
    friend class BurgSeamModule;
    friend class BurgModule;
    friend class FirelinkModule;
    void releaseRemoObjects();
    Renderer& renderer_;
    char map_id_[16]{};
    friend class MapLifecycle;
    MapLifecycle lifecycle_;
    bool actors_acquired_ = false;
    void waitForGpu();
    void releaseSurfaces();
    void closeMusic();
    void closeAmbience();
    void closeSound();
    void releaseCinematics();
    void releaseActors();
    void releaseLighting();
    void releaseFrameDiagnostics();
    void closeScene();
    void stopReader();
    void detachSpatial();
    void releaseCollision();
    void unbindRenderer();
    FirelinkEvents firelink_events{};
    MapFallTriggers fall_triggers{};
    PlayerCollisionLayers player_collision_layers{};
    ObjectBarriers fog_barriers{}; // borrowed world; cleared before world/data release
    GroundedActionPassage player_passage{};
    int firelink_npc_hint=-1, firelink_treasure_hint=-1, burg_treasure_hint=-1;
    AsylumEventCoordinator asylum_events{};
    BurgAlleyEvent burg_alley{};
    struct ParishGate {
        bool present=false, requested=false, boar_commanded=false, hint=false;
        int collision_part=-1;
        CharHandle gate, lever, guard_using, guard_restored;
        float previous_time=0, cooldown=0;
        uint32_t clip=0;
    } parish_gate;
    WorldObjectAction source_object_action{};
    ChestLifecycle chest_event{};
    int chest_loot_hint=-1;
    bool source_object_hint=false;
    int burg_ambush_actor=-1,burg_ambush_door=-1;
    bool burg_ambush_ready=false;
    char map_dir[160]{};
    char scene_path[192]{};
    char coll_path[192]{};
    char tex_dir[192]{};
    CutsceneCameraDiagnostic cutscene_diagnostic{};
    CrowTransfer crow_transfer{ds::app::allocateRemoBytes, ds::app::releaseRemoBytes};
    CharacterData crow_data{};
    CharacterGpu crow_gpu{};
    CrowNest crow_nest{};
    CharacterData crow_nest_data{};
    CharacterGpu crow_nest_gpu{};
    bool crow_nest_hint=false;
    uint32_t crow_completed_scene=0;
    ThreadedBlobReader reader{};
    bool async{};
    Scene scene{};
    RenderSettings rset{};
    CollisionData coll{};
    CollisionWorld world{};
    gameplay::AdjacentCameraCollision adjacent_camera{};
    int oscar_wall_collision_part{};
    int cp1_collision_part{};
    CollisionBvh coll_bvh{};
    CollisionQuery col_query{};
    NavMesh navmesh{};
    NavQuery nav_query{};
    LadderSet ladders{};
    CameraSystem cameras{};
    CameraHandle bow_camera{};
    CameraHandle diagnostic_camera{};
    CameraHandle handoff_target_camera{};
    CameraHandle stream_preview_camera{};
    Actors actors{};
    RemoActorPlayback remo_actor_playback{ds::app::allocateRemoBytes, ds::app::releaseRemoBytes};
    CharHandle remo_actor_handle{};
    Mat34* remo_actor_skin{};
    uint32_t remo_actor_skin_count{};
    const CharacterData* remo_actor_model{};
    uint32_t remo_actor_last_cut{};
    bool diagnostic_actor_ready{};
    bool remo_map_actor_visible[kMaxActors] {};
    bool remo_boss_was_visible{};
    struct ExtraRemoActor {
        RemoActorPlayback playback{ds::app::allocateRemoBytes, ds::app::releaseRemoBytes};
        CharHandle handle;
        Mat34* skin = nullptr;
        uint32_t skin_count = 0;
        uint32_t entity_id = 0;
        uint32_t selected_cut = 0;
        bool multi_cut = false;
        bool player_appearance = false;
        const CharacterData* model = nullptr;
    };
    ExtraRemoActor extra_remo_actors[5];
    struct RemoObjectSlot {
        RemoActorPlayback playback{ds::app::allocateRemoBytes,ds::app::releaseRemoBytes};
        CharHandle handle;
        CharTransform original_transform;
        Mat34* skin=nullptr;
        const CharacterData* model=nullptr;
        uint32_t entity=0,bones=0,cut=0;
        bool original_visible=false,source_only=false;
    };
    RemoObjectSlot remo_objects[5]{};
    SoundBankData sound_bank{};
    Ndsp3dsBackend sound_backend{};
    AudioSystem audio{};
    AudioLoopHandle coating_audio{};
    uint32_t coating_sound=0;
    gameplay::CutsceneSoundPlayback opening_sound_cues{};
    bool opening_sound_cues_ready{};
    AmbienceData ambience{};
    Ndsp3dsStreamer streamer{};
    AmbienceSystem amb{};
    AmbienceData boss_music_data{};
    Ndsp3dsStreamer music_streamer{};
    gameplay::BossMusic boss_music{};
    Vec3 starting_treasure_pos{};
    bool starting_treasure_floor_corrected{};
    bool treasure_near_start_floor{};
    StreamConfig scfg{};
    StreamStats sstats{};
    DrawList dl{};
    bool draw_list_linear=false; // map-owned CPU buffer; never passed to Scene::freeDrawList
    Profiler prof{};
    FrameSample* profiler_linear=nullptr; // released after Profiler stops/drains its borrowed ring
    OscarController oscar_controller{};
    BonfireMenu bonfire_menu{};
    OscarDialogueBank oscar_dialogue_bank{};
    gameplay::MerchantText merchant_dialogue{};
    bool solaire_hint=false;
    gameplay::Merchant merchant{gameplay::female_merchant_profile::kProfile};
    bool merchant_hint=false, merchant_ready=false;
    LightingData light_data{};
    ds::visuals::SurfaceEffects surfaces{};
    bool surfaces_ready{};
    LightingSystem lighting{};
    bool lighting_on{};
};
}
