#pragma once
#include "actor_state.h"
#include "runtime_diagnostics.h"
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
int enemyAiForActor(const Actors* a, int actor);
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
// Takes every block a wake of residency unit `unit` will hold, before it reads a byte: the key
// blocks its map load allocated (into residency.key_owner, each in its pool), and the reader's
// core and scratch blocks (probed, then freed for begin). False, holding nothing, when one fails.
bool reserveResidentModelKeys(Actors* A, int unit);
// Frees the reserved key blocks not handed to the reader yet.
void releaseResidencyReservation(ResidencyKeyOwner* owner);
// The keys of sleeping model `model` read again from its file (residencyDir: chars_dir, or objs_dir
// for an object unit) into
// residency.fresh, a new segmented copy for adoptCharacterKeys, into the blocks
// reserveResidentModelKeys took: begin opens it and reads the core block, each step reads about
// `byte_budget` key bytes.
LoadError beginResidentModelKeys(Actors* A, int model);
LoadError stepResidentModelKeys(Actors* A, uint32_t byte_budget, bool* done);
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
Vec3 applyMat34(const Mat34& m, const Vec3& v);
bool ladderClips(const CharacterData& c, CharacterController::LadderClip* out);
bool ladderSlideClips(const CharacterData& c, CharacterController::LadderClip* out);
bool attackWindow(const CharacterData& c, int anim, float* w0, float* w1);
bool hasMappedAttackWindow(const CharacterData& c, int anim);
int nearestTarget(const Actors* A, const Vec3& p, float* dist);
bool actorActive(const Actors* A, int i);
Vec3 actorFeet(const Actors* A, int i);
uint32_t lockCandidates(const Actors* A, LockCandidate* out, uint32_t max);
LockTargetState lockState(const Actors* A, int i);
uint32_t lockIdentity(const Actors* A, int i);
bool syncNpcVariant(Actors*,EnemyAiRuntime&);
int playerWeaponBlade(const CharacterData& c,uint32_t weapon);
bool playerEquipmentPresent(const CharacterData& c,uint32_t item,bool left);
int bindPlayerEvades(Actors* A,CharacterController& player,const SourceActionInputs& inputs,unsigned weight_class);
void bindPlayerReactionWindows(Actors* A,CharacterController& player,const SourceActionInputs& inputs,uint32_t shield);
bool startPlayerAttack(Actors* A, CharacterController* player, uint32_t weapon, bool heavy, float yaw,uint32_t shield=0,const CharacterStats& stats={},uint32_t context=0);
bool updatePlayerAttack(Actors* A, const CharacterController& player);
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
void applyHits(Actors* A, CharacterController* player, ProgressionState& progression, const WorldCollision& collision,
               uint32_t frame, DeferredLog* log, PlayerEffects* effects=nullptr);
void updateNpcAttacks(Actors* A, const CharacterController& player, float dt, const WorldCollision& world);
bool playHollowLocomotion(Actors* A, Actor& a, uint32_t id);
void updateHollowAi(Actors* A, const CharacterController& player, float dt, uint32_t frame, NavMesh& navmesh,
                    NavQuery& nav_query, const CollisionQuery& collision, const WorldCollision& world,bool player_using_item);
void logSlowAiFrame(Actors* A, uint32_t frame, float total_ms);  // one bounded line when the frame's AI was slow
// Lua garbage the AI may keep between collections, from the free normal heap (OriginalAi::setGarbageBudget).
void updateAiGarbageBudget(Actors* A, uint32_t frame, size_t max_bytes);
void emitPlayerBomb(Actors* A,BombUse& use,const CharacterController& player,ProgressionState& inventory,
                    const CollisionQuery& collision,bool locked,Vec3 target);
void emitPlayerArrow(Actors* A,BowUse& bow,const CharacterController& player,ProgressionState& inventory,
                     const CollisionQuery& collision,bool aimed,Vec3 sight,const Vec3* precision_eye=nullptr);
void updateNpcProjectiles(Actors* A,const CharacterController& player,const CollisionQuery& collision,float dt);
void updateNpcAttackMotion(Actors* A,const CharacterController& player,const NavMesh& navmesh,const CollisionQuery& collision);
void updateNpcSwings(Actors* A);
void respawnActors(Actors* A, const ProgressionState* progression = nullptr);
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
