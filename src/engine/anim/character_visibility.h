#pragma once
#include <cstdint>
namespace ds {
// DSA1 keeps its NpcParam/instance uint32 contract. DSA2 extends only the material
// selector domain. Bit31 remains the enable flag; it is never a wearable group.
using CharacterDisplayMask = uint64_t;
constexpr CharacterDisplayMask kCharacterMaskEnabled = uint64_t{1} << 31;
inline bool characterPartVisible(uint16_t part, CharacterDisplayMask mask) {
    if(part>64)return false;
    return !part || !(mask & kCharacterMaskEnabled) || (mask & (uint64_t{1} << (part-1)));
}
}
