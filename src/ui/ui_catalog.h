// Display metadata for item ids: name, category, description, icon, what the player may do with it.
// The catalog is a read-only table owned by whoever supplies it (the game or the demo); it must
// outlive the DualScreenUI that points at it. Ids missing from it are shown by number, never with
// invented names or stats. The game's own catalogue (gameplay/progression/item_catalog.h), once loaded, comes before
// the hand-written table: it knows every item.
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
    ItemCatalog(const ItemInfo* items, uint32_t count, bool game = false) : items_(items), count_(count), game_(game) {}
    // An entry made from the game's catalogue lives until kMadeEntries more have been asked for: use it at once.
    const ItemInfo* find(ItemRef item) const;
    ItemCategory category(ItemRef item) const;  // find()'s without making an entry; Unknown when not known
    uint32_t size() const { return count_; }
    const ItemInfo& at(uint32_t i) const { return items_[i]; }

private:
    const ItemInfo* items_ = nullptr;
    uint32_t count_ = 0;
    bool game_ = false;  // also covers gameplay::item_catalog
};
constexpr unsigned kMadeEntries = 8;

// Source-backed Undead Asylum goods currently exposed by the gameplay runtime.
const ItemCatalog& gameItemCatalog();
// nullptr only when a bound action/ammo role (or a source key) is available.
const char* alphaItemLimitation(ItemRef item);

// What the item's detail line says. A caption of the game's catalogue is read from the card and stays until the next one.
const char* itemDescription(const ItemCatalog* catalog, ItemRef item);
// Its picture in the game's catalogue (item_catalog::icon), -1: none.
int itemPictureIndex(ItemRef item);

// Category of an item: the catalog's, else a guess from the id space only (Unknown for goods).
ItemCategory categoryOf(const ItemCatalog* catalog, ItemRef item);

}  // namespace ds::ui
