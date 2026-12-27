#pragma once
#include <cstdint>

// The player's clips off an edge and the landing by height and load (c0000.esd machine 0: states 14, 15 and 31-33; TAE a00).
// All of them are in the reaction pack (dsconv.weapon_packs.FALL_CLIPS); data without them keep the plain pose.
namespace ds::gameplay {
constexpr uint32_t kFallStart=1550,kFallLoop=1500;                    // once, then until the floor
constexpr uint32_t kLandLight=1750,kLandHard=1755,kLandHeavy=1760;
// The original asks its physics (IsFalling); here a body is falling after this long without a floor, so that a step down of
// a stair stays a step. Port policy.
constexpr float kFallDelay=.1f;

// The landing after `height` metres with `load` percent of the greatest equipment load; 0: none. The original blends 1750
// with 1755 and 1755 with 1760 by a ratio that is not recovered; the first clip of each pair stands for the blend.
inline uint32_t landingClip(float height,float load) {
    const float light=load>100?1.f:2.f,hard=load>100?3.f:load>50?4.f:6.f,heavy=load>100?6.f:load>50?8.f:12.f;
    return height>=heavy?kLandHeavy:height>=hard?kLandHard:height>=light?kLandLight:0;
}
}  // namespace ds::gameplay
