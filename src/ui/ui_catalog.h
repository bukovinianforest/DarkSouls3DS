// Display metadata for item ids: name, category, description, icon, what the player may do with it.
// The catalog is a read-only table owned by whoever supplies it (the game or the demo); it must
// outlive the DualScreenUI that points at it. Ids missing from it are shown by number, never with
// invented names or stats.
#pragma once

#include "ui_types.h"

namespace ds::ui {

enum ItemCaps : uint8_t { kCapUse = 1 << 0, kCapEquip = 1 << 1, kCapQuickSlot = 1 << 2, kCapAmmo=1<<3 };

struct ItemStat {
    const char* name;
    int32_t value;
};

struct ItemInfo {
    ItemRef item;
    const char* name = nullptr;
    const char* description = nullptr;  // nullptr: none known
    ItemCategory category = ItemCategory::Unknown;
    uint16_t icon = 0;                   // UiIcon id, 0: none (the category's fallback symbol is drawn)
    uint8_t caps = 0;
    uint8_t equip_mask = 0;              // EquipKindBits, for kCapEquip
    uint8_t stat_count = 0;
    const ItemStat* stats = nullptr;     // only values the data actually has
};

class ItemCatalog {
public:
    ItemCatalog() = default;
    ItemCatalog(const ItemInfo* items, uint32_t count) : items_(items), count_(count) {}
    const ItemInfo* find(ItemRef item) const;
    uint32_t size() const { return count_; }
    const ItemInfo& at(uint32_t i) const { return items_[i]; }

private:
    const ItemInfo* items_ = nullptr;
    uint32_t count_ = 0;
};

// Source-backed Undead Asylum goods currently exposed by the gameplay runtime.
const ItemCatalog& gameItemCatalog();
// nullptr only when a bound action/ammo role (or a source key) is available.
const char* alphaItemLimitation(ItemRef item);

// Category of an item: the catalog's, else a guess from the id space only (Unknown for goods).
ItemCategory categoryOf(const ItemCatalog* catalog, ItemRef item);

}  // namespace ds::ui
