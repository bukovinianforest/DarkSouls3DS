#pragma once
#include <cstdint>
#include <cstring>
#include "asylum_source_tables.h"
#include "burg_source_tables.h"
#include "homeward_source_tables.h"
#include "darksign_source.h"

namespace ds::gameplay::world_maps {
// Stable map identities in save v7. Source map numbers, not asset bundle versions.
constexpr uint32_t Asylum = 1801, Firelink = 1002, Burg = 1001;
// The one table of supported maps: stable identity <-> asset/MSB map name.
// Runtime code compares identities; map name literals live only here.
struct MapInfo { uint32_t id; const char* name; };
inline constexpr MapInfo kMaps[] = {
    {Asylum, "m18_01_00_00"},
    {Firelink, "m10_02_00_00"},
    {Burg, "m10_01_00_00"},
};
inline const char* name(uint32_t id) {
    for (const auto& map : kMaps) if (map.id == id) return map.name;
    return nullptr;
}
inline uint32_t id(const char* name) {
    if (!name) return 0;
    for (const auto& map : kMaps) if (!std::strcmp(name, map.name)) return map.id;
    return 0;
}
// True when `name` is the asset name of map `map`; unknown names never match.
// With a constant `map` this folds to one strcmp against the table literal.
inline bool is(const char* name, uint32_t map) {
    const char* expected = world_maps::name(map);
    return expected && name && !std::strcmp(name, expected);
}
struct Bonfire { uint32_t map, object, flag, spawn; float x,y,z; uint8_t initial_level; };
// Firelink: EMEVD 0 RegisterBonfire(11020992,1021960,initial_kindle_level=10),
// MSB c1000_0000 interaction anchor. Native parameter 10 = two five-charge levels.
constexpr Bonfire bonfires[] = {
    {Asylum,1811960,asylum_source::kBonfires[0].flag,1812960,
     asylum_source::kBonfires[0].x,asylum_source::kBonfires[0].y,asylum_source::kBonfires[0].z,1},
    {Asylum,1811961,asylum_source::kBonfires[1].flag,1812961,
     asylum_source::kBonfires[1].x,asylum_source::kBonfires[1].y,asylum_source::kBonfires[1].z,1},
    {Firelink,1021960,11020992,1022960,-51.8f,-60.1f,-55.7f,2},
    {Burg,burg_source::kBonfire,burg_source::kBonfireFlag,burg_source::kCheckpoint,
     burg_source::kBonfirePosition[0],burg_source::kBonfirePosition[1],burg_source::kBonfirePosition[2],1},
    // Undead Parish (same m10_01 map): EMEVD 11010008 RegisterBonfire(11010960,1011964) without a
    // kindle argument, talk proxy c1000_0005, SpawnPointEvent 1012964. Save v16 appends this slot.
    {Burg,burg_source::kParishBonfire,burg_source::kParishBonfireFlag,burg_source::kParishCheckpoint,
     burg_source::kParishBonfirePosition[0],burg_source::kParishBonfirePosition[1],burg_source::kParishBonfirePosition[2],1},
};
inline uint32_t checkpointMap(uint32_t entity) {
    if(entity==homeward_source::kFallbackSpawn)return homeward_source::kFallbackMap;
    if(entity==1812900)return Asylum;
    for(const auto& b:bonfires)if(b.spawn==entity)return b.map;
    return 0;
}
} // namespace ds::gameplay::world_maps
