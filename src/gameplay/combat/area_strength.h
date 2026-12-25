#pragma once
// The strength of an area on the hand-written maps: what the generated rows of area_strength_source_tables.h multiply.
// A data-driven map carries the same factors itself (section RATE, map_encounter::rates).
#include "area_strength_source_tables.h"
#include "equipment_source_tables.h"
#include <array>
#include <cstddef>
namespace ds::gameplay::area_strength {
// An index, not a pointer: the sanitizers refuse to compare an address in a constant expression.
constexpr int indexOf(uint32_t npc) {
    int i=0;
    for(const auto& r:kRates) { if(r.npc==npc)return i; ++i; }
    return -1;
}
inline const Rates* byNpc(uint32_t npc) { const int i=indexOf(npc);return i<0?nullptr:&kRates[i]; }
// Health of a character or of one of its parts, and its stamina: cut to a whole number (native 0x406B70, 0x402C00).
constexpr float health(float base,uint32_t npc) {
    const int i=indexOf(npc);
    return i<0?base:float(int(base*kRates[i].health));
}
// The profile as the character wears it. Its attacks are shared with others: ownedAttack (npc_source.h) raises those.
constexpr combat_source::NpcVariant raise(combat_source::NpcVariant v) {
    const int row=indexOf(v.npc);
    if(row<0)return v;
    const Rates& r=kRates[row];
    v.hp=health(v.hp,v.npc);v.stamina=float(int(v.stamina*r.stamina));
    for(unsigned i=0;i<7;++i)v.defense[i]*=r.defense[i<4?0:i-3];
    return v;
}
constexpr const combat_source::NpcVariant& profileOf(const combat_source::NpcVariant& v) { return v; }
template<class Npc> constexpr const combat_source::NpcVariant& profileOf(const Npc& n) { return n.profile; }
template<class Row,std::size_t N> constexpr std::array<combat_source::NpcVariant,N> raiseAll(const Row (&rows)[N]) {
    std::array<combat_source::NpcVariant,N> out{};
    for(std::size_t i=0;i<N;++i)out[i]=raise(profileOf(rows[i]));
    return out;
}
} // namespace ds::gameplay::area_strength
