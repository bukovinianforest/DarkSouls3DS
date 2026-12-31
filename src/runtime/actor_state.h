#pragma once
#include <3ds.h>
#include <citro3d.h>
#include <malloc.h>
#include <sys/stat.h>

#include <cmath>
#include <atomic>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "gameplay/combat/critical_actions.h"

#include <dirent.h>

#include "engine/anim/animation.h"
#include "engine/audio/ambience_system.h"
#include "engine/audio/sound_places.h"
#include "gameplay/boss/boss_music.h"
#include "gameplay/audio/tae_sound.h"
#include "gameplay/combat/attack_feedback.h"
#include "gameplay/combat/contact_policy.h"
#include "gameplay/combat/weapon_versus.h"
#include "engine/audio/audio_system.h"
#include "engine/scene/character_world.h"
#include "engine/scene/door_system.h"
#include "engine/camera/camera.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/sight_mask.h"
#include "engine/combat/combat_world.h"
#include "engine/combat/character_volumes.h"
#include "engine/combat/boss_actor.h"
#include "taurus_diagnostics.h"
#include "gameplay/progression/evil_eye.h"
#include "animation_sets.h"
#include "weapon_pack_residency.h"
#include "helpers.h"
#include "segmented_key_owner.h"
#include "gameplay/boss/bell_gargoyle_encounter.h"
#include "gameplay/boss/gargoyle_breath.h"
#include "gameplay/boss/gargoyle_tail.h"
#include "engine/profiling/spatial_benchmark.h"
#include "examples/integration_demo.h"
#include "engine/nav/ladders.h"
#include "engine/nav/nav_query.h"
#include "engine/nav/navmesh.h"
#include "engine/nav/agent_motion.h"
#include "examples/character_demo.h"
#include "examples/navigation_demo.h"
#include "engine/anim/character.h"
#include "engine/assets/scene_file.h"
#include "engine/camera/free_camera.h"
#include "gameplay/camera/target_lock.h"
#include "gameplay/camera/third_person_camera.h"
#include "gameplay/camera/bow_aim.h"
#include "engine/collision/collision_world.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/character/combat_input.h"
#include "gameplay/combat/player_melee.h"
#include "gameplay/character/player_items.h"
#include "gameplay/character/soul_mass.h"
#include "gameplay/character/bow_source_tables.h"
#include "gameplay/testing/recovery_input_test.h"
#include "gameplay/testing/route_resume_test.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/gameplay_trace.h"
#include "gameplay/cutscene/cutscene_camera_diagnostic.h"
#include "gameplay/cutscene/cutscene_sound_playback.h"
#include "gameplay/cutscene/remo_actor_playback.h"
#include "gameplay/progression/enemy_ailments.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/character/player_appearance.h"
#include "gameplay/progression/save_location.h"
#include "gameplay/progression/save_worker_3ds.h"
#include "gameplay/progression/asylum_events.h"
#include "gameplay/progression/oscar_controller.h"
#include "gameplay/progression/oscar_dialogue.h"
#include "gameplay/progression/asylum_door_action.h"
#include "gameplay/boss/asylum_demon_controller.h"
#include "gameplay/boss/asylum_demon_runtime.h"
#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/npc_action.h"
#include "gameplay/ai/humanoid_action.h"
#include "gameplay/ai/humanoid_equipment.h"
#include "gameplay/ai/crossbow_variant_source.h"
#include "gameplay/ai/npc_action_source_tables.h"
#include "gameplay/ai/original_ai_world.h"
#include "gameplay/ai/original_boss.h"
#include "gameplay/ai/common_goal_policy.h"
#include "gameplay/character/animation_state.h"
#include "gameplay/character/actor_animation.h"
#include "gameplay/combat/npc_attack.h"
#include "gameplay/ai/patrol_source_tables.h"
#include "gameplay/combat/combat_pressure.h"
#include "gameplay/combat/projectiles.h"
#include "gameplay/combat/npc_projectiles.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/npc_guard.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/boss/hellkite_encounter.h"
#include "gameplay/boss/hellkite_battle.h"
#include "gameplay/ai/hearing.h"
#include "gameplay/ai/hollow_ai.h"
#include "gameplay/ai/hollow_ai_navigation.h"
#include "engine/platform/async_writer_3ds.h"
#include "engine/platform/audio_3ds.h"
#include "engine/platform/blob_reader_3ds.h"
#include "engine/profiling/profiler.h"
#include "engine/renderer/renderer.h"
#include "gameplay/progression/parish_special_tables.h"
#include "gameplay/progression/burg_fire_tables.h"
#include "runtime/actor_residency.h"
#include "engine/scene/scene.h"
#include "lighting/lighting_system.h"
#include "visuals/surface_effects.h"
#include "visuals/asylum_visibility.h"
#include "visuals/visual_zone.h"
#include "ui/hud_view.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_input.h"
#include "ui/ui_renderer_3ds.h"
#include "ui/ui_skin.h"
#include "ui/ui_system.h"
#include "ui/title_screen_3ds.h"
#include "ui/title_startup.h"
#include "app/app_config.h"
#include "runtime/map_traps.h"
#include "app/app_log.h"
#include "app/app_platform.h"
namespace ds::runtime {
using namespace ds::gameplay;
using ds::app::Config;
// Burg's required roster is 32: 16 source objects (the levers o1200, the gates o1201 and the Firelink
// lift's posed copy o1460 included) and 16 characters (Parish knight c2793, boar c3460, Balder c2560,
// Berenike c2570, Andre c2640, the Bell Gargoyles c5350 and the Hellkite c3430/c3431 included); no spare slot.
// Slot 33 is the Bell Gargoyle's severed tail c5352, loaded at the roof wake and freed at the sleep
// (loadGargoyleTail). Registry slots only: a sleeping unit (actor_residency.h) keeps its slot and metadata.
constexpr int kModuleModels = 33;
// A map run by its event script (maps/scripted_module.h) also draws up to 28 object models of that script.
constexpr int kMaxModels = 56;
// The Burg loads 89 map actors (75 encounters, 10 Parish specials, ambush, BK, Solaire and Andre); the most of any
// map is the Demon Ruins' 202, then Blighttown's 134.
constexpr int kMaxActors = 212;
// 26 object instances +89 map actors +2 source dragon appearances, plus spare slots; +1 for the Bell
// Gargoyle's severed tail c5352 (the whole Burg roster awake used all 117, Task 13 Azahar) and +1 for Andre.
constexpr int kModuleInstances = 121;
// A scripted map: its enemies, the player and up to 48 script objects.
constexpr int kMaxWorldInstances = 262;
// One controller per reviewed Burg placement and Parish special, plus the existing ambush,
// BK and Solaire. Never silently truncate the source roster at the former 13-controller limit.
constexpr int kResidentEnemyAi = int(sizeof(burg_encounter::kNpcs)/sizeof(burg_encounter::kNpcs[0]))+
                                 int(sizeof(parish_special::kNpcs)/sizeof(parish_special::kNpcs[0]))+3;
// The most enemies a generic map places (MAX_PLACED of dsconv/gameplay/map_encounters.py). A map above the
// resident controllers allocates the rest for its stay (EnemyAiTable).
constexpr int kMaxEnemyAi = 208;
static_assert(kResidentEnemyAi>=13 && kResidentEnemyAi<=kMaxEnemyAi && kMaxEnemyAi<=kMaxActors,"source NPC roster exceeds actor capacity");
// Above the capacity the script machine refuses to load and no enemy of the map has an AI.
static_assert(kMaxActors<=gameplay::NpcAttackGroup::kMaxNpcs,"a map with more characters would have none that attacks");
static_assert(uint32_t(kMaxEnemyAi)<=gameplay::OriginalAi::kMaxActorCapacity,"the script machine holds the largest roster");
constexpr int kMaxDoors = 32; // Retain Burg source door instances without starving the player model.
// Normal-heap bytes the player's weapon pack keys may take before the rest goes to linear memory
// (PackKeyBudget, block prefixes included). Task 11a: Longsword + left Dagger was 16,672 B short of
// main's linear free at the last Burg point with the same resident actors, while normal had
// +146,624 B there, so 24 KiB of the keys stay in normal memory.
constexpr size_t kWeaponPackNormalKeyBytes = 24u << 10;
constexpr int kMaxPendingSounds = 32;

struct PendingSound {       // a TAE PlaySound event of this frame
    uint8_t type;
    uint32_t id;
    Vec3 pos;
    uint32_t clip;
    const char* emitter;    // CharacterWorld instance name, valid until freeActors
};

struct MissingSound {
    uint8_t type = 0;
    uint16_t material = 0;
    uint32_t id = 0, clip = 0, count = 0;
    const char* emitter = nullptr;
};

// How loadModel stored a model's animation keys; a residency wake reads them back the same way.
// Context: segmented per-clip blocks, linear for contextMotion clips, else normal heap, no donor.
enum class ModelKeyOwner : uint8_t { Other, Context };
struct Model {
    CharacterData data;
    CharacterGpu gpu;
    int world_model;        // CharacterWorld model id
    int treasure_bone=-1;   // optional source dummy90 attachment, no DSA mutation
    Vec3 treasure_local{};
    char name[16];
    int residency_unit=-1;  // ActorResidency unit, -1: always resident
    ModelKeyOwner key_owner=ModelKeyOwner::Other;
    // A Context load's key blocks by pool (normal, linear) and file size: what a wake takes again.
    uint32_t loaded_bytes[3]{};
};

// What the source tables say about an actor's key. Every enemy asks each frame and every answer is a search (the roster
// of a converted map, several tables of a hand-written one), so they are looked up once: sourceRows().
struct SourceRows {
    uint32_t key = 0, revision = 0;                       // hold for this key under this map_encounter::g_revision
    const burg_encounter::Npc* encounter = nullptr;       // sourceEncounter
    const burg_encounter::Npc* poise = nullptr;           // sourcePoiseEncounter
    const combat_source::NpcVariant* variant = nullptr;   // sourceNpcVariant
    const hearing_source::Listener* ear = nullptr;        // listener(variant->think)
    float nose = 0;                                       // noseReach(variant->think)
    const OriginalThink* think = nullptr;                 // OriginalAiData::think(variant->think), once think_known
    float hp = 0;                                         // asylumHollowHp
    bool think_known = false;
    bool roster = false;                                  // map_encounter::byKey
    bool humanoid = false;                                // sourceHumanoid
};
// The clip playIdle chose last and everything it chose it by.
struct IdleChoice {
    const dsf::CharAnim* anims = nullptr;
    uint32_t anim_count = 0, key = 0, revision = 0, offset = 0;
    int32_t standby = 0;
    bool resting = false;
    int clip = -1;
};

struct Actor : AnimationSets { // one MSB instance; variant_offset is an explicit source mode, unbound actors use NpcParam
    CharHandle ch;
    int model;
    int instance;
    int32_t entity_id = -1;
    uint32_t progression_key = 0; // source entity or generated anonymous map/part save key
    int clip;               // demo cycle: current clip index
    float until;            // seconds until the next clip
    int combat = -1;        // CombatWorld id (a target of the player's attacks)
    int16_t ai_slot = -1;   // its EnemyAiRuntime when it has one; enemyAiForActor checks it
    float health = 100.0f;
    float max_health = 100.0f;
    ds::ui::HealthFeedback health_feedback;
    gameplay::EnemyAilments ailments; // poison, toxic and bleed of the player's weapons
    float talisman = 0;     // seconds of Lloyd's Talisman left: no Estus, and a mimic sleeps
    PoiseState poise; // source-bound optional NPCs reuse the existing native resource kernel
    float react = 0;        // seconds of hit reaction left
    SlideMotion push;       // how the blow it reacts to slides it (updateNpcAttackMotion), the way and the seconds gone
    Vec3 push_way;
    float push_time = 0;
    float sunk = 0;     // metres its place lies under the floor above it: the ground such a one looks out of (Chaos Eaters)
    bool interaction_only = false; // initial friendly map NPC: no combat adapter yet
    bool friendly = false; // interaction_only until the map's script makes it hostile, but it can be hit (kEncounterFriendly)
    bool dead = false;
    DeathWatch death_watch;  // Ring of the Evil Eye: the run saw it alive, then dead
    bool kneels = false;       // exhausted by its own blow until its script lets it rise (boss_requests.h, kKneel)
    bool visit_enabled = true; // EMEVD visit presence is independent of death/respawn
    // Its residency unit sleeps: no instance, combat volume or AI update; all state is kept.
    bool dormant = false;
    // Far from the player and quiet: its AI does not run (instance, pose clock and state kept).
    // The source's backread analogue, see updateHollowAi; Actors::ai_backread_m sets the radius.
    bool ai_parked = false;
    // Roster maps (map_encounters): busy or off its placement, so its placement room's draw groups do not hide it.
    bool roams = false;
    bool walled = false; // not drawn: walls hide it from the camera (hollow_integration.cpp, updateWalled)
    uint32_t wall = ~0u; // the collision triangle that hid it last, asked first the next time
    int8_t residency_group = -1; // actor_residency_tables kGroups index, or -1
    bool untouchable = false; // the map's script: no blow reaches it
    bool immortal = false;    // ... or its last point of health stays (SetImmortalityState, native 0x320700)
    // A skeleton of a living necromancer (actor_revival.cpp): it falls apart instead of dying, lies and rises again.
    enum class Revival : uint8_t { None, Falls, Lies, Rises };
    Revival revival = Revival::None;
    bool shut = false;        // ... and no blow reaches it, no lock holds it meanwhile
    bool unbound = false;     // its necromancer is dead
    float revival_time = 0;   // seconds of this part
    uint8_t nature = 0;       // weapon_versus::Nature
    bool undying() const { return (nature&gameplay::weapon_versus::Undying) && !unbound; }
    // Its health after a loss. `divine`: only such a blow ends an undying one.
    float left(float loss,bool divine=false) const {
        const float rest=health-loss;
        return rest<1 && (undying()?!divine:immortal)?1.f:std::fmax(0.f,rest);
    }
    bool helper = false;      // a white phantom of the player's side (helpers.h)
    float charm = 0;          // seconds an enemy fights on the player's side (Undead Rapport)
    bool ally() const { return helper || charm > 0; }
    bool aliveForGameplay() const { return visit_enabled && !dead && !dormant; }
    bool touchable() const { return aliveForGameplay() && !untouchable && !shut; }
    bool attacked_by_player = false; // accepted CombatWorld contact, including a fully guarded hit
    uint8_t player_hits = 0;         // counts those contacts, for whoever asks about new ones
    bool event_controlled = false; // source ForceAnimation/DisableAI ownership; still damageable
    bool held = false; // source gravity and collision off until its event: no combat volume either
    // Set by a map's event script (maps/scripted_module.h).
    bool awaiting = false; // its AI is off until an event: event_controlled, but quiet enough for its model to sleep
    static constexpr int32_t kSourceStandby = -2;
    int32_t standby = kSourceStandby; // clip it rests in instead of its MSB one; -1: the plain idle
    bool relocated = false; // the script moved it to `place`: a residency wake puts it there, a respawn home
    Vec3 place;
    float place_yaw = 0;
    uint32_t parts = 0;     // the display mask the script gave it, 0: its placement's; a residency wake draws it so
    const Vec3& rest() const { return relocated ? place : home; }
    float restYaw() const { return relocated ? place_yaw : home_yaw; }
    bool critical_reserved = false; // existing actor, owned by Actors::critical until source recovery/cancel
    uint32_t parried_clip=0; // owned source receiving reaction, not an ordinary stagger
    bool engaged = false;   // hit or turned to the player: no more demo clip cycling, it stands idle between
    Vec3 home;              // MSB position and facing: a respawn puts it back there
    float home_yaw = 0;
    bool can_attack = false;  // the example NPC rule drives it (attack clips with blade windows, a weapon)
    bool demo_cycle = false; // explicitly selected map viewer only; never a gameplay fallback
    bool ownsOutgoingCombat() const {
        return aliveForGameplay() && can_attack && !interaction_only && !event_controlled && !critical_reserved && react<=0;
    }
    bool ranged = false, arrow_emitted = false;
    uint32_t missing_locomotion[8]{};
    uint8_t missing_locomotion_count=0,locomotion_reports=0,locomotion_samples=0;
    uint32_t locomotion_clip=~0u;
    float locomotion_sample_clock=0;
    uint8_t attack_count=0;
    int blade = -1;         // hit volume of the weapon its display mask shows
    uint32_t attack_clips[NpcAttackSettings::kMaxAttacks] = {};
    float attack_seconds[NpcAttackSettings::kMaxAttacks] = {};
    int swing = -1;         // CombatWorld swing of its current attack
    float window0 = 0, window1 = 0;  // that attack's blade window (s)
    float shot_time = 0;    // the bullets of its clip up to here are out, once `arrow_emitted`
    bool has_prev = false;  // the blade at the previous frame of the window (a0, b0)
    Vec3 a0, b0;
    mutable SourceRows rows; // read them through sourceRows()
    IdleChoice idle;
};

// The path buffer and TAE attack windows of a placed controller (6.8 KB on the console). A sleeping
// placement-group member returns them to the heap (actor_residency.h); every other controller keeps
// them from its attach to the map's unload.
struct EnemyAiAwakeState {
    NavPath path;
    TaeAttackDriver tae_attack_driver; // source TAE/AtkParam volumes for supported unarmed attacks
};

struct EnemyAiRuntime {
    int actor = -1;
    EnemyAiAwakeState* awake = nullptr; // null only while its placement group sleeps
    HollowAiController controller;
    OriginalHollow source_ai;
    AiWorld source_world;
    NpcAction action;
    HumanoidEquipment equipment;
    HumanoidAction person_action;   // people_actions.h; `person_acted`: it ran after the last change of hands
    bool person_acted=false;
    uint8_t weapon_slot=0;          // of the right hand, 1: the second weapon
    NpcVariantAction variant_action;
    uint32_t guard_pose_clip=0;float guard_pose_time=0;
    bool source_error_logged=false;
    uint32_t source_unsupported_reported=0;
    uint32_t source_memory_decision=0;
    bool use_tae_attack_driver = false;
    bool blocked_attack_pending=false,evasion_failed_pending=false,guard_reacting=false,action_rejected_pending=false;
    uint32_t combat_events_pending=0;
    bool attack_hit_pending=false;
    bool navigation_failed_pending=false;
    bool pressure_nav_failed=false;
    NpcGuard guard;
    Mat34* guard_skin=nullptr;
    uint8_t* guard_mask=nullptr;
    float attack_prev_time = 0.0f, root_prev_time=0.0f;
    CombatPressure pressure;
    // Source logic 10001 routes an accepted ObjAct through the ordinary path owner.
    Vec3 object_point;
    bool object_approach = false;
    bool lured = false; // following an Alluring Skull lure (port approximation); logs transitions
    Vec3 heard_point;           // the last sound it heard and how long it still minds it (hearing_source::Listener)
    float heard_left = 0.0f;
    Quarrel quarrel;            // whom it fights (helpers.h)
    gameplay::AiRequests event_request{};
    // Source SetNest: the AI's POINT_INITIAL; respawn still uses Actor::home.
    bool nest_set = false;
    Vec3 nest;
    // The way it walks while nobody is there (patrol_source_tables.h): the point it leads to now, null: it stands.
    const gameplay::patrol_source::Route* route=nullptr;
    uint8_t route_at=0;
    bool route_back=false;
    Vec3 routePoint() const { const float* p=route->points[route_at];return Vec3(p[0],p[1],p[2]); }
    void routeNext(uint32_t roll);
    HollowAiOutput output;
    NavStatus path_status = NavStatus::InvalidMesh;
    uint8_t path_phase = 0; // 0 idle, 1 sliced A*, 2 sliced waypoint build
    uint32_t waypoint = 1;
    float replan = 0.0f, stuck = 0.0f;
    Vec3 path_goal, path_request;
    Vec3 goal_anchor, start_failure_pos;
    float approach_radius = 0.0f;
    uint16_t rejected_approach_slots = 0;
    uint8_t approach_slot = 0;
    float body_hold = 0.0f;
    bool approach_slot_valid = false, approach_no_slot = false, goal_anchor_valid = false;
    bool start_failure_cached = false;
    HollowGoalFailure goal_failure;
    uint32_t goal_retry_skips = 0;
    uint32_t path_revision = 0;
    uint32_t nav_requests = 0, nav_failures = 0, path_cancels = 0;
    uint32_t attack_starts = 0, player_hits = 0, player_blocks = 0, player_guard_breaks = 0;
    float player_damage = 0.0f;
    bool path_valid = false, los_cached = false, last_blocked = false, last_separated = false;
    uint16_t source_nav_flags[2]{};
    bool source_nav_valid[2]{};
    // Its own entry of the two above was read here, under this revision of the navmesh.
    Vec3 source_nav_at;
    uint32_t source_nav_revision = 0;
    uint32_t sight_wall = ~0u;  // the collision triangle that hid its foe last, asked first the next time
    float yaw_of[2] = {2, 2}, yaw = 0;  // its facing by the y and w of its rotation (2: none yet)
    struct { bool active = false; float from = 0, speed = 0, seconds = 0; Vec3 way; } fall;  // actor_fall.cpp
};
// The controllers of a map: the resident ones every map uses and, on a map with more enemies, a block of its
// own. reserve() comes before the first enemy loads, release() after the last one is freed.
class EnemyAiTable {
public:
    EnemyAiTable() = default;
    ~EnemyAiTable() { release(); }
    EnemyAiTable(const EnemyAiTable&) = delete;
    EnemyAiTable& operator=(const EnemyAiTable&) = delete;
    EnemyAiRuntime& operator[](int i) { return i < kResidentEnemyAi ? resident_[i] : more_[i - kResidentEnemyAi]; }
    const EnemyAiRuntime& operator[](int i) const { return i < kResidentEnemyAi ? resident_[i] : more_[i - kResidentEnemyAi]; }
    int size() const { return kResidentEnemyAi + more_count_; }
    bool reserve(int count);  // false: only the resident ones are available
    void release() { delete[] more_; more_ = nullptr; more_count_ = 0; }
private:
    EnemyAiRuntime resident_[kResidentEnemyAi];
    EnemyAiRuntime* more_ = nullptr;
    int more_count_ = 0;
};

// Combat example rules (the framework itself has none): gameplay::CombatRules (damage, health), the
// stamina of the player's attacks and the NPC attack clips.
// Player stamina and motion corrections come from equipment_source_tables.h.
// c2500 attacks for the example NPC rule (gameplay::NpcAttackGroup); the blade is live in their TAE
// type 1 window
constexpr uint32_t kNpcSwordAttackClips[3] = {3000, 3001, 3002};
constexpr uint32_t kNpcUnarmedAttackClips[3] = {13000, 13001, 13002};
// c0000 guard layer: the bones from here up take the guard clip (Upper_Root keeps the walk's bob)
constexpr const char* kGuardLayerBone = "Spine";
// c2500 (checked by the head's height over the clip): 2000 a short flinch (0.6 s), 2004 a heavier one
// (1.1 s), 2200 death (falls to the ground and stays); 9000 is a crouching idle, not a death
constexpr uint32_t kTargetLightFlinch = 2000, kTargetHeavyFlinch = 2004, kTargetDeathClip = 2200;
constexpr uint32_t kTargetIdleClip = 0;
constexpr uint32_t kOscarDefaultAnimation = 7805; // MSB m18_01 c0000_0002 / entity 6023
struct PlayerAttack {
    bool critical=false;
    bool parry=false;
    bool two_hand=false,kick=false;int body_dummy=-1;
    bool left_hand=false;   // the left weapon's attack (5000 + right wepmotionOneHandId), blade on L_Weapon
    bool falling=false;uint32_t weapon=0;CharacterStats stats{};       // the attack the player is in
    uint32_t clip = 0;
    float window0 = 0, window1 = 0;  // seconds: the blade is live (TAE event type 1)
    float damage = 0, source_physical=0, legacy_damage=0;
    float element[3]={0,0,0};        // magic, fire, lightning (EquippedAttack::element)
    AttackModifiers modifiers;       // humanity and worn attack rates when the swing started
    float stamina_damage=0;
    bool unblockable=false;
    uint8_t attribute=4;
    bool heavy = false;
    int swing = -1;
    int blade = -1;         // source attachment hit volume of the selected weapon
    const combat_source::WhipStrike* whip = nullptr;  // a whip instead strikes with its own bent volumes
    WallProbe wall;         // the root of the weapon against the map; no volumes for falls, jump attacks and kicks
    uint8_t atk_obj = 0;    // AtkParam_Pc atkObj of the attack against breakable props (0: breaks none)
    AttackWindowFeedback feedback;
    PlayerMeleeFrame previous;
    // A two-behaviour clip (task 10b): the TAE1 judge swept now, hit 1's judge and start, hit 0's swing
    // once hit 1 began. The damage fields above stay hit 0's; `second` holds hit 1's source values.
    PlayerHitSequence hits;
    EquippedAttack second;
    uint8_t second_atk_obj=0;
    // Hit (0/1) of a player contact of this attack's swings, -1: another swing.
    int hitOf(int contact_swing) const {return hits.hitOf(contact_swing,swing);}
    bool ownsSwing(int contact_swing) const {return contact_swing==swing || (hits.hit==1 && contact_swing==hits.first_swing);}
    // One serial per attack action for the AI (the swing hit 0 began with), not one per hit.
    int serial() const {return swing<0?-1:hits.hit==1?hits.first_swing:swing;}
    // Source TAE2 bullet of this clip (Drake Sword two-handed R2); the source-time dummy
    // pose is captured during contact sampling and launched once with world collision.
    const combat_source::PlayerBullet* bullet=nullptr;
    bool bullet_due=false,bullet_fired=false;
    Vec3 bullet_origin{};
    float bullet_yaw=0;
};

struct PlayerCritical {
    int actor=-1,swing=-1,victim_combat=-1,attacker_anim=-1,victim_anim=-1;
    CharHandle victim;
    const critical_source::Throw* source=nullptr;
    const critical_source::Motion* motion=nullptr;
    const critical_source::Motion* second=nullptr;   // hit 1 of a two-hit critical (TAE304 judge+1)
    float second_damage=0,second_element[3]={0,0,0};
    CriticalTimeline clock;
    Vec3 victim_origin;
    float yaw=0;
    float trace_time=-1;
    uint32_t trace_count=0,trace_lost=0;
    bool first=true,attacker_released=false,victim_released=false,death_reaction=false;
    bool riposte=false;
    bool active()const{return actor>=0;}
};

// Where the enemy AI spent the current frame, in system ticks (logged only for slow frames).
struct AiFrameProbe {
    uint64_t start = 0, navigation_start = 0, movement_start = 0, end = 0;
    uint64_t lua = 0, lua_slowest = 0, collecting = 0;  // collecting: Lua calls that ran a collection
    long lua_slowest_entity = -1;
    uint32_t collecting_calls = 0, freed_kb = 0, live_kb = 0;
    uint32_t logged = 0;  // lines written this session
};

// The GPU copy of the equipped parts of one pack (weapon_packs.pack(group) == data when it was
// made): only the batches whose material part is in `parts`, their vertices and indices (read again
// from the pack file straight into the linear block gpu.vdat owns) and the textures their materials
// name. gpu.data is the copy's CharacterData, at the start of `tables` (one malloc block with its
// batches, materials and textures; info and bones are the pack's; its vdat is null after the upload).
struct WeaponPackGpuSlot {
    uint8_t group = 0;                    // 0: free
    const CharacterData* data = nullptr;  // the pack it was made from (may be freed once detached)
    CharacterDisplayMask parts = 0;       // the wanted parts it was made for
    uint32_t vertex_bytes = 0;            // vertex and index bytes uploaded
    void* tables = nullptr;               // owned (malloc): gpu.data and its tables, freed with the upload
    CharacterGpu gpu;                     // gpu.data null: the upload failed (not retried for these parts)
    uint32_t next_texture = 0;            // textures imported so far, one per frame during play; drawn once all are
    float ms = 0, read_ms = 0;            // what the upload took so far
    bool ready() const { return gpu.data && next_texture >= gpu.data->texture_count; }
};

// A worn pack armor piece (ar_<id>.dsa, player_body_source::packArmor): mesh-only, on the
// c0000 skeleton, drawn with the player's skin (weapon_pack_gpu.cpp, syncPlayerArmorPacks).
struct ArmorPackSlot {
    uint32_t armor = 0;                   // 0: free
    bool failed = false;                  // the load or upload failed: not retried until re-equipped
    CharacterData data{};                 // the file's metadata (upload data released)
    CharacterGpu gpu;
};

// An animated weapon in one hand (weapon_rig.cpp): its model, its clips and the pose of this frame.
constexpr uint32_t kWeaponRigBones=32;
struct WeaponRigSlot {
    uint16_t model = 0;                   // 0: a rigid weapon or an empty hand
    uint16_t wait = 0, countdown = 0;     // the load ran out of memory: tried again after so many frames (syncPlayerWeaponRigs)
    uint32_t refused = 0;                 // the vertex bytes of that load (0: not known), asked for before the file is read again
    bool posed = false;                   // skin holds this frame's pose
    CharacterData data{};                 // the file's metadata and clips (upload data released); empty: the load failed
    CharacterGpu gpu;
    Mat34 skin[kWeaponRigBones];
};

struct SourceBoss;
struct Actors {
    uint8_t player_hair=0;
    uint16_t player_face=0;
    bool combat_log = false, combat_pressure = false;
    AiFrameProbe ai_probe;
    float ai_backread_m = 0; // Config::ai_backread_m at load; 0: every enemy AI runs every frame
    OriginalAi original_ai;
    bool burg_bindings_ready = true;
    bool firelink_bindings_ready = true;
    bool oscar_bindings_ready = true;
    bool asylum_return_bindings_ready = true;
    OriginalBoss original_boss;
    BossActor taurus_boss;
    AsylumDemonController taurus_controller; // shared source-GOAL FSM with explicit c2250 profile
    OriginalBoss taurus_ai;
    AsylumDemonCommand taurus_command;
    int taurus_model=-1;
    bool taurus_blocked=false,taurus_hud=false,taurus_hit=false,taurus_attacked=false,taurus_error=false;
    bool taurus_on_ground=false; // observed collision support, never a forced actor state
    bool taurus_anchor_support=false; // source short Move still needs ordinary terrain contact
    bool taurus_fog_hint=false,taurus_death_sound=false;
    uint32_t taurus_event_clip=0;
    float taurus_event_time=-1;
    NavQuery taurus_nav_query;
    NavPath taurus_nav_path{};
    unsigned taurus_nav_point=0;
    float taurus_nav_retry=0;
    TaurusMovementTrace taurus_trace;
    uint64_t taurus_steps=0;
    float taurus_dt=0;
    Vec3 taurus_wall_normal;
    uint32_t taurus_replans=0;
    // Bell Gargoyles (c5350, Parish roof): 1010800 and 1010801 are source-only BossActors sharing
    // the Taurus FSM/adapter; 1010802 is the tower statue (standby 7000, never hittable).
    struct BellGargoyle {
        BossActor boss;
        AsylumDemonController controller;
        OriginalBoss ai;
        AsylumDemonCommand command;
        ds::ui::HealthFeedback health;
        bool bound=false,hit=false,blocked=false,error=false,dead=false;
        Vec3 wall_normal;
        float dt=0;
        // Fire breath (Bullet 53500/53501, bell_gargoyle_source::kBreath): the bullet ring, a team-2
        // CombatWorld owner and its swing (as hellkite_fire_owner), the window of the live bullets,
        // and the breath clock of the 1.5 s hit record (advanced in updateGargoylesAfter, read in
        // applyHits). breath_hits / breath_attack: player hits since the reset and the last row.
        GargoyleBreath breath;
        int breath_owner=-1,breath_swing=-1;
        float breath_swing_age=0,breath_clock=0;
        const bell_gargoyle_source::BreathWindow* breath_window=nullptr;
        bool breath_open=false; // the last frame was inside the window's [start,end)
        uint32_t breath_hits=0,breath_attack=0;
        // Tail cut (EMEVD 11015397, gargoyles[0] only): the NPC part, clip 8000 holding the FSM until it
        // ends, and c5352 waiting to be placed at dummy 130 after this frame's pose.
        GargoyleTail tail;
        bool cut_reaction=false,tail_place=false;
        Quarrel quarrel;        // whom it fights: the player or a white phantom (helpers.h)
        // Neither the statue on the tower, nor on its way down, nor over.
        bool fighting() const {
            return bound && !dead && controller.active() && controller.hp()>0 &&
                controller.state()!=AsylumDemonState::Standby && controller.state()!=AsylumDemonState::Entrance;
        }
    };
    BellGargoyle gargoyles[2];
    Helpers helpers;
    EvilEye evil_eye;        // state 199 of the player: drain-weapon window; DeathWatch of every boss below
    DeathWatch boss_watch[16],gargoyle_watch[2];
    SourceBoss* bosses=nullptr; // of a map without a hand-written module (source_boss.h)
    int boss_count=0;
    BossActor gargoyle_statue;
    int gargoyle_model=-1;
    // The severed tail c5352 (MSB 1010810): loaded at the roof wake under the roof claim (Task 10 size
    // gate, ruling R3), freed at the sleep; never loaded once 11015397 or flag 3 is set. tail_bytes: its
    // resident bytes (the file: core and keys on the normal heap, mesh linear, texture shared with c5350).
    CharHandle gargoyle_tail;
    int gargoyle_tail_model=-1;
    uint32_t gargoyle_tail_bytes=0;
    // failed: refused this wake (no retry until the next wake); wait_instance: refused for a full instance pool,
    // so a freed instance also ends the refusal.
    bool gargoyle_tail_awake=false,gargoyle_tail_failed=false,gargoyle_tail_wait_instance=false;
    // While the tail can still be cut and c5352 is not loaded, one world instance stays free of the
    // residency roster (memberSlotFree): the +1 in kModuleInstances is the tail's.
    bool gargoyle_tail_reserve=false;
    // Diagnostics: c5352 file reads (loadModel calls) and refusal log lines since the map load.
    uint32_t gargoyle_tail_reads=0,gargoyle_tail_refusals=0;
    uint32_t gargoyle_tail_reward_revision=UINT32_MAX;
    // Bell Gargoyle lots (settleGargoyleLots). gargoyle_lot_timer: seconds since flag 3 while lot 9020 (common
    // event 970 slot 3, ContinueOnRest) waits, -1 when idle; it keeps running across death and rest and only a
    // map load drops it (ruling R14: reset in initializeGargoyles, not in actorsReset), as event 970 ends on
    // flag 3 at a load. gargoyle_pending_lot: a death lot (EMEVD 11010750 slot i) that met a full inventory,
    // retried each second (gargoyle_lot_retry) without a new roll; runtime state only, a reload or actorsReset
    // drops it (ruling R8). gargoyle_lot_notice: inventory key of the last item notice of these lots (also read
    // by host tests). gargoyle_lot_logged: bit i, the pending death lot i's capacity line is logged; bit 2, the
    // 9020 capacity line (one line per pending entry, not one per retry).
    float gargoyle_lot_timer=-1, gargoyle_lot_retry=0;
    uint32_t gargoyle_pending_lot[2]{};
    uint32_t gargoyle_lot_notice=0;
    uint8_t gargoyle_lot_logged=0;
    // The tail cut waits on flag 11015397's capacity: logged once until the cut lands or the gargoyles reset.
    bool gargoyle_tail_cut_deferred=false;
    // Ruling R12: the player walked through the entry fog 1011990 (clip 7410 passage ended on the arena side)
    // in this life. Runtime only, never saved: cleared by resetGargoyles at map load, death and rest. The
    // arena seal requires it, since 11015390/11015393/11010000 persist and region 1012990 also covers the
    // fog anchor in front of the wall, where the first AI re-fires after a death.
    bool gargoyle_walked_this_life=false;
    BellGargoyleEncounter gargoyle_encounter;
    CombatPressure boss_pressure;
    float pressure_slot_seconds[4]{};
    uint32_t pressure_group_peak=0,pressure_group_over_limit=0;
    bool source_boss_error_logged=false;
    bool asylum_boss_hit_pending=false;
    AnimationSystem anim;   // declared before `world`: the world is destroyed first
    CharacterWorld world;
    DoorSystem doors;       // animated doors (maps/<map>/objs/), instances in `world`
    int parish_hazard_owner=-1, parish_hazard_swing=-1;
    MapTraps traps;         // of the event script
    // Burg EMEVD 11010008 burning-corpse hazards: one team-2 owner, one swing channel per hazard.
    static constexpr unsigned kBurgFires=sizeof(burg_fire::kHazards)/sizeof(burg_fire::kHazards[0]);
    static_assert(kBurgFires<=CombatWorld::kSwingChannels,"one swing channel per Burg hazard");
    int burg_fire_owner=-1, burg_fire_swing[kBurgFires];
    float burg_fire_clock[kBurgFires]{};
    int door_hint = -1;     // door the player could open now (game mode)
    int ladder_hint = -1;   // ladder the player could get onto now (when no door is in reach)
    int oscar_hint = -1;    // source-bound Oscar talk / corpse interaction
    int asylum_route_hint = 0; // 1: source CP1 light-wall action, 2: boss fog 11815390
    CharHandle asylum_boulder_moving, asylum_boulder_parked;
    CharHandle starting_cell_corpse;
    CharHandle source_shortcut_ladder;
    CharHandle remo_only_object;
    CharHandle lift;  // o1460_0000 (entity 1021000): driven in m10_02, posed copy in m10_01; never a door
    int asylum_boulder_root_bone = -1;
    float asylum_boulder_duration = 0.0f;
    bool asylum_boulder_started = false, asylum_boulder_complete = false, asylum_boulder_has_prev = false;
    Vec3 asylum_boulder_prev;
    float asylum_boulder_hazard_left = 0.0f;
    bool asylum_boulder_hazard_hit = false;
    int bonfire_hint = -1;  // registered asylum bonfire object entity
    BreakableSystem* breakables = nullptr;  // MapSession::Breakables::system while the map's table is on
    int map_treasure_hint = -1; // source MSB open treasure table index
    int enemy_loot_hint = -1;   // saved NPC ItemLotParam drop, independent of the corpse mesh
    uint32_t view_groups[4] = {};  // draw groups of the last view: lock-on takes only actors shown there
    bool use_view_groups = false;
    Vec3 view_eye;                 // its camera
    Frustum view_frustum{};        // and what that camera sees
    uint32_t boss_frame=0;         // counts updateSourceBossesAfter, for what a boss does only now and then
    const SightMask* sight=nullptr; // the map's: which walls hide a waiting character (updateWalled)
    examples::CharacterDemo demo;
    examples::NavigationDemo nav_demo;
    examples::IntegrationDemo api_demo;
    Model models[kMaxModels];
    int model_capacity = kModuleModels; // of the loaded map; the AnimationSystem and world tables are sized to it
    int model_count = 0;
    int hellkite_model=-1,hellkite_tail_model=-1,hellkite_fire_owner=-1,hellkite_fire_swing=-1;
    CharHandle hellkite_actor,hellkite_flyby,hellkite_tail;
    BossActor hellkite_boss;
    gameplay::HellkiteBattle hellkite_battle;
    AsylumDemonController hellkite_controller;
    OriginalBoss hellkite_ai;
    AsylumDemonCommand hellkite_command;
    bool hellkite_blocked=false,hellkite_return_request=false,hellkite_ai_attached=false;
    uint32_t hellkite_reward_revision=UINT32_MAX;
    gameplay::HellkiteEncounter hellkite_encounter;
    gameplay::HellkitePerch hellkite_perch;
    gameplay::HellkiteFire hellkite_fire;
    float hellkite_previous_time=0;
    bool hellkite_breath_started=false;
    bool hellkite_suspended=false;
    uint8_t hellkite_samples=0;
    Vec3 hellkite_flames[5]{};
    uint8_t hellkite_flame_count=0;
    bool fragmented_character_loads=false;
    // The people of a hand-written map load with its script (maps/talk_module.h): those the script keeps away now have
    // no model.
    static constexpr int kMaxAway=32;
    bool people=false;
    int32_t people_away[kMaxAway];
    int people_away_count=0;
    // The few objects of such a map that its script poses, hides and opens (story_objects of the converter).
    static constexpr int kMaxScriptObjects=8;
    char script_objects[kMaxScriptObjects][16]{};
    int script_object_count=0;
    bool scriptObject(const char* part) const {
        for(int i=0;i<script_object_count;++i)if(!std::strncmp(script_objects[i],part,sizeof(script_objects[i])))return true;
        return false;
    }
    bool personAway(int32_t entity) const {
        for(int i=0;i<people_away_count;++i)if(people_away[i]==entity)return true;
        return false;
    }
    ActorResidency residency;
    Actor actors[kMaxActors];
    int actor_count = 0;
    class StrikeFeed* strikes=nullptr; // the effects of the map's attacks (strike_feed.h), when it has any
    uint32_t anim_events = 0;        // TAE events delivered in the last frame (overlay)
    PendingSound sounds[kMaxPendingSounds];
    int sound_count = 0;
    uint32_t sound_queue_dropped=0, sound_cues[3]{}, sound_dummy_resolved=0, sound_dummy_fallback=0;
    uint32_t sound_absent_suppressed=0;
    MissingSound missing_sounds[16];
    uint32_t missing_sound_kinds = 0, missing_sound_overflow = 0;
    int player_prev_anim = -1;       // the player's clip and its local time at the last sound scan
    float player_prev_time = 0;
    int player_guard_anim=-1, player_guard_prev_anim=-1;
    float player_guard_time=0, player_guard_prev_time=0;
    uint32_t player_guard_layer=0;
    CombatWorld combat;              // the MSB actors and the player, each the other's target
    ProjectilePool projectiles;
    SoulMasses soul_masses;          // owners as lock-on ids, kPlayerHome for the player
    PlayerNoise noise; // what the enemies of data-driven maps can hear
    // Event flags that AI scripts set (AiWorld); the map's event script takes them over in its next frame.
    struct AskedFlags {
        struct Row { uint32_t id;bool on; } rows[8];
        uint8_t count=0;
        bool add(uint32_t id,bool on) {
            for(uint8_t i=0;i<count;++i)if(rows[i].id==id){rows[i].on=on;return true;}
            if(count==8)return false;
            rows[count++]={id,on};return true;
        }
    } asked_flags;
    float player_silence=0; // metres around the player in which no person casts a sorcery or a pyromancy (Vow of Silence)
    float player_unseen=0; // seconds left in which no enemy sees or hears the player (scripted_map.cpp, kUnseen)
    float player_priority=0; // added to the player's score as a target while a script prefers them (scripted_map.cpp, kPreferred)
    uint32_t combat_dropped_reported=0;
    uint32_t melee_occluded=0, melee_invalid=0;
    BossActor asylum_boss;           // dedicated owner; c2232 never enters the generic Actor/NPC loop
    AsylumDemonController asylum_boss_controller;
    ds::ui::HealthFeedback boss_health_feedback,taurus_health_feedback;
    bool asylum_boss_blocked = false;
    int asylum_boss_model = -1;
    Vec3 asylum_boss_home, asylum_boss_standby;
    float asylum_boss_home_yaw = 0.0f;
    bool asylum_boss_spawned = false;
    float asylum_boss_damage_scale = kNpcPhysicalScale;
    int player_combat = -1;
    PlayerAttack attack;
    uint32_t moveset_volume_records=0;
    uint32_t moveset_admission_records=0;
    uint32_t moveset_contact_records=0;
    uint32_t overlap_records=0,overlap_omitted=0;
    const ProgressionState* player_loadout=nullptr; // borrowed persistent owner, no copied loadout
    HumanoidEquipment* player_hands=nullptr; // borrowed authoritative PlayerSession owner
    uint32_t falling_admission_records=0; // bounded, failure/success only; no per-frame dump
    uint32_t falling_contact_records=0;
    bool falling_body_was_disabled=false;
    PlayerCritical critical;
    CombatRules rules;
    NpcAttackGroup npc_attacks;      // the example NPC rule over the actors that can attack
    EnemyAiTable enemy_ai;
    int enemy_ai_count = 0;
    int ai_nav_owner = -1; // one shared sliced NavQuery job, advanced incrementally
    bool boss_nav_search = false; // that job is a boss's (source_boss.cpp) and still searches
    int ai_nav_cursor = 0;
    uint32_t legacy_attack_starts = 0, legacy_player_hits = 0, legacy_player_blocks = 0;
    uint32_t legacy_player_guard_breaks = 0;
    float legacy_player_damage = 0.0f;
    uint32_t hits = 0, kills = 0;
    int last_hit = -1;               // HitResult of a hit on the player this frame (CSV), -1 none
    int last_hit_shown = -1;         // the last one since the respawn (overlay)
    uint32_t hits_taken = 0, blocked = 0, dodged = 0, deaths = 0;
    uint8_t* guard_mask = nullptr;   // player bones under kGuardLayerBone (the guard layer)
    // The player's pose shown last and the one the current clip blends from, bone_count entries each in one block
    // (updatePlayerPose; null: clips follow each other without a blend).
    LocalTq* player_pose = nullptr;
    uint32_t player_pose_serial = 0;       // AnimationRequest::serial of the clip shown
    bool player_pose_shown = false;        // player_pose holds a pose
    Mat34* scratch_model = nullptr;  // per-bone model matrices (largest skeleton)
    Mat34* player_skin = nullptr;
    // A right-hand weapon held in the left hand (task 9): player_skin with R_Weapon replaced by
    // skin[L_Weapon]*left_hand_frame (leftHandFrame), for its draw; the attack sweeps compose the same.
    Mat34* player_left_skin = nullptr;
    Mat34 left_hand_frame{};
    int left_hand_bone = -1, right_hand_bone = -1;
    uint32_t left_unsupported_item = 0;  // the left item last logged as left-hand-unsupported
    uint32_t left_draw_refused_item = 0; // the left item last logged as not drawable (playerLeftWeaponMask)
    int player_model = -1;
    int player_anim = -1;
    // The player's weapon class packs (wp_aNN.dsa, player_files.h) and their composite view,
    // through which every player clip, TAE window and hit volume is read (playerView). Pack keys
    // take kWeaponPackNormalKeyBytes of normal heap, then linear memory (allocatePackKeys, reset at
    // each map load; declared before weapon_packs, which frees its blocks into it). Only a c0000
    // player has packs (weapon_packs_active).
    PackKeyBudget weapon_pack_key_budget;
    // Burg's geometry claim for the packs while none is changing (weaponPackGeometryClaim; reset at each
    // map load by loadPlayerWeaponPacks).
    uint32_t weapon_pack_settled_claim = 0;
    WeaponPackResidency weapon_packs;
    bool weapon_packs_active = false;
    uint8_t cast_pack = 0;                  // pinned clip pack of the selected spell (requestPlayerCastPack)
    bool stone_pack = false, lens_pack = false;     // the clips of the Prism Stone and of the Binoculars (guide_items.h)
    bool spare_pack = false;                // the clips of seldom actions (warp, Repair Powder) are pinned (requestPlayerSparePack)
    uint8_t wear_changed = 0;               // a blow changed the state of a held item (1) or a piece of armour (2): GameRuntime::applyWear
    bool reaction_pack = false;             // the clips of blows, falls and bounces are pinned (loadPlayerWeaponPacks)
    uint8_t death_pack = 0;                 // pinned pack of the clip the player dies with (bindPlayerReaction)
    uint8_t guard_pack = 0;                 // pinned pack of the held weapon's two-handed guard (requestPlayerGuardPack)
    uint32_t guard_family = 0;              // its clips are bound (GameRuntime::applyPlayerHandMode); 0: the shield's
    bool roll_pack = false;                 // the Dark Wood Grain Ring's rolls are pinned (requestPlayerRollPack)
    float player_attack_rate = 1;           // attack rate of the player's timed effect (applyPlayerBuffSettings)
    bool solaire_pack_pin = false;          // Solaire (n6001) borrows a23 keys: pin(23) for his lifetime
    uint8_t weapon_class_missing[32] = {};  // bit per pack group whose required class clips are absent
    const char* player_admission = nullptr; // why the last player attack was refused (null: admitted)
    // GPU copies of the equipped parts of packs (weapon_pack_gpu.cpp): made at the frame boundary when
    // such a pack enters the view or the equipped parts change, detached when it leaves it, no equipped
    // item draws from it or the parts change, and freed after the next beginFrame (released, like
    // ActorResidency::pending_gpu).
    static constexpr uint32_t kWeaponPackGpuPending = 2 * WeaponPackResidency::kMaxPacks;
    WeaponPackGpuSlot weapon_pack_gpu[WeaponPackResidency::kMaxPacks];
    WeaponPackGpuSlot weapon_pack_gpu_released[kWeaponPackGpuPending];
    int weapon_pack_gpu_pending = 0;
    // The worn pack armor, one slot per armor slot (Head..Legs); a replaced piece is freed after the
    // next beginFrame like a weapon pack copy (releasePlayerWeaponPackGpu).
    ArmorPackSlot armor_packs[4];
    ArmorPackSlot armor_packs_released[5];
    int armor_packs_pending = 0;
    // Chameleon: what the player looks like, <map>/disguise/disguise.dsa, loaded while it lasts (syncPlayerDisguise).
    static constexpr uint32_t kDisguiseBones = 8;
    ArmorPackSlot disguise;               // armor 1: asked for
    Mat34 disguise_skin[kDisguiseBones];
    WeaponRigSlot weapon_rigs[2];         // right, left
    WeaponRigSlot weapon_rigs_released[2];
    int weapon_rigs_pending = 0;
    float player_time = 0;
    int focus = -1;                  // nearest visible actor (overlay)
    uint32_t visible = 0;
};

// Lock-on ids of the bosses, past every actor index.
constexpr int kAsylumBossLockId = kMaxActors;
constexpr int kTaurusLockId = kMaxActors + 1;
constexpr int kHellkiteLockId = kMaxActors + 2;
constexpr int kGargoyleLockId = kMaxActors + 3; // + index (0: 1010800, 1: 1010801)
constexpr int kSourceBossLockId = kMaxActors + 5; // + index in Actors::bosses, the last ids
inline int gargoyleOfLock(int id) { return id == kGargoyleLockId ? 0 : id == kGargoyleLockId + 1 ? 1 : -1; }

} // namespace ds::runtime
