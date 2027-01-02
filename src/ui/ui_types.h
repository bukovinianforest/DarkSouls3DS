// Dual-screen UI: data contracts between the gameplay layer and the UI (docs/UI_ARCHITECTURE.md).
// Everything here is plain fixed-size data: the UI keeps read-only copies of these snapshots and
// never owns gameplay state. Items are referred to by stable ids (the game's param ids), never by
// list positions.
#pragma once

#include <cstdint>

namespace ds::ui {

constexpr int kTopWidth = 400, kTopHeight = 240;
constexpr int kBottomWidth = 320, kBottomHeight = 240;

// The game's separate param id spaces (EquipParamGoods, EquipParamWeapon, EquipParamProtector,
// EquipParamAccessory). Goods 2010 is the Dungeon Cell Key.
enum class ItemSpace : uint8_t { None, Goods, Weapon, Armor, Ring };

struct ItemRef {
    ItemSpace space = ItemSpace::None;
    uint32_t id = 0;
    bool valid() const { return space != ItemSpace::None && id != 0; }
    bool operator==(const ItemRef& o) const { return space == o.space && id == o.id; }
    bool operator!=(const ItemRef& o) const { return !(*this == o); }
};

// gameplay::inventoryKey: the item kind in the four top bits.
inline ItemRef itemOfKey(uint32_t key) {
    constexpr ItemSpace spaces[] = {ItemSpace::Goods, ItemSpace::Weapon, ItemSpace::Armor, ItemSpace::Ring};
    return key >> 28 < 4 ? ItemRef{spaces[key >> 28], key & 0x0FFFFFFFu} : ItemRef();
}
inline ItemRef goods(uint32_t id) { return {ItemSpace::Goods, id}; }

// Display categories (inventory filter tabs). They come from the item catalog, not the id space.
enum class ItemCategory : uint8_t { Consumable, Key, Material, Weapon, Shield, Armor, Ring, Unknown, Count };

enum class EquipSlot : uint8_t { RightHand1, RightHand2, LeftHand1, LeftHand2, Head, Chest, Hands, Legs, Ring1, Ring2, Count };
constexpr int kEquipSlotCount = int(EquipSlot::Count);
constexpr int kQuickSlotCount = 5;

// What an item can be put into, one bit per slot kind (ItemInfo::equip_mask).
enum EquipKindBits : uint8_t {
    kEquipWeapon = 1 << 0, kEquipShield = 1 << 1, kEquipHead = 1 << 2, kEquipChest = 1 << 3,
    kEquipHands = 1 << 4, kEquipLegs = 1 << 5, kEquipRing = 1 << 6,
    // A right-hand weapon the left hand may also hold (EquipParamWeapon leftHandEquipable, melee):
    // the left slots accept kEquipShield | kEquipLeftWeapon, so a bow is never offered there.
    kEquipLeftWeapon = 1 << 7,
};
uint8_t equipKindOfSlot(EquipSlot slot);

// Mirrors gameplay::CharacterState (the adapter checks the values); Unknown when not provided.
enum class PlayerActivity : uint8_t { Idle, Moving, Running, Rolling, Staggered, Dead, Jumping, Acting, Climbing, Unknown };
enum class PlayerAction : uint8_t { None, BowDraw, BowHold, BowFire, BowReload, BowEmpty, BonfireEnter, BonfireRest, BonfireExit };

struct Meter {
    int32_t value = 0;
    int32_t max = 0;
    bool supported = false;  // false: the game has no such value; the UI omits it
};

// Player status as the gameplay layer reports it. Fields the game does not track stay unsupported
// and are not shown as numbers.
struct PlayerStatusSnapshot {
    char character_name[17] = "Chosen Undead";
    Meter hp, stamina;
    // Poison, toxic, bleed, curse (kind 0..3): the build-up nearest to breaking out, and a bit per one that runs.
    Meter ailment_buildup;
    uint8_t ailment_kind=0,ailments_active=0;
    PlayerActivity activity = PlayerActivity::Unknown;
    PlayerAction action = PlayerAction::None; // read-only phase of the active gameplay action
    bool guarding = false;
    bool locked_on = false;
    bool cutscene = false;           // a scripted camera owns the view (dashboard hand swaps refused)
    Meter level, souls;              // not tracked by the current game
    char context_hint[48] = {};      // e.g. "A: Take Dungeon Cell Key" (empty: none)
    char location[24] = {};          // e.g. "m18_01_00_00"
    Meter humanity;                 // consumable Humanity counter, independent of goods quantity
    bool form_supported=false, human=false;
};

struct InventoryEntry {
    ItemRef item;
    uint32_t quantity = 0;
};

struct InventorySnapshot {
    static constexpr uint32_t kMaxEntries = 512;  // ProgressionState::kMaxGoods
    uint32_t count = 0;
    InventoryEntry entries[kMaxEntries];
};

struct EquipSlotState {
    ItemRef item;            // invalid: empty slot (or an item the game cannot name, see label)
    bool supported = false;  // false: the game has no such slot yet
    char label[24] = {};     // what the game knows when it has no item id (e.g. a model name)
    uint16_t weapon_model = 0;  // the weapon's model number (WP_A_<n>) when that is all the game knows
    uint8_t allowed_kind = 0; // 0 uses the generic slot; gameplay may restrict supported item kinds
};

struct EquipmentSnapshot {
    EquipSlotState slots[kEquipSlotCount];
    ItemRef quick[kQuickSlotCount];
    bool quick_supported = false;
    uint8_t quick_capacity = kQuickSlotCount; // must match the gameplay/save slot contract
    uint8_t active_quick = 0;  // the quick slot whose item is the selected consumable
    uint8_t active_right=0,active_left=0;
    char details[3][96]{}; // bounded production-derived before/after preview
    char load_summary[64]{}; // current weight/max/percent/class, derived from the loadout
    bool ranged=false,under_stats=false,ranged_two_hands=false; // ranged_two_hands: a bow
    bool crossbow_right=false,crossbow_left=false; // which hand fires one: the controls differ
    bool two_hands=false; // both hands hold the right weapon: the left item rests
    bool can_two_hand=false; // the right weapon has a two-hand stance: the dashboard shows the grip button
    ItemRef ammo; // one supported source ammo type; ownership remains in InventorySnapshot
    uint32_t ammo_quantity=0;
    ItemRef spell;            // the selected attuned spell (goods id), invalid when none is attuned
    uint16_t spell_uses=0, spell_max=0;
    uint8_t spell_count=0;    // attuned spells; a tap on the bottom-screen spell row cycles them
    int32_t ranged_attack=0; // source physical AR before target defense, not guaranteed HP damage
};
inline const char* loadClassName(unsigned category) {
    static const char* const names[]={"Unknown","Light","Medium","Heavy","Overload"};
    return names[category<5?category:0];
}

// Upper-screen HUD inputs. Screen positions are top-screen pixels (0..399, 0..239).
struct HudState {
    struct ProjectileLine {int16_t x0=0,y0=0,x1=0,y1=0;};
    static constexpr unsigned kProjectiles=16;
    uint8_t projectile_count=0;
    ProjectileLine projectiles[kProjectiles];
    Meter hp, stamina;
    bool recovery_visible = false;
    int16_t recovery_x = 0, recovery_y = 0;
    bool loot_visible = false;
    int16_t loot_x = 0, loot_y = 0;
    bool precision_aim = false;
    bool lock_on = false;
    int16_t lock_x = 0, lock_y = 0;
    bool boss_visible = false;
    char boss_name[32] = {};
    int32_t boss_hp = 0, boss_hp_max = 0;
    int32_t boss_trail = 0, boss_damage = 0;
    // Second boss of a pair (Bell Gargoyle 1010801), drawn above the first bar.
    bool boss2_visible = false;
    char boss2_name[32] = {};
    int32_t boss2_hp = 0, boss2_hp_max = 0;
    int32_t boss2_trail = 0, boss2_damage = 0;
    static constexpr uint8_t kMaxEnemyBars = 4;
    struct EnemyHealth {
        uint32_t entity = 0;
        Meter hp;
        int32_t trail = 0, damage = 0;
        int16_t x = 0, y = 0;
        bool locked = false;
    };
    uint8_t enemy_count = 0;
    EnemyHealth enemies[kMaxEnemyBars];
};

enum class UIActionType : uint8_t {
    None, SelectItem, UseItem, EquipItem, UnequipItem, AssignQuickSlot,
    DialogueAdvance, DialogueChoice, DialogueCancel, DialogueLess, DialogueMore, SelectAmmo, LevelIncrease, LevelDecrease, LevelConfirm, LevelCancel, ActivateHandSlot, QuitGame,
    SetUpscaler,    // slot = GraphicsUpscaler value
    SetResolution,  // slot = GraphicsResolution value
    SetContrast,    // slot = 0 low, 1 medium, 2 high
    SetCameraSpeed, // slot = camera speed step (cameraSpeedScale)
    SetControls,    // slot = control layout: 0 auto, 1 classic, 2 Remastered (app::ControlLayout)
    SwitchGrip,     // one hand <-> two hands
    CycleSpell,     // the bottom-screen spell row: select the next attuned spell
    ServiceMove,    // slot = ServiceStep: the gameplay layer owns the cursor of a service list
    ServicePick,    // slot = visible row
    ServiceBack,
};

// Camera speed of the System page: right stick (C-Stick / Circle Pad Pro) orbit rate, 50 % .. 200 % in
// 25 % steps, then 50 % steps to 500 % and 100 % steps to 1000 %.
constexpr uint8_t kCameraSpeedCount = 18, kCameraSpeedDefault = 2;
inline float cameraSpeedScale(uint8_t step) {
    if (step >= kCameraSpeedCount) step = kCameraSpeedDefault;
    return step <= 6 ? 0.5f + 0.25f * float(step) : step <= 12 ? 2.0f + 0.5f * float(step - 6) : 5.0f + float(step - 12);
}
inline uint8_t cameraSpeedStep(float scale) {  // nearest step; out of range or non-finite: 100 %
    if (!(scale >= 0.5f && scale <= 10.0f)) return kCameraSpeedDefault;
    return scale <= 2.0f ? uint8_t((scale - 0.5f) / 0.25f + 0.5f)
         : scale <= 5.0f ? uint8_t(6.5f + (scale - 2.0f) / 0.5f) : uint8_t(12.5f + (scale - 5.0f));
}

constexpr uint8_t kControlLayoutCount = 3, kContrastCount = 3;

// Graphics options of the System page (the runtime maps them onto the renderer's upscaler).
enum GraphicsUpscaler : uint8_t { kUpscalerOff, kUpscalerNearest, kUpscalerBilinear, kUpscalerSharpen, kUpscalerCount };
// Dynamic, then the fixed world resolutions 90 % .. 50 % of 400x240.
enum GraphicsResolution : uint8_t { kResolutionDynamic, kResolution90, kResolution80, kResolution70, kResolution60,
                                    kResolution50, kResolutionCount };
const char* upscalerLabel(uint8_t upscaler);
const char* resolutionLabel(uint8_t resolution);

struct GraphicsSnapshot {
    bool supported = false;   // false: the System page shows only Quit Game
    uint8_t upscaler = kUpscalerOff;
    uint8_t resolution = kResolution80;  // kept while the upscaler is off
    uint8_t contrast = 1;     // 0 low, 1 medium, 2 high (ToneGrade)
    bool unavailable = false; // the last change could not be applied (e.g. not enough VRAM)
    uint16_t world_width = 400, world_height = 240;  // what the world renders at this frame
    bool operator==(const GraphicsSnapshot& o) const {
        return supported == o.supported && upscaler == o.upscaler && resolution == o.resolution && contrast == o.contrast &&
               unavailable == o.unavailable && world_width == o.world_width && world_height == o.world_height;
    }
};

struct DialogueSnapshot {
    bool active = false;
    bool cancelable = true;
    uint8_t choice_count = 0;
    uint8_t selected_choice = 0;
    char speaker[32] = {};
    char text[385] = {};
    char choices[3][36] = {};
    bool quantity_controls = false;
    bool vertical_choices = false; // full lower-screen list for long shop labels
};

// Fixed read-only leveling preview, populated from the authoritative gameplay service.
struct LevelUpSnapshot {
    bool active=false,affordable=false;
    uint8_t base[8]{},pending[8]{};
    uint16_t level=0,next_level=0;
    uint32_t souls=0,cost=0;
    unsigned hp=0,next_hp=0,stamina=0,next_stamina=0,roll=0,next_roll=0;
    float load=0,next_load=0,attack=0,next_attack=0,defense=0,next_defense=0;
};

// A list on the whole lower screen that the gameplay layer walks: what a bonfire or a smith offers, the spells to
// attune, the equipment to improve. It holds the visible rows only; the cursor and the list stay with the owner.
enum ServiceStep : uint8_t { kServiceUp, kServiceDown, kServicePageUp, kServicePageDown };
struct ServiceRow {
    ItemRef item;            // valid: its picture, and its name when `text` is empty
    char text[40] = {};
    char value[16] = {};     // right-aligned
    bool dim = false;        // cannot be picked now
    bool marked = false;     // attuned, equipped
};
struct ServiceSnapshot {
    static constexpr uint8_t kRows = 6;
    bool active = false;
    uint8_t rows = 0, cursor = 0;    // visible rows, and which of them is selected
    uint16_t first = 0, total = 0;   // the first visible row's place in the whole list
    char title[32] = {};
    char status[48] = {};            // e.g. the souls held, the attunement slots used
    char detail[200] = {};           // about the selected row
    char empty[48] = {};             // shown when total is 0
    char pick[24] = {};              // what A does ("Attune"), empty: "Select"
    ServiceRow row[kRows];
};

// A request for the gameplay layer, which validates and executes it (or ignores it). The UI never
// changes its snapshots itself; the next snapshot shows the result.
//   SelectItem      item = the quick-slot item to make the selected consumable, slot = quick index
//   UseItem         item
//   EquipItem       item into equip slot `slot` (EquipSlot)
//   UnequipItem     equip slot `slot`; item = what the snapshot showed there
//   AssignQuickSlot item into quick slot `slot` (invalid item: clear it)
struct UIAction {
    UIActionType type = UIActionType::None;
    ItemRef item;
    uint8_t slot = 0;
    uint32_t serial = 0;  // increases by one per emitted action
};

// Logical UI buttons (UiInputMapper turns HID keys into these).
enum UiButton : uint32_t {
    kUiUp = 1 << 0, kUiDown = 1 << 1, kUiLeft = 1 << 2, kUiRight = 1 << 3,
    kUiConfirm = 1 << 4, kUiBack = 1 << 5, kUiTabPrev = 1 << 6, kUiTabNext = 1 << 7, kUiMenu = 1 << 8,
};

struct UIInput {
    uint32_t pressed = 0;      // UiButton edges this frame (D-pad auto-repeat included)
    uint32_t held = 0;
    bool touch_pressed = false;  // a finger went down this frame at (touch_x, touch_y)
    bool touch_held = false;
    bool touch_released = false;
    int16_t touch_x = -1, touch_y = -1;
};

const char* categoryName(ItemCategory c);
const char* slotName(EquipSlot s);
const char* activityName(PlayerActivity a, PlayerAction action = PlayerAction::None);

}  // namespace ds::ui
