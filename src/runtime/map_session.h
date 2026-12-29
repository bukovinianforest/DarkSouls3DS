#pragma once
#include "strike_feed.h"
#include "actor_state.h"
#include "gameplay/progression/burg_alley_event.h"
#include "gameplay/progression/world_object_action.h"
#include "gameplay/progression/chest_lifecycle.h"
#include "gameplay/progression/firelink_events.h"
#include "gameplay/progression/firelink_lift.h"
#include "gameplay/progression/female_merchant.h"
#include "gameplay/progression/merchant_text.h"
#include "gameplay/progression/dialogue_voice.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/core/object_barriers.h"
#include "gameplay/core/grounded_action_passage.h"
#include "engine/collision/collision_window.h"
#include "map_lifecycle.h"
#include "map_seams.h"
#include "gameplay/camera/adjacent_camera_collision.h"
#include "gameplay/cutscene/crow_transfer.h"
#include "gameplay/progression/crow_nest.h"
#include "lighting/lighting_system.h"
#include "breakable_debris_cache.h"
#include "gargoyle_sound_bank.h"
#include "npc_talk.h"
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
    friend class TalkModule;
    friend class BurgModule;
    friend class FirelinkModule;
    friend class ScriptedModule;
    friend class ScriptedMap;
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
    void startSoundPlaces(float ambience_master,uint32_t sample_block);
    bool switchSound(int32_t entity,bool on);
    bool ambientSound(int32_t entity) const;
    void closeSound();
    void releaseCinematics();
    void releaseActors();
    void releaseLighting();
    void releaseFrameDiagnostics();
    void closeScene();
    void releaseBreakables();  // closeScene, before the scene: the scene borrows the run index and the bits
    void stopReader();
    void detachSpatial();
    void releaseCollision();
    void unbindRenderer();
    FirelinkEvents firelink_events{};
    MapFallTriggers fall_triggers{};
    MapSeams seams{};                      // the walkable borders with neighbouring maps (seams.dsw)
    PlayerCollisionLayers player_collision_layers{};
    ObjectBarriers fog_barriers{}; // borrowed world; cleared before world/data release
    ObjectBarriers gargoyle_barriers{}; // Bell Gargoyle walls (Burg), same lifetime as fog_barriers
    GroundedActionPassage player_passage{};
    int firelink_npc_hint=-1, firelink_treasure_hint=-1, burg_treasure_hint=-1;
    int breakable_treasure_hint=-1;  // breakable_treasure::kHidden row in reach (runtime_breakables.cpp)
    // Breakable props of the map (GameRuntime::loadBreakables, runtime_breakables.cpp). Everything is
    // allocated at load; `bits` is the save's bitset (ProgressionState::brokenBits), borrowed.
    struct Breakables {
        BreakableTable table{};
        BreakableSystem system;
        DebrisPool piles;
        DebrisCache cache;
        uint32_t* cell_first=nullptr;   // buildCellRunIndex: cell_count + 1
        uint32_t* run_order=nullptr;    // buildCellRunIndex: run_count
        uint8_t* bits=nullptr;
        uint8_t* hide=nullptr;          // props broken this frame whose mesh goes at the frame boundary
        uint32_t hide_count=0;
        Mat34* skin=nullptr;            // DebrisPool::kPiles slices of skin_bones matrices
        uint32_t skin_bones=0;          // the largest bone count of the pack's debris models
        uint32_t pile_record[DebrisPool::kPiles]{};
        uint32_t broken=0;              // props broken on the map: saved and this visit
        int32_t treasure_record[3]={-1,-1,-1};  // record of breakable_treasure::kHidden[i]'s prop, -1 none
        bool on=false, debris=false, skin_logged=false, sound_logged=false;
        // The props of the map's event script stand behind the table's own: the script hides and restores them, and
        // nothing about them is saved. merged: the records of both, in place of the file's.
        dsf::BreakableRecord* merged=nullptr;
        uint32_t scripted_first=0xFFFFFFFFu;
    } breakables;
    const char* script_hint=nullptr;    // prompt of the map's event script (maps/scripted_module.h)
    AsylumEventCoordinator asylum_events{};
    BurgAlleyEvent burg_alley{};
    struct ParishGate {
        bool present=false, requested=false, boar_commanded=false, hint=false;
        int collision_part=-1;
        CharHandle gate, lever, guard_using, guard_restored;
        float previous_time=0, cooldown=0;
        uint32_t clip=0;
    } parish_gate;
    // The other gate of the map, o1201_1001: the lever o1200_1001 raises it for good (EMEVD 11010621).
    struct SideGate {
        bool present=false, hint=false, moving=false;
        int collision_part=-1;
        CharHandle gate, lever;
        float time=0;
    } side_gate;
    // Firelink lift o1460 (m10_02, maps/firelink_lift.cpp): one clock drives the drawn pose, the two
    // bound platform parts and the gate parts. `clip` is the clip shown (ride, plates or restore pose).
    struct FirelinkLift {
        bool present=false;          // platform parts bound (prepareCollision) and object posed
        bool running=false;          // `clip` plays; `time` advances in beforePlayerSteps
        bool sound_pending=false, sound_from_start=false; // sound window (sound_from, sound_to] for afterBossUpdate
        int platform_part[2]={-1,-1}, gate_part[2]={-1,-1}, platform_bone[2]={-1,-1};
        CharHandle object;
        gameplay::firelink_lift::Machine machine;
        uint32_t clip=0;
        float time=0, duration=0, sound_from=0, sound_to=0;
        uint32_t sound_clip=0;
        float offset[2]={0,0};       // platform bone y minus firelink_lift_source::kBindY
        bool flag_write_logged=false;              // the current flag request's refusal was logged
        int8_t gate_fail_logged[2]={-1,-1};        // gate target whose failed switch was logged
    } firelink_lift;
    struct ParishBell {
        bool hint=false, cutscene_pending=false;
        uint8_t sounds_left=0;
        float sound_wait=0;
        uint32_t rng=0x2545f491u;
    } parish_bell;
    WorldObjectAction source_object_action{};
    ChestLifecycle chest_event{};
    int chest_loot_hint=-1;
    bool source_object_hint=false;
    int burg_ambush_actor=-1,burg_ambush_door=-1;
    bool burg_ambush_ready=false;
    uint8_t zone_tick=0;              // spaces the floor queries of GameRuntime::updateZoneSide
    char map_dir[160]{};
    char scene_path[192]{};
    char coll_path[192]{};
    char tex_dir[192]{};
    CutsceneCameraDiagnostic cutscene_diagnostic{};
    CrowTransfer crow_transfer{ds::app::allocateRemoBytes, ds::app::releaseRemoBytes};
    CharacterData crow_data{};
    CharacterGpu crow_gpu{};
    // What a scene from data needs beside the loaded actors: models read for it alone, and the map's objects it moves, with the
    // places they go back to.
    struct StoryStage {
        static constexpr uint32_t kModels=6;
        struct Model { char name[8]{};CharacterData data{};CharacterGpu gpu{}; } models[kModels];
        struct Moved { CharHandle ch;CharTransform home;bool visible=false; } moved[gameplay::StoryScene::kMaxProps];
        uint32_t model_count=0,moved_count=0;
    } story_stage{};
    CrowNest crow_nest{};
    CharacterData crow_nest_data{};
    CharacterGpu crow_nest_gpu{};
    // The bell o1303 of cutscene 100100 (cinematics/o1303), loaded only while that scene plays.
    CharacterData bell_cinematic_data{};
    CharacterGpu bell_cinematic_gpu{};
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
    SightMask sight;               // sight.dss, optional: the walls nobody sees through
    CollisionQuery col_query{};
    CollisionWindow player_window{},camera_window{}; // over coll_bvh: around the player's body, and from the head to the eye
    bool floor_effects=false;               // some floor slows, poisons or burns (ailment_source::floor, burns)
    bool floor_burns=false;
    NavMesh navmesh{};
    NavQuery nav_query{};
    LadderSet ladders{};
    CameraSystem cameras{};
    CameraHandle bow_camera{};
    gameplay::guide_items::PathStones path_stones;      // the Prism Stones dropped during this visit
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
    // Bell Gargoyle cues (Burg): an overlay of `audio` resident near the Parish roof. After `audio` and
    // `sound_backend`, so it is destroyed first; closeSound closes it before their shutdown.
    GargoyleSoundBank gargoyle_sounds{};
    AudioLoopHandle coating_audio{};
    uint32_t coating_sound=0;
    gameplay::CutsceneSoundPlayback opening_sound_cues{};
    bool opening_sound_cues_ready{};
    AmbienceData ambience{};
    Ndsp3dsStreamer streamer{};
    AmbienceSystem amb{};
    SoundPlaces sound_places{};  // after `audio`, whose voices its loops use
    // Sounds (MSB entities) the event script has switched off. It starts before the sounds are loaded: switchSound.
    static constexpr uint32_t kSilentSounds=16;
    int32_t silent_sounds[kSilentSounds]{};
    uint32_t silent_sound_count=0;
    // Burg roof wind (MSB sound 1013801): its `ambience` emitter, -1 when not found (nothing gated).
    int32_t roof_wind_emitter=-1;
    AmbienceData boss_music_data{};
    // Burg: the Bell Gargoyle track (gargoyle_music.dsb); `music_track` is the one the streamer holds
    // (gameplay::burg_music; kNone off Burg or when music is unavailable).
    AmbienceData gargoyle_music_data{};
    uint8_t music_track=0;
    bool music_switch_failed=false;  // a failed switch is not retried in this map session
    // Maps that run their own event script: the MSB sound entity it wants to hear now, the one the streamer holds and
    // the last one that could not be opened (music_<entity>.dsb); 0: none.
    int32_t script_music=0,script_track=0,script_music_failed=0;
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
    NpcTalk npc_talk{};
    bool talk_hint=false;
    float talk_distance=1e9f;                             // m to the nearest speaker of the map
    LightingData light_data{};
    ds::visuals::SurfaceEffects surfaces{};
    StrikeFeed strikes{};                              // the attack effects that are up; their pictures are `surfaces`'
    bool surfaces_ready{};
    LightingSystem lighting{};
    bool lighting_on{};
    uint8_t light_slot{},light_loaded{};   // the set the script asks for, the one in use (lighting_1.dsl)
};
}
