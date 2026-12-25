#pragma once
#include <cstdint>
#include "progression_state.h"
#include "world_maps.h"
// Travel between bonfires (DarkSoulsRemastered.exe SHA-256 7316a495...c71a). The places are the 21 rows of 0x1ACE5A0:
// flag, bonfire, name; the list 0x6EAE30 shows the rows whose flag is on, without the bonfire the player sits at. The
// flag goes on with the bonfire's talk list (0x4DA920 -> 0x6EA9C0). global_event.lua Lua_Warp: clip 7725, whose request
// 40 (TAE 231) leaves for the bonfire's place. The respawn point stays where it was (0x24FC10, 0x2C80F0).
namespace ds::gameplay::warp_source {
struct Place { uint16_t flag; uint32_t bonfire; const char* name; };
inline constexpr Place kPlaces[] = {
    {200,1021960,"Firelink Shrine"},{205,1011961,"Sunlight Altar"},{203,1511960,"Anor Londo"},
    {207,1511950,"Chamber of the Princess"},{208,1511962,"Darkmoon Tomb"},{204,1601950,"The Abyss"},
    {202,1401960,"Daughter of Chaos"},{206,1311950,"Altar of the Gravelord"},{201,1321960,"Stone Dragon"},
    {209,1211963,"Sanctuary Garden"},{210,1211961,"Oolacile Sanctuary"},{211,1211962,"Oolacile Township"},
    {212,1211950,"Chasm of the Abyss"},{213,1211964,"Oolacile Township Dungeon"},{214,1001960,"Depths"},
    {215,1011964,"Undead Parish"},{216,1101960,"Painted World of Ariamis"},{217,1311961,"Tomb of the Giants"},
    {218,1701960,"The Duke's Archives"},{219,1701950,"Crystal Cave"},{220,1301962,"Catacombs"},
};
inline constexpr unsigned kPlaceCount=sizeof(kPlaces)/sizeof(kPlaces[0]);
inline constexpr uint32_t kLordvessel=ProgressionState::kLordvessel;
inline constexpr uint32_t kWithoutVessel=717;           // ESD t100000 state 4, row 12: the serpent's bonfire of New Londo
// Common event 706: not from the Painted World, nor while this flag of the Duke's Archives is on.
inline constexpr uint32_t kNoWayMap=1100,kNoWayFlag=11705170;
inline constexpr uint32_t kClip=7725;
inline constexpr uint8_t kPack=241;                     // chars/c0000/wp_a241.dsa (dsconv.weapon_packs.SPARE_PACK)
inline constexpr float kLeave=4.f;                      // TAE 231 of that clip

inline const Place* place(uint32_t bonfire) {
    for(const auto& p:kPlaces)if(p.bonfire==bonfire)return &p;
    return nullptr;
}
inline bool offered(const ProgressionState& state) { return state.flag(ProgressionState::kLordvesselTaken) || state.flag(kWithoutVessel); }
inline bool possible(const ProgressionState& state) {
    return state.flag(kWithoutVessel) || (state.currentMap()!=kNoWayMap && !state.flag(kNoWayFlag));
}
// The places the list shows at `from`, in its order; `out` holds kPlaceCount. `absent`: maps the data does not hold
// (world_maps::bit), whose places are left out.
inline unsigned places(const ProgressionState& state,uint32_t from,const Place** out,uint32_t absent=0) {
    unsigned n=0;
    for(const auto& p:kPlaces)if(p.bonfire!=from && state.flag(p.flag)) {
        const uint32_t spawn=BonfireController::spawnFor(p.bonfire);
        if(spawn && !(world_maps::bit(world_maps::checkpointMap(spawn))&absent))out[n++]=&p;
    }
    return n;
}
} // namespace ds::gameplay::warp_source
