// Melee hit detection: upright capsules for the combatants, blade segments swept between frames for
// the attacks. Platform independent and rule free: it reports who was hit, where and by which swing;
// what a hit does (damage, reactions, rules) is the caller's.
//
//   CombatWorld combat;  combat.init(32);
//   int player = combat.add(CombatantDesc{0.35f, 1.7f, 0}, feet);
//   per frame: combat.setPosition(id, feet) for movers; setEnabled(id, false) for the dead / invulnerable
//   attack:  int s = combat.beginSwing(player);  while the blade is live: combat.sweep(s, a0, b0, a1, b1, r);
//            combat.endSwing(s);  then takeHits() -> HitEvent {attacker, target, swing, point, part}
//   several attacks of one attacker at once (a hammer and its shockwave): beginSwing(attacker, channel)
//   bullets, as many as fly: beginFreeSwing(attacker), one for each hit list
//   a large target hit per body part: setBodyParts(id, parts, n) each frame (world-space capsules)
#pragma once

#include <cstdint>

#include "../math3d.h"

namespace ds {

struct CombatantDesc {
    float radius = 0.35f;  // capsule around the vertical axis, from the feet up to `height`
    float height = 1.7f;
    uint8_t team = 0;      // swings never hit their own team
};

struct HitEvent {
    int attacker = -1;
    int target = -1;
    int swing = -1;
    Vec3 point;            // between the blade and the target's axis (or body part) at the closest approach
    int part = -1;         // index in the target's body parts, -1 = its upright capsule
    int tag = -1;          // the sweep's: which of the shapes that share the swing
};

// Read-only witness of an accepted geometric sweep contact. Optional diagnostic
// observer; it cannot change admission, damage, deduplication or stored events.
struct SweepContactWitness {
    int attacker=-1,target=-1,swing=-1,part=-1;
    Vec3 blade_a,blade_b,target_a,target_b;
    float blade_radius=0,target_radius=0,distance_squared=0;
    uint8_t substep=0,substeps=0;
};

// A capsule of a target's body in world space (a == b: a sphere).
struct BodyPart {
    Vec3 a, b;
    float radius = 0.0f;
};

struct CombatRayHit {
    int target = -1, part = -1;  // part -1: upright capsule
    float fraction = 0;         // along the requested segment, [0, 1]
    Vec3 point;
};

class CombatWorld {
public:
    static constexpr uint32_t kMaxCombatants = 256;  // targets of one swing are kept in a set of this many bits
    static constexpr int kSubsteps = 4;            // blade poses tested between two frames
    static constexpr int kMaxSubsteps = 32;
    static constexpr int kSwingChannels = 4;       // concurrent swings per attacker
    static constexpr int kFreeSwings = 64;         // ... and of all attackers beside those

    CombatWorld() = default;
    ~CombatWorld() { shutdown(); }
    CombatWorld(const CombatWorld&) = delete;
    CombatWorld& operator=(const CombatWorld&) = delete;

    bool init(uint32_t max_combatants = kMaxCombatants, uint32_t event_capacity = 32);
    void shutdown();
    bool initialized() const { return slots_ != nullptr; }

    int add(const CombatantDesc& desc, const Vec3& feet);  // -1 if full or the shape is invalid
    void remove(int id);
    bool valid(int id) const;
    void setPosition(int id, const Vec3& feet);
    void setEnabled(int id, bool enabled);  // a disabled combatant is never hit (dead, invulnerable)
    void setTeam(int id, uint8_t team);
    bool enabled(int id) const;
    // Source paired actions reserve their two existing combatants. Ordinary
    // sweeps cannot hit either participant while reserved; the reviewed TAE
    // throw event submits one contact through the same queue/dedup identity.
    bool reservePair(int swing, int target);
    bool pairContact(int swing, int target, const Vec3& point);
    // A reviewed two-hit paired action (TAE304 judges j then j+1) submits its second contact through
    // the same reservation: clears the victim from the swing's hit set so pairContact accepts it once
    // more. False (nothing changed) unless the swing is active and both sides still hold this pair.
    bool rearmPairContact(int swing, int target);
    void releasePair(int swing, int target, bool attacker=true, bool victim=true);
    bool reserved(int id) const;
    // Body parts replace the upright capsule as what swings hit (a large character: one capsule per
    // bone). The caller owns `parts` and keeps it valid until it calls again, clears (nullptr / 0) or
    // removes the combatant; call it again after changing the array (bounds are computed here).
    // False if the id is invalid or a part is not finite / has a negative radius.
    bool setBodyParts(int id, const BodyPart* parts, uint32_t count);
    uint32_t bodyPartCount(int id) const;

