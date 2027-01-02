// The UI's own state (navigation, selection, popups) next to its read-only copies of the gameplay
// snapshots. DualScreenUI changes it; the views only read it.
#pragma once

#include "ui_catalog.h"
#include "ui_types.h"

namespace ds::ui {

enum class UiScreen : uint8_t { Dashboard, Inventory, Equipment, Status, System };

class UiSkin;
// Where the four equipment slots go when the original skin is drawn: Classic, on the upper screen as
// in the original HUD; Adapted, on the lower screen's dashboard (the upper screen keeps the bars,
// boss bar, lock-on and notices).
enum class HudLayout : uint8_t { Classic, Adapted };
constexpr int kMenuTabCount = 4;  // Inventory, Equipment, Status, System

// Rows of the System page: the three graphics options, the camera speed and the controls (when graphics options are supported),
// then Quit Game.
enum SystemRow : uint8_t { kSystemUpscaler, kSystemResolution, kSystemContrast, kSystemCamera, kSystemControls, kSystemQuit, kSystemRowCount };
inline uint8_t firstSystemRow(bool graphics) { return graphics ? kSystemUpscaler : kSystemQuit; }

enum class InvFilter : uint8_t { All, Consumable, Key, Material, Weapon, Armor, Ring, Count };
constexpr int kInvFilterCount = int(InvFilter::Count);
bool filterAccepts(InvFilter f, ItemCategory c);
const char* filterLabel(InvFilter f);

enum class PopupKind : uint8_t { None, ItemCommands, EquipPicker, QuickAssign };
enum class CommandKind : uint8_t { None, Use, Equip, QuickSlot, Remove, Pick, Ammo, Activate, Assign };

struct PopupEntry {
    CommandKind kind = CommandKind::None;
    ItemRef item;
    uint8_t slot = 0;    // EquipSlot, or the quick slot index when `quick`
    bool quick = false;
    bool enabled = false;
};

// Equipment rows: the ten equip slots, then the quick slots.
constexpr int kEquipRows = kEquipSlotCount + kQuickSlotCount;

struct UiModel {
    static constexpr int kMaxPopup = int(InventorySnapshot::kMaxEntries) + 1;

    const ItemCatalog* catalog = nullptr;
    UiScreen screen = UiScreen::Dashboard;

    PlayerStatusSnapshot status;
    InventorySnapshot inventory;  // validated: valid ids, quantity > 0, no duplicates, sorted
    EquipmentSnapshot equipment;
    HudState hud;
    DialogueSnapshot dialogue;
    LevelUpSnapshot leveling;
    ServiceSnapshot service;
    uint8_t level_cursor=0;
    bool level_confirm=false,level_yes=false;
    bool quit_confirm=false,quit_yes=false,quit_requested=false;
    GraphicsSnapshot graphics;   // System page options (supported=false: Quit Game only)
    uint8_t system_cursor = 0;   // SystemRow
    uint8_t camera_speed = kCameraSpeedDefault;  // System page camera speed step

    uint8_t control_layout = 0;  // System page Controls row: auto, classic, Remastered
    bool remastered_controls = false;  // what applies now: the button hints follow it

    InvFilter filter = InvFilter::All;
    uint16_t filtered[InventorySnapshot::kMaxEntries] = {};
    int filtered_count = 0;
    ItemRef inv_selected;
    int inv_cursor = 0, inv_scroll = 0;

    int equip_cursor = 0, equip_scroll = 0;

    PopupKind popup = PopupKind::None;
    PopupEntry popup_entries[kMaxPopup];
    int popup_count = 0, popup_cursor = 0, popup_scroll = 0;

    char message[48] = {};
    float message_time = 0;
    bool death_active=false,death_sacrifice=false;
    uint8_t death_alpha=0;
    bool message_warning = false;
    bool low_hp = false;

    // "Item obtained" notice (postItemNotice); drawn by the original skin, as a message otherwise.
    ItemRef notice_item;
    uint32_t notice_count = 0;
    float notice_time = 0;

    // Presentation (DualScreenUI::setPresentation): the skin (nullptr: the generic views) and the
    // rows a list page shows with it.
    const UiSkin* skin = nullptr;
    HudLayout hud_layout = HudLayout::Classic;
    int list_rows = 7, popup_rows = 6;

    const InventoryEntry* selectedEntry() const {
        return inv_cursor >= 0 && inv_cursor < filtered_count ? &inventory.entries[filtered[inv_cursor]] : nullptr;
    }
};

}  // namespace ds::ui
