#pragma once
#include "actor_state.h"
#include "gameplay/character/player_magic.h"
#include "runtime_diagnostics.h"
#include <cstring>
namespace ds::gameplay { class MapFallTriggers; }
namespace ds::runtime {
using ds::app::DeferredLog;
const char* collisionPartName(const void* ctx, uint32_t i);
int currentPart(const CollisionWorld& world, const Vec3& eye, bool asylum_water_rules=false);
float asylumHollowHp(uint32_t entity_id);
HollowAiSettings asylumHollowAiSettings(uint32_t entity_id);
bool arrowWindow(const CharacterData& c,int anim,float* time,int* dummy);
uint32_t actorAnimationId(const Actor& actor,const CharacterData& data,uint32_t base);
uint32_t actorIdleAnimationId(const Actor& actor,const CharacterData& data,bool resting);
const char* hitResultName(HitResult r);
int npcBlade(const CharacterData& c, uint32_t mask);
// The actor's AI slot, or -1. Asked for every actor several times a frame: the slot it was given first, the search
// only when that is not it.
int findEnemyAi(const Actors* a, int actor);
inline int enemyAiForActor(const Actors* a, int actor) {
    if (actor >= 0 && actor < kMaxActors) {
        const int slot = a->actors[actor].ai_slot;
        if (slot >= 0 && slot < a->enemy_ai_count && a->enemy_ai[slot].actor == actor) return slot;
    }
    return findEnemyAi(a, actor);
}
// The rows of the source tables for the actor's key.
void bindSourceRows(const Actor& a);
inline const SourceRows& sourceRows(const Actor& a) {
    if (a.rows.revision != map_encounter::g_revision || a.rows.key != a.progression_key) bindSourceRows(a);
    return a.rows;
}
// The MSB part name of an actor's placement (its instance carries the same name while awake).
inline const char* partName(const Actors& A,const Actor& a) { return A.models[a.model].data.instances[a.instance].name; }
const char* targetName(const Actors* A, int target);
void observePlayerCombat(Actors* actors,uint32_t source_mask);
bool publishOscarDialogue(ds::ui::DualScreenUI& ui, const OscarController& controller,
                          const OscarDialogueBank& bank);
bool nearAsylumBonfire(uint32_t entity,Vec3 player);
const char* gameplayContextPrompt(const Actors& actors, const CharacterController& player,
                                 const ProgressionState& progression, bool oscar_choice_pending,
                                 const Vec3& starting_treasure_pos);
bool segmentHitsExpandedAabb(const Vec3& a, const Vec3& b, const float* mn, const float* mx, float radius);
bool asylumScenePartHidden(const dsf::Part& part, const ProgressionState& progression);
void filterAsylumSceneObjects(const SceneData& scene, const ProgressionState& progression, DrawList* list);
uint32_t asylumDoorEntity(const char* name);
int asylumDoorIndex(const Actors& actors, uint32_t entity_id);
bool f2EastRouteSideAction(const Actors& actors, const CollisionWorld& collision,
                           const Vec3& feet, const Vec3& facing, int* door_out, DoorAction* action_out);
void printOverlayStatic(bool diagnostic = false, bool actor = false);
void printOverlayLine(int line, const Profiler& prof, const SceneData& s, const Config& cfg, const FreeCamera& cam,
                      const DrawList& dl, const StreamStats& ss, const RenderStats& rs, const Renderer& r,
                      const CollisionData& cd, int part, int env, bool use_groups, bool fog, bool markers,
                      const char* point, const Benchmark& bench, const Actors& actors, float anim_ms,
                      const CharacterController* player, const GameplayFrame& game_frame, bool paused, bool avatar_ready);
int loadModel(Actors* A, Renderer* r, const char* dir, const char* name, uint32_t* max_bones);
// The Bell Gargoyle's severed tail c5352 (maps/<map>/chars/c5352): loaded into the next model slot with
// one hidden instance (Actors::gargoyle_tail), its texture borrowed from c5350; the model index, or -1
// (logged). freeGargoyleTail releases it again (model, instance, GPU upload). Burg only, during play,
// under the roof claim (BurgModule).
int loadGargoyleTail(Actors* A, Renderer* r, const char* map_dir);
void freeGargoyleTail(Actors* A, Renderer* r);
// Takes every block a wake of residency unit `unit` will hold, before it reads a byte, into
// residency.key_owner: the key blocks its map load allocated, each in its pool, and the reader's
// core and scratch blocks. False, holding nothing, when one fails.
bool reserveResidentModelKeys(Actors* A, int unit);
// Moves the linear key blocks of awake unit `unit` to the normal heap, in clip order, while each fits in
// `room` bytes; its next wakes take them there too. Returns the bytes moved. Between frames only.
uint32_t moveResidentModelKeys(Actors* A, int unit, uint64_t room);
// Frees the reserved key blocks not handed to the reader yet.
void releaseResidencyReservation(ResidencyKeyOwner* owner);
// The next piece of the wake in progress (residency.read, ResidencyRead::Kind), of residency.waking's file or texture
// `next_texture`: handed to the wake's thread, or done before the call returns when `here`, or without a thread.
// The keys go into residency.fresh, a new segmented copy for adoptCharacterKeys, in the blocks
// reserveResidentModelKeys took. False: the unit's model cannot be read this way.
bool readResident(Actors* A, ResidencyRead::Kind kind, uint32_t byte_budget, bool here);
// Once residency.worker is idle: ends that piece on the main thread (frees what the thread gave back, logs) and returns
// its result; `done` when every key is read. A texture's file stays in residency.read for the caller to free.
LoadError finishResidentRead(Actors* A, bool* done);
// Frees the linear blocks the wake's thread gave back. Main thread, the worker idle.
void freeGivenBack();
// What a wake of model `model` takes: keys by pool, the reader's core and scratch blocks, mesh and
// textures; the map load's own figures where it recorded them, else a bound from the metadata
// (keys as allocateWakeKeys places them, before compaction).
void boundResidentModel(const Actors* A, int model, ResidencyUnitState* unit);
void loadDoors(Actors* A, Renderer* r, DIR* d, const char* dir, const Config& cfg, CollisionWorld* collision,
               const ProgressionState* progression, uint32_t* max_bones);
void loadActors(Actors* A, Renderer* r, const char* map_dir, const Config& cfg, CollisionWorld* collision,
                const ProgressionState* progression);
void logCombatDecision(bool enabled,uint32_t entity,CombatPressure& p,const CombatDecisionSample& s,float dt,
                       const OriginalGoalPlan& queue,uint8_t cursor);
void logCombatPressure(bool enabled,uint32_t entity,const CombatPressure& p,const OriginalGoalCounters& goals,
                       uint32_t decisions,uint32_t interrupts,uint32_t responses);
void freeActors(Actors* A, Renderer* r);
void logBurgActorMemory(const Actors& actors,const char* stage);
int animationIndex(const CharacterData& c, uint32_t id);
bool actionClip(const CharacterData& c, uint32_t id, CharacterController::ActionClip* out);
// The way a clip walks round something; false: it goes straight ahead, and nothing is written.
bool actionPath(const CharacterData& c, uint32_t id, CharacterController::ActionClip::Path* out);
Vec3 applyMat34(const Mat34& m, const Vec3& v);
bool ladderClips(const CharacterData& c, CharacterController::LadderClip* out);
bool ladderSlideClips(const CharacterData& c, CharacterController::LadderClip* out);
bool attackWindow(const CharacterData& c, int anim, float* w0, float* w1);
bool hasMappedAttackWindow(const CharacterData& c, int anim);
int nearestTarget(const Actors* A, const Vec3& p, float* dist);
bool actorActive(const Actors* A, int i);
Vec3 actorFeet(const Actors* A, int i);
// Its feet, or the ground above them where its place lies under the floor (Actor::sunk): what sights and shots go by.
Vec3 actorGround(const Actors* A, int i);
uint32_t lockCandidates(const Actors* A, LockCandidate* out, uint32_t max);
LockTargetState lockState(const Actors* A, int i);
uint32_t lockIdentity(const Actors* A, int i);
bool syncNpcVariant(Actors*,EnemyAiRuntime&);
// The animation set of one of the enemy's effects (0: its NpcParam set). False: not an effect of its sets.
bool setStance(Actors*,Actor&,uint32_t effect);
// The set it spawns with; an enemy without sets keeps its NpcParam clips.
void resetStance(Actors*,Actor&);
// The effects and part switches (TAE 66, 67 and 233) its clip has passed since the last call.
void updateStance(Actors*,Actor&);
// A set that sleeps on dry ground (dsf::kStanceWet) follows the floor under its enemy.
void updateWetStance(Actors*,Actor&,const Vec3& feet,const CollisionQuery&);
// TAE state of its clip: 7 no turning, 24 no flinch, 49 no lock-on. Read for enemies with animation sets only.
bool stanceFlag(const Actors*,const Actor&,int32_t flag);
int playerWeaponBlade(const CharacterData& c,uint32_t weapon);
// The player character as its clips, TAE windows and hit volumes are read: the weapon pack view over
// the c0000 player model once it is built, else the model itself (another avatar, or before the first
// commit). The view's tables change at commitPlayerWeaponPacks: never keep a reference, a clip index
// or a hit volume index across it. Requires player_model >= 0.
inline const CharacterData& playerView(const Actors* A) {
    const CharacterData& base=A->models[A->player_model].data;
    const CharacterData& view=A->weapon_packs.view();
    return A->weapon_packs_active && view.anim_count && view.info==base.info ? view : base;
}
// The class pack of an item (wp_aNN.dsa, player_files.h): a weapon's motion group, which holds
// its clips (and its mesh when it is not baked into c0000); 48 for a shield not baked into c0000, whose
// mesh-only pack holds no clips (shield clips stay in c0000); 0 for no item, a baked shield, the bow
// (a44) or an unsupported item.
uint8_t weaponPackGroup(uint32_t item);
// Requests the packs of the active right and left hand from weapon_packs (unchanged hands: no-op).
void requestPlayerWeaponPacks(Actors* A,const ProgressionState& progression);
// The rolls of the Dark Wood Grain Ring (loadout_source::kNimblePack) while it is worn at a light load.
void requestPlayerRollPack(Actors* A,const ProgressionState& progression);
// The guard of the weapon held in both hands (0: none is); its first clip id once the pack is in the view, else 0.
uint32_t requestPlayerGuardPack(Actors* A,uint32_t weapon);
// The pack of the clips of seldom actions: a bonfire's list of places is open, or Repair Powder lies in a quick slot or is
// used from the list (GameRuntime::useListedItem).
void requestPlayerSparePack(Actors* A,bool wanted,bool stone=false,bool lens=false);
// Pins the clip pack (wp_a200 and up, magic_source::CastClip::pack) of the selected spell while a hand
// holds a catalyst that casts it, and unpins the one before. Cheap when nothing changed.
void requestPlayerCastPack(Actors* A,const ProgressionState& progression);
// Null when a player attack with `weapon` may start as far as its class pack goes; else the refusal
// reason: "weapon-pack-memory" (the pack's load failed out of memory and waits for, or runs, its
// retry: WeaponPackResidency::outOfMemory), "weapon-pack-loading" (the pack is not in the view yet, or
// failed otherwise), "weapon-pack-clips" (the committed pack lacks a required class clip) or
// "weapon-pack-item" (the committed pack does not declare the weapon's mesh bit or blade,
// packWeaponPresent).
const char* playerWeaponRefusal(const Actors* A,uint32_t weapon);
// True for every playerWeaponRefusal reason: the input paths (attack, left attack, parry, critical)
// post weaponPackRefusalMessage once per refusal and log it once.
inline bool weaponPackRefusal(const char* reason) {
    return reason && (!std::strcmp(reason,"weapon-pack-loading") || !std::strcmp(reason,"weapon-pack-clips") ||
                      !std::strcmp(reason,"weapon-pack-item") || !std::strcmp(reason,"weapon-pack-memory"));
}
// The UI message of a weaponPackRefusal reason: "Not enough memory" for "weapon-pack-memory", else
// "Weapon not ready".
inline const char* weaponPackRefusalMessage(const char* reason) {
    return reason && !std::strcmp(reason,"weapon-pack-memory")?"Not enough memory":"Weapon not ready";
}
// Burg's geometry budget and the player's weapon packs (preloadMap, afterActorResidency). The linear key
// bytes the packs hold at the map load count as the budget's own (weaponPackLinearHeld); the claim takes
// them out again, with what out-of-memory loads still need (WeaponPackResidency::outOfMemoryNeed). While
// the residency changes (WeaponPackResidency::busy: a class swap releases the old pack, then streams the
// new one or waits for its retry) the claim never drops below its value before the change, so the bytes
// the old pack frees stay out of the geometry budget for the new one, and the claim moves only when the
// new pack needs more. Once nothing changes the claim is what the packs hold (it may then drop, and the
// streamer gets the difference). Updates weapon_pack_settled_claim. Both 0 without packs.
inline uint32_t weaponPackLinearHeld(const Actors* A) {
    const size_t held=A->weapon_packs_active?A->weapon_pack_key_budget.linear_bytes:0;
    return held<UINT32_MAX?uint32_t(held):UINT32_MAX;
}
inline uint32_t weaponPackGeometryClaim(Actors* A) {
    if(!A->weapon_packs_active){A->weapon_pack_settled_claim=0;return 0;}
    const uint64_t live=uint64_t(weaponPackLinearHeld(A))+A->weapon_packs.outOfMemoryNeed();
    const uint32_t now=live<UINT32_MAX?uint32_t(live):UINT32_MAX;
    if(!A->weapon_packs.busy()){A->weapon_pack_settled_claim=now;return now;}
    return now>A->weapon_pack_settled_claim?now:A->weapon_pack_settled_claim;
}
// Frame boundary: commits weapon_packs over the player model. When the view changed it re-resolves
// every cached player clip and hit volume index by clip id (pose, sound scan, guard layer, swing,
// critical pair), ends an action whose clip left the view (the player returns to idle; a released
// clip is never sampled), checks the required clips of each newly ready class and logs the memory.
// True when the view changed.
bool commitPlayerWeaponPacks(Actors* A,CharacterController* player);
// One line: requests, readiness and memory of the packs and of the composite view.
void logPlayerWeaponPacks(const Actors* A,const char* stage);
// The required clips of the ready classes of the active hands (player_loadout) in the view: a class
// whose pack lacks one is refused (playerWeaponRefusal "weapon-pack-clips") and logged.
void checkPlayerWeaponClasses(Actors* A);
// Baked items (Equipment.pack_bit == kNoPackBit): c's materials hold the item's c0000 display bit and,
// for a melee weapon, c (the player view) holds its blade hit volume. False for a pack item.
bool playerEquipmentPresent(const CharacterData& c,uint32_t item,bool left);
// Any item in `left` or the right hand. Baked items: the rule above on playerView. Pack items: the pack
// of Equipment.pack_group is not failed (a load that failed out of memory counts as loading: it is
// retried) and, once it is in the view, declares the item (packWeaponPresent); while it is still
// loading the item may be equipped and its attacks are refused ("weapon-pack-loading", or
// "weapon-pack-memory") until it is ready.
bool playerEquipmentPresent(const Actors* A,uint32_t item,bool left);
// The pack item `item` is drawable and usable: `pack` has a material with its pack bit and, for a
// melee weapon, both the pack and the view (whose hit volumes the attack sweeps read) hold its blade.
bool packWeaponPresent(const CharacterData& pack,const CharacterData& view,uint32_t item);
// Frame boundary, after commitPlayerWeaponPacks: detaches the GPU copy of every pack that left the view
// or no longer holds the mesh of an equipped item (packDisplayMask 0) or whose wanted parts changed,
// and uploads the equipped parts of each pack item (`right` weapon, `left` shield) once it is in the
// view (once, not per frame; logged with a reason). The vertices are read from the pack file the pack
// was loaded from (same header and size, else the upload fails and is not retried for those parts;
// the weapon stays usable). A baked weapon of a pack group uploads nothing. `in_steps` (during play): the call
// that starts an upload reads its vertices only, each later one imports a texture; it is drawn once all are there.
void syncPlayerWeaponPackGpu(Actors* A,Renderer* r,uint32_t right,uint32_t left,bool in_steps=false);
// Worn pack armor (Head..Legs ids in `armor`, any level): loads ar_<id>.dsa (player_files.h) for every pack armor piece not yet loaded and detaches the others. Synchronous: a map load
// or an equipment change, never per frame. False when a wanted piece failed (logged; it draws nothing).
bool syncPlayerArmorPacks(Actors* A,Renderer* r,const uint32_t armor[4]);
// The object Chameleon shows instead of the player: loads the map's when `worn` turns on, frees it like an armor pack when it
// ends. Synchronous at the change, a comparison otherwise. A map without the file draws the player see-through (logged).
void syncPlayerDisguise(Actors* A,Renderer* r,const char* map_dir,bool worn);
// The animated weapons of both hands (weaponRigModel): loads we_<model>.dsa when a hand holds another one and
// detaches the old one. Synchronous at the change, a comparison otherwise. A load that ran out of memory is tried again
// after WeaponPackResidency::kOomRetryWait frames, each time twice as long, up to kOomRetryMaxWait.
void syncPlayerWeaponRigs(Actors* A,Renderer* r,uint32_t right,uint32_t left);
// After beginFrame: frees the detached rigs; all (map unload): also those in use.
void releasePlayerWeaponRigs(Actors* A,Renderer* r,bool all);
// The rig of `item` in that hand; null while it is not loaded or for a rigid weapon.
const CharacterData* playerWeaponRig(const Actors* A,uint32_t item,bool left);
// Why a weapon that strikes with its rig (a whip) cannot, as a weaponPackRefusal reason: "weapon-pack-memory" while the load
// is tried again, "weapon-pack-loading" when the file failed or the hand has just changed; null: the rig is there.
const char* weaponRigRefusal(const Actors* A,uint32_t item,bool left);
// The hand bone that holds it: L_Weapon for the left weapon and for a bow (its string hand is the right one).
int weaponRigHand(const Actors* A,uint32_t item,bool left);
// Poses both rigs at the player's clip and time, on the hand bones of scratch_model (updatePlayerPose).
void posePlayerWeaponRigs(Actors* A,uint32_t clip,float time);
// What sweepPlayerWhipFrame needs of the whip in that hand; rig null when it is not loaded.
WhipPose playerWhipPose(const Actors* A,uint32_t item,bool left,uint32_t clip);
// The armor pack file of `armor` is on the card (an armor change is refused if not).
bool playerArmorPackAvailable(const Actors* A,uint32_t armor);
// The material parts of one pack that the equipped items draw (characterPartVisible mask).
struct PackMeshWant {uint8_t group;CharacterDisplayMask parts;};
// The same for explicit wants (count <= kMaxPacks; tests, and the item overload above).
void syncPlayerWeaponPackGpu(Actors* A,Renderer* r,const PackMeshWant* wants,uint32_t count,bool in_steps=false);
// After beginFrame: frees the copies detached before it. all (map unload, after the GPU is idle): also
// the copies in use.
void releasePlayerWeaponPackGpu(Actors* A,Renderer* r,bool all);
// The pack draws of the player for the right weapon and left item (0 when the left hand is hidden):
// one per resident pack copy with a non-zero packDisplayMask, none for baked items, plus one
// left_hand draw (leftWeaponPackMask; A->player_left_skin) for a pack weapon held in the left hand.
struct PlayerPackDraw {const CharacterGpu* gpu;uint8_t group;CharacterDisplayMask mask;bool left_hand=false;};
uint32_t playerWeaponPackDraws(const Actors* A,uint32_t right,uint32_t left,PlayerPackDraw* out,uint32_t capacity);
// player_left_skin = player_skin with R_Weapon on L_Weapon (leftHandFrame); false without the frame.
bool updatePlayerLeftSkin(Actors* A);
// The mask of a second c0000 draw (player_left_skin) showing a baked right-hand weapon held in the
// left hand; 0 when `left` is not one or the model has always-drawn (part 0) materials.
// Logs once per item when it refuses an equipped baked left weapon.
CharacterDisplayMask playerLeftWeaponMask(Actors* A,uint32_t left);
int bindPlayerEvades(Actors* A,CharacterController& player,const SourceActionInputs& inputs,unsigned weight_class);
// Gives the player the clip of the blow just taken (hit_reactions.h): at once from the reaction pack, a death as soon as its
// own pack is loaded. Cheap when nothing waits.
void bindPlayerReaction(Actors* A,CharacterController& player,const SourceActionInputs& inputs,bool petrified);
void bindPlayerReactionWindows(Actors* A,CharacterController& player,const SourceActionInputs& inputs,uint32_t shield,
                               uint32_t two_hand_family=0);
bool startPlayerAttack(Actors* A, CharacterController* player, uint32_t weapon, bool heavy, float yaw,uint32_t shield=0,const CharacterStats& stats={},uint32_t context=0);
// The left weapon's attack (Command::LeftLight). Refusals in A->player_admission: a weapon pack
// reason (weaponPackRefusal), "left-hand-unsupported" (no source row; logged once per equip), others.
bool startPlayerLeftAttack(Actors* A,CharacterController* player,uint32_t left,uint32_t right,float yaw,const CharacterStats& stats={});
bool updatePlayerAttack(Actors* A, const CharacterController& player,const CollisionQuery* map=nullptr,const CollisionFilter& walls={});
// The swing whose root met a wall since: the weapon bounces and wears. False without one.
bool bouncePlayerOffWall(Actors* A,CharacterController* player,ProgressionState& progression);
// Launches the TAE2 bullet that updatePlayerAttack captured this frame (Drake Sword R2).
void emitPlayerBullet(Actors* A,const CharacterController& player,const CollisionQuery& collision);
bool startPlayerBackstab(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&,
                        const CollisionQuery&,const WorldCollision&);
bool startPlayerRiposte(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&,
                        const CollisionQuery&,const WorldCollision&);
bool startPlayerParry(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&);
bool updatePlayerParry(Actors*,const CharacterController&,const WorldCollision&);
bool applyPlayerParry(Actors*,CharacterController&,int,const WorldCollision&,uint32_t);
bool startPlayerBackstep(Actors*,CharacterController&,uint32_t,uint32_t,const CharacterStats&);

void updatePlayerBackstab(Actors*,CharacterController&,float,const CollisionQuery&,const WorldCollision&,uint32_t);
void cancelPlayerBackstab(Actors*,CharacterController* player=nullptr,const char* reason="owner-release");
int actorOfCombatant(const Actors* A, int combatant);
int gargoyleOfCombatant(const Actors* A, int combatant); // Bell Gargoyle index 0/1, -1 if none
void playIdle(Actors* A, Actor& a, float fade);
void endNpcSwing(Actors* A, Actor& a);
// What a blow or a hazard does to an NPC once its damage is known: HP, reaction clip, death with the reward (none for a
// helper), AI event. Flinch None: its poise held.
enum class NpcFlinch : uint8_t { None, Light, Heavy };
struct NpcBlow { int clip=-1;uint32_t receiving=0,reward=0;bool reacts=false; };
NpcBlow receiveNpcBlow(Actors* A,int actor,float damage,NpcFlinch flinch,ProgressionState& progression,const WorldCollision& collision);
// Poison, toxic and bleed of the player's weapons on enemies and bosses, once per simulation step.
// Enemies that step off a ledge of their way (actor_fall.cpp).
NavFilter enemyWays(const Actor& a);
void startEnemyFall(Actors* A,EnemyAiRuntime& ai,const Vec3& feet,const Vec3& way);
void advanceEnemyFalls(Actors* A,ProgressionState& progression,const WorldCollision& collision,const CollisionQuery& query,
                       const gameplay::MapFallTriggers& lethal,float dt);
void advanceRevivals(Actors* A,ProgressionState& progression,const WorldCollision& collision,float dt); // skeletons, actor_revival.cpp
void advanceEnemyAilments(Actors* A,ProgressionState& progression,const WorldCollision& collision,float dt);
bool npcEvades(const Actors* A,int actor);               // the invulnerable part of a human's roll or step
void npcGuardCuts(const EnemyAiRuntime& ai,uint32_t key,float cuts[3]);  // magic, fire and lightning cut of its raised guard, %
void npcGuardReaction(Actors* A,int actor,uint8_t damage_level,bool broken);
// The attack row of a shot's contact, 0 for one that harms nobody. Encounter data keeps one row per bullet: a blast
// whose own row it lacks strikes with the bullet's.
uint32_t shotAttack(const ProjectilePool::Shot& shot,ProjectilePool::Phase by,uint32_t caster);
void applyHits(Actors* A, CharacterController* player, ProgressionState& progression, const WorldCollision& collision,
               uint32_t frame, DeferredLog* log, PlayerEffects* effects=nullptr);
void updateNpcAttacks(Actors* A, const CharacterController& player, float dt, const WorldCollision& world);
// Ring of the Evil Eye (native 0x32D6F0): HP the player gets for the deaths seen since the last call.
float sweepDeathsForEvilEye(Actors* A, const ProgressionState& progression, bool player_alive, float dt);
bool playHollowLocomotion(Actors* A, Actor& a, uint32_t id);
void updateHollowAi(Actors* A, const CharacterController& player, float dt, uint32_t frame, NavMesh& navmesh,
                    NavQuery& nav_query, const CollisionQuery& collision, const WorldCollision& world,bool player_using_item);
void logSlowAiFrame(Actors* A, uint32_t frame, float total_ms);  // one bounded line when the frame's AI was slow
// Lua garbage the AI may keep between collections, from the free normal heap (OriginalAi::setGarbageBudget).
void updateAiGarbageBudget(Actors* A, uint32_t frame, size_t max_bytes);
void emitPlayerBomb(Actors* A,BombUse& use,const CharacterController& player,ProgressionState& inventory,
                    const CollisionQuery& collision,bool locked,Vec3 target,int lock_id=-1,PlayerEffects* effects=nullptr);
// Releases the spell SpellUse cued this frame: a projectile from the cast point toward the lock (or
// straight ahead; lock_id: the lock-on id a homing shot follows), a blast around the player, an effect on
// the player or a coating of the right weapon. Uses one charge of the attuned spell on success.
// Karmic Justice breaks out around the player; power: of the talisman it was cast with.
void emitRetort(Actors* A,const CharacterController& player,float power);
// Returns the spell when it is one the owner of the map carries out (kReturn), 0 otherwise.
uint32_t emitPlayerSpell(Actors* A,SpellUse& use,CharacterController& player,ProgressionState& progression,PlayerEffects& effects,
                     const CollisionQuery& collision,bool locked,Vec3 target,int lock_id=-1);
void emitPlayerArrow(Actors* A,BowUse& bow,const CharacterController& player,ProgressionState& inventory,
                     const CollisionQuery& collision,bool aimed,Vec3 sight,const Vec3* precision_eye=nullptr);
// The bullets of an enemy's or a boss's clip that leave their muzzles after the clip time `from`, up to its present one
// (-1: from its start on), towards `target`; `foe` is the lock-on id homing ones follow. `muted`: BossActor::mutedAttacks.
void releaseProjectiles(Actors* A,int attacker,uint32_t key,const CharacterData& cd,AnimHandle h,float from,const Mat34& world,
                        const Vec3& target,int foe,uint16_t muted=0);
// Homing soul masses follow their caster and start at whom his side fights. Before updateNpcProjectiles.
void updateSoulMasses(Actors* A,const CharacterController& player,const CollisionQuery& collision,float dt);
void updateNpcProjectiles(Actors* A,const CharacterController& player,const CollisionQuery& collision,float dt);
void updateNpcAttackMotion(Actors* A,const CharacterController& player,const NavMesh& navmesh,const CollisionQuery& collision,float dt);
void updateNpcSwings(Actors* A);
void respawnActors(Actors* A, const ProgressionState* progression = nullptr);
void reviveActor(Actors* A, int actor);  // one enemy again, at its placement; a spawner of the map brings it back
// Clears an AI's pursuit, path, pending reactions and guard pose (not its controller or HP).
void resetEnemyAiRuntime(Actors* A, EnemyAiRuntime& ai);
// EnemyAiRuntime::awake: allocated (value-initialised) when absent; false when the heap refuses.
bool acquireEnemyAiAwake(EnemyAiRuntime& ai);
// Frees it; the controller's windows must have ended (retire, endNpcSwing).
void releaseEnemyAiAwake(EnemyAiRuntime& ai);
void updatePlayerPose(Actors* A, const AnimationRequest& request, const LayerRequest& layer);
void pushSound(Actors* A, const TaeSoundCue& cue, const Vec3& pos, uint32_t clip, const char* emitter,
               uint32_t event_type);
void queueSound(Actors* A, const AnimEvent& ev);
void queuePlayerSounds(Actors* A, const Vec3& pos);
float updateActors(Actors* A, float dt, const VisParams& vp, const Config& cfg);
bool insideAsylumRollingRegion(const Vec3& p);
void updateAsylumRollingBall(Actors* A, ProgressionState* progression, CharacterController* player,
                             CollisionWorld* collision, int wall_part, float dt, bool enabled);
void placeAtEntity(FreeCamera* cam, const dsf::Entity& e);
}
