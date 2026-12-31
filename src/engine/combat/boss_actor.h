// A large NPC (a boss) driven by its converted data: one CharacterWorld instance, one CombatWorld
// combatant whose defence is the model's ragdoll bodies (BDV1), the TAE attack windows of its clips
// swept with the AtkParam hit volumes (ATK1, DMY1), its root motion moved against the map and other
// bodies. Mechanism only: which clip to play and when, turning, damage, reactions and death are the
// caller's (a gameplay BossController). Platform independent; no allocation after spawn().
//
//   BossActor boss;
//   boss.spawn(&world, &anim, &combat, model, feet, yaw);     // the model needs CMB1 (NpcParam)
//   per frame:  controller decides: boss.playClip(3000) ...  (boss.clipState() tells where it is)
//               world.updateVisibility(); anim.update(dt); anim.evaluate();   // as for every character
//               boss.update(&query, filter, input);            // root motion, move, body parts, swings
//               combat.takeHits(): e.attacker == boss.combatant() -> boss.attackOfSwing(e.swing)
//                                  e.target == boss.combatant()   -> boss.bodyPartBone(e.part)
//               anim.takeEvents(): e.instance == boss.animation() -> TAE events (128: PlaySound)
//   boss.release();
#pragma once

#include <cstdint>

#include "../anim/animation.h"
#include "../anim/character.h"
#include "../collision/collision_query.h"
#include "../scene/character_world.h"
#include "character_volumes.h"
#include "combat_world.h"

namespace ds {

struct BossClipState {
    uint32_t anim_id = 0;     // original animation id of the playing clip (valid if clip >= 0)
    int clip = -1;            // clip index in the model, -1: none
    float time = 0.0f;        // clip seconds
    float duration = 0.0f;
    bool looping = false;
    bool finished = false;    // a clip played once reached its end (it holds the last pose)
};

struct BossMoveInput {
    bool body_volumes = true;                 // false: too far for anything to hit it, so its body volumes stay as they were
    const UprightBody* bodies = nullptr;  // characters the boss must not walk through (the player)
    uint32_t body_count = 0;
    Vec3 move = Vec3(0, 0, 0);            // extra world-space move this frame (added to the root motion)
    float turn = 0.0f;                    // extra yaw this frame (radians)
    bool root_motion = true;              // apply the clip's recorded root motion
    bool clip_space_root = false;         // source absolute translation track; remove accumulated root yaw
    bool follow_ground = true;            // false: keep the root motion's height change (a scripted drop)
    float ground_radius = 0.5f;           // source support footprint; legacy bosses retain their default
    bool walls = true;                    // false: LargeBodyDesc's walls
    bool ground_reference_known = false;
    float ground_reference_y = 0;
    LargeBodyDiagnostics* diagnostics = nullptr; // borrowed read-only observation, no ownership
    // Opt-in ordinary unsupported-body physics. Authored vertical root motion
    // (follow_ground=false) remains authoritative. Existing callers are unchanged.
    bool fall_on_unsupported = false;
    float fall_dt = 0, gravity = 0, terminal_speed = 0;
    // With fall_on_unsupported: the steps of this frame's clip turn aside or stop at an edge with no floor within
    // `keep_drop` metres below it. For the ways its AI walks; an attack may still carry the body over.
    bool keep_to_floor = false;
    float keep_drop = 5;
};

struct BossFrameResult {
    LargeBodyMove move;                   // the mover's result (feet, wall and body contacts, ground)
    Vec3 root_delta = Vec3(0, 0, 0);      // world-space root motion of this frame, before collision
    float root_yaw = 0.0f;
    uint32_t body_parts = 0;              // defensive volumes placed this frame
    uint32_t attack_hits = 0;             // hits the attack windows added to CombatWorld this frame
    Vec3 gravity_delta;
    CollisionHit gravity_contact;
    bool gravity_hit = false, falling = false;
    float landed = 0;                     // metres of the fall that ended this frame, 0: none did
};

class BossActor {
public:
    static constexpr uint32_t kMaxBodyParts = 128;  // the hydra c3530 has 97

    BossActor() = default;
    BossActor(const BossActor&) = delete;
    BossActor& operator=(const BossActor&) = delete;
    ~BossActor() { release(); }

    // Creates the instance (pose sampled every frame: LOD 0), registers the combatant (the CMB1 body
    // capsule, CombatWorld `team`: the caller's convention, CMB1 keeps NpcParam's raw teamType) and
    // makes the volume bones available. False, with nothing created, if the model is invalid, has no
    // CMB1, or a world is full.
    bool spawn(CharacterWorld* world, AnimationSystem* anim, CombatWorld* combat, int model, const Vec3& feet,
               float yaw, uint8_t team = 1);
    // Ends the swings, removes the combatant and destroys the instance; safe to call twice.
    void release();
    bool active() const { return world_ != nullptr; }

