#include "ui_demo_data.h"

#include <cmath>

#include "../ui_gameplay_adapter.h"
#include "../ui_icons.h"
#include "../ui_input.h"

namespace ds::ui::demo {
namespace {

constexpr ItemRef weapon(uint32_t id) { return {ItemSpace::Weapon, id}; }
constexpr ItemRef armor(uint32_t id) { return {ItemSpace::Armor, id}; }
constexpr ItemRef ring(uint32_t id) { return {ItemSpace::Ring, id}; }

constexpr uint32_t kFlask = 900001, kFirebomb = 900002, kKnife = 900003, kSoul = 900004, kEmber = 900005;
constexpr uint32_t kLongStone = 900006, kPebble0 = 900010, kPebbles = 20, kUncatalogued = 123456;
constexpr uint32_t kSword = 9000100, kShield = 9000200, kClub = 9000300;
constexpr uint32_t kHelm = 9001000, kMail = 9001100, kGauntlets = 9001200, kBoots = 9001300, kRing = 9002000;

const ItemStat kSwordStats[] = {{"Mock attack", 80}, {"Mock weight", 3}};
const ItemStat kShieldStats[] = {{"Mock stability", 50}};

const char* const kPebbleNames[kPebbles] = {
    "Demo Pebble 01", "Demo Pebble 02", "Demo Pebble 03", "Demo Pebble 04", "Demo Pebble 05",
    "Demo Pebble 06", "Demo Pebble 07", "Demo Pebble 08", "Demo Pebble 09", "Demo Pebble 10",
    "Demo Pebble 11", "Demo Pebble 12", "Demo Pebble 13", "Demo Pebble 14", "Demo Pebble 15",
    "Demo Pebble 16", "Demo Pebble 17", "Demo Pebble 18", "Demo Pebble 19", "Demo Pebble 20",
};

ItemInfo info(ItemRef item, const char* name, const char* desc, ItemCategory cat, uint16_t icon, uint8_t caps,
              uint8_t equip = 0, uint8_t stat_count = 0, const ItemStat* stats = nullptr) {
    ItemInfo i;
    i.item = item, i.name = name, i.description = desc, i.category = cat, i.icon = icon, i.caps = caps;
    i.equip_mask = equip, i.stat_count = stat_count, i.stats = stats;
    return i;
}

}  // namespace

const ItemCatalog& demoCatalog() {
    static ItemInfo table[48];
    static ItemCatalog catalog;
    static bool built = false;
    if (built) return catalog;
    uint32_t n = 0;
    table[n++] = *gameItemCatalog().find(goods(gameplay::kDungeonCellKey));  // the game's own entry
    table[n++] = info(goods(kFlask), "Demo Flask", "Mock consumable. In the demo it restores 40 HP.",
                      ItemCategory::Consumable, kIconFlask, kCapUse | kCapQuickSlot);
    table[n++] = info(goods(kFirebomb), "Demo Firebomb", "Mock throwable. Using it only posts a message.",
                      ItemCategory::Consumable, kIconBomb, kCapUse | kCapQuickSlot);
    table[n++] = info(goods(kKnife), "Demo Throwing Knife", "Mock throwable.", ItemCategory::Consumable, kIconSword,
                      kCapUse | kCapQuickSlot);
    table[n++] = info(goods(kSoul), "Demo Soul", "Mock consumable without a quick-slot use.",
                      ItemCategory::Consumable, kIconSoul, kCapUse);
    table[n++] = info(goods(kEmber), "Demo Ember", "Mock material with no icon: the category symbol is drawn.",
                      ItemCategory::Material, kIconNone, 0);
    table[n++] = info(goods(kLongStone), "Demo Stone With An Exceptionally Long Name For Truncation",
                      "Mock material with a description that is far too long for the three lines of the detail "
                      "panel, so the last visible line has to end in two dots and the rest is not shown at all.",
                      ItemCategory::Material, kIconNone, 0);
    for (uint32_t p = 0; p < kPebbles; ++p)
        table[n++] = info(goods(kPebble0 + p), kPebbleNames[p], nullptr, ItemCategory::Material, kIconNone, 0);
    table[n++] = info(weapon(kSword), "Demo Sword", "Mock weapon with mock stats.", ItemCategory::Weapon, kIconSword,
                      kCapEquip, uint8_t(kEquipWeapon | kEquipLeftWeapon), 2, kSwordStats);
    table[n++] = info(weapon(kShield), "Demo Shield", "Mock shield.", ItemCategory::Shield, kIconShield, kCapEquip,
                      kEquipShield, 1, kShieldStats);
    table[n++] = info(weapon(kClub), "Demo Club", "Mock weapon with no icon and no stats.", ItemCategory::Weapon,
                      kIconNone, kCapEquip, kEquipWeapon);
    table[n++] = info(armor(kHelm), "Demo Helm", "Mock head armor.", ItemCategory::Armor, kIconHelm, kCapEquip, kEquipHead);
    table[n++] = info(armor(kMail), "Demo Mail", "Mock chest armor.", ItemCategory::Armor, kIconArmor, kCapEquip, kEquipChest);
    table[n++] = info(armor(kGauntlets), "Demo Gauntlets", "Mock hand armor.", ItemCategory::Armor, kIconGauntlet,
                      kCapEquip, kEquipHands);
    table[n++] = info(armor(kBoots), "Demo Boots", "Mock leg armor.", ItemCategory::Armor, kIconBoots, kCapEquip, kEquipLegs);
    table[n++] = info(ring(kRing), "Demo Ring", "Mock ring.", ItemCategory::Ring, kIconRing, kCapEquip, kEquipRing);
    catalog = ItemCatalog(table, n);
    built = true;
    return catalog;
}

void DemoGame::reset() {
    goods_.newGame();
    goods_.collectStartingKey(false); // goods 2010 and flag 51810000 via the available MSB treasure action
    goods_.add(kFlask, 5);
    goods_.add(kFirebomb, 12);
    goods_.add(kKnife, 30);
    goods_.add(kSoul, 1);
    goods_.add(kEmber, 3);
    goods_.add(kLongStone, 999999);
    for (uint32_t p = 0; p < kPebbles; ++p) goods_.add(kPebble0 + p, p + 1);
    goods_.add(kUncatalogued, 2);  // an id the catalog does not know: shown by number

    const ItemRef extras[] = {weapon(kSword), weapon(kShield), weapon(kClub), armor(kHelm), armor(kMail),
                              armor(kGauntlets), armor(kBoots), ring(kRing)};
    extra_count_ = 0;
    // Synthetic UI fixture owns two of each weapon for the second-hand-slot picker.
    for (const ItemRef& e : extras) extras_[extra_count_++] = {e, e.space==ItemSpace::Weapon?2u:1u};

    equipment_ = EquipmentSnapshot();
    for (EquipSlotState& s : equipment_.slots) s.supported = true;
    equipment_.slots[int(EquipSlot::RightHand1)].item = weapon(kSword);
    const char kModel[] = "WP_A_0204 (model)";  // how the game's weapon looks: a label, no item id
    for (size_t i = 0; i < sizeof(kModel); ++i) equipment_.slots[int(EquipSlot::RightHand2)].label[i] = kModel[i];
    equipment_.slots[int(EquipSlot::LeftHand1)].item = weapon(kShield);
    equipment_.slots[int(EquipSlot::Head)].item = armor(kHelm);
    equipment_.quick_supported = true;
    equipment_.quick[0] = goods(kFlask);
    equipment_.quick[1] = goods(kFirebomb);
    equipment_.active_quick = 0;
    hp_ = stamina_ = 100;
    boss_hp_ = 500;
    locked_ = false;
    handled_ = rejected_ = 0;
}

bool DemoGame::carried(ItemRef item) const {
    if (item.space == ItemSpace::Goods) return goods_.has(item.id);
    for (int i = 0; i < extra_count_; ++i)
        if (extras_[i].item == item) return true;
    return false;
}

bool DemoGame::consumeGoods(uint32_t id) {
    gameplay::ProgressionState::Snapshot s = goods_.snapshot();
    for (uint16_t i = 0; i < s.goods_count; ++i) {
        if (s.goods[i] != id) continue;
        if (--s.quantities[i] == 0) {  // ProgressionState has no remove(): rewrite its snapshot
            for (uint16_t k = i; k + 1 < s.goods_count; ++k) s.goods[k] = s.goods[k + 1], s.quantities[k] = s.quantities[k + 1];
            --s.goods_count;
            s.goods[s.goods_count] = s.quantities[s.goods_count] = 0;
        }
        return goods_.restore(s);
    }
    return false;
}

InventorySnapshot DemoGame::inventory() const {
    InventorySnapshot inv;
    inventoryFromProgression(goods_, &inv);
    for (int i = 0; i < extra_count_ && inv.count < InventorySnapshot::kMaxEntries; ++i) inv.entries[inv.count++] = extras_[i];
    return inv;
}

bool DemoGame::handle(const UIAction& a, DualScreenUI& ui) {
    const ItemCatalog& cat = demoCatalog();
    const ItemInfo* info = cat.find(a.item);
    const char* name = info && info->name ? info->name : "item";
    char msg[48];
    auto say = [&](const char* verb) {
        int n = 0;
        for (const char* p = verb; *p && n < 46; ++p) msg[n++] = *p;
        msg[n++] = ' ';
        for (const char* p = name; *p && n < 47; ++p) msg[n++] = *p;
        msg[n] = 0;
        ui.postMessage(msg, 2.0f);
    };
    auto reject = [&](const char* why) {
        ++rejected_;
        ui.postMessage(why, 2.0f, true);
        return false;
    };
    switch (a.type) {
        case UIActionType::SelectItem:
            if (a.slot >= kQuickSlotCount || !a.item.valid() || equipment_.quick[a.slot] != a.item)
                return reject("Nothing in that quick slot");
            equipment_.active_quick = a.slot;
            break;
        case UIActionType::UseItem:
            if (!info || !(info->caps & kCapUse) || !carried(a.item)) return reject("Cannot use that");
            if (a.item.space != ItemSpace::Goods || !consumeGoods(a.item.id)) return reject("Cannot use that");
            if (a.item.id == kFlask) hp_ = hp_ + 40 > 100 ? 100 : hp_ + 40;
            say("Used");
            break;
        case UIActionType::EquipItem: {
            if (a.slot >= kEquipSlotCount || !info || !(info->caps & kCapEquip) || !carried(a.item) ||
                !(info->equip_mask & equipKindOfSlot(EquipSlot(a.slot))))
                return reject("Cannot equip that there");
            for (EquipSlotState& s : equipment_.slots)
                if (s.item == a.item) s.item = ItemRef();  // one of each: move it
            equipment_.slots[a.slot].item = a.item;
            say("Equipped");
            break;
        }
        case UIActionType::UnequipItem:
            if (a.slot >= kEquipSlotCount || !equipment_.slots[a.slot].item.valid()) return reject("Slot already empty");
            equipment_.slots[a.slot].item = ItemRef();
            say("Removed");
            break;
        case UIActionType::AssignQuickSlot:
            if (a.slot >= kQuickSlotCount) return reject("No such quick slot");
            if (!a.item.valid()) {
                equipment_.quick[a.slot] = ItemRef();
                break;
            }
            if (!info || !(info->caps & kCapQuickSlot) || !carried(a.item)) return reject("Cannot assign that");
            for (ItemRef& q : equipment_.quick)
                if (q == a.item) q = ItemRef();
            equipment_.quick[a.slot] = a.item;
            say("Quick slot:");
            break;
        default: return reject("Unknown request");
    }
    ++handled_;
    return true;
}

void DemoGame::tick(float dt) {
    if (!(dt > 0.0f)) return;
    stamina_ += 18.0f * dt;  // the game's MovementSettings regeneration
    if (stamina_ > 100.0f) stamina_ = 100.0f;
}

void DemoGame::damage(int amount) {
    hp_ -= float(amount);
    if (hp_ < 0) hp_ = 0;
    if (hp_ > 100) hp_ = 100;
}

void DemoGame::spendStamina(float amount) {
    stamina_ -= amount;
    if (stamina_ < 0) stamina_ = 0;
}

void DemoGame::hitBoss(int amount) {
    boss_hp_ -= amount;
    if (boss_hp_ <= 0) boss_hp_ = 500;
}

void DemoGame::publish(DualScreenUI& ui, float time) const {
    PlayerVitals v;
    v.health = hp_;
    v.stamina = stamina_;
    v.state = hp_ <= 0 ? gameplay::CharacterState::Dead : gameplay::CharacterState::Idle;
    v.locked_on = locked_;
    v.context_hint = "Demo hint: START opens the menu";
    v.location = "demo (no map)";
    const PlayerStatusSnapshot status = playerStatus(v);
    ui.setPlayerStatus(status);
    ui.setInventory(inventory());
    ui.setEquipment(equipment_);
    HudState hud;
    hud.hp = status.hp;
    hud.stamina = status.stamina;
    hud.lock_on = locked_;
    hud.lock_x = int16_t(200 + 60 * std::cos(time));
    hud.lock_y = int16_t(110 + 30 * std::sin(time));
    setBossBar(&hud, true, "Demo Boss", float(boss_hp_), 500.0f);
    ui.setHud(hud);
}

// --- script ------------------------------------------------------------------------------------

namespace {

enum class Ev : uint8_t { Key, Tap };
struct Step {
    float t;
    Ev kind;
    uint32_t keys;
    int16_t x, y;
    float hold;
};

constexpr float kPhaseStart[DemoScript::kPhases + 1] = {0, 2, 10, 18, 28, 44, 60, 68};
constexpr bool kPhaseEvery[DemoScript::kPhases] = {false, false, true, false, false, true, false};

// The menu walk of phases 4 and 5 (seconds from the phase start).
const Step kMenuWalk[] = {
    {0.0f, Ev::Key, hid::kStart, 0, 0, 0.05f},
    {0.5f, Ev::Key, hid::kDDown, 0, 0, 1.5f},  // held: auto-repeat down the list
    {2.5f, Ev::Key, hid::kDUp, 0, 0, 0.05f},
    {3.0f, Ev::Key, hid::kDRight, 0, 0, 0.05f},
    {3.5f, Ev::Key, hid::kDRight, 0, 0, 0.05f},
    {4.0f, Ev::Key, hid::kDRight, 0, 0, 0.05f},
    {4.5f, Ev::Key, hid::kDLeft, 0, 0, 0.05f},
    {5.0f, Ev::Key, hid::kDLeft, 0, 0, 0.05f},
    {5.5f, Ev::Key, hid::kDLeft, 0, 0, 0.05f},
    {6.0f, Ev::Key, hid::kA, 0, 0, 0.05f},     // commands of the selected item
    {6.4f, Ev::Key, hid::kDDown, 0, 0, 0.05f},
    {6.8f, Ev::Key, hid::kA, 0, 0, 0.05f},     // run one
    {7.5f, Ev::Key, hid::kR, 0, 0, 0.05f},     // EQUIP tab
    {8.0f, Ev::Key, hid::kDDown, 0, 0, 0.05f},
    {8.3f, Ev::Key, hid::kDDown, 0, 0, 0.05f},
    {8.6f, Ev::Key, hid::kDDown, 0, 0, 0.05f},
    {9.0f, Ev::Key, hid::kA, 0, 0, 0.05f},     // picker for Left hand 2
    {9.5f, Ev::Key, hid::kA, 0, 0, 0.05f},     // pick
    {10.0f, Ev::Key, hid::kDDown, 0, 0, 1.4f}, // down to the quick slots
    {11.6f, Ev::Key, hid::kA, 0, 0, 0.05f},
    {12.0f, Ev::Key, hid::kA, 0, 0, 0.05f},
    {12.5f, Ev::Key, hid::kL, 0, 0, 0.05f},    // back to ITEMS
    {13.0f, Ev::Tap, 0, 150, 42 + 3 * 18 + 9, 0.10f},  // select row 4
    {13.5f, Ev::Tap, 0, 150, 42 + 3 * 18 + 9, 0.10f},  // same row: commands
    {14.0f, Ev::Tap, 0, 230, 46 + 16 + 9, 0.10f},      // first command
    {14.4f, Ev::Tap, 0, 308, 150, 0.10f},              // scroll down a page
    {14.8f, Ev::Tap, 0, 240, 10, 0.10f},               // STATUS tab
    {15.3f, Ev::Key, hid::kB, 0, 0, 0.05f},            // close the menu
};

void addStep(const Step& s, float t0, float now, ScriptFrame* f, float dt) {
    const float start = t0 + s.t;
    if (now < start || now >= start + s.hold) return;
    const bool first = now - dt < start;
    if (s.kind == Ev::Key) {
        f->held |= s.keys;
        if (first) f->down |= s.keys;
    } else {
        f->held |= hid::kTouch;
        if (first) f->down |= hid::kTouch;
        f->touch_x = s.x, f->touch_y = s.y;
    }
}

}  // namespace

const char* DemoScript::phaseName(int phase) {
    static const char* const kNames[kPhases] = {"boot", "dashboard-static-onchange", "dashboard-static-every",
                                                "dashboard-live-onchange", "menu-onchange", "menu-every",
                                                "touch-dashboard"};
    return phase >= 0 && phase < kPhases ? kNames[phase] : "?";
}

float DemoScript::duration() { return kPhaseStart[kPhases]; }

ScriptFrame DemoScript::next(float dt) {
    if (!(dt > 0.0f) || dt > 0.5f) dt = 1.0f / 30.0f;
    time_ += dt;
    ScriptFrame f;
    const float t = time_;
    if (t >= duration()) {
        f.done = true;
        f.phase = kPhases - 1;
        return f;
    }
    int phase = 0;
    while (phase + 1 < kPhases && t >= kPhaseStart[phase + 1]) ++phase;
    f.phase = phase;
    f.every_frame = kPhaseEvery[phase];
    if (phase == 3) {  // live dashboard: stamina, damage, boss hits, lock-on
        const float l = t - kPhaseStart[3];
        static const Step kLive[] = {
            {0.5f, Ev::Key, hid::kR, 0, 0, 1.0f},     {3.0f, Ev::Key, hid::kR, 0, 0, 1.0f},
            {6.0f, Ev::Key, hid::kR, 0, 0, 1.0f},     {2.0f, Ev::Key, hid::kDLeft, 0, 0, 0.05f},
            {5.0f, Ev::Key, hid::kDLeft, 0, 0, 0.05f}, {8.0f, Ev::Key, hid::kDLeft, 0, 0, 0.05f},
            {1.2f, Ev::Key, hid::kY, 0, 0, 0.05f},     {7.2f, Ev::Key, hid::kY, 0, 0, 0.05f},
        };
        for (const Step& s : kLive) addStep(s, kPhaseStart[3], t, &f, dt);
        for (int k = 0; k < 9; ++k) addStep({1.0f + k, Ev::Key, hid::kX, 0, 0, 0.05f}, kPhaseStart[3], t, &f, dt);
        (void)l;
    } else if (phase == 4 || phase == 5) {
        for (const Step& s : kMenuWalk) addStep(s, kPhaseStart[phase], t, &f, dt);
    } else if (phase == 6) {
        const float t0 = kPhaseStart[6];
        for (int q = 0; q < kQuickSlotCount; ++q)
            addStep({0.3f + 0.4f * q, Ev::Tap, 0, int16_t(8 + q * 62 + 28), 127, 0.1f}, t0, t, &f, dt);
        // Rapid taps: open the menu with ITEMS, close it with X, one frame apart.
        for (int k = 0; k < 6; ++k) {
            const bool open = k % 2 == 0;
            addStep({2.5f + k * 0.067f, Ev::Tap, 0, int16_t(open ? 56 : 302), int16_t(open ? 219 : 10), 0.034f}, t0, t,
                    &f, dt);
        }
        addStep({3.5f, Ev::Tap, 0, -5, 300, 0.1f}, t0, t, &f, dt);   // an invalid position: ignored
        addStep({4.0f, Ev::Tap, 0, 160, 100, 1.5f}, t0, t, &f, dt);  // a long press: one touch only
        addStep({6.0f, Ev::Tap, 0, 160, 219, 0.1f}, t0, t, &f, dt);  // EQUIP
        addStep({6.5f, Ev::Key, hid::kStart, 0, 0, 0.05f}, t0, t, &f, dt);  // close
    }
    return f;
}

}  // namespace ds::ui::demo
