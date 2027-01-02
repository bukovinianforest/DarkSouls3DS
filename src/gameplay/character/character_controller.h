#pragma once

#include "../core/world_collision.h"
#include "combat_resources.h"
#include "hit_reactions.h"

namespace ds::gameplay {

enum class CharacterState { Idle, Moving, Running, Rolling, Staggered, Dead, Jumping, Acting, Climbing };

// Another character's body for the player to keep out of: an upright cylinder on its feet.
struct Body {
    Vec3 feet;
    float radius = 0.35f;
    float height = 1.7f;
};

struct PlayerInput {
    float move_x = 0, move_z = 0;
    bool run = false;
    bool guard = false;  // held: raises the shield while standing or walking (not running)
    bool roll = false;  // pressed edge; consume once, even when several fixed ticks run
    bool jump = false;  // pressed edge, same rule; only a run (or one just ended) turns into a jump
    bool attack = false;  // an attack waits for the current action to let it through: it goes before walking and guarding
    bool ladder_slide = false; // ordinary B press, admitted only by the ladder owner
    // Lock-on: standing and walking face lock_target (the target's feet) and the stick strafes (back
    // steps keep the facing); running, evades and jumps still go along the stick.
    bool lock_on = false;
    Vec3 lock_target;
    // Live characters the player cannot walk through (the app's array, read during update only); the
    // world's collision still has the last word, so a body never pushes the player into a wall.
    const Body* bodies = nullptr;
    int body_count = 0;
};

struct MovementSettings {
    float walk_speed = 2.2f, run_speed = 4.5f, roll_speed = 5.5f;
    float roll_duration = 0.65f, roll_cost = 25.0f;
    float invulnerable_start = 0.10f, invulnerable_end = 0.35f;
    float sprint_cost_per_second = 20.0f, stamina_regen = 18.0f;
    float gravity = 18.0f, terminal_speed = 25.0f;
    // step_height: stairs of the maps have risers of up to 0.21 m; with 0.40 m a runner climbed rubble and kerbs.
    // step_down: an edge this low is walked down without leaving the ground.
    float radius = 0.32f, height = 1.65f, step_height = 0.30f, step_down = 0.40f;
    // running jump: 4.6 m/s up (about 0.6 m high, 0.5 s in the air, 2.3 m at run speed), keeps the run's
    // horizontal speed, no steering in the air; allowed while running or within run_jump_window after
    float jump_speed = 4.6f, jump_cost = 15.0f, run_jump_window = 0.35f;
    float action_align_time = 0.25f;  // an action steps onto its stand point and turns within this time
    // on a ladder the feet stay this far before its face (the ladder clips' hands and feet reach about
    // 0.42 m ahead of the root); the stick past ladder_stick (forward / back) climbs
    float ladder_standoff = 0.42f, ladder_stick = 0.5f;
    // Port policy (slopes and stairs): walking/running on the ground keeps its flat speed along the
    // surface, and a source clip plays as much slower. The grade is measured from the feet's own recent
    // ground motion (stair treads have flat normals). DSR moves the player with a Havok
    // hkpCharacterProxy (RTTI 0x1BD8880) whose plane projection is not recovered here.
    bool surface_speed = true;
    float surface_grade_max = 1.0f;     // rise/run cap (45 degrees): at most 1/sqrt(2) of flat speed
};

// Guard and hit reactions. Example values (no original tables); the app sets the reaction times
// from its clips' durations.
struct CombatSettings {
    float guard_raise_time = 0.12f;      // s the guard must be held before it blocks
    float guard_half_angle = 1.31f;      // rad (75 deg) either side of the facing: hits from there are blocked
    float guard_walk_scale = 0.55f;      // walk speed while guarding
    float guard_regen_scale = 0.35f;     // stamina regeneration while guarding
    float block_stamina_per_damage = 1.0f;  // a blocked hit costs this much stamina per point of damage
    float block_recoil = 0.3f;           // s a blocked hit holds the character in place (guard stays up)
    float stagger_time = 0.45f;          // s of the hit reaction
    float guard_break_time = 1.2f;       // s of the reaction to a hit the stamina could not block
    float death_time = 2.0f;             // s of the death clip; the character stays Dead afterwards
    float physical_guard_fraction = 1.0f; // supported shield physical cut; default preserves existing callers
    float source_defense[7]{}; // neutral/strike/slash/thrust/magic/fire/lightning; selected source loadout
    float damage_taken=1; // damage cut rate of the worn pieces, on every channel after defense
    float noise=1; // how loud the player's animations are for enemies (equippedNoise)
    float sight=1; // how far enemies see the player, a rate of their eye distance (equippedSight, applyPlayerBuff)
    float channel_taken[4]={1,1,1,1}; // physical/magic/fire/lightning rate of a timed effect (applyPlayerBuff)
    float source_guard[4]{}; // physical/magic/fire/lightning shield fractions
    // Opt in only for the source-bound player. Legacy fixtures/controllers keep
    // their existing public float resource behavior.
    bool native_stamina=false;
    float native_regen=0,load_regen_scale=1,stamina_floor=0;
    uint8_t source_movement_class=0; // 0: legacy; source class4 has no dash/superDash
    float sprint_exhaustion_seconds=0;
    bool source_poise=false;
    float poise_max=0,poise_recovery=0;
    uint8_t source_guard_level=0,source_guard_motion=0;
    uint8_t source_guard_weapon_motion=0; // EquipParamWeapon.wepmotionCategory, not guardmotionCategory
    bool source_guard_requirements_met=true; // supported one-hand Knight shields
    bool source_guard_two_handed=false;
    uint32_t source_guard_family=0; // the clips of the guard with both hands (kTwoHandGuardPack): 100000, 120000, 130000
};

struct HitInfo {
    float damage = 0;
    Vec3 from;                 // the attacker's feet: the guard blocks hits from in front
    bool unblockable = false;
    float stamina_damage = -1; // source AtkParam stamina damage; negative retains legacy damage-based cost
    float blocked_damage = -1; // already defended per-channel shield chip; negative keeps legacy physical-only cut
    float poise_damage = -1; // negative: unsupported source/legacy hit, retain the existing reaction
    int8_t guard_action = -1; // native GetGuardLevelAction (0/1/3/4), -1 retains legacy pose
    int8_t source_damage_level = -1; // source guard-break damage query; negative retains legacy hit policy
    bool undodged = false;     // AtkParam isDisableNoDamage: a roll or a step does not avoid it
    bool missile = false;      // a bullet: it does not wear what the guard is held with
    float push = 0;            // metres the blow slides whom it moves (AtkParam knockbackDist, pushFacing)
    uint8_t physical = 0;      // AtkParam atkAttribute, for the way to die
    bool fire = false;         // AtkParam spAttribute 2
};

enum class HitResult : uint8_t { Ignored, Blocked, GuardBroken, Staggered, Killed, Damaged };

// Shared by actions and evades; preserve the complete source gate intervals.
struct ActionWindow { float start=0,end=0; uint16_t gate=0; bool start_exclusive=false; };

class CharacterController {
public:
    void setStart(const Vec3& feet, float yaw, const WorldCollision* world);
    // EMEVD Move(..., short_move=True): reposition a living player while preserving HP and stamina.
    // end_action: a map handover that may interrupt any action (roll, attack); the controller then starts Idle
    // with health and stamina kept. Without it an uncancellable Acting state still refuses the move.
    bool shortMove(const Vec3& feet, float yaw, const WorldCollision* world, bool end_action = false);
    // Failure recovery to previously verified real support. Keeps HP, stamina,
    // reaction/death state and clocks; never revives or manufactures a floor.
    bool recoverSupportedPosition(const Vec3& feet,const WorldCollision* world);
    void update(const PlayerInput& input, float camera_yaw, float dt, const WorldCollision* world);
    // A hit: ignored while invulnerable (an evade's window) or dead; blocked by a raised guard facing
    // the attacker (stamina pays for it; without enough the guard breaks into a long reaction);
    // otherwise damage, then a hit reaction (Staggered) or death. On a ladder the character holds on.
    HitResult hit(const HitInfo& hit);
    bool damage(float amount);  // an unblockable hit; false if ignored
    // What the blows since the last call wear (progression/durability.h): blows on the guard, the ones among them that
    // broke it, and blows that did damage past it.
    struct WearContacts { uint8_t guard=0, broken=0, body=0; };
    WearContacts takeWearContacts() { const auto c=wear_contacts_;wear_contacts_={};return c; }
    bool kill(); // source lethal world events bypass combat guard and roll invulnerability
    // Periodic/environmental HP loss without combat admission or a hit reaction.
    // Lethal loss reuses kill(); runtime still owns the single death receipt.
    float drainHealth(float amount);
    // Production Continue only, after supported placement and resource maxima.
    // Does not run damage, death, healing, or item transactions.
    bool resumeHealth(float health);
    // Source status uses the post-guard-break guarded-hit bit, independently
    // of physical damage/chip. Query before hit() changes guard/SP/action state.
    bool guardedStatusContact(const HitInfo& hit) const;
    float heal(float amount);   // clamps to the existing health cap; returns HP restored
    // Accepted bonfire rest: restore current RPG maxima and clear resource debt.
    // Keeps placement/collision and action ownership; never revives a dead player.
    float restoreAtBonfire();
    HitResult lastHit() const { return last_hit_; } // current/last reaction; a poise-only HP hit preserves its owner
    float reactionTime() const { return reaction_time_; }  // length of the current (or last) Staggered
    // Source-bound guard uses TAE0/3; unbound/legacy clients retain their raise time.
    bool guarding() const { return guard_time_ >= 0.0f; }
    bool guardUp() const;
    float guardTime() const { return guard_time_; }   // s since the guard went up, -1 when down
    bool recoiling() const { return recoil_ > 0.0f; }  // a blocked hit holds the character
    uint32_t blockedHitSerial() const { return blocked_hit_serial_; } // accepted blocks, for pose feedback
    uint32_t guardHitClipId() const { return guard_hit_clip_>=0 ? guard_hit_clips_[guard_hit_clip_].clip_id : 0; }
    float guardHitTime() const { return guard_hit_time_; }
    float guardHitDuration() const { return guard_hit_clip_>=0 ? guard_hit_clips_[guard_hit_clip_].duration : 0; }
    bool sourceGuardReactions() const { return guard_hit_clips_[0].clip_id!=0; }
    float poise() const { return poise_.current(); }
    float staminaCarry() const { return stamina_carry_; }
    void setCombatSettings(const CombatSettings& s) {
        if(s.source_poise && !combat_.source_poise)poise_.reset(s.poise_max);
        if(s.native_stamina && !combat_.native_stamina){stamina_=std::trunc(stamina_);stamina_carry_=0;}
        combat_ = s;
        plain_death_time_=s.death_time;
    }
    const CombatSettings& combatSettings() const { return combat_; }
    // A moving platform under the player moved by `delta` this frame: shift the feet and the fall start
    // height with it (no landing, no fall damage) and turn him by `turn` radians, his action and his roll with him.
    // Nothing else changes; non-finite input is ignored.
    void carry(const Vec3& delta, float turn = 0);
    Vec3 position() const { return feet_; }
    float yaw() const { return yaw_; }
    bool grounded() const { return grounded_; }
    // One receipt per supported landing. Runtime consumes it after each fixed
    // step and owns source damage/health. Placement and kinematic climbing reset
    // history; jump and plunge retain the last support height, not their apex.
    float takeLandedHeight() {const float height=landed_height_;landed_height_=0;return height;}
    // Height fallen so far below the last support while airborne (0 on the ground or without history).
    float fallDepth() const {return !grounded_ && fall_ready_ ? fall_origin_y_-feet_.y : 0.f;}
    bool moving() const { return state_ == CharacterState::Moving || state_ == CharacterState::Running; }
    bool running() const { return state_ == CharacterState::Running; }
    float speed() const { return speed_; }
    float health() const { return health_; }
    float maxHealth() const { return max_health_; }
    float maxStamina() const { return max_stamina_; }
    bool setResourceMaximums(float hp,float stamina,bool preserve_current=false);
    float stamina() const { return stamina_; } // authoritative signed value; UI clamps its meter at zero
    CharacterState state() const { return state_; }
    float stateTime() const { return state_time_; }
    bool invulnerable() const;
    // Orders of a map script (EMEVD 2004[15], 2004[31]) until taken back or setStart(): nothing hurts him, and no wall or
    // floor of the map holds him.
    void setUntouchable(bool on) { untouchable_=on; }
    void setThroughMap(bool on) { through_map_=on; }
    bool throughMap() const { return through_map_; }
    const MovementSettings& settings() const { return settings_; }
    // Source MoveParam walk[4], dash[4], superDash. Only the currently bound
    // load/hand family is sampled; immutable keys stay with CharacterData.
    struct LocomotionClip {
        static constexpr int kMaxSamples=64;
        uint32_t id=0;
        float duration=0;
        float distance[kMaxSamples]{};
        StaminaTrack stamina;
    };
    // 4 clips (walk) or 9 (walk, dash, sprint); all four dash slots without an id: neither the run nor the jump exists.
    bool setLocomotionClips(const LocomotionClip* clips,unsigned count,
                            float dash_enter,float dash_exit,float debit_interval);
    bool sourceLocomotion() const { return locomotion_count_!=0; }
    uint32_t locomotionClipId() const { return moving() && locomotion_clip_>=0?locomotion_[locomotion_clip_].id:0; }
    float locomotionTime() const { return locomotion_time_; }
    unsigned locomotionKind() const { return !locomotionClipId()?0:locomotion_clip_==8?3:locomotion_clip_>=4?2:1; }
    // Walking locked on (facing the target, not the walk direction), and that walk direction relative
    // to the facing: x right, z forward, unit length; (0, 0, 1) when not strafing.
    bool strafing() const { return strafing_; }
    Vec3 walkDirection() const { return strafing_ ? walk_local_ : Vec3(0, 0, 1); }