    // Nearest receiving body along a segment; the caller clips it to world
    // geometry first. Same team/disabled/paired exclusions as ordinary sweeps.
    // Read-only: no swing, damage event, dedup change or allocation. Ties use
    // combatant then body-part order. An origin inside a body has fraction 0.
    bool raycast(int attacker, const Vec3& from, const Vec3& to, CombatRayHit* hit) const;

    // One swing per attacker and channel at a time: beginSwing ends the previous swing on that
    // channel (beginSwing(a) is channel 0). Each target is hit at most once per swing. Returns the
    // swing id (-1 if the attacker or channel is invalid).
    int beginSwing(int attacker, int channel = 0);
    // A swing beside the attacker's channels, for what flies on while it strikes again. It lasts until endSwing or until
    // its attacker is removed. -1 when all kFreeSwings run.
    int beginFreeSwing(int attacker);
    void endSwing(int swing);
    bool swingActive(int swing) const;
    // Tests the blade (radius `radius`) moving from a0-b0 to a1-b1 at `substeps` poses (1..kMaxSubsteps);
    // returns the hits this call added. `tag` comes back in them.
    uint32_t sweep(int swing, const Vec3& a0, const Vec3& b0, const Vec3& a1, const Vec3& b1, float radius,
                   int substeps = kSubsteps, int tag = -1);
    // Same contact kernel and swing identity; source-qualified actions may test
    // one eligible target without consuming contacts on ineligible characters.
    uint32_t sweepTarget(int swing,int target,const Vec3& a0,const Vec3& b0,const Vec3& a1,const Vec3& b1,
                         float radius,int substeps=kSubsteps);
    // Hits in order; returns how many were copied (and removed from the queue).
    uint32_t takeHits(HitEvent* out, uint32_t max);
    uint32_t dropped() const { return dropped_; }
    using ContactObserver=void (*)(const SweepContactWitness&,void*);
    void setContactObserver(ContactObserver observer,void* user=nullptr){observer_=observer;observer_user_=user;}

private:
    uint32_t sweepImpl(int swing,int target,const Vec3&,const Vec3&,const Vec3&,const Vec3&,float,int,int tag);
    uint64_t* hitSet(int swing);                       // targets that an active swing has hit
    void setSide(int id);
    struct Slot {
        bool live = false, enabled = true;
        int pair = -1;
        CombatantDesc desc;
        Vec3 feet;
        int swing[kSwingChannels] = {-1, -1, -1, -1};  // the attacker's active swings
        uint64_t hit[kSwingChannels][kMaxCombatants / 64] = {};  // targets hit by each
        const BodyPart* parts = nullptr;               // caller-owned, or nullptr: the upright capsule
        uint32_t part_count = 0;
        Vec3 parts_center;                             // bounding sphere of the parts
        float parts_radius = 0.0f;
    };
    struct FreeSwing { int swing = -1; uint64_t hit[kMaxCombatants / 64] = {}; };
    Slot* slots_ = nullptr;
    FreeSwing free_[kFreeSwings];
    uint16_t side_[kMaxCombatants] = {};               // whom a sweep can meet at all: team + 1, 0 nobody
    uint32_t capacity_ = 0;
    HitEvent* events_ = nullptr;
    uint32_t event_capacity_ = 0, event_count_ = 0, dropped_ = 0;
    int next_swing_ = 0;
    ContactObserver observer_=nullptr;void* observer_user_=nullptr;
};

}  // namespace ds
