#pragma once

#include <cstdint>
#include <cstdio>
#include "appearance_source_tables.h"
#include "player_body_source_tables.h"

namespace ds {
namespace gameplay {

// One selected appearance is resident; variants share all gameplay state.
inline bool playerAppearanceFile(char* out,size_t size,unsigned hair,uint16_t face) {
    if(hair>1 || !appearance_source::valid(face))return false;
    int n=face?std::snprintf(out,size,"c0000_f%u_h%u",unsigned(face),hair):
        std::snprintf(out,size,"%s",hair?"c0000_h1":"c0000");
    return n>=0 && size_t(n)<size;
}

// Offline c0000 parts, independent of NpcParam display bits and weapon slots 24..29.
constexpr uint64_t kHumanAppearanceBit = 1u << 30;
constexpr uint64_t kHollowAppearanceBit = 1u << 23;

inline uint64_t playerAppearanceMask(uint64_t equipment_mask, bool human) {
    uint64_t mask=(equipment_mask & ~(kHumanAppearanceBit | kHollowAppearanceBit | player_body_source::kBodyBits)) |
                  0x80000000u | (human ? kHumanAppearanceBit : kHollowAppearanceBit);
    for(const auto& g:player_body_source::kGroups)
        if(g.hollow!=human && !(mask & g.hidden_by))mask|=1ull<<g.bit;
    return mask;
}

}  // namespace gameplay
}  // namespace ds
