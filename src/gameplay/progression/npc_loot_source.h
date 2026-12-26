#pragma once
#include "asylum_source_tables.h"
#include "burg_encounter_tables.h"
#include "firelink_encounter_tables.h"
#include "optional_encounter_tables.h"
#include "parish_special_tables.h"
#include "burg_ambush_source_tables.h"
#include "solaire_loot_source.h"
#include "asylum_return_source_tables.h"
#include "map_encounters.h"
#include <functional>
namespace ds::gameplay {
// ItemLotParam22500000: source none95 / Demon's Greataxe5, retained as a weighted drop.
constexpr asylum_source::EnemyLootSlot kTaurusLootSlots[]={
    {asylum_source::LootCategory::Goods,0,0,95,0},
    {asylum_source::LootCategory::Weapon,751000,1,5,0}};
constexpr asylum_source::EnemyLootRow kTaurusLootRow={1010700,22500000,0,0,2};
// Source instance/progression keys, not lot IDs (which are shared across maps).
// These tables are the same stable MSB bindings used by the map actor loaders.
// Unknown keys have no presentation/interaction owner; never guess from position.
// compiled*: the hand-written maps' tables alone, the same whatever roster is loaded.
inline uint32_t compiledEnemyMap(uint32_t key) {
    if(key==optional_encounter::kHollowOscar || asylum_return_source::byKey(key))return 1801;
    if(key==6001 || key==kTaurusLootRow.entity || optional_encounter::byKey(key) ||
       burg_encounter::byKey(key) || burg_ambush_source::byKey(key) || parish_special::byKey(key))return 1001;
    if(firelink_encounter::byKey(key))return 1002;
    for(const auto& row:asylum_source::kEnemyLootRows)if(row.entity==key)return 1801;
    return 0;
}
inline uint32_t sourceEnemyLootMap(uint32_t key) {
    return map_encounter::byKey(key)?map_encounter::loaded()->map:compiledEnemyMap(key);
}
constexpr unsigned sourceLootBaseRowCount() {
    return sizeof(asylum_source::kEnemyLootRows)/sizeof(asylum_source::kEnemyLootRows[0])+
           sizeof(burg_encounter::kLootRows)/sizeof(burg_encounter::kLootRows[0])+
           sizeof(firelink_encounter::kLootRows)/sizeof(firelink_encounter::kLootRows[0])+
           sizeof(optional_encounter::kLootRows)/sizeof(optional_encounter::kLootRows[0])+
           sizeof(burg_ambush_source::kLootRows)/sizeof(burg_ambush_source::kLootRows[0])+1+
           sizeof(solaire_loot::kRows)/sizeof(solaire_loot::kRows[0]);
}
constexpr unsigned kParishLootStart=sourceLootBaseRowCount()+sizeof(asylum_return_source::kLootRows)/sizeof(asylum_return_source::kLootRows[0]);
constexpr unsigned kRosterLootStart=kParishLootStart+sizeof(parish_special::kLootRows)/sizeof(parish_special::kLootRows[0]);
inline unsigned sourceLootRowCount() {
    return kRosterLootStart+(map_encounter::loaded()?map_encounter::loaded()->lot_count:0);
}
inline const asylum_source::EnemyLootRow& compiledLootRow(unsigned index) {
    if(index>=kParishLootStart)return parish_special::kLootRows[index-kParishLootStart];
    if(index>=sourceLootBaseRowCount())return asylum_return_source::kLootRows[index-sourceLootBaseRowCount()];
    constexpr unsigned base=sizeof(asylum_source::kEnemyLootRows)/sizeof(asylum_source::kEnemyLootRows[0]);
    constexpr unsigned burg=sizeof(burg_encounter::kLootRows)/sizeof(burg_encounter::kLootRows[0]);
    constexpr unsigned firelink=sizeof(firelink_encounter::kLootRows)/sizeof(firelink_encounter::kLootRows[0]);
    constexpr unsigned previous=sourceLootBaseRowCount()-sizeof(solaire_loot::kRows)/sizeof(solaire_loot::kRows[0]);
    if(index>=previous)return solaire_loot::kRows[index-previous];
    if(index==previous-1)return kTaurusLootRow;
    if(index>=previous-1-sizeof(burg_ambush_source::kLootRows)/sizeof(burg_ambush_source::kLootRows[0]))
        return burg_ambush_source::kLootRows[index-(previous-1-sizeof(burg_ambush_source::kLootRows)/sizeof(burg_ambush_source::kLootRows[0]))];
    if(index>=base+burg+firelink)return optional_encounter::kLootRows[index-base-burg-firelink];
    if(index>=base+burg)return firelink_encounter::kLootRows[index-base-burg];
    return index<base ? asylum_source::kEnemyLootRows[index] : burg_encounter::kLootRows[index-base];
}
inline const asylum_source::EnemyLootRow& sourceLootRow(unsigned index) {
    return index<kRosterLootStart?compiledLootRow(index):map_encounter::loaded()->lots[index-kRosterLootStart];
}
// The rows [first, end) a death rolls. A character of a loaded roster can have the number of an enemy of a hand-written
// map (6010: a soldier of the Parish, a character of Anor Londo): only the roster's rows are its own.
struct LootRows { unsigned first,end; };
inline LootRows sourceLootRows(uint32_t entity) {
    return map_encounter::byKey(entity)?LootRows{kRosterLootStart,sourceLootRowCount()}:LootRows{0,kRosterLootStart};
}
inline const asylum_source::EnemyLootSlot& compiledLootSlot(const asylum_source::EnemyLootRow& row,unsigned index) {
    if(parish_special::byKey(row.entity))return parish_special::kLootSlots[row.first+index];
    if(asylum_return_source::byKey(row.entity))return asylum_return_source::kLootSlots[row.first+index];
    if(row.entity==1010700)return kTaurusLootSlots[index];
    if(row.entity==6001)return solaire_loot::kSlots[row.first+index];
    if(burg_ambush_source::byKey(row.entity))return burg_ambush_source::kLootSlots[row.first+index];
    if(optional_encounter::byKey(row.entity) || row.entity==optional_encounter::kHollowOscar)
        return optional_encounter::kLootSlots[row.first+index];
    if(firelink_encounter::byKey(row.entity))return firelink_encounter::kLootSlots[row.first+index];
    return burg_encounter::byKey(row.entity) ? burg_encounter::kLootSlots[row.first+index] :
        asylum_source::kEnemyLootSlots[row.first+index];
}
inline const asylum_source::EnemyLootSlot& sourceLootSlot(const asylum_source::EnemyLootRow& row,unsigned index) {
    const auto* here=map_encounter::loaded();
    return here && std::less_equal<>()(here->lots,&row) && std::less<>()(&row,here->lots+here->lot_count) ?
        here->slots[row.first+index] : compiledLootSlot(row,index);
}
inline bool compiledLot(uint32_t entity,uint32_t lot) {
    for(unsigned i=0;i<kRosterLootStart;++i)if(const auto& row=compiledLootRow(i);row.entity==entity && row.lot==lot)return true;
    return false;
}
// The map a drop lies on, 0: not known here. Only the numbers of characters (below 10000) occur on several maps; the lot
// tells them apart.
inline uint32_t sourceDropMap(uint32_t entity,uint32_t lot) {
    const uint32_t here=map_encounter::byKey(entity)?map_encounter::loaded()->map:0;
    const uint32_t own=compiledEnemyMap(entity);
    // The Asylum's second visit has the hand-written map's Oscar on its own roster: one place, one drop.
    if(here && (entity>=10000 || world_maps::place(here)==own))return here;
    return own && (entity>=10000 || compiledLot(entity,lot))?own:here;
}
}
