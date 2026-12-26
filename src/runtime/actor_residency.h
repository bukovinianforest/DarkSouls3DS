// Sleep and wake of map character models by the player's distance
// (data: gameplay/progression/actor_residency_tables.h).
//
// A sleeping unit's actors keep their slots, HP, death, AI slot and loot state; they have no
// CharacterWorld instance (handles stale), no combat volume and no AI update (Actor::dormant).
// Its model keeps its metadata block; the key blocks are released at once, the GPU upload at
// the next Renderer::beginFrame (the previous frame may still draw it). Waking reads the file
// again through the model's own key owner, piece by piece (the core block, then about
// kWakeReadBudget bytes of keys at a time), then uploads the mesh and the textures, one an update,
// adopts the keys and places the actors at their MSB homes, each in updates of its own (one actor
// per update, the nearest to the player first). A wake that fails at any step releases what it took
// and leaves the unit asleep, consistent, and retried later; a wake the player walks away from
// while it reads keys is cancelled the same way.
//
// Every file of a wake in play is read by a thread of its own (WakeWorker), so no frame waits for the
// SD card. The main thread takes all memory beforehand and hands the thread one piece of work at a
// time (ResidencyRead); while that runs, the reader, the second load and the reserved blocks are the
// thread's, and nothing ends the wake. Linear memory has no lock: a linear block the thread gives back
// is freed once its work has ended. A placement (`all`) does the same work itself, in the same call,
// and so does the HOST, which has no thread.
//
// Memory: at most maxAwake(map) units are awake (the nearest needed first); a wake starts only
// while the normal and linear heaps hold its bytes above a reserve, and once every block it will
// hold is taken (one for the upload's vertices, the map load's key blocks, the reader's core and
// scratch blocks): a fragmented heap can hold the bytes without the blocks. A nearer unit that lacks
// the slot, the memory or the blocks sends farther quiet units to sleep when that makes room (only
// units at least kSwitchMargin farther, so two units at about the same distance do not take turns);
// else it waits and is logged. One that lacks only the vertices' block just waits for a hole and
// looks for it every few updates (kVerticesRetry).
// Burg's geometry budget leaves linear room for the largest units that may be awake together.
//
// Object units (Unit::object: the Firelink lift's copy in the Parish doorway) are one placed object
// with no Actor. They sleep and wake by the player's distance to their bounds only, through the same
// admission, block reservation, phases, retry and deferred GPU release; the wake's last phase places
// the object (its MSB transform, recorded at load) and raises objects_placed, and the caller has the
// map module pose it before anything samples or draws it. While one is awake, waking, or asleep with
// its upload not yet released, Burg's geometry budget leaves its bytes out (claim); otherwise they
// belong to the streamed world.
//
// Sealed arena (owner decision 2026-12-11): while ActorResidency::sealed is set (the Bell Gargoyle
// fight behind its entry fog, by fight state and the walk through that fog in this life, rulings R10 and
// R12: BurgModule::updateGargoylesBefore), every unit, object units included,
// counts as not needed wherever the player is, the whole roster too: awake units sleep through the
// usual path (an engaged member still pins its unit, and a unit pinned when the seal starts or while it
// holds stays awake until the seal ends: seal_held, ruling R13), a wake still reading keys is cancelled
// and none starts. Their state stays as with any sleep. The linear bytes Burg's budget keeps for character
// units' wakes (residencyLinearReserve's largest units) that no unit holds go to the geometry budget
// meanwhile (residencySealedCredit); object units leave the claim as usual. Groups keep their placed
// members and sleep by their own rules, but place none meanwhile: the instances and memory the units
// freed stay theirs (the whole roster's waiting group members would take them).
// Once the seal ends the distance rules (or the whole roster) apply again at the next update.
#pragma once
#include "engine/anim/character.h"
#include "engine/renderer/renderer.h"
#include "engine/scene/character_world.h"
#include "engine/math3d.h"
#include <cstdint>
#include "gameplay/progression/actor_residency_tables.h"
#include "wake_worker.h"
namespace ds { class NavMesh; }
namespace ds::runtime {
struct Actors;
// The per-clip key blocks a unit's map load allocated, in its order: bytes with their
// AmbushKeyBlock header, kLinear set for linear memory. A wake takes the same blocks again.
struct ResidencyKeyBlocks {
    static constexpr int kMax=80; // c5250: 73 clips
    static constexpr uint32_t kLinear=1u<<31;
    uint32_t block[kMax]{};
    uint16_t count=0;
    bool overflow=false;     // more blocks than kMax: the model stays resident
    uint32_t extra_linear=0; // of the linear bytes, those the unit's linear_keys budget moved there
};
// allocate_keys context of a wake: the blocks reserveResidentModelKeys took, handed to the reader
// in the map load's order. Bytes count every block held, handed out or not.
struct ResidencyKeyOwner {
    const ResidencyKeyBlocks* blocks=nullptr;
    void* reserved[ResidencyKeyBlocks::kMax]{};
    void* core=nullptr;      // the reader's core and scratch blocks, until it asks for them
    void* scratch=nullptr;
    uint32_t core_bytes=0,scratch_bytes=0;
    uint32_t next=0;
    size_t linear_bytes=0,normal_bytes=0;
};
struct ResidencyUnitState {
    const gameplay::actor_residency::Unit* source=nullptr;
    int model=-1;            // Actors::models index
    bool resident=true;
    bool person=false;       // of the people of a hand-written map (map_encounters.h)
    bool wanted=false;       // an arena unit's: alive and within its load radius at the last update
    uint8_t deferred=0;      // its wait for room is logged: 1 limit, memory or blocks, 2 the vertices' block; cleared when it wakes
    uint16_t retry=0;        // updates until a failed or memory-deferred wake is tried again
    uint32_t wakes=0,sleeps=0,failures=0;
    // Bytes a wake takes (data sizes, not allocator figures): animation keys by pool, the GPU mesh
    // (linear), textures and the reader's temporary clip block (normal heap). Until the first wake,
    // the bound sleepUnitAtLoad computed from the metadata (keys before compaction); then exact.
    uint32_t key_normal_bytes=0,key_linear_bytes=0,mesh_bytes=0,texture_bytes=0,scratch_bytes=0;
    uint32_t core_bytes=0;   // the second metadata+mesh block a wake holds until it adopts the keys
    ResidencyKeyBlocks keys; // its map load's key blocks
    // Object units only: the Actors field that holds the object's instance (invalid while asleep),
    // its MSB instance and transform, and its world bounds over every pose.
    CharHandle* object=nullptr;
    uint32_t object_instance=0;
    CharTransform object_home;
    Vec3 object_min,object_max;
};
// A placement group (actor_residency_tables kGroups): its members (Actor::residency_group) sleep and
// wake one at a time, their models stay resident.
struct ResidencyGroupState {
    const gameplay::actor_residency::Group* source=nullptr;
    bool resident=true;      // every member placed
    bool deferred=false;     // its wait for room is logged; cleared when a member is placed
    uint16_t retry=0;        // updates until a memory-deferred member is tried again
    uint32_t wakes=0,sleeps=0;
};
// The piece of a wake's work that its thread does, or did: its request, then its result.
struct ResidencyRead {
    // Open: the file's core block. Keys: about `budget` bytes of keys; the last ones bring the vertices to their linear
    // block. Texture: one texture's file.
    enum class Kind : uint8_t { None, Open, Keys, Texture } kind=Kind::None;
    bool done=false;         // Keys: every key is read
    LoadError result=LoadError::None;
    uint32_t budget=0,before=0; // before: file bytes read when the piece was asked for
    const CharacterData* donor=nullptr;
    char path[300]{};
    uint8_t* file=nullptr;   // Texture: its bytes (malloc), null when it could not be read
    uint32_t bytes=0;
};
struct ActorResidency {
    // One per enemy model and per person of the map: Darkroot lists 27, Burg 7. 424 bytes each; the masks of units hold 32.
    static constexpr int kMaxUnits=32;
    static constexpr uint32_t kPeopleLinear=3u<<20; // the geometry budget of a hand-written map leaves this much for its people
    static constexpr uint16_t kRetryUpdates=120;
    static constexpr uint16_t kVerticesRetry=4; // while no hole holds a wake's vertices: a look every fifth update
    static constexpr uint32_t kWakeReadBudget=48u<<10; // key bytes read per update during play (compact: about a third of the rows)
    // Free memory a wake leaves to the rest of the game. Normal, once it holds only its keys: the
    // 1.5 MiB below which the Lua AI keeps no garbage between collections (updateAiGarbageBudget),
    // plus 128 KiB for a 64 KiB budget. Normal, at the wake's peak (core and scratch blocks too,
    // about a second): kWakeNormalReserve. Linear: under the lowest free linear memory of the
    // owner's Burg run r4618a362 (676 KB, no failed allocation).
    static constexpr uint32_t kNormalReserve=(3u<<19)+(128u<<10),kWakeNormalReserve=512u<<10,kLinearReserve=640u<<10;
    // A placement's wakes run before the rest of the map load, which then takes more normal heap
    // (814 KB in the Azahar 64 MB run worst-pair-2, 2026-12-05): they keep this much more.
    static constexpr uint32_t kPlacementMargin=1u<<20;
    // settleResidencyKeys keeps this beside kPlacementMargin: from there to steady play the heap grew by
    // 1,160,688 bytes (Azahar tour of 8 Burg places, 2026-12-23; the AI's garbage included).
    static constexpr uint32_t kSettlePlayMargin=192u<<10;
    // A nearer unit takes an awake unit's slot or memory only when that unit is this much farther
    // (console run r637c282c: c2792 and c2793 took turns at equal distance, each wake a hitch).
    static constexpr float kSwitchMargin=8.f;
    uint16_t map=0;          // world_maps id of the loaded map
    // The original's roster (config full_roster): every unit and group is needed wherever the
    // player is, wakes at placement and never sleeps; distances and the awake limit no longer
    // apply. A wake that lacks memory still waits and retries like any other.
    bool whole_map=false;
    // The sealed arena (see the top of this file): set by the map module before each update.
    bool sealed=false;
    // Units the seal in force put to sleep and their bytes (keys and mesh linear, keys normal);
    // GameRuntime::afterActorResidency logs them and clears them when the seal ends.
    uint16_t seal_sleeps=0;
    uint32_t seal_linear=0,seal_normal=0;
    // Ruling R13: bit u, unit u was pinned (an engaged member) when the seal started or while it held;
    // it stays awake until the seal ends, even once its members are quiet. Cleared when not sealed.
    uint32_t seal_held=0;
    ResidencyUnitState units[kMaxUnits];
    // Units of a map whose enemies come from a map_encounters roster: every enemy model, made by residencyUnitFor.
    gameplay::actor_residency::Unit roster_units[kMaxUnits]{};
    int roster_unit_count=0;
    int count=0;
    static constexpr int kMaxGroups=4;
    // Normal heap a member's wake takes above kNormalReserve: its Lua environment (about 10 KB),
    // its AI awake state (EnemyAiAwakeState, 6.8 KB) and its pose, with room to spare.
    static constexpr uint32_t kGroupMemberNormal=96u<<10;
    // Normal heap a placed living member surely frees when its group sleeps (Azahar: about 23 KB).
    // Units come first: awake groups sleep for a needed unit only when this much, counted over
    // their members, covers what the unit lacks, so a sleep never goes for nothing.
    static constexpr uint32_t kGroupMemberFreed=18u<<10;
    ResidencyGroupState groups[kMaxGroups];
    int group_count=0;
    CharacterGpu pending_gpu[kMaxUnits]; // released uploads, freed after the GPU's previous frame
    int pending_count=0;
    char chars_dir[192]{};
    char objs_dir[192]{};    // object units' model directories
    // An object unit's instance was placed by the last update: its map module poses it before the
    // next animation sample (GameRuntime::afterActorResidency clears it).
    bool objects_placed=false;
    // The wake in progress (one at a time): its unit, phase (1 reading keys, 2 keys read, 3 mesh
    // uploaded, 4 keys adopted: placing actors), reader and the second load of the model.
    int waking=-1;
    uint8_t wake_phase=0;
    SegmentedCharacterStream stream;
    CharacterData fresh;
    ResidencyKeyOwner key_owner;
    WakeWorker worker;
    ResidencyRead read;
    uint16_t next_texture=0; // of the upload in progress
    // The wake's vertices: one linear block of the mesh's size, taken before anything is read; the upload keeps it.
    // Without such a hole nothing is read. None is kept between the wakes: that cost the streamed world more than it
    // gave (docs/runtime/runtime-architecture.md, "Actor residency").
    uint8_t* vertices=nullptr;
    uint32_t vertices_bytes=0;
    uint16_t wake_updates=0; // those with work of the main thread
    uint64_t wake_started=0; // tick
    // Main-thread work: of the last whole wake, of its largest update, of the largest update so far.
    float last_wake_ms=0,last_wake_max_step_ms=0,max_step_ms=0;
    // The last wake's updates by phase: the first (blocks taken), its largest of the key reads, its largest of the GPU
    // upload (the vertices, a texture), the adoption, its largest actor placement.
    float phase_begin_ms=0,phase_keys_ms=0,phase_gpu_ms=0,phase_adopt_ms=0,phase_place_ms=0;
    uint16_t place_updates=0;
    // The key blocks of the model loadModel loaded last, if a unit's: sleepUnitAtLoad takes them.
    ResidencyKeyBlocks loading;
    int loading_model=-1;
    // HOST fault injection: the next wake fails at this step (1 data, 2 GPU, 3 adopt, 4 the last
    // member's instance, 5 taking its blocks).
    uint8_t fail_next_wake_at=0;
    // HOST memory figures (the fake platform has none): with room_override, the free normal heap
    // and free linear memory a wake sees.
    bool room_override=false;
    uint64_t room_normal=0,room_linear=0;
    // The state of a map without units; releases a reader still open (not the pending uploads).
    void reset();
};
enum class ResidencyWake : uint8_t { None, Woken, Failed };
// The directory of a unit's model files (chars/ or objs/ of the map).
inline const char* residencyDir(const ActorResidency& R, const ResidencyUnitState& unit) {
    return unit.object ? R.objs_dir : R.chars_dir;
}
// In loadActors, after model `model` (a listed unit) and its actors exist: register it and put it
// to sleep at once (no GPU upload has been drawn). Returns false when it is not a unit.
bool sleepUnitAtLoad(Actors* A, Renderer* r, uint16_t map, int model, const char* chars_dir);
// In loadDoors, after object model `model` (a listed object unit) placed its one instance in *slot:
// register it and put it to sleep at once (no frame has drawn it). The instance's transform is kept
// for its wakes. Returns false when it is not an object unit (it stays as placed).
bool sleepObjectAtLoad(Actors* A, Renderer* r, uint16_t map, int model, uint32_t instance, CharHandle* slot,
                       const char* objs_dir);
// In loadActors, after every enemy AI is attached: register the map's placement groups, mark their
// members and put each group to sleep (no frame has drawn it; the Lua environments are collected).
void sleepGroupsAtLoad(Actors* A);
// Every gameplay update: wake at most one needed unit (all of them with `all`, during map
// placement) and put far, quiet units to sleep. Returns what the wake did.
ResidencyWake updateActorResidency(Actors* A, Renderer* r, const Vec3& player, bool all);
// Free normal heap a wake of `unit` needs, reserves (and with `placement` the margin) included.
uint64_t residencyNormalNeed(const ResidencyUnitState& unit,bool placement);
// Linear bytes Burg's geometry budget leaves for wakes: the largest maxAwake(map) units' keys and
// meshes, less what awake and waking units already hold (preloadMap, after the placement's wakes).
// With the map's walkable `floor`, on a map whose units sleep by distance: what the place that needs most needs together.
uint32_t residencyLinearReserve(const Actors* A, const NavMesh* floor = nullptr);
// The whole roster only, before Burg's geometry budget reads linear memory: the linear keys of the awake
// character units move to the normal heap while it keeps, over kNormalReserve, kPlacementMargin (the rest of the
// map load) and kSettlePlayMargin, the group members still to place and the largest wake that may come (the
// people's too). The streamed world gets the linear bytes. Returns the bytes moved.
uint32_t settleResidencyKeys(Actors* A);
// Every sleeping unit could wake now and leave `geometry` linear bytes for the world: a roster map then keeps
// them all (whole_map) and reads no model during play.
bool residencyFitsWhole(const Actors* A, uint32_t geometry);
// The model's unit: actor_residency_tables' entry, or on a roster map (map_encounters) the unit of its enemy
// model, made on the first call. Null: the model is always resident.
const gameplay::actor_residency::Unit* residencyUnitFor(ActorResidency& R, const char* model);
// Linear bytes (keys and mesh) of the object units Burg's geometry budget leaves out now: those
// awake, waking, or asleep with their GPU upload still pending (until releaseResidencyGpu). It
// follows the units' state, so the load/release hysteresis keeps it from toggling at a radius.
uint32_t residencyGeometryClaim(const Actors* A);
// Linear bytes the awake and waking object units hold (preloadMap counts them as the budget's own:
// the claim takes them out again while it lasts).
uint32_t residencyObjectHeld(const Actors* A);
// The model's keys and mesh are in memory: it is no unit's, or its unit is awake.
bool residencyAwake(const Actors* A, int model);
// While the arena is sealed: the linear bytes of residencyLinearReserve's largest character units that
// no unit holds now (awake, waking, or asleep with its upload pending), which Burg's geometry budget
// may use; 0 otherwise. Applied by afterActorResidency.
uint32_t residencySealedCredit(const Actors* A);
// At Renderer::beginFrame's deferred release point: free the GPU uploads of units that slept.
void releaseResidencyGpu(Actors* A, Renderer* r);
// Map unload: free the pending uploads too (the renderer is idle by then).
void shutdownActorResidency(Actors* A, Renderer* r);
// True while actor `i` (a unit member) must keep its unit awake: combat, attack, shot, event.
// events=false: an event-held member (AI off; its map module keeps the event state) does not pin.
bool residencyPinned(const Actors* A, int i, bool events = true);
} // namespace ds::runtime
