// Corpse treasures hidden inside breakable props (numeric source data only).
// EMEVD m10_01_00_00 event 11010400 (ContinueOnRest), started by event 0 for slots 2/3/4: while the prop
// obj_1 is intact the corpse obj's treasure is disabled (SetTreasureState 0, ForceAnimation 100 loop);
// IfObjectDestructionState(1, obj_1) then ForceAnimation 101 + SetTreasureState 1; with the slot flag on
// at load it skips to EndOfAnimation 101 + SetTreasureState 1. The demake's persistent equivalent of
// "destroyed" is the prop's bit in the save's broken bitset.
// MSB m10_01_00_00: treasure parts and entity ids; `point` is the corpse part translation (interaction),
// `anchor` its dummy 90 at the end of clip 101 (shine), both in the runtime basis.
// ItemLotParam: item_lot_1 and the consecutive rows after it (the demake's lot chain rule, INFERRED as in
// dsconv.gameplay.item_data.lot_chain): 1010510..1010514 carry one param row name (one set); four rows
// share getItemFlagId 51010510, the weapon row has 51010511.
#pragma once
#include <cstdint>

#include "../progression/progression_state.h"

namespace ds::gameplay::breakable_treasure {

// One ItemLotParam row: lotItemId01 / lotItemNum01 / getItemFlagId, category as the Burg treasure
// table (0 weapon, 1 protector, 2 accessory, 3 goods).
struct Item { uint32_t lot, flag, item, count; uint8_t category; };
struct Hidden {
    uint32_t map;
    int32_t breakable, corpse;  // MSB entity ids: obj_1 (the prop) and obj (the corpse)
    const char* part;           // corpse MSB part
    float point[3], anchor[3];
    uint8_t first_item, item_count;
};

constexpr Item kItems[] = {
    {1010040, 51010040, 500, 1, 3},
    {1010370, 51010370, 401, 1, 3},
    {1010510, 51010510, 220000, 1, 1},
    {1010511, 51010510, 221000, 1, 1},
    {1010512, 51010510, 222000, 1, 1},
    {1010513, 51010510, 223000, 1, 1},
    {1010514, 51010511, 1300000, 1, 0},
};
constexpr Hidden kHidden[] = {
    {1001, 1011502, 1011652, "o0500_0004", {5.5f, 38.12f, -114.65f}, {5.5225f, 38.279f, -114.714f}, 0, 1},
    {1001, 1011503, 1011653, "o0500_0027", {-61.68f, -43.57f, 39.09f}, {-61.6252f, -43.4089f, 39.0597f}, 1, 1},
    {1001, 1011504, 1011654, "o0500_0034", {0.77f, -31.4f, 76.51f}, {0.7079f, -31.2389f, 76.5175f}, 2, 5},
};
constexpr unsigned kHiddenCount = sizeof(kHidden) / sizeof(kHidden[0]);

// Collected once the first row's flag is on. Every row of the treasure is awarded and flagged in one
// transaction (nothing changes when the inventory or the flag store is full).
inline ProgressionState::LotResult collectHidden(unsigned index, ProgressionState& state) {
    using Result = ProgressionState::LotResult;
    if (index >= kHiddenCount || state.currentMap() != kHidden[index].map) return Result::UnknownLot;
    const Hidden& h = kHidden[index];
    if (state.flag(kItems[h.first_item].flag)) return Result::AlreadyAwarded;
    ProgressionState next = state;
    for (unsigned k = 0; k < h.item_count; ++k) {
        const Item& it = kItems[h.first_item + k];
        if (!next.add(inventoryKey(ItemKind(it.category), it.item), it.count) || !next.setFlag(it.flag))
            return Result::Capacity;
    }
    state = next;
    return Result::Awarded;
}

}  // namespace ds::gameplay::breakable_treasure
