#pragma once
#include "gameplay/character/guide_items.h"
#include "gameplay/progression/burg_treasure_tables.h"
#include "gameplay/progression/item_catalog.h"
#include "gameplay/progression/map_encounters.h"
#include "gameplay/progression/progression_state.h"
#include "treasure_source_tables.h"

namespace ds::visuals {
struct TreasurePoint {
    Vec3 position;
    uint32_t entity=0,lot=0;
    bool recovery=false;
    bool stone=false;       // a Prism Stone: small, its colour runs through seven
};
// Upper bound from the existing 32 saved drops, the largest supported static
// treasure set (Firelink), and one recovery. This does not increase gameplay caps.
// A white summon sign on the ground.
struct SignPoint { Vec3 position;float yaw=0,strength=1; };
struct TreasureFrame {
    static constexpr unsigned kMaxSigns=3,kSignStrokes=21;
    SignPoint signs[kMaxSigns]{};
    unsigned sign_count=0;
    static constexpr unsigned kCapacity=gameplay::ProgressionState::kMaxSavedEnemyLoot+treasure_source::kMaxStatic+1+gameplay::guide_items::PathStones::kMost;
    TreasurePoint points[kCapacity]{};
    unsigned count=0,unsupported=0,overflow=0;
};
inline bool treasureLotSupported(uint32_t lot) {
    if(const auto* row=gameplay::map_encounter::lot(lot))return row->rarity<=3;
    for(const auto& row:treasure_source::kLots)if(row.id==lot)return row.rarity<=3;
    if(const auto* row=gameplay::item_catalog::lot(lot))return row->rarity<=3;
    return false;
}
// `frame`: what the map's module placed already.
inline TreasureFrame treasurePresentation(const gameplay::ProgressionState& state,bool starting_corpse_visible,TreasureFrame frame={}) {
    auto add=[&](TreasurePoint p){
        if(frame.count<TreasureFrame::kCapacity)frame.points[frame.count++]=p;
        else ++frame.overflow;
    };
    for(const auto& a:treasure_source::kAnchors) {
        if(a.map!=state.currentMap() || state.flag(a.flag) || (a.opened_flag && !state.flag(a.opened_flag)) ||
           (a.lot==gameplay::kStartingTreasureLot && !starting_corpse_visible))continue;
        add({vec3(a.position),0,a.lot,false});
    }
    if(state.currentMap()==1001)for(const auto& t:gameplay::burg_encounter::kLotTreasures)
        if(state.lotDue(t.lot))add({vec3(t.shine),0,t.lot,false});
    // Multiple rows on one corpse have one original ChrShineTreasureSlot. The
    // transaction remains entirely in ProgressionState (including capacity failure).
    for(unsigned i=0;i<state.enemyLootCount();++i) {
        if(!state.enemyLootOnCurrentMap(uint8_t(i)))continue;
        const auto& drop=*state.enemyLoot(i);
        if(!treasureLotSupported(drop.lot)){++frame.unsupported;continue;}
        bool seen=false;
        for(unsigned j=0;j<frame.count;++j)seen|=frame.points[j].entity==drop.entity;
        if(!seen)add({drop.position,drop.entity,drop.lot,false});
    }
    if(state.recoveryOnCurrentMap())add({state.recovery().position+Vec3(0,treasure_source::kRecoveryOffsetY,0),0,0,true});
    return frame;
}
} // namespace ds::visuals