    // Evades driven by the motion recorded in the evade clips (the app reads it through the engine's
    // Animation API, rootMotion). The clip whose motion needs the smallest turn is chosen, the
    // character turns so that motion points along the input (backwards without input), follows it
    // exactly while the clip plays at its natural speed, and may move again once the motion is done
    // (else at the clip's end). Without evade clips: constant roll_speed for roll_duration.
    struct EvadeClip {
        static constexpr int kMaxSamples = 64;
        uint32_t clip_id = 0;
        float duration = 0;   // clip length in seconds
        float direction = 0;  // direction of the motion in the model's frame, atan2(x, z) (bind pose faces +z)
        int count = 0;        // samples of the distance travelled along it, evenly spaced over `duration`
        float distance[kMaxSamples] = {};
        bool source_windows = false;
        // c0000 ESD opt-in. Legacy callers retain MovementSettings::roll_cost.
        bool source_stamina = false;
        float stamina_cost = 0, minimum_stamina = 0; // admission is strictly above the minimum
        uint8_t window_count = 0;
        ActionWindow windows[32]{};
        StaminaTrack stamina;
    };
    static constexpr int kMaxEvadeClips = 4;
    int setEvadeClips(const EvadeClip* clips, int count);  // returns how many were usable
    // The running jump of the source (MoveParam.dashEscapeF): a forward leap that ends in a roll, moved by its clip like
    // the rolls. The body stays at the height of its floor; over an edge it falls as soon as the clip's gravity is back.
    // Without the clip a jump is the ballistic one of MovementSettings.
    bool setLeapClip(const EvadeClip& clip);
    bool leaping() const { return state_==CharacterState::Rolling && evade_clip_==kLeap; }
    uint32_t evadeClipId() const;  // clip of the current or last evade, 0 without evade clips
    float evadeClipTime() const;   // normalized time of the evade animation now

