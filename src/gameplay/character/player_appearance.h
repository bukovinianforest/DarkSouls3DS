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

// The armor that is worn: which naked parts it replaces (bit 0 helm .. bit 3 legs) and which body and
// armor meshes it hides (EquipParamProtector invisibleFlagNN).
struct WornArmor { uint64_t hides=0; uint8_t slots=0; };
inline void addWorn(WornArmor& worn,const player_body_source::Piece& piece) {
    worn.hides|=piece.hides;worn.slots|=uint8_t(1u<<(piece.slot-1));
}
// Any reinforcement level; empty slots and unknown ids add nothing.
inline WornArmor wornArmor(const uint32_t* armor, unsigned count) {
    WornArmor worn;
    for(unsigned i=0;i<count;++i)if(const auto* piece=player_body_source::piece(armor[i]))addWorn(worn,*piece);
    return worn;
}
// equipment_mask: the c0000 attachment bits; armor baked into c0000 also counts as worn through them
// (an NPC that borrows the player's model has only the mask). worn: the player's equipped pieces.
inline uint64_t playerAppearanceMask(uint64_t equipment_mask, bool human, WornArmor worn = {}) {
    uint64_t mask=(equipment_mask & ~(kHumanAppearanceBit | kHollowAppearanceBit | player_body_source::kBodyBits)) |
                  0x80000000u | (human ? kHumanAppearanceBit : kHollowAppearanceBit);
    for(const auto& baked:player_body_source::kBakedPieces)
        if(mask>>baked.bit&1)addWorn(worn,player_body_source::kPieces[baked.piece]);
    for(const auto& g:player_body_source::kGroups)
        if(g.hollow!=human && !(g.slot && worn.slots>>(g.slot-1)&1) && !(g.flag>=0 && worn.hides>>g.flag&1))mask|=1ull<<g.bit;
    return mask;
}
// The meshes of an armor pack (chars/c0000/ar_<id>.dsa): bit 0 is always drawn, the others are source
// material flags NN (armor_packs.flag_bit) that another worn piece may hide.
inline uint64_t armorPackMask(const WornArmor& worn) {
    const uint64_t shown=~worn.hides & ((1ull<<48)-1);
    return 0x80000001u | (shown & ((1ull<<30)-1))<<1 | (shown>>30)<<32;
}

}  // namespace gameplay
}  // namespace ds
