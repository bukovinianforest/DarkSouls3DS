// The falls of the bosses, one rule for all of them: a lethal surface of the map or a fall without an end kills, a landing
// hurts by its height. The caller runs the boss's own death, so that its fight ends as with any other.
#pragma once
#include "engine/combat/boss_actor.h"
#include "gameplay/combat/enemy_fall.h"
#include "gameplay/core/map_fall_triggers.h"
namespace ds::runtime {
// The clips its AI walks with: idle, walks, runs and steps. Over an edge only an attack or a blow carries a boss.
inline bool bossWalks(uint32_t plain_clip) { return plain_clip<1000; }
// The share of its full health that the last BossActor::update took; `before`: its feet before that.
inline float bossFallLoss(const gameplay::MapFallTriggers& lethal,const BossActor& boss,const BossFrameResult& moved,
                          const Vec3& before,uint32_t encounter_flags) {
    if(!moved.falling && !(moved.landed>0))return 0;
    if(lethal.crossing(before,boss.feet()).part>=0 || gameplay::fellOutOfWorld(boss.fallHeight(),boss.fallSeconds()))return 1;
    return gameplay::enemyFallLoss(moved.landed,encounter_flags);
}
}  // namespace ds::runtime
