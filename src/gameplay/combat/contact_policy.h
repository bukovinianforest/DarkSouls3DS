#pragma once
#include "../core/world_collision.h"
#include <cmath>

namespace ds::gameplay {
enum class MeleeContactResult : uint8_t { Clear, Occluded, Invalid };
constexpr float kHumanoidContactAnchor=1.2f, kBossContactAnchor=2.5f;
constexpr float kContactEndpointEpsilon=0.001f;
// CombatWorld can deliver a queued contact after another contact in the same
// batch kills/staggers its owner. Normal TAE-window closure is NOT interruption;
// the driver's recent-swing mapping intentionally remains valid in that case.
// Apply only to melee: an already emitted arrow survives its owner's death.
inline bool liveMeleeOwner(bool present,float health,bool interrupted) {
    return present && std::isfinite(health) && health>0 && !interrupted;
}
// Conservative gameplay admission of an already reported CombatWorld contact.
// The anchor uses the existing actor sight height, not a reconstructed native
// weapon/world collision volume. Projectiles retain their own swept world test.
inline MeleeContactResult meleeContact(const WorldCollision& world,Vec3 anchor,Vec3 point,SurfaceHit* obstruction=nullptr) {
    if(!world.valid())return MeleeContactResult::Invalid;
    const auto finite=[](Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);};
    if(!finite(anchor)||!finite(point))return MeleeContactResult::Invalid;
    const Vec3 delta=point-anchor;const float distance=length(delta);
    if(!std::isfinite(distance))return MeleeContactResult::Invalid;
    if(distance<=kContactEndpointEpsilon)return MeleeContactResult::Clear;
    // Exclude only endpoint rounding (1 mm), not a wall-sized tolerance.
    SurfaceHit hit;
    if(!world.raycast(anchor,delta*(1/distance),distance-kContactEndpointEpsilon,&hit))return MeleeContactResult::Clear;
    if(obstruction)*obstruction=hit;
    return MeleeContactResult::Occluded;
}
} // namespace ds::gameplay