    // Actions (opening a door): the character steps onto `stand` and turns to `yaw` within
    // action_align_time, then follows the clip's recorded motion along that facing (like evades) while
    // the clip plays at its natural speed; input is ignored until it ends. False if not possible now
    // (airborne, rolling, staggered, dead, already acting) or the clip is unusable.
    // Attacks are actions too: `cancel_time` lets movement, an evade or a jump end the action early,
    // `chain_time` lets a new action replace it (a combo), `stamina_cost` is paid at the start (it
    // needs some stamina left; source debits may go below zero, legacy debits clamp to 0).
    struct ActionClip {
        static constexpr int kMaxSamples = 64;
        uint32_t clip_id = 0;
        float duration = 0;  // seconds
        int count = 0;       // samples of the distance moved along the facing, evenly spaced; 0 = in place
        float distance[kMaxSamples] = {};
        // A clip that walks round something (the levers of Anor Londo): how far to the left of the facing it started with
        // and how far turned, at the same samples. Kept by the caller while the clip plays; null: straight ahead.
        struct Path { float left[kMaxSamples],turn[kMaxSamples]; };
        const Path* path = nullptr;
        float cancel_time = -1.0f;  // < 0: never (the clip plays to its end)
        float chain_time = -1.0f;   // < 0: never
        float stamina_cost = 0.0f;
        // Opt-in BowTurn support: track an existing lock-on target without restarting
        // the action clock. Ordinary attacks, doors and item actions keep their facing.
        bool track_lock_target = false;
        bool loop_in_place = false; // bonfire seated loop; no root motion, cost or attack/cancel windows
        enum Gate : uint16_t { Attack=1, Move=2, Guard=4, Evade=8, Item=16, Invulnerable=32, PoiseResetHold=64, GuardActive=128, WeaponSwitch=256,
                              RightInput=512, LeftInput=1024 };  // an attack key pressed now waits for the cancel
        using Window = ActionWindow;
        static constexpr unsigned kMaxWindows=32;
        // Opt-in TAE0/verified TAE300 flags. A missing flag denies that transition;
        // legacy actions retain their existing cancel_time/chain_time contract.
        bool source_windows=false;
        uint8_t window_count=0;
        Window windows[kMaxWindows]{};
        bool source_stamina = false; // complete debit below zero; legacy clamps at zero
        float success_attack_start=-1,success_attack_end=-1; // conditional source TAE0/18
        StaminaTrack stamina;
    };
    bool startAction(const ActionClip& clip, const Vec3& stand, float yaw,
                     ActionClip::Gate transition=ActionClip::Attack);
    // Source falling attack: startup -> airborne loop -> landing, using normal gravity/collision.
    // Admission requires airborne descent; no target snapping or special boss damage.
    bool startFallingAction(const ActionClip& startup,const ActionClip& air,const ActionClip& landing,float yaw);
    bool fallingAction()const{return falling_phase_!=0;}
    // Down from a height: the landing's clip (fall_landing.h) holds the character until its own flags let go. Only on the
    // floor, and only out of a plain fall or a jump.
    bool land(const ActionClip& clip);
    float verticalVelocity()const{return velocity_y_;} // read-only admission diagnostics
    bool canChain() const;  // acting, and past the current action's chain time
    bool canTransition(ActionClip::Gate gate) const;
    bool markActionSuccess(uint32_t clip_id) {
        if(state_!=CharacterState::Acting || action_.clip_id!=clip_id || action_.success_attack_start<0)return false;
        action_success_=true;return true;
    }
    // Optional source reaction gates; legacy callers still wait reactionTime().
    bool setReactionClip(HitResult reaction,const ActionClip& clip);
    bool setGuardReactionClip(unsigned action,const ActionClip& clip);
    // The clip the last blow asks for (hit_reactions.h); 0: the blow named none (no source damage level, a ladder), or its
    // clip is not to be had. The runtime binds it in the frame of the blow, a death as soon as its pack is loaded; until
    // then the plain reaction plays. A bound clip moves the character along reactionYaw() and gives its gates.
    uint32_t reactionClipId() const { return state_==CharacterState::Staggered || state_==CharacterState::Dead ? reaction_id_ : 0; }
    // Where the body is drawn: on the floor under the capsule's centre, which itself stands on what is under its toes or
    // behind its heels; a stair riser, which that floor takes within one tick, is spread over the next moments.
    // Collision, hits and the camera's own smoothing keep position().
    Vec3 drawnFeet() const { return feet_+Vec3(0,floor_gap_+step_lift_,0); }
    // Died in the air and is still on the way down; the time of the death clip starts on the floor.
    bool fallsDead() const { return state_==CharacterState::Dead && falls_dead_; }
    bool reactionBound() const { return reaction_bound_ && reactionClipId(); }
    float reactionYaw() const { return reaction_yaw_; }
    float reactionClipTime() const { return std::fmin(1.f,state_time_/reaction_.duration); } // normalized; while bound
    bool bindReaction(const ActionClip& clip);
    void refuseReaction() { if(!reaction_bound_)reaction_id_=0; }
    bool chooseDeath(uint32_t clip); // another way to die (petrified), while its clip is not bound
    // The character's own blow bounced off a guard: `clip` plays as a reaction and costs `stamina`.
    bool rebound(uint32_t clip,float stamina);
    bool setGuardStaminaClips(const ActionClip& raise,const ActionClip& loop);
    // A gameplay owner may release only its own action; never clears hit/death states.
    bool cancelAction(uint32_t clip_id);
    uint32_t actionClipId() const;  // clip of the current action, 0 when not acting
    uint32_t actionSerial() const { return action_serial_; }
    float actionClipTime() const;   // normalized time of the action animation now

