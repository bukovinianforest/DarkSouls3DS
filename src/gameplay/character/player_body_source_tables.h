#pragma once
#include <cstdint>
// Generated from source FLVER body parts and EquipParamProtector invisibleFlagNN.
namespace ds::gameplay::player_body_source {
struct Group {bool hollow; uint64_t hidden_by; uint8_t bit;};
constexpr Group kGroups[] = {
    {false, 0ull, 4},
    {false, 149537876344833ull, 5},
    {false, 299075752689666ull, 6},
    {false, 598151505379332ull, 7},
    {false, 1196303010758664ull, 8},
    {false, 1495378763448330ull, 9},
    {true, 0ull, 10},
    {true, 149537876344833ull, 11},
    {true, 299075752689666ull, 12},
    {true, 598151505379332ull, 13},
    {true, 1196303010758664ull, 14},
    {true, 1495378763448330ull, 15},
    {false, 1ull, 37},
    {true, 1ull, 38},
    {false, 140737488355328ull, 51},
    {true, 140737488355328ull, 52},
};
constexpr uint64_t kBodyBits=0x001800600000fff0ull;
}
