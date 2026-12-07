// Target lock-on: picks one of the candidates the caller gathered (live, active NPCs) when the player
// asks for a lock, then follows that target and releases it when it dies, leaves, gets too far or
// stays hidden behind geometry. The camera and the character controller read the target point;
// this class owns no characters and only casts rays through WorldCollision.
//
//   TargetLock lock;
//   on the button: if (lock.locked()) lock.release(LockLoss::Manual);
//                  else lock.acquire(candidates, n, player.position(), camera.position(), view_dir, &world);
//   per frame:     if (lock.locked()) lock.update(state_of(lock.target()), feet_of(lock.target()),
//                                                 player.position(), dt, &world);
#pragma once

#include <cstdint>

#include "../core/world_collision.h"

namespace ds::gameplay {

struct LockOnSettings {
    float acquire_range = 12.0f;   // m from the player's feet to a candidate's
    float break_range = 15.0f;     // m: a locked target farther than this is released
    float lost_time = 0.75f;       // s a locked target may stay hidden behind geometry
    float check_interval = 0.15f;  // s between line-of-sight checks of the locked target (~7 per second)
    float eye_height = 1.5f;       // line of sight from this high above the player's feet
    float target_height = 1.1f;    // to this high above the target's feet (also the point the camera keeps in view)
    float distance_weight = 0.03f; // rad per m added to a candidate's angle from the view centre (nearer wins close calls)
    uint32_t max_rays = 6;         // line-of-sight tests per acquisition, best candidates first
};

struct LockCandidate {
    int id = -1;   // the caller's (actor index); kept as the target id
    Vec3 feet;
    uint32_t identity = 0; // optional existing generational handle; 0 for legacy callers
};

enum class LockTargetState : uint8_t { Active, Dead, Inactive };  // Inactive: hidden, despawned, out of the scene

enum class LockLoss : uint8_t { None, Manual, TargetDead, TargetInactive, TooFar, Occluded, Reset };
const char* lockLossName(LockLoss loss);

class TargetLock {
public:
    static constexpr uint32_t kMaxCandidates = 96;  // every map actor (runtime kMaxActors 88) and the bosses

    void setSettings(const LockOnSettings& s) { settings_ = s; }
    const LockOnSettings& settings() const { return settings_; }

    // Candidates within acquire_range of the player and in front of the camera (the half-space ahead
    // of `eye` along `view_dir`) are ranked by their angle from the view centre plus distance_weight
    // times their distance, ties by id; the first one in line of sight (player's eye to its chest, at
    // most max_rays tested) becomes the target. Returns its id, -1 if none (then nothing changes).
    int acquire(const LockCandidate* candidates, uint32_t count, const Vec3& player_feet, const Vec3& eye,
                const Vec3& view_dir, const WorldCollision* world);
    // Port input policy: -1 selects left, +1 right in camera space, relative to the
    // current target. Same eligibility/LOS budget as acquisition; failure retains lock.
    int switchTarget(int direction, const LockCandidate* candidates, uint32_t count,
                     const Vec3& player_feet, const Vec3& eye, const Vec3& view_dir,
                     const WorldCollision* world);
    // Once per frame while locked. Returns false when the lock was released (reason: lastLoss()).
    // Line of sight is checked every check_interval; one failed check does not release the lock.
    bool update(LockTargetState state, const Vec3& target_feet, const Vec3& player_feet, float dt,
                const WorldCollision* world, uint32_t identity = 0);
    void release(LockLoss reason);

    bool locked() const { return target_ >= 0; }
    int target() const { return target_; }
    uint32_t targetIdentity() const { return identity_; }
    Vec3 targetFeet() const { return feet_; }
    Vec3 targetPoint() const { return feet_ + Vec3(0, settings_.target_height, 0); }
    float distance() const { return distance_; }       // player's feet to the target's, last update
    bool occluded() const { return occluded_; }        // result of the last line-of-sight check
    float hiddenTime() const { return hidden_time_; }  // seconds hidden so far
    LockLoss lastLoss() const { return last_loss_; }
    uint32_t raysLastCall() const { return rays_; }    // rays cast by the last acquire() / update()

private:
    int select(int direction, const LockCandidate*, uint32_t, const Vec3& player_feet,
               const Vec3& eye, const Vec3& view_dir, const WorldCollision*);
    bool lineOfSight(const Vec3& player_feet, const Vec3& target_feet, const WorldCollision* world);
    LockOnSettings settings_;
    int target_ = -1;
    uint32_t identity_ = 0;
    Vec3 feet_;
    float distance_ = 0, hidden_time_ = 0, check_time_ = 0;
    bool occluded_ = false;
    LockLoss last_loss_ = LockLoss::None;
    uint32_t rays_ = 0;
};

}  // namespace ds::gameplay
