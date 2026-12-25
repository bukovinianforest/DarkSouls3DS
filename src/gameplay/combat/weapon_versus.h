#pragma once
// Whom a weapon harms more, and the two kinds of enemy a plain one does not finish: ghosts and the skeletons of a living
// necromancer. Native 0x326AD0 and the hit record 0x526A80; KB gameplay_semantics 356, 357, 359, 362.
#include "gameplay/combat/npc_source.h"
#include "gameplay/combat/weapon_versus_tables.h"
namespace ds::gameplay::weapon_versus {
// SpEffect 3180 (goods 312) and a curse: among the ghosts for its time (stateInfo).
constexpr unsigned kStateAmongGhosts=157;
// SpEffect 5451 "Skeleton Immortal", what the death of its necromancer takes away.
constexpr uint32_t kUndyingEffect=5451;
inline uint8_t natureOf(uint32_t key) { const auto* npc=sourceNpcVariant(key);return npc?nature(npc->npc):uint8_t(0); }
// The product of the rates that count against this nature: of the attack, before the defence.
inline float rate(const Weapon* w,uint8_t nature) {
    if(!w || !nature)return 1;
    return (nature&Demon?w->demon:1)*(nature&Saint?w->saint:1)*(nature&WeakA?w->weak_a:1)*(nature&WeakB?w->weak_b:1);
}
inline bool divine(const Weapon* w) { return w && w->saint>1; }
inline bool passesThrough(const Weapon* w,uint8_t nature,bool among_ghosts) { return (nature&Ghost) && !among_ghosts && !(w && w->ghost); }
// AtkParam_Npc.isGhostAtk: all blows of c2670 and c2680, no other row. No guard stops them, unless the player is among the ghosts.
inline bool ghostAttack(uint32_t attack) { return (attack>=267000 && attack<=267013) || (attack>=268000 && attack<=268003); }
}