    CharHandle handle() const { return handle_; }
    AnimHandle animation() const;
    int combatant() const { return combatant_; }
    const CharacterData* data() const { return data_; }
    Vec3 feet() const { return feet_; }
    float yaw() const { return yaw_; }
    bool falling() const { return falling_; }
    float verticalSpeed() const { return fall_velocity_; }
    float fallHeight() const { return falling_ ? fall_from_ - feet_.y : 0; }
    float fallSeconds() const { return falling_ ? fall_seconds_ : 0; }
    Mat34 worldMatrix() const;
    // Places the boss without collision (a teleport); the next update() starts a new motion interval.
    bool setPlacement(const Vec3& feet, float yaw);

    // Animation by original id (e.g. 3000). False if the id was not converted for this model.
    bool hasClip(uint32_t anim_id) const;
    bool playClip(uint32_t anim_id, bool loop = false, float fade_seconds = 0.2f);
    BossClipState clipState() const;

    // Call once per frame after AnimationSystem::evaluate().
    BossFrameResult update(const CollisionQuery* query, const CollisionFilter& filter, const BossMoveInput& in);

    // Attacks: windows open while their TAE event overlaps the frame (see TaeAttackDriver).
    void setAttacksEnabled(bool on);              // off: ends every swing now and opens none
    bool attacksEnabled() const { return attacks_; }
    void stopAttacks();                           // ends the current swings (a stagger, death)
    void cancelAttacks(); // lifecycle cancellation also discards queued-contact receipts
    uint32_t activeAttacks(const TaeAttackDriver::Window** out) const { return driver_.activeWindows(out); }
    // Attacks whose behaviour judge has one of these hundreds (bit n: n00 to n99) open no window from now on.
    void muteAttacks(uint16_t groups) { driver_.mute(groups); }
    uint16_t mutedAttacks() const { return driver_.muted(); }
    const dsf::CharAttack* attackOfSwing(int swing) const { return driver_.attackOfSwing(swing); }
    const TaeAttackDriver::Stats& attackStats() const { return driver_.stats(); }

    // Defence: the body parts placed by the last update(); HitEvent::part indexes them.
    void setHittable(bool on);                    // CombatWorld::setEnabled
    uint32_t bodyParts(const BodyPart** out) const {
        *out = parts_;
        return part_count_;
    }
    int bodyPartBone(int part) const;             // bone index of a HitEvent::part, -1 if none
    int bodyPartSource(int part)const;
    // Which volumes can be hit: the first 64 at once (the rest all on), or one of them.
    void setBodyPartMask(uint64_t enabled){body_mask_[0]=enabled;body_mask_[1]=UINT64_MAX;}
    uint64_t bodyPartMask()const{return body_mask_[0];}
    void setBodyPart(uint32_t volume,bool on) {
        if(volume>=kMaxBodyParts)return;
        const uint64_t bit=uint64_t{1}<<(volume&63);
        body_mask_[volume>>6]=on?body_mask_[volume>>6]|bit:body_mask_[volume>>6]&~bit;
    }
    const char* bodyPartName(int part) const;     // the ragdoll body's name ("" if none)

private:
    void rootMotionWorld(int clip, float t0, float t1, bool clip_space, Vec3* d, float* dyaw) const;

    CharacterWorld* world_ = nullptr;
    AnimationSystem* anim_ = nullptr;
    CombatWorld* combat_ = nullptr;
    const CharacterData* data_ = nullptr;
    int anim_model_ = -1;
    CharHandle handle_;
    int combatant_ = -1;
    Vec3 feet_ = Vec3(0, 0, 0);
    float yaw_ = 0.0f;
    float fall_velocity_ = 0;
    bool falling_ = false;
    float fall_from_ = 0, fall_seconds_ = 0;
    // The end of `move`, or of the nearest way aside of it that has a floor; false: it stays where it is.
    void keepToFloor(const CollisionQuery& query, const CollisionFilter& filter, const LargeBodyDesc& desc,
                     const BossMoveInput& in, const Vec3& delta, LargeBodyMove* move) const;
    LargeBodyDesc desc_;
    TaeAttackDriver driver_;
    bool attacks_ = true;
    // the clip and time the last update() (or playClip/setPlacement) left: start of this frame's interval
    int prev_clip_ = -1;
    float prev_time_ = 0.0f;
    bool restarted_ = false;  // playClip() since the last update()
    BodyPart* parts_ = nullptr;             // one per volume of the model, allocated by spawn()
    uint8_t part_sources_[kMaxBodyParts]{};
    uint64_t body_mask_[2]={UINT64_MAX,UINT64_MAX};
    uint32_t part_capacity_ = 0;
    uint32_t part_count_ = 0;
};

}  // namespace ds
