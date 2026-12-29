#pragma once
#include <cstdint>
#include <cstring>
#include "asylum_source_tables.h"
#include "burg_source_tables.h"
#include "homeward_source_tables.h"
#include "darksign_source.h"
#include "world_bonfire_tables.h"

namespace ds::gameplay::world_maps {
// Stable map identities in saves. Source map numbers, not asset bundle versions.
constexpr uint32_t Asylum = 1801, Firelink = 1002, Burg = 1001, LowerBurg = 1003, Altar = 1800,
                   AsylumReturn = 1802;
// The one table of loadable maps: stable identity (area * 100 + block) <-> asset/MSB map name.
// Runtime code compares identities; map name literals live only here.
// `module` marks the maps with a hand-written MapModule. The others load through the generic path
// (geometry, collision, lighting, encounters.dse, seams.dse) from their own files. Every map keeps saves.
// `scene`: a part of another map that loads by itself (converter map_zones.py): its enemies, events, collision and
// borders are its own, and any other file it lacks comes from the folder of the whole map.
struct MapInfo { uint32_t id; const char* name; bool module; const char* scene; };
inline constexpr MapInfo kMaps[] = {
    {Asylum, "m18_01_00_00", true, nullptr},
    {Firelink, "m10_02_00_00", true, nullptr},
    {Burg, "m10_01_00_00", true, nullptr},
    {1000, "m10_00_00_00", false, nullptr},  // Depths
    {1100, "m11_00_00_00", false, nullptr},  // Painted World
    // Its map file comes from m12_00_00_01, as in the game (dsconv.gamedir.map_file); the id in saves is this one.
    {1200, "m12_00_00_00", false, nullptr},  // Darkroot
    {1201, "m12_01_00_00", false, nullptr},  // Oolacile, Chasm
    {1300, "m13_00_00_00", false, nullptr},  // Catacombs
    {1301, "m13_01_00_00", false, nullptr},  // Tomb of the Giants
    {1302, "m13_02_00_00", false, nullptr},  // Great Hollow, Ash Lake
    {1400, "m14_00_00_00", false, nullptr},  // Blighttown
    {1401, "m14_01_00_00", false, nullptr},  // Demon Ruins, Lost Izalith
    {1500, "m15_00_00_00", false, nullptr},  // Sen's Fortress
    {1501, "m15_01_00_00", false, nullptr},  // Anor Londo
    {1600, "m16_00_00_00", false, nullptr},  // New Londo Ruins
    {1700, "m17_00_00_00", false, nullptr},  // Duke's Archives
    {1800, "m18_00_00_00", false, nullptr},  // Kiln of the First Flame
    {LowerBurg, "m10_03_00_00", false, "m10_01_00_00"},
    // The Asylum when the crow brings the player back: the same map, run by the game's own scripts.
    {AsylumReturn, "m18_02_00_00", false, "m18_01_00_00"},
};
// The game's number of a map: a map and its later visit are one place, with the same bonfires and checkpoints.
inline constexpr uint32_t place(uint32_t id) { return id == AsylumReturn ? Asylum : id; }
inline const char* name(uint32_t id) {
    for (const auto& map : kMaps) if (map.id == id) return map.name;
    return nullptr;
}
inline bool hasModule(uint32_t id);
// The map's bit in a set of maps (PersistentSession::absent_maps_); 0 for an unknown id.
static_assert(sizeof(kMaps) / sizeof(kMaps[0]) <= 32);
inline uint32_t bit(uint32_t id) {
    uint32_t b = 1;
    for (const auto& map : kMaps) { if (map.id == id) return b; b <<= 1; }
    return 0;
}
inline uint32_t id(const char* name) {
    if (!name) return 0;
    for (const auto& map : kMaps) if (!std::strcmp(name, map.name)) return map.id;
    return 0;
}
// The game's own map: `name`, or the map a zone is a part of.
inline const char* sceneName(uint32_t id) {
    for (const auto& map : kMaps) if (map.id == id) return map.scene ? map.scene : map.name;
    return nullptr;
}
// The map that holds the other floors of this one's scene (kCollPartOtherZone): a zone for its whole map, and back.
inline uint32_t otherSide(uint32_t id) {
    for (const auto& map : kMaps) {
        if (!map.scene || place(map.id) != map.id) continue;
        const uint32_t whole = world_maps::id(map.scene);
        if (map.id == id) return whole;
        if (whole == id) return map.id;
    }
    return 0;
}
inline bool hasZone(uint32_t id) { return hasModule(id) && otherSide(id); }
// Maps with a hand-written MapModule.
inline bool hasModule(uint32_t id) {
    for (const auto& map : kMaps) if (map.id == id) return map.module;
    return false;
}
// True when `name` is the asset name of map `map`; unknown names never match.
// With a constant `map` this folds to one strcmp against the table literal.
inline bool is(const char* name, uint32_t map) {
    const char* expected = world_maps::name(map);
    return expected && name && !std::strcmp(name, expected);
}
// `required`: the flag that reveals the bonfire, 0 when it always burns.
struct Bonfire { uint32_t map, object, flag, spawn; float x,y,z; uint8_t initial_level; uint32_t required; };
// Firelink: EMEVD 0 RegisterBonfire(11020992,1021960,initial_kindle_level=10),
// MSB c1000_0000 interaction anchor. Native parameter 10 = two five-charge levels.
constexpr Bonfire kModuleBonfires[] = {
    {Asylum,1811960,asylum_source::kBonfires[0].flag,1812960,
     asylum_source::kBonfires[0].x,asylum_source::kBonfires[0].y,asylum_source::kBonfires[0].z,1,0},
    {Asylum,1811961,asylum_source::kBonfires[1].flag,1812961,
     asylum_source::kBonfires[1].x,asylum_source::kBonfires[1].y,asylum_source::kBonfires[1].z,1,0},
    {Firelink,1021960,11020992,1022960,-51.8f,-60.1f,-55.7f,2,0},
    {Burg,burg_source::kBonfire,burg_source::kBonfireFlag,burg_source::kCheckpoint,
     burg_source::kBonfirePosition[0],burg_source::kBonfirePosition[1],burg_source::kBonfirePosition[2],1,0},
    // Undead Parish (same m10_01 map): EMEVD 11010008 RegisterBonfire(11010960,1011964) without a
    // kindle argument, talk proxy c1000_0005, SpawnPointEvent 1012964. Save v16 appends this slot.
    {Burg,burg_source::kParishBonfire,burg_source::kParishBonfireFlag,burg_source::kParishCheckpoint,
     burg_source::kParishBonfirePosition[0],burg_source::kParishBonfirePosition[1],burg_source::kParishBonfirePosition[2],1,0},
    // Altar of Sunlight, under the Hellkite's bridge (same m10_01 map): EMEVD 11010008 RegisterBonfire(11010984,1011961)
    // without a kindle argument, talk proxy c1000_0001, SpawnPointEvent 1012961.
    {Burg,1011961,11010984,1012961,24.35f,10.0f,22.2f,1,0},
};
// The rows above keep the first slots of older saves; the other maps' generated rows follow.
struct BonfireTable {
    static constexpr unsigned kModules=sizeof(kModuleBonfires)/sizeof(kModuleBonfires[0]);
    static constexpr unsigned kCount=kModules+sizeof(world_bonfire_source::kRows)/sizeof(world_bonfire_source::kRows[0]);
    Bonfire rows[kCount]{};
    constexpr BonfireTable() {
        for(unsigned i=0;i<kModules;++i)rows[i]=kModuleBonfires[i];
        for(unsigned i=kModules;i<kCount;++i) {
            const auto& r=world_bonfire_source::kRows[i-kModules];
            rows[i]=Bonfire{r.map,r.object,r.flag,r.spawn,r.x,r.y,r.z,r.initial_level,r.required};
        }
    }
};
inline constexpr BonfireTable kBonfireTable{};
inline constexpr const auto& bonfires=kBonfireTable.rows;
inline uint32_t checkpointMap(uint32_t entity) {
    if(entity==homeward_source::kFallbackSpawn)return homeward_source::kFallbackMap;
    if(entity==1812900)return Asylum;
    for(const auto& b:bonfires)if(b.spawn==entity)return b.map;
    // SpawnPointEvents of EMEVD SetRespawnPoint that belong to no bonfire: the Painted World's entrance (event 11510230),
    // the Archives' prison (11700000), the Kiln (11806200's map).
    if(entity==1102511)return 1100;
    if(entity==1702900)return 1700;
    if(entity==1802130)return 1800;
    return 0;
}
} // namespace ds::gameplay::world_maps