    // Ladders: the character gets on from below or from above, climbs a rung per move while the stick
    // is held forward (up) or back (down), and gets off at either end, every move driven by its clip's
    // recorded motion (the app reads it through rootMotion): vertical motion scaled so that a whole
    // number of rungs fits the ladder, forward motion and turns as recorded. No collision on the
    // ladder. The clips alternate between two hand poses, A and B (each step ends in the other one),
    // so the ladder clips come in that order: on from below (ends in A); a rung up from A, from B;
    // off at the top from A, from B; on from above (ends in A); a rung down from A, from B; off at the
    // bottom from A, from B. Between moves the next upward step's first frame is shown.
    enum LadderMove {
        kLadderOnBottom, kLadderUpA, kLadderUpB, kLadderOffTopA, kLadderOffTopB,
        kLadderOnTop, kLadderDownA, kLadderDownB, kLadderOffBottomA, kLadderOffBottomB, kLadderMoves
    };
    struct LadderClip {
        static constexpr int kMaxSamples = 32;
        uint32_t clip_id = 0;
        float duration = 0;               // seconds
        int count = 0;                    // samples, evenly spaced over `duration`, of the motion since the
        float forward[kMaxSamples] = {};  // clip's start along its starting facing,
        float up[kMaxSamples] = {};       // upwards,
        float turn[kMaxSamples] = {};     // and of the change of yaw (radians)
    };
    struct LadderSpec {
        Vec3 foot;       // on the ladder's face at the bottom floor's height
        Vec3 facing;     // horizontal: a climber faces it; the top floor lies beyond the face
        float top = 0;   // height of the top floor
    };
    // kLadderMoves clips in LadderMove order; false (and no climbing) if one has no usable motion.
    bool setLadderClips(const LadderClip* clips);
    // Source7000 start,7001/7005 alternating half-metre segments,7002 exit.
    // Optional: missing/invalid resources preserve ordinary climbing.
    bool setLadderSlideClips(const LadderClip* clips);
    bool ladderSliding()const{return state_==CharacterState::Climbing && slide_move_>=0;}
    bool cancelClimb(); // map unload releases movement ownership without changing HP or progression
    // Gets on from below (standing before the face) or from above (on the top floor, turning around
    // while stepping down). With `world`, both floors' heights come from it (the floor under the spot
    // where each move off the ladder ends, within 0.5 m of the given height): navmesh heights can sit
    // a little off the collision floor. False if not possible now (not standing, rolling, acting,
    // ...), without ladder clips, or for a ladder too short for getting on and off.
    bool startClimb(const LadderSpec& ladder, bool from_top, const WorldCollision* world = nullptr);
    int ladderRung() const { return rung_; }       // 0 = lowest; while moving, the rung the move began on
    int ladderRungs() const { return rungs_; }     // the highest rung
    uint32_t climbClipId() const;   // clip of the current ladder move (between moves: see above), 0 off the ladder
    float climbClipTime() const;    // its normalized time now

private:
    bool guardFacesContact(const HitInfo& hit) const;
    void resetFallHistory() {fall_origin_y_=feet_.y;landed_height_=0;fall_ready_=grounded_;grade_rise_=grade_run_=0;}
    float guardStaminaCost(const HitInfo& hit) const;
    LocomotionClip locomotion_[9];
    unsigned locomotion_count_=0;
    int locomotion_clip_=-1;
    float locomotion_time_=0,dash_enter_=0,dash_exit_=0,sprint_interval_=0;
    bool dashing_=false;
    float locomotionDisplacement(unsigned clip,float dt);
    bool action_success_=false;
    bool startActionImpl(const ActionClip&,const Vec3&,float,ActionClip::Gate,bool airborne);
    void beginLadderMove(int move);
    void updateClimb(float stick, bool slide, float dt, const WorldCollision& world);
    bool ladderExitSupported(const Vec3& feet,const WorldCollision& world)const;
    void updateLadderSlide(float dt,const WorldCollision& world);
    float ladderSample(const float* samples, int move, float t) const;
    float ladderLevel(int rung) const { return ladder_.foot.y + rung_base_ + float(rung) * rung_step_; }
    float evadeDistance(const EvadeClip& c, float t) const;
    int selectEvade(const Vec3& direction, float* yaw) const;
    float actionDistance(float t) const;
    const ActionClip& staggerClip() const { return reaction_bound_?reaction_:last_hit_==HitResult::GuardBroken?guard_break_clip_:stagger_clip_; }
    void react(const Reaction& reaction,const Vec3& travel,float push);
    static float clipDistance(const ActionClip& clip,float t);
    static float clipSample(const ActionClip& clip,const float* samples,float t);
    Vec3 actionAside(float t) const; // how far a path has taken the character off the straight way
    void move(const Vec3& displacement, float dt, const WorldCollision& world, const Body* bodies = nullptr,
              int body_count = 0);
    bool overSlit(const WorldCollision& world, bool stands) const;
    void changeState(CharacterState state);
    void spendStamina(float amount,bool source_debt=false);
    void regenerateStamina(float dt,unsigned percent);
    unsigned staminaPercent() const;
    bool poiseResetHeld() const;
    MovementSettings settings_;
    CombatSettings combat_;
    float plain_death_time_=2;            // combat_.death_time before a death clip of its own lengthened it
    Vec3 feet_, roll_direction_;
    float yaw_ = 0, velocity_y_ = 0, speed_ = 0;
    static constexpr float kWedgeSeconds = 0.5f;
    float wedged_ = 0, wedge_low_ = 0;  // s the walls beside it have held the falling capsule up, its lowest place (m)
    float fall_origin_y_=0,landed_height_=0;
    float max_health_=100,max_stamina_=100;
    float health_ = 100, stamina_ = 100, regen_delay_ = 0;
    float stamina_carry_=0,sprint_debit_carry_=0,sprint_recovery_=0;
    PoiseState poise_;
    float state_time_ = 0;
    bool exhausted_ = false, grounded_ = false, fall_ready_=false;
    bool untouchable_=false, through_map_=false;
    float grade_rise_=0, grade_run_=0;  // decayed sums of recent grounded locomotion (surface_speed)
    bool strafing_ = false;
    Vec3 walk_local_;
    float guard_time_ = -1.0f, recoil_ = 0, reaction_time_ = 0.45f;
    HitResult last_hit_ = HitResult::Ignored;
    uint32_t blocked_hit_serial_ = 0;
    WearContacts wear_contacts_;
    CharacterState state_ = CharacterState::Idle;
    static constexpr int kLeap = kMaxEvadeClips;  // the leap's place after the rolls
    static bool usable(const EvadeClip&);
    float gravityShare() const;
    EvadeClip evade_clips_[kMaxEvadeClips+1];
    bool leap_bound_ = false;
    int evade_clip_count_ = 0, evade_clip_ = -1;
    float motion_end_ = 0;  // evade time after which the recorded motion is (almost) complete
    float since_run_ = 1e9f;  // seconds since the character was last running
    Vec3 jump_velocity_;      // horizontal velocity of the current jump
    ActionClip action_;
    ActionClip falling_air_,falling_land_;
    uint8_t falling_phase_=0;
    ActionClip stagger_clip_,guard_break_clip_,reaction_;
    uint32_t reaction_id_=0;
    uint8_t reaction_count_=0;
    bool reaction_bound_=false;
    bool falls_dead_=false;
    float floor_gap_=0,step_lift_=0;   // drawnFeet(): from the feet to the floor under the centre, if there is one and no slit; what is left of a step
    float reaction_yaw_=0;
    SlideMotion push_;       // of the current reaction or blow on the guard
    Vec3 push_way_;
    ActionClip guard_hit_clips_[3],guard_raise_clip_,guard_loop_clip_;
    int guard_hit_clip_=-1;
    float guard_hit_time_=0;
    float guard_hit_yaw_=0;
    Vec3 action_stand_;
    uint32_t action_serial_=0; // accepted action/placement identity; never reset by setStart
    float action_yaw_ = 0;
    LadderClip ladder_clips_[kLadderMoves];
    bool ladder_ready_ = false;
    LadderClip slide_clips_[4];
    bool slide_ready_=false,slide_request_=false;
    int slide_move_=-1;
    LadderSpec ladder_;
    int ladder_move_ = -1;        // LadderMove now, -1 between moves
    int rung_ = 0, rungs_ = 0;
    bool pose_b_ = false;         // hands in pose B
    float rung_base_ = 0, rung_step_ = 0;  // feet height on rung 0 above the foot, and between rungs
    Vec3 move_from_;              // feet when the move began
    float move_yaw_ = 0, move_y1_ = 0;     // yaw when it began, feet height at its end
};

}  // namespace ds::gameplay
