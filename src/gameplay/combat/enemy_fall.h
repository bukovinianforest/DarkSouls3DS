#pragma once
#include "engine/assets/dsm_format.h"
#include <cmath>
// What a fall does to an enemy or a boss: EnemyIns 0x348D30 -> 0x2DD920, KB gameplay_semantics 296.
namespace ds::gameplay {
constexpr float kFallHarmless=5,kFallDeadly=20;     // metres
// Out of the world: the player's port rule (KB 76). Without it a body that no floor and no lethal surface meets never dies.
constexpr float kFallDeepest=30,kFallLongest=8;
inline bool fellOutOfWorld(float height,float seconds) { return height>=kFallDeepest || seconds>=kFallLongest; }
// The share of the full health that a landing takes. `flags`: kEncounterSoftFall and kEncounterNoFall (fallDamageDump).
inline float enemyFallLoss(float height,uint32_t flags) {
    if(height<kFallHarmless)return 0;
    if(height>=kFallDeadly)return 1;
    const float share=flags&dsf::kEncounterNoFall?0.f:flags&dsf::kEncounterSoftFall?.25f:1.f;
    return share>0?std::pow(height/15,1.8f)*share:0;
}
}  // namespace ds::gameplay
