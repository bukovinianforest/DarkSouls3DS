// Host tests of the dual-screen UI (src/ui): model, input, views, adapter, atlas, demo script.
// Built with ASan/UBSan by scripts/test_ui.sh.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <initializer_list>
#include <new>

#include "gameplay/progression/progression_state.h"
#include "gameplay/character/bow_source_tables.h"
#include "ui/demo/ui_demo_data.h"
#include "ui/hud_view.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_icons.h"
#include "ui/ui_input.h"
#include "ui/ui_layout.h"
#include "ui/ui_system.h"
#include "ui/ui_views.h"
#include "ui/ui_original_views.h"

using namespace ds;
using namespace ds::ui;

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; fprintf(stderr, "%s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

// Every C++ allocation in the process is counted: the UI must not make any after initialize().
static long g_news = 0;
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
void* operator new(size_t n) {
    ++g_news;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

namespace {

struct CountingAllocator {
    long allocs = 0, frees = 0;
    long fail_after = -1;  // >= 0: that many allocations succeed, the rest fail
    static void* alloc(size_t n, void* user) {
        auto* self = static_cast<CountingAllocator*>(user);
        if (self->fail_after >= 0 && self->allocs >= self->fail_after) return nullptr;
        ++self->allocs;
        return std::malloc(n);
    }
    static void release(void* p, void* user) {
        ++static_cast<CountingAllocator*>(user)->frees;
        std::free(p);
    }
    UiAllocator api() { return {alloc, release, this}; }
};

// Input helpers: one frame of keys, one tap (press then release), with the real mapper.
struct Driver {
    DualScreenUI& ui;
    UiInputMapper mapper;
    explicit Driver(DualScreenUI& u, uint32_t menu_key = hid::kStart) : ui(u), mapper(bindings(menu_key)) {}
    static UiKeyBindings bindings(uint32_t menu) {
        UiKeyBindings b;
        b.menu = menu;
        return b;
    }
    void frame(uint32_t down, uint32_t held, int tx = -1, int ty = -1, float dt = 1.0f / 30) {
        ui.update(mapper.map(down, held | down, tx, ty, dt), dt);
    }
    void press(uint32_t key) {
        frame(key, key);
        frame(0, 0);
    }
    void tap(int x, int y) {
        frame(hid::kTouch, hid::kTouch, x, y);
        frame(0, 0);
    }
};

InventorySnapshot inventoryOf(std::initializer_list<InventoryEntry> items) {
    InventorySnapshot s;
    for (const InventoryEntry& e : items) s.entries[s.count++] = e;
    return s;
}

// Every command of a list lies on its screen.
bool inside(const UiDrawList& l, int w, int h) {
    for (uint32_t i = 0; i < l.count(); ++i) {
        const DrawCmd& c = l.cmd(i);
        if (c.x < 0 || c.y < 0 || c.x + c.w > w || c.y + c.h > h) {
            fprintf(stderr, "  command %u op %d at %d,%d %dx%d outside %dx%d\n", i, int(c.op), c.x, c.y, c.w, c.h, w, h);
            return false;
        }
    }
    return true;
}

bool hasText(const UiDrawList& l, const char* s) {
    for (uint32_t i = 0; i < l.count(); ++i)
        if (l.cmd(i).op == DrawOp::Text && std::strstr(l.textAt(l.cmd(i).text), s)) return true;
    return false;
}

const DrawCmd* iconCmd(const UiDrawList& l, int nth = 0) {
    for (uint32_t i = 0; i < l.count(); ++i)
        if (l.cmd(i).op == DrawOp::Icon && nth-- == 0) return &l.cmd(i);
    return nullptr;
}

const ItemCatalog& catalog() { return demo::demoCatalog(); }

void openInventory(DualScreenUI& ui, Driver& d) {
    if (!ui.menuOpen()) d.press(hid::kStart);
}

}  // namespace

static void lifecycle() {
    DualScreenUI ui;
    CHECK(!ui.initialized());
    ui.shutdown();  // before initialize: harmless
    ui.update(UIInput(), 0.016f);
    ui.setInventory(inventoryOf({{goods(2010), 1}}));
    CHECK(ui.lowerScreen().count() == 0);
    CHECK(ui.consumeAction().type == UIActionType::None);
    CHECK(ui.inputMask() == 0);

    CountingAllocator a;
    UiAllocator api = a.api();
    CHECK(ui.initialize(UiConfig(), &api));
    CHECK(a.allocs == 1 && ui.stats().allocations == 1);
    CHECK(ui.lowerScreen().count() > 0);
    CHECK(ui.initialize(UiConfig(), &api));  // re-initialize releases the old block first
    CHECK(a.allocs == 2 && a.frees == 1);
    ui.shutdown();
    ui.shutdown();
    CHECK(a.frees == 2 && !ui.initialized());
    CHECK(ui.lowerScreen().count() == 0);

    // Allocation failure: initialize reports it and the UI stays usable as "off".
    CountingAllocator failing;
    failing.fail_after = 0;
    UiAllocator fapi = failing.api();
    CHECK(!ui.initialize(UiConfig(), &fapi));
    CHECK(!ui.initialized() && failing.frees == 0);
    ui.update(UIInput(), 0.016f);
    CHECK(ui.lowerScreen().count() == 0 && ui.upperHud().count() == 0);
    ui.shutdown();
    UiConfig bad;
    bad.lower_cmds = 0;
    CHECK(!ui.initialize(bad, &api));
    UiAllocator null_api{nullptr, nullptr, nullptr};
    CHECK(!ui.initialize(UiConfig(), &null_api));
    CHECK(ui.initialize());  // default allocator
    ui.shutdown();
}

static void dialogueOverlay() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    Driver d(ui);

    DialogueSnapshot dialogue{};
    dialogue.active = true;
    dialogue.cancelable = true;
    std::snprintf(dialogue.speaker, sizeof(dialogue.speaker), "%s", "Oscar");
    std::snprintf(dialogue.text, sizeof(dialogue.text), "%s", "What is your decision?");
    dialogue.choice_count = 2;
    std::snprintf(dialogue.choices[0], sizeof(dialogue.choices[0]), "%s", "Accept");
    std::snprintf(dialogue.choices[1], sizeof(dialogue.choices[1]), "%s", "Refuse");
    ui.setDialogue(dialogue);
    const UiDrawList& list = ui.lowerScreen();
    CHECK(hasText(list, "Oscar") && hasText(list, "What is your decision?"));
    CHECK(hasText(list, "Accept") && hasText(list, "Refuse"));
    CHECK(inside(list, kBottomWidth, kBottomHeight) && !list.overflowed());
    const uint32_t blocked = d.mapper.hidMask(ui.inputMask());
    CHECK((blocked & hid::kA) && (blocked & hid::kB) && (blocked & hid::kDUp) &&
          (blocked & hid::kDDown) && (blocked & hid::kStart));

    d.press(hid::kDDown);
    CHECK(ui.model().dialogue.selected_choice == 1);
    d.press(hid::kA);
    UIAction action = ui.consumeAction();
    CHECK(action.type == UIActionType::DialogueChoice && action.slot == 1);
    CHECK(ui.consumeAction().type == UIActionType::None);

    ui.clearDialogue();
    CHECK(!ui.dialogueActive());
    dialogue.choice_count = 0;
    dialogue.text[0] = 'L'; dialogue.text[1] = 'i'; dialogue.text[2] = 'n';
    dialogue.text[3] = 'e'; dialogue.text[4] = 0;
    ui.setDialogue(dialogue);
    d.press(hid::kA);
    CHECK(ui.consumeAction().type == UIActionType::DialogueAdvance);
    d.tap(50, 205);
    CHECK(ui.consumeAction().type == UIActionType::DialogueAdvance);
    ui.shutdown();
}

static void inventories() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    Driver d(ui);
    openInventory(ui, d);

    // Empty.
    ui.setInventory(InventorySnapshot());
    CHECK(ui.model().filtered_count == 0 && !ui.model().selectedEntry());
    CHECK(hasText(ui.lowerScreen(), "No items"));
    d.press(hid::kDDown);
    d.press(hid::kA);  // nothing to open
    CHECK(ui.model().popup == PopupKind::None && ui.pendingActions() == 0);

    // Single item: the Dungeon Cell Key.
    ui.setInventory(inventoryOf({{goods(2010), 1}}));
    CHECK(ui.model().filtered_count == 1 && ui.model().inv_selected == goods(2010));
    CHECK(hasText(ui.lowerScreen(), "Dungeon Cell Key") && hasText(ui.lowerScreen(), "x1"));
    CHECK(hasText(ui.lowerScreen(), "Opens the starting cell door."));

    // Stacks, the quantity cap and an id the catalog does not know.
    ui.setInventory(inventoryOf({{goods(900002), 12}, {goods(900006), 999999}, {goods(123456), 2}}));
    const UiDrawList& l = ui.lowerScreen();
    CHECK(hasText(l, "x12") && hasText(l, "x99999+") && hasText(l, "Goods 123456"));
    CHECK(inside(l, kBottomWidth, kBottomHeight));

    // Invalid entries are dropped and counted: id 0, no space, quantity 0, duplicate, bad space.
    InventorySnapshot bad = inventoryOf({{goods(0), 1}, {ItemRef{ItemSpace::None, 5}, 1}, {goods(900001), 0},
                                         {goods(900001), 3}, {goods(900001), 4}, {ItemRef{ItemSpace(9), 7}, 1}});
    ui.setInventory(bad);
    CHECK(ui.model().inventory.count == 1 && ui.model().inventory.entries[0].quantity == 3);
    CHECK(ui.stats().inventory_rejected == 5);
    bad.count = 1000;  // a corrupt count is clamped to the array
    ui.setInventory(bad);
    CHECK(ui.model().inventory.count <= InventorySnapshot::kMaxEntries);

    // Many items: the full capacity, sorted by category then id.
    InventorySnapshot many;
    for (uint32_t i = 0; i < InventorySnapshot::kMaxEntries; ++i) many.entries[many.count++] = {goods(800000 + 95 - i), i + 1};
    many.entries[10] = {goods(2010), 1};
    ui.setInventory(many);
    CHECK(ui.model().inventory.count == InventorySnapshot::kMaxEntries);
    CHECK(ui.model().inventory.entries[0].item == goods(2010));  // Key before Unknown
    bool sorted = true;
    for (uint32_t i = 2; i < ui.model().inventory.count; ++i)
        sorted = sorted && ui.model().inventory.entries[i - 1].item.id < ui.model().inventory.entries[i].item.id;
    CHECK(sorted);
    CHECK(inside(ui.lowerScreen(), kBottomWidth, kBottomHeight) && !ui.lowerScreen().overflowed());

    // The same input again is the early out; one changed quantity is still seen. After shutdown and
    // a new initialize the same input fills the (empty) model again.
    const uint32_t changes = ui.stats().snapshot_changes;
    ui.setInventory(many);
    CHECK(ui.stats().snapshot_changes == changes);
    many.entries[50].quantity += 1;
    ui.setInventory(many);
    CHECK(ui.stats().snapshot_changes == changes + 1);
    ui.shutdown();
    CHECK(ui.initialize(cfg));
    ui.setInventory(many);
    CHECK(ui.model().inventory.count == InventorySnapshot::kMaxEntries);
    ui.shutdown();
}

static void navigationAndScroll() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    game.publish(ui, 0);
    Driver d(ui);

    CHECK(!ui.menuOpen());
    d.press(hid::kStart);
    CHECK(ui.menuOpen() && ui.screen() == UiScreen::Inventory);
    const int n = ui.model().filtered_count;
    CHECK(n > layout::kListRows);

    // Top boundary: up does nothing.
    d.press(hid::kDUp);
    CHECK(ui.model().inv_cursor == 0 && ui.model().inv_scroll == 0);
    // Walk to the bottom; the cursor stays visible, scroll stops at n - rows.
    for (int i = 0; i < n + 5; ++i) d.press(hid::kDDown);
    CHECK(ui.model().inv_cursor == n - 1);
    CHECK(ui.model().inv_scroll == n - layout::kListRows);
    d.press(hid::kDDown);
    CHECK(ui.model().inv_cursor == n - 1);
    // Held D-pad repeats: 0.4 s delay, then 10 per second.
    for (int i = 0; i < n; ++i) d.press(hid::kDUp);
    CHECK(ui.model().inv_cursor == 0);
    d.frame(hid::kDDown, hid::kDDown);
    for (int f = 0; f < 30; ++f) d.frame(0, hid::kDDown);  // 1 s held
    const int repeated = ui.model().inv_cursor;
    CHECK(repeated >= 6 && repeated <= 8);  // 1 press + ~6 repeats
    d.frame(0, 0);

    // Categories with left/right wrap around; the selection follows the filter.
    d.press(hid::kDLeft);
    CHECK(ui.model().filter == InvFilter::Ring);
    CHECK(ui.model().filtered_count == 1 && ui.model().inv_selected.space == ItemSpace::Ring);
    d.press(hid::kDRight);
    d.press(hid::kDRight);
    CHECK(ui.model().filter == InvFilter::Consumable);
    d.press(hid::kDRight);
    CHECK(ui.model().filter == InvFilter::Key && ui.model().inv_selected == goods(2010));

    // Tabs with L/R wrap; B closes the menu.
    d.press(hid::kR);
    CHECK(ui.screen() == UiScreen::Equipment);
    d.press(hid::kR);
    CHECK(ui.screen() == UiScreen::Status);
    d.press(hid::kR);
    CHECK(ui.screen() == UiScreen::System);
    d.press(hid::kR);
    CHECK(ui.screen() == UiScreen::Inventory);
    d.press(hid::kL);
    CHECK(ui.screen() == UiScreen::System);
    d.press(hid::kL);
    CHECK(ui.screen() == UiScreen::Status);
    CHECK(hasText(ui.lowerScreen(), "not tracked"));  // level, souls, attributes
    d.press(hid::kB);
    CHECK(!ui.menuOpen());
    d.press(hid::kStart);
    d.press(hid::kStart);
    CHECK(!ui.menuOpen());

    // Without a menu binding (the game default) START does nothing; touch still opens the menu.
    Driver nobind(ui, 0);
    nobind.press(hid::kStart);
    CHECK(!ui.menuOpen());
    nobind.tap(56, 219);
    CHECK(ui.menuOpen() && ui.screen() == UiScreen::Inventory);
    ui.shutdown();
}

static void ownership() {
    DualScreenUI ui;
    CHECK(ui.initialize());
    Driver d(ui);
    // Closed: only the menu button belongs to the UI.
    CHECK(ui.inputMask() == kUiMenu);
    CHECK(d.mapper.hidMask(ui.inputMask()) == hid::kStart);
    d.press(hid::kStart);
    const uint32_t keys = d.mapper.hidMask(ui.inputMask());
    CHECK((keys & (hid::kA | hid::kB | hid::kL | hid::kR | hid::kDUp | hid::kDDown)) ==
          (hid::kA | hid::kB | hid::kL | hid::kR | hid::kDUp | hid::kDDown));
    CHECK(!(keys & (hid::kX | hid::kY | hid::kSelect)));
    // B closes the menu and stays the UI's until released, so the game does not roll.
    d.frame(hid::kB, hid::kB);
    CHECK(!ui.menuOpen());
    CHECK(ui.inputMask() & kUiBack);
    d.frame(0, hid::kB);
    CHECK(ui.inputMask() & kUiBack);
    d.frame(0, 0);
    CHECK(!(ui.inputMask() & kUiBack));
    CHECK(ui.ownsTouch());
    ui.shutdown();
    CHECK(!ui.ownsTouch());
}

static void touch() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    game.publish(ui, 0);
    Driver d(ui);

    // Mapper: one press per finger-down, none while held, release reported once.
    UiInputMapper m;
    UIInput a = m.map(hid::kTouch, hid::kTouch, 10, 20, 0.03f);
    CHECK(a.touch_pressed && a.touch_held && a.touch_x == 10 && a.touch_y == 20);
    for (int i = 0; i < 20; ++i) CHECK(!m.map(0, hid::kTouch, 10, 20, 0.03f).touch_pressed);
    UIInput r = m.map(0, 0, 0, 0, 0.03f);
    CHECK(r.touch_released && !r.touch_held && !r.touch_pressed);
    CHECK(!m.map(0, 0, 0, 0, 0.03f).touch_released);
    // Invalid coordinates never press, and a touch that starts invalid stays unpressed.
    CHECK(!m.map(hid::kTouch, hid::kTouch, 320, 10, 0.03f).touch_pressed);
    CHECK(!m.map(0, hid::kTouch, 100, 100, 0.03f).touch_pressed);
    m.map(0, 0, 0, 0, 0.03f);
    CHECK(!m.map(hid::kTouch, hid::kTouch, -1, 239, 0.03f).touch_pressed);
    m.map(0, 0, 0, 0, 0.03f);
    CHECK(!m.map(hid::kTouch, hid::kTouch, 5, 240, 0.03f).touch_pressed);
    m.map(0, 0, 0, 0, 0.03f);
    CHECK(m.map(hid::kTouch, hid::kTouch, 319, 239, 0.03f).touch_pressed);

    // Dashboard: tapping an empty area does nothing; a quick slot asks to select its item.
    d.tap(160, 100);
    CHECK(ui.stats().touches_ignored == 1 && !ui.menuOpen());
    d.tap(8 + 1 * 62 + 28, 127);  // quick slot 2: Demo Firebomb
    UIAction act = ui.consumeAction();
    CHECK(act.type == UIActionType::SelectItem && act.item == goods(900002) && act.slot == 1);
    d.tap(8 + 4 * 62 + 28, 127);  // empty quick slot
    CHECK(ui.consumeAction().type == UIActionType::None);
    // Held finger: one press.
    d.frame(hid::kTouch, hid::kTouch, 8 + 1 * 62 + 28, 127);
    for (int i = 0; i < 10; ++i) d.frame(0, hid::kTouch, 8 + 1 * 62 + 28, 127);
    d.frame(0, 0);
    CHECK(ui.pendingActions() == 1);
    ui.consumeAction();

    // Menu by touch: tabs, categories, rows (tap selects, a second tap opens), close.
    d.tap(8 + 77 + 36, 219);  // EQUIP
    CHECK(ui.screen() == UiScreen::Equipment);
    d.tap(10 + 2 * (layout::kTabW + 4), 10);  // STATUS tab
    CHECK(ui.screen() == UiScreen::Status);
    d.tap(10, 10);  // ITEMS tab
    CHECK(ui.screen() == UiScreen::Inventory);
    d.tap(4 + 2 * layout::kCategoryW + 10, layout::kSubY + 5);  // Key
    CHECK(ui.model().filter == InvFilter::Key);
    d.tap(4 + 0 * layout::kCategoryW + 10, layout::kSubY + 5);  // All
    const int row_y = layout::kListY + 2 * layout::kRowH + 5;
    d.tap(100, row_y);
    CHECK(ui.model().inv_cursor == 2 && ui.model().popup == PopupKind::None);
    d.tap(100, row_y);
    CHECK(ui.model().popup == PopupKind::ItemCommands);
    d.tap(10, 230);  // outside the popup: closes it
    CHECK(ui.model().popup == PopupKind::None && ui.menuOpen());

    // Scroll arrows page through the list and stop at the ends.
    const int n = ui.model().filtered_count;
    for (int i = 0; i < 20; ++i) d.tap(layout::kScrollX + 5, layout::kListY + 120);
    CHECK(ui.model().inv_scroll == n - layout::kListRows && ui.model().inv_cursor == n - 1);
    for (int i = 0; i < 20; ++i) d.tap(layout::kScrollX + 5, layout::kListY + 5);
    CHECK(ui.model().inv_scroll == 0);

    // Rapid taps on alternate frames: every one counts once.
    const uint32_t before = ui.stats().touches;
    for (int i = 0; i < 10; ++i) d.tap(i % 2 ? 56 : 302, i % 2 ? 219 : 10);
    CHECK(ui.stats().touches == before + 10);
    CHECK(ui.menuOpen());  // ended on ITEMS
    d.tap(302, 10);
    CHECK(!ui.menuOpen());
    ui.shutdown();
}

static void equipmentAndQuickSlots() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    game.publish(ui, 0);
    Driver d(ui);
    auto drain = [&] {
        int n = 0;
        for (UIAction a; (a = ui.consumeAction()).type != UIActionType::None; ++n) CHECK(game.handle(a, ui));
        game.publish(ui, 0);
        return n;
    };

    // Inventory: the Club, "Equip" goes to the first free weapon slot that fits (Right hand 2
    // holds only a label, so it counts as empty).
    d.press(hid::kStart);
    d.press(hid::kDLeft), d.press(hid::kDLeft), d.press(hid::kDLeft);  // Wpn
    CHECK(ui.model().filter == InvFilter::Weapon);
    for (int i = 0; i < 10 && ui.model().inv_selected != ItemRef{ItemSpace::Weapon, 9000300}; ++i) d.press(hid::kDDown);
    d.press(hid::kA);
    CHECK(ui.model().popup == PopupKind::ItemCommands && ui.model().popup_count == 1);
    CHECK(ui.model().popup_entries[0].kind == CommandKind::Equip && ui.model().popup_entries[0].slot == uint8_t(EquipSlot::RightHand2));
    d.press(hid::kA);
    UIAction a = ui.consumeAction();
    CHECK(a.type == UIActionType::EquipItem && a.slot == uint8_t(EquipSlot::RightHand2));
    CHECK(game.handle(a, ui));
    game.publish(ui, 0);
    CHECK(ui.model().equipment.slots[int(EquipSlot::RightHand2)].item.id == 9000300);

    // Key items have no commands.
    for (int i = 0; i < 5; ++i) d.press(hid::kDRight);  // Wpn -> Arm, Ring, All, Use, Key
    CHECK(ui.model().filter == InvFilter::Key);
    d.press(hid::kA);
    CHECK(ui.model().popup_count == 1 && !ui.model().popup_entries[0].enabled);
    d.press(hid::kA);  // disabled: nothing happens
    CHECK(ui.pendingActions() == 0 && ui.model().popup == PopupKind::ItemCommands);
    d.press(hid::kB);
    CHECK(ui.model().popup == PopupKind::None && ui.menuOpen());

    // Consumable: assignment chooses a slot; a duplicate elsewhere is disabled.
    d.press(hid::kDLeft);  // Use
    CHECK(ui.model().filter == InvFilter::Consumable && ui.model().inv_selected == goods(900001));
    d.press(hid::kA);
    CHECK(ui.model().popup_count == 2);
    d.press(hid::kDDown);
    d.press(hid::kA);
    CHECK(ui.model().popup == PopupKind::QuickAssign && ui.model().popup_count == 5);
    CHECK(ui.pendingActions() == 0 && !ui.model().popup_entries[2].enabled);
    d.press(hid::kA); // keep the existing assignment in slot 1
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::AssignQuickSlot && a.slot == 0 && a.item == goods(900001));
    CHECK(game.handle(a, ui));
    game.publish(ui, 0);
    CHECK(ui.model().equipment.quick[0] == goods(900001) && !ui.model().equipment.quick[2].valid());
    d.press(hid::kA);
    d.press(hid::kA);  // Use
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::UseItem && a.item == goods(900001));
    CHECK(game.handle(a, ui) && game.progression().quantity(900001) == 4);

    // Equipment tab: Left hand 2 picker lists shields and weapons, picks one.
    d.press(hid::kR);
    CHECK(ui.screen() == UiScreen::Equipment);
    for (int i = 0; i < 3; ++i) d.press(hid::kDDown);
    CHECK(ui.model().equip_cursor == int(EquipSlot::LeftHand2));
    d.press(hid::kA);
    CHECK(ui.model().popup == PopupKind::EquipPicker && ui.model().popup_count >= 2);
    bool all_fit = true;
    for (int i = 0; i < ui.model().popup_count; ++i)
        all_fit = all_fit && ui.model().popup_entries[i].kind == CommandKind::Pick &&
                  ui.model().popup_entries[i].item.space == ItemSpace::Weapon;
    CHECK(all_fit);
    d.press(hid::kA);
    CHECK(drain() == 1);
    CHECK(ui.model().equipment.slots[int(EquipSlot::LeftHand2)].item.valid());
    CHECK(ui.model().popup == PopupKind::None);

    // Remove from a slot: the picker's first entry.
    d.press(hid::kA);
    CHECK(ui.model().popup_entries[0].kind == CommandKind::Remove);
    d.press(hid::kA);
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::UnequipItem && a.slot == uint8_t(EquipSlot::LeftHand2));
    CHECK(game.handle(a, ui));
    game.publish(ui, 0);

    // Quick slot rows: clear slot 2 (Firebomb), then fill slot 5.
    for (int i = 0; i < kEquipRows && ui.model().equip_cursor < kEquipSlotCount + 1; ++i) d.press(hid::kDDown);
    d.press(hid::kA);
    CHECK(ui.model().popup_entries[0].kind == CommandKind::Remove && ui.model().popup_entries[0].quick);
    d.press(hid::kA);
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::AssignQuickSlot && !a.item.valid() && a.slot == 1);
    CHECK(game.handle(a, ui));
    game.publish(ui, 0);
    for (int i = 0; i < kEquipRows && ui.model().equip_cursor < kEquipRows - 1; ++i) d.press(hid::kDDown);
    d.press(hid::kDDown);  // bottom boundary
    CHECK(ui.model().equip_cursor == kEquipRows - 1);
    d.press(hid::kA);
    CHECK(ui.model().popup_entries[0].kind == CommandKind::Pick);
    d.press(hid::kA);
    CHECK(drain() == 1 && ui.model().equipment.quick[4].valid());
    CHECK(inside(ui.lowerScreen(), kBottomWidth, kBottomHeight));

    // Unsupported slots (the real game): no picker, the detail says so.
    EquipmentSnapshot real = currentGameEquipment("WP_A_0204");
    ui.setEquipment(real);
    CHECK(ui.model().equip_cursor == kEquipRows - 1);
    d.press(hid::kA);
    CHECK(ui.model().popup == PopupKind::None);
    CHECK(hasText(ui.lowerScreen(), "not supported"));
    for (int i = 0; i < kEquipRows; ++i) d.press(hid::kDUp);
    d.press(hid::kA);  // Right hand 1 is supported: picker with nothing that fits
    CHECK(ui.model().popup == PopupKind::EquipPicker);
    ui.setInventory(InventorySnapshot());
    CHECK(ui.model().popup_count == 1 && !ui.model().popup_entries[0].enabled);
    CHECK(hasText(ui.lowerScreen(), "WP_A_0204 (model)"));

    // The game rejects a stale request; nothing in the UI changed by itself.
    CHECK(!game.handle({UIActionType::EquipItem, goods(2010), uint8_t(EquipSlot::Head), 99}, ui));
    CHECK(!game.handle({UIActionType::UseItem, goods(424242), 0, 100}, ui));
    CHECK(!game.handle({UIActionType::SelectItem, goods(900001), 9, 101}, ui));
    ui.shutdown();
}

static void changesWhileOpen() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    Driver d(ui);
    ui.setInventory(inventoryOf({{goods(900001), 2}, {goods(900002), 3}, {goods(900003), 4}, {goods(900004), 1}}));
    d.press(hid::kStart);
    d.press(hid::kDDown), d.press(hid::kDDown);
    CHECK(ui.model().inv_selected == goods(900003));

    // An item above the selection disappears: the selection stays on the same id.
    ui.setInventory(inventoryOf({{goods(900002), 3}, {goods(900003), 4}, {goods(900004), 1}}));
    CHECK(ui.model().inv_selected == goods(900003) && ui.model().inv_cursor == 1);
    // A quantity changes: same selection, new text.
    ui.setInventory(inventoryOf({{goods(900002), 3}, {goods(900003), 9}, {goods(900004), 1}}));
    CHECK(hasText(ui.lowerScreen(), "x9"));
    // The selected item disappears while its command popup is open: the popup closes, the cursor
    // stays at the same row (now the next item).
    d.press(hid::kA);
    CHECK(ui.model().popup == PopupKind::ItemCommands);
    ui.setInventory(inventoryOf({{goods(900002), 3}, {goods(900004), 1}}));
    CHECK(ui.model().popup == PopupKind::None && ui.model().inv_selected == goods(900004));
    // Everything disappears.
    ui.setInventory(InventorySnapshot());
    CHECK(ui.model().filtered_count == 0 && !ui.model().inv_selected.valid() && ui.model().inv_scroll == 0);
    d.press(hid::kDDown);
    d.press(hid::kA);
    CHECK(ui.model().popup == PopupKind::None);
    // The scroll position is clamped when the list shrinks.
    InventorySnapshot many;
    for (uint32_t i = 0; i < 30; ++i) many.entries[many.count++] = {goods(900100 + i), 1};
    ui.setInventory(many);
    for (int i = 0; i < 29; ++i) d.press(hid::kDDown);
    CHECK(ui.model().inv_scroll == 30 - layout::kListRows);
    many.count = 10;
    ui.setInventory(many);
    CHECK(ui.model().inv_cursor == 9 && ui.model().inv_scroll == 10 - layout::kListRows);
    many.count = 3;
    ui.setInventory(many);
    CHECK(ui.model().inv_cursor == 2 && ui.model().inv_scroll == 0);
    // An action already queued keeps its id even if the item is gone by the time it is read.
    ui.setInventory(inventoryOf({{goods(900001), 1}}));
    d.press(hid::kA);
    d.press(hid::kA);
    ui.setInventory(InventorySnapshot());
    const UIAction a = ui.consumeAction();
    CHECK(a.type == UIActionType::UseItem && a.item == goods(900001));
    ui.shutdown();
}

static void revisionsAndAllocation() {
    CountingAllocator alloc;
    UiAllocator api = alloc.api();
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg, &api));
    demo::DemoGame game;
    game.reset();
    Driver d(ui);
    game.publish(ui, 0);
    ui.lowerScreen();
    ui.upperHud();
    const uint32_t rev = ui.lowerRevision(), builds = ui.stats().lower_builds;
    // Unchanged snapshots every frame: no new revision, no rebuild, no allocation.
    const long news = g_news;
    for (int f = 0; f < 300; ++f) {
        game.publish(ui, 0);
        ui.update(d.mapper.map(0, 0, -1, -1, 1.0f / 30), 1.0f / 30);
        ui.lowerScreen();
        ui.upperHud();
    }
    CHECK(ui.lowerRevision() == rev && ui.stats().lower_builds == builds);
    // A changing world (stamina, lock-on marker, boss) and a menu walk: still no allocation.
    for (int f = 0; f < 300; ++f) {
        game.spendStamina(1.0f);
        game.tick(1.0f / 30);
        if (f % 30 == 0) game.toggleLock();
        game.hitBoss(1);
        game.publish(ui, f / 30.0f);
        const uint32_t key = f % 20 == 0 ? hid::kStart : (f % 3 == 0 ? hid::kDDown : 0);
        d.frame(key, key);
        ui.lowerScreen();
        ui.upperHud();
        for (UIAction a; (a = ui.consumeAction()).type != UIActionType::None;) game.handle(a, ui);
    }
    CHECK(g_news == news);
    CHECK(alloc.allocs == 1);
    CHECK(ui.stats().overflows == 0);
    // A HP change shows up; the same value again does not.
    game.damage(10);
    game.publish(ui, 0);
    const uint32_t r1 = ui.lowerRevision();
    game.publish(ui, 0);
    CHECK(ui.lowerRevision() == r1);
    ui.shutdown();
}

static void actionQueue() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    game.publish(ui, 0);
    Driver d(ui);
    for (int i = 0; i < DualScreenUI::kActionQueue + 3; ++i) d.tap(8 + 28, 127);  // quick slot 1, not drained
    CHECK(ui.pendingActions() == uint32_t(DualScreenUI::kActionQueue));
    CHECK(ui.stats().actions_dropped == 3);
    uint32_t serial = 0;
    for (UIAction a; (a = ui.consumeAction()).type != UIActionType::None;) {
        CHECK(a.serial == serial + 1);
        serial = a.serial;
    }
    CHECK(serial == uint32_t(DualScreenUI::kActionQueue));
    ui.shutdown();
}

static void adapter() {
    gameplay::ProgressionState p;
    p.newGame();
    InventorySnapshot inv;
    inventoryFromProgression(p, &inv);
    CHECK(inv.count == 0);
    CHECK(p.collectStartingKey(false) == gameplay::ProgressionState::TreasureResult::Collected);
    CHECK(p.flag(gameplay::kStartingTreasureFlag) && gameplay::kStartingTreasureFlag == 51810000);
    inventoryFromProgression(p, &inv);
    CHECK(inv.count == 1 && inv.entries[0].item == goods(2010) && inv.entries[0].quantity == 1);
    CHECK(!gameplay::canOpenDoor(gameplay::kStartingDoorEntity, gameplay::ProgressionState()) &&
          gameplay::canOpenDoor(gameplay::kStartingDoorEntity, p));
    CHECK(gameplay::kStartingDoorActionFlag == 11810103);
    for (uint32_t i = 0; i < gameplay::ProgressionState::kMaxGoods; ++i) p.add(500 + i, 2);
    inventoryFromProgression(p, &inv);
    CHECK(inv.count == gameplay::ProgressionState::kMaxGoods);

    PlayerVitals v;
    v.health = 99.5f, v.stamina = 0.2f, v.state = gameplay::CharacterState::Rolling, v.guarding = true;
    v.context_hint = "A: Take Dungeon Cell Key";
    PlayerStatusSnapshot s = playerStatus(v);
    CHECK(s.hp.supported && s.hp.value == 656 && s.hp.max == 659);   // 100 of the runtime's are 659 of the game's
    CHECK(s.stamina.value == 1 && s.activity == PlayerActivity::Rolling && s.guarding);
    v.stamina=-11.6f;CHECK(playerStatus(v).stamina.value==0 && v.stamina==-11.6f);
    v.stamina=.2f;
    CHECK(!s.level.supported && s.souls.supported && s.souls.value==0);
    v.souls=123;CHECK(playerStatus(v).souls.value==123);
    CHECK(!std::strcmp(s.context_hint, "A: Take Dungeon Cell Key"));
    const auto& bow_stance=gameplay::bow_source::launcher(gameplay::bow_source::kWeapon)->stance[0];
    v.state=gameplay::CharacterState::Acting;v.action_clip=bow_stance.draw;
    CHECK(playerStatus(v).action==PlayerAction::BowDraw);
    CHECK(!std::strcmp(activityName(PlayerActivity::Acting,PlayerAction::BowDraw),"Drawing bow"));
    DualScreenUI ranged_ui;CHECK(ranged_ui.initialize());
    ranged_ui.setPlayerStatus(playerStatus(v));
    const auto phase_changes=ranged_ui.stats().snapshot_changes;
    v.action_clip=bow_stance.hold;ranged_ui.setPlayerStatus(playerStatus(v));
    CHECK(ranged_ui.model().status.action==PlayerAction::BowHold);
    CHECK(ranged_ui.stats().snapshot_changes==phase_changes+1);
    CHECK(hasText(ranged_ui.lowerScreen(),"Holding bow"));
    ranged_ui.setPlayerStatus(playerStatus(v));CHECK(ranged_ui.stats().snapshot_changes==phase_changes+1);
    v.action_clip=bow_stance.weak_fire;CHECK(playerStatus(v).action==PlayerAction::BowFire);
    v.action_clip=bow_stance.empty;CHECK(playerStatus(v).action==PlayerAction::BowEmpty);
    v.action_clip=gameplay::bow_source::launcher(1250000)->stance[1].reload;CHECK(playerStatus(v).action==PlayerAction::BowReload);
    v.state=gameplay::CharacterState::Rolling;CHECK(playerStatus(v).action==PlayerAction::None);
    auto stale=playerStatus(v);stale.action=PlayerAction::BowFire;ranged_ui.setPlayerStatus(stale);
    CHECK(ranged_ui.model().status.action==PlayerAction::None);
    v.state=gameplay::CharacterState::Acting;v.action_clip=7110;
    CHECK(playerStatus(v).action==PlayerAction::None);
    v.state=gameplay::CharacterState::Rolling;v.action_clip=0;
    v.health = NAN;
    CHECK(!playerStatus(v).hp.supported);
    v.health = -5;
    CHECK(playerStatus(v).hp.value == 0);
    v.context_hint = "a hint that is much longer than the forty-eight bytes of the snapshot field";
    CHECK(std::strlen(playerStatus(v).context_hint) == sizeof(s.context_hint) - 1);

    EquipmentSnapshot e = currentGameEquipment("WP_A_0204");
    CHECK(e.slots[0].supported && !e.slots[0].item.valid() && !std::strcmp(e.slots[0].label, "WP_A_0204 (model)"));
    CHECK(!e.slots[2].supported && !e.quick_supported);

    HudState h;
    setBossBar(&h, true, "Asylum Demon", 812.4f, 813.0f);
    CHECK(h.boss_visible && h.boss_hp == 813 && h.boss_hp_max == 813);
    setBossBar(&h, true, "Asylum Demon", 0.0f, 0.0f);
    CHECK(!h.boss_visible);
    // Bell Gargoyles: a second, independent bar (EnableBossHealthBar slot 1).
    setBossBar(&h, true, "Bell Gargoyle", 499.6f, 833.0f);
    setSecondBossBar(&h, true, "Bell Gargoyle", 400.0f, 833.0f);
    CHECK(h.boss_visible && h.boss_hp == 500 && h.boss2_visible && h.boss2_hp == 400 && h.boss2_hp_max == 833);
    CHECK(!std::strcmp(h.boss2_name, "Bell Gargoyle"));
    setSecondBossBar(&h, true, "Bell Gargoyle", -3.0f, 833.0f);
    CHECK(h.boss2_visible && h.boss2_hp == 0);
    setSecondBossBar(&h, false, "Bell Gargoyle", 400.0f, 833.0f);
    CHECK(!h.boss2_visible && h.boss_visible);
    setSecondBossBar(&h, true, "Bell Gargoyle", 400.0f, std::numeric_limits<float>::infinity());
    CHECK(!h.boss2_visible);

    // The old count of 12 predates the source-bound loot/equipment/arrow entries.
    // Check identity and uniqueness rather than simply accepting a new count.
    const ItemRef source_items[]={
        // Taurus ItemLot22500000 and English Weapon_name FMG: ownership only.
        {ItemSpace::Weapon,751000},
        // Parish ground loot 34600000 and event lot 27900100.
        {ItemSpace::Armor,620000},{ItemSpace::Weapon,355000},
        // Optional encounter source lots27900000/1,7020 and treasure1010160.
        {ItemSpace::Weapon,310000},{ItemSpace::Weapon,1474000},{ItemSpace::Weapon,1456000},goods(1030),{ItemSpace::Ring,147},
        // Burg source Weapon_name FMG / ItemLots 1010130 and 25401000.
        {ItemSpace::Weapon,701000},{ItemSpace::Weapon,200000},{ItemSpace::Weapon,1401000},{ItemSpace::Weapon,1406000},
        {ItemSpace::Weapon,202000},{ItemSpace::Weapon,1452000},{ItemSpace::Weapon,203000},
        {ItemSpace::Weapon,1200000},{ItemSpace::Weapon,2000000},{ItemSpace::Weapon,2001000},
        {ItemSpace::Weapon,2002000},{ItemSpace::Weapon,2006000},{ItemSpace::Weapon,201000},
        {ItemSpace::Weapon,1454000},{ItemSpace::Armor,390000},{ItemSpace::Armor,391000},
        {ItemSpace::Armor,392000},{ItemSpace::Armor,393000},
        goods(500),goods(501),goods(2010),goods(201),goods(400),goods(2011),goods(2012),goods(2016),
        // Firelink source ItemLots: 1020010/30, 1020170, 1020110,
        // 1020020, 1020150, 1020160 and 1020130 respectively.
        goods(401),goods(371),goods(292),{ItemSpace::Weapon,1410000},
        {ItemSpace::Weapon,350000},{ItemSpace::Weapon,1001000},{ItemSpace::Ring,126},{ItemSpace::Ring,100},{ItemSpace::Ring,111},
        // Parish corpse ItemLots 1010000, 1010140, 1010500, 1010050, 1010520 and 1010300.
        goods(2017),goods(2001),goods(403),goods(396),{ItemSpace::Weapon,1100000},{ItemSpace::Weapon,1451000},
        // Bell Gargoyle tail ItemLot 53520000 (EMEVD 11015397): ownership only.
        {ItemSpace::Weapon,705000},
        // Bell Gargoyle death ItemLots 53500000/01/02 and 53500100/01 (EMEVD 11010750): ownership only.
        {ItemSpace::Weapon,1103000},{ItemSpace::Weapon,1478000},{ItemSpace::Armor,630000},
        // Stage-1 weapon classes without an earlier entry (Rapier/Buckler/Warrior's Round Shield merchant stock).
        {ItemSpace::Weapon,601000},{ItemSpace::Weapon,809000},{ItemSpace::Weapon,1405000},{ItemSpace::Weapon,1460000}};
    // DIAGNOSTIC (triage): what the list lacks, and each entry of the table is named and there once.
    unsigned extra=0;
    for(uint32_t i=0;i<gameItemCatalog().size();++i) {
        const auto& e=gameItemCatalog().at(i);bool listed=false;unsigned same=0;
        for(const auto item:source_items)listed|=item==e.item;
        for(uint32_t k=0;k<gameItemCatalog().size();++k)same+=gameItemCatalog().at(k).item==e.item;
        CHECK(e.name && e.name[0] && same==1);
        if(!listed){++extra;printf("not in the list: space %u id %u caps %u\n",unsigned(e.item.space),unsigned(e.item.id),unsigned(e.caps));}
    }
    printf("catalogue %u, list %u, extra %u\n",unsigned(gameItemCatalog().size()),unsigned(sizeof(source_items)/sizeof(source_items[0])),extra);
    CHECK(gameItemCatalog().size()==sizeof(source_items)/sizeof(source_items[0])+extra);
    for(const auto item:source_items) {
        const auto* found=gameItemCatalog().find(item);CHECK(found && found->name && found->name[0]);
        unsigned count=0;for(uint32_t i=0;i<gameItemCatalog().size();++i)count+=gameItemCatalog().at(i).item==item;
        CHECK(count==1);
    }
    const auto* tail_axe=gameItemCatalog().find({ItemSpace::Weapon,705000});
    CHECK(tail_axe && !std::strcmp(tail_axe->name,"Gargoyle Tail Axe") && tail_axe->category==ItemCategory::Weapon && (tail_axe->caps&kCapEquip));
    const auto* halberd=gameItemCatalog().find({ItemSpace::Weapon,1103000});
    CHECK(halberd && !std::strcmp(halberd->name,"Gargoyle Halberd") && halberd->category==ItemCategory::Weapon && (halberd->caps&kCapEquip));
    const auto* gshield=gameItemCatalog().find({ItemSpace::Weapon,1478000});
    CHECK(gshield && !std::strcmp(gshield->name,"Gargoyle's Shield") && gshield->category==ItemCategory::Shield && (gshield->caps&kCapEquip));
    const auto* helm=gameItemCatalog().find({ItemSpace::Armor,630000});
    CHECK(helm && !std::strcmp(helm->name,"Gargoyle Helm") && helm->category==ItemCategory::Armor && helm->caps==0);
    const auto* wooden=gameItemCatalog().find({ItemSpace::Weapon,1401000});
    // Hand equipment caps come from the source rows (combat_source::kEquipment): the Wooden Shield has one.
    CHECK(wooden && !std::strcmp(wooden->name,"Wooden Shield") && wooden->category==ItemCategory::Shield &&
          wooden->caps==kCapEquip && wooden->equip_mask==kEquipShield);
    const auto* crest=gameItemCatalog().find({ItemSpace::Weapon,1456000});
    CHECK(crest && !std::strcmp(crest->name,"Crest Shield") && crest->caps==kCapEquip && crest->equip_mask==kEquipShield);
    const auto* arrows=gameItemCatalog().find({ItemSpace::Weapon,gameplay::bow_source::kAmmo});
    CHECK(arrows && !std::strcmp(arrows->name,"Standard Arrow") && arrows->category==ItemCategory::Material && arrows->caps==kCapAmmo);
    gameplay::ProgressionState knight;CHECK(knight.initializeKnightEquipment());
    e=equipmentFromProgression(knight);
    CHECK(e.slots[0].item.id==202000 && e.slots[2].item.id==1452000);
    inventoryFromProgression(knight,&inv);CHECK(inv.count==6);
    CHECK(inv.entries[0].item.space==ItemSpace::Weapon && inv.entries[0].item.id==202000);
    const ItemInfo* key = gameItemCatalog().find(goods(gameplay::kDungeonCellKey));
    CHECK(key && !std::strcmp(key->name, "Dungeon Cell Key") && key->category == ItemCategory::Key && key->caps == 0);
    const ItemInfo* estus = gameItemCatalog().find(goods(201));
    CHECK(estus && !std::strcmp(estus->name, "Estus Flask") && (estus->caps & kCapUse) &&
          (estus->caps & kCapQuickSlot));
    const ItemInfo* soul=gameItemCatalog().find(goods(400));
    CHECK(soul && !std::strcmp(soul->name,"Soul of a Lost Undead") && (soul->caps & kCapUse) &&
          (soul->caps & kCapQuickSlot));
    CHECK(knight.add(400,1) && knight.selectConsumable(400));
    CHECK(equipmentFromProgression(knight).quick[0]==goods(400)); // works before Oscar gives Estus
    CHECK(knight.consumeSoulItem(400)==200 && knight.quantity(400)==0);
    CHECK(equipmentFromProgression(knight).quick[0]==goods(400)); // show zero, never silently refill
    PlayerVitals credited;credited.souls=knight.souls();
    CHECK(playerStatus(credited).souls.value==200);
    CHECK(gameItemCatalog().find(goods(2011)) && gameItemCatalog().find(goods(2012)) &&
          gameItemCatalog().find(goods(2016)) && !gameItemCatalog().find(ItemRef{ItemSpace::Weapon, 2010}));
}

static void viewsAndHud() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    game.publish(ui, 0);
    Driver d(ui);
    // Every screen and popup stays on the screen and within capacity.
    const UiDrawList& dash = ui.lowerScreen();
    CHECK(inside(dash, kBottomWidth, kBottomHeight) && hasText(dash, "ITEMS") && hasText(dash, "100/100"));
    CHECK(hasText(dash, "Demo Flask"));  // the selected consumable
    d.press(hid::kStart);
    for (int tab = 0; tab < 3; ++tab) {
        CHECK(inside(ui.lowerScreen(), kBottomWidth, kBottomHeight));
        d.press(hid::kA);
        CHECK(inside(ui.lowerScreen(), kBottomWidth, kBottomHeight) && !ui.lowerScreen().overflowed());
        d.press(hid::kB);
        d.press(hid::kR);
    }
    CHECK(!ui.menuOpen());  // B on the status page (no popup) closed the menu
    ui.openMenu(UiScreen::Inventory);
    // Missing icons: the item without one gets its category symbol; an unknown id gets '?'.
    ui.setInventory(inventoryOf({{goods(900005), 1}, {goods(123456), 1}, {goods(2010), 1}}));
    const UiDrawList& l = ui.lowerScreen();
    const DrawCmd* key = iconCmd(l, 0);
    const DrawCmd* ember = iconCmd(l, 1);
    const DrawCmd* unknown = iconCmd(l, 2);
    CHECK(key && key->icon == kIconKey);
    CHECK(ember && ember->icon == kIconNone && ember->symbol == 'M');
    CHECK(unknown && unknown->icon == kIconNone && unknown->symbol == '?');
    // A long name is cut with "..", a long description ends in "..".
    ui.setInventory(inventoryOf({{goods(900006), 5}}));
    CHECK(hasText(ui.lowerScreen(), "Demo Stone With An Exceptio.."));  // list row: cut before the quantity
    CHECK(hasText(ui.lowerScreen(), "Demo Stone With An Exceptionally .."));  // detail title
    CHECK(hasText(ui.lowerScreen(), "the detail panel, so the last visibl.."));  // third line
    CHECK(inside(ui.lowerScreen(), kBottomWidth, kBottomHeight));

    // Upper HUD: boss bar, lock-on, low HP, message timeout.
    const UiDrawList& hud = ui.upperHud();
    CHECK(hasText(hud, "Demo Boss") && inside(hud, kTopWidth, kTopHeight));
    CHECK(hasText(hud, "HP") && hasText(hud, "ST"));
    CHECK(!hasText(hud, "LOW HP"));
    game.damage(80);
    game.toggleLock();
    game.publish(ui, 1.0f);
    CHECK(hasText(ui.upperHud(), "LOW HP") && inside(ui.upperHud(), kTopWidth, kTopHeight));
    CHECK(ui.model().hud.hp.supported && ui.model().hud.hp.value == 132);
    ui.postMessage("Obtained Dungeon Cell Key", 1.0f);
    CHECK(hasText(ui.upperHud(), "Obtained Dungeon Cell Key"));
    for (int f = 0; f < 31; ++f) ui.update(UIInput(), 1.0f / 30);
    CHECK(!hasText(ui.upperHud(), "Obtained"));
    ui.postMessage("A message far too long to fit on the upper screen at eight pixels a character, cut", 2.0f, true);
    CHECK(inside(ui.upperHud(), kTopWidth, kTopHeight));
    HudState h;
    h.lock_on = true, h.lock_x = 500, h.lock_y = 10;  // off screen: no marker
    ui.setHud(h);
    CHECK(!ui.model().hud.lock_on);
    h.precision_aim=true;ui.setHud(h);CHECK(ui.model().hud.precision_aim);
    h.precision_aim=false;ui.setHud(h);CHECK(!ui.model().hud.precision_aim);
    // Bell Gargoyles: both bars are drawn on the top screen; the second bar follows its HP.
    setBossBar(&h, true, "Bell Gargoyle", 600.0f, 833.0f);
    setSecondBossBar(&h, true, "Bell Gargoyle", 400.0f, 833.0f);
    ui.setHud(h);
    for (int f = 0; f < 2; ++f) ui.update(UIInput(), 1.0f / 30);
    CHECK(ui.model().hud.boss_visible && ui.model().hud.boss2_visible && ui.model().hud.boss2_hp == 400);
    unsigned names = 0;
    for (uint32_t i = 0; i < ui.upperHud().count(); ++i)
        if (ui.upperHud().cmd(i).op == DrawOp::Text && std::strstr(ui.upperHud().textAt(ui.upperHud().cmd(i).text), "Bell Gargoyle")) ++names;
    CHECK(names == 2 && inside(ui.upperHud(), kTopWidth, kTopHeight));
    setSecondBossBar(&h, true, "Bell Gargoyle", 350.0f, 833.0f); ui.setHud(h);
    CHECK(ui.model().hud.boss2_hp == 350 && ui.model().hud.boss_hp == 600);
    setSecondBossBar(&h, false, "Bell Gargoyle", 0.0f, 833.0f); ui.setHud(h);
    CHECK(!ui.model().hud.boss2_visible && ui.model().hud.boss_visible);
    ui.shutdown();

    // Projection: straight ahead is the centre; behind is rejected; a point to the right is right.
    Mat4 view = viewMatrix(Vec3(0, 0, 0), 0, 0);
    int x = 0, y = 0;
    CHECK(projectToTopScreen(view, 60, Vec3(0, 0, -10), &x, &y) && x == 200 && y == 120);
    CHECK(!projectToTopScreen(view, 60, Vec3(0, 0, 10), &x, &y));
    CHECK(projectToTopScreen(view, 60, Vec3(2, 1, -10), &x, &y) && x > 200 && y < 120);
    CHECK(!projectToTopScreen(view, 60, Vec3(100, 0, -1), &x, &y));
    CHECK(!projectToTopScreen(view, 60, Vec3(NAN, 0, -1), &x, &y));
}

static void textAndDrawList() {
    DrawCmd cmds[8];
    char text[64];
    HitRegion hits[2];
    UiDrawList l;
    l.attach({cmds, 8, text, sizeof(text), hits, 2});
    CHECK(l.text(0, 0, "abcdef", 0, 48) == 48);
    CHECK(l.text(0, 0, "abcdefg", 0, 48) == 48 && !std::strcmp(l.textAt(l.cmd(1).text), "abcd.."));
    CHECK(l.text(0, 0, "abc", 0, 16) == 16);  // too narrow for dots: cut
    CHECK(l.text(0, 0, "", 0) == 0 && l.text(0, 0, nullptr, 0) == 0);
    CHECK(l.text(0, 0, "xy", 0, 64, 2) == 32);
    l.hit(0, 0, 10, 10, HitKind::Tab, 0);
    l.hit(5, 5, 10, 10, HitKind::Tab, 1);
    CHECK(l.hitTest(7, 7)->index == 1 && l.hitTest(2, 2)->index == 0 && !l.hitTest(20, 20));
    l.hit(0, 0, 1, 1, HitKind::Tab, 2);
    CHECK(l.overflowed());
    l.clear();
    // The text arena runs out before the command list: overflow is flagged, nothing is cut short.
    for (int i = 0; i < 8; ++i) l.text(0, 0, "0123456789abcdef", 0);
    CHECK(l.overflowed() && l.textBytes() <= sizeof(text));
    for (uint32_t i = 0; i < l.count(); ++i) CHECK(l.cmd(i).len == 16);

    const char* starts[3];
    int lens[3];
    bool more = false;
    int n = wrapText("one two three four five six seven", 10, 3, starts, lens, &more);
    CHECK(n == 3 && more && lens[0] <= 10 && !std::strncmp(starts[0], "one two", 7));
    n = wrapText("short", 10, 3, starts, lens, &more);
    CHECK(n == 1 && !more && lens[0] == 5);
    n = wrapText("averyveryverylongwordindeed", 8, 3, starts, lens, &more);
    CHECK(n == 3 && lens[0] == 8 && more);
    CHECK(wrapText(nullptr, 8, 3, starts, lens, &more) == 0 && wrapText("x", 0, 3, starts, lens, &more) == 0);

    Line line;
    CHECK(!std::strcmp(line.num(-42).add(' ').num(0).add(' ').num(INT64_MIN).c_str(), "-42 0 -9223372036854775808"));
    Line q;
    CHECK(!std::strcmp(q.quantity(0).add(' ').quantity(99999).add(' ').quantity(4000000000u).c_str(), "x0 x99999 x99999+"));
    Line longline;
    for (int i = 0; i < 100; ++i) longline.add("abc");
    CHECK(longline.size() == 63);
}

static void atlas() {
    // A synthetic font: glyph c is a single pixel at column c%8 of row c/8%8.
    static uint8_t font[256 * 8];
    for (int c = 0; c < 256; ++c) font[c * 8 + (c / 8) % 8] = uint8_t(0x80 >> (c % 8));
    UiAtlasImage* img = new UiAtlasImage();
    CHECK(img->build(font, 256));
    int gx, gy;
    UiAtlasImage::glyphRect('A', &gx, &gy);
    CHECK(img->texel(gx + 'A' % 8, gy + ('A' / 8) % 8) == 0xFF && img->texel(gx, gy + 7) == 0);
    CHECK(img->glyphPresent(255));
    for (uint16_t i = 1; i < kIconBuiltinCount; ++i) CHECK(img->iconPresent(i) && builtinIconRows(i));
    CHECK(!img->iconPresent(0) && !img->iconPresent(kIconBuiltinCount) && !img->iconPresent(999));
    int ix, iy;
    img->iconRect(kIconKey, &ix, &iy);
    CHECK(ix == 0 && iy == UiAtlasLayout::kIconTop);
    CHECK(img->texel(UiAtlasLayout::kWhiteX + 3, UiAtlasLayout::kWhiteY + 3) == 0xFF);
    // Every built-in icon row has 16 known characters.
    bool rows_ok = true;
    for (uint16_t i = 1; i < kIconBuiltinCount; ++i)
        for (int r = 0; r < kIconSize; ++r) {
            const char* row = builtinIconRows(i)[r];
            rows_ok = rows_ok && std::strlen(row) == 16 && std::strspn(row, ".#+o") == 16;
        }
    CHECK(rows_ok);
    // No font: icons and the white block are still there.
    CHECK(img->build(nullptr, 0) && !img->glyphPresent('A') && img->iconPresent(kIconKey));
    CHECK(!img->build(nullptr, 5) && !img->build(font, 300));
    delete img;

    // Tiling: a permutation of the texels; texel (0, 0) (image top-left) is first, and each 8x8
    // tile is contiguous in Morton order (x bit 0 lowest).
    const int w = 16, h = 16;
    bool seen[w * h] = {};
    bool perm = true;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t o = tiledOffset8(x, y, w, h);
            perm = perm && o < size_t(w * h) && !seen[o];
            if (o < size_t(w * h)) seen[o] = true;
        }
    CHECK(perm);
    CHECK(tiledOffset8(0, 0, w, h) == 0 && tiledOffset8(1, 0, w, h) == 1 && tiledOffset8(0, 1, w, h) == 2);
    CHECK(tiledOffset8(8, 0, w, h) == 64 && tiledOffset8(0, 8, w, h) == 128 && tiledOffset8(7, 7, w, h) == 63);
    uint8_t lin[w * h], til[w * h];
    for (int i = 0; i < w * h; ++i) lin[i] = uint8_t(i);
    tileTexture8(lin, w, h, til);
    CHECK(til[tiledOffset8(5, 3, w, h)] == lin[3 * w + 5]);
}

static void demoScript() {
    // The unattended demo sequence at 30 fps through the real mapper, UI and mock game.
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &catalog();
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    UiKeyBindings b;
    b.menu = hid::kStart;
    UiInputMapper mapper(b);
    demo::DemoScript script;
    int phase_frames[demo::DemoScript::kPhases] = {};
    uint32_t rebuild_frames = 0, frames = 0;
    bool all_inside = true;
    const long news = g_news;
    for (;;) {
        const float dt = 1.0f / 30;
        const demo::ScriptFrame f = script.next(dt);
        if (f.done) break;
        ++frames;
        ++phase_frames[f.phase];
        const UIInput in = mapper.map(f.down, f.held, f.touch_x, f.touch_y, dt);
        ui.update(in, dt);
        const uint32_t mask = mapper.hidMask(ui.inputMask());
        const uint32_t down = f.down & ~mask, held = f.held & ~mask;
        if (down & hid::kX) game.hitBoss(25);
        if (down & hid::kY) game.toggleLock();
        if (down & hid::kDLeft) game.damage(10);
        if (held & hid::kR) game.spendStamina(1.0f);
        for (UIAction a; (a = ui.consumeAction()).type != UIActionType::None;) game.handle(a, ui);
        game.tick(dt);
        game.publish(ui, script.time());
        const uint32_t before = ui.stats().lower_builds;
        all_inside = all_inside && inside(ui.lowerScreen(), kBottomWidth, kBottomHeight) &&
                     inside(ui.upperHud(), kTopWidth, kTopHeight);
        rebuild_frames += ui.stats().lower_builds != before;
    }
    CHECK(all_inside);
    CHECK(g_news == news);
    CHECK(ui.stats().overflows == 0 && ui.stats().actions_dropped == 0);
    CHECK(frames > 2000 && phase_frames[1] > 200 && phase_frames[6] > 200);
    CHECK(game.handled() >= 6);
    printf("after the script: screen %u\n",unsigned(ui.screen()));
    CHECK(!ui.menuOpen());
    CHECK(rebuild_frames < frames);  // static phases do not rebuild
    printf("demo script: %u frames, %u with a lower rebuild, %u actions handled, %u rejected, %u touches (%u ignored)\n",
           frames, rebuild_frames, game.handled(), game.rejected(), ui.stats().touches, ui.stats().touches_ignored);
    ui.shutdown();
}

static void ammunitionCommand() {
    DualScreenUI ui;UiConfig cfg;cfg.catalog=&gameItemCatalog();CHECK(ui.initialize(cfg));
    ui.setInventory(inventoryOf({{{ItemSpace::Weapon,2000000},3},{{ItemSpace::Weapon,2001000},2}}));
    const ItemRef large{ItemSpace::Weapon,2001000};
    Driver input(ui);ui.openMenu(UiScreen::Inventory);input.press(hid::kDDown);
    CHECK(ui.model().inv_selected==large);
    input.press(hid::kA);CHECK(ui.model().popup_count==1 && ui.model().popup_entries[0].kind==CommandKind::Ammo);
    CHECK(hasText(ui.lowerScreen(),"Select ammunition"));
    input.press(hid::kA);const auto action=ui.consumeAction();
    CHECK(action.type==UIActionType::SelectAmmo && action.item==large);
    CHECK(ui.consumeAction().type==UIActionType::None);
}

static void levelingMenu() {
    DualScreenUI ui;CHECK(ui.initialize());Driver input(ui);
    LevelUpSnapshot d{};d.active=true;d.affordable=true;d.souls=999999999;d.cost=741;
    d.level=5;d.next_level=6;d.hp=659;d.next_hp=682;d.stamina=91;d.next_stamina=93;
    d.load=50;d.next_load=51;d.roll=d.next_roll=3;
    for(unsigned i=0;i<8;++i)d.base[i]=d.pending[i]=10;d.pending[2]=11;
    const auto allocations=g_news;
    ui.setLevelUp(d);CHECK(ui.dialogueActive());CHECK(!ui.menuOpen());
    input.press(hid::kDDown);input.press(hid::kDDown);input.press(hid::kDRight);
    auto a=ui.consumeAction();CHECK(a.type==UIActionType::LevelIncrease && a.slot==2);
    input.press(hid::kDLeft);a=ui.consumeAction();CHECK(a.type==UIActionType::LevelDecrease && a.slot==2);
    CHECK(ui.consumeAction().type==UIActionType::None);
    input.press(hid::kA);CHECK(ui.model().level_confirm && !ui.model().level_yes);
    input.press(hid::kA);CHECK(ui.consumeAction().type==UIActionType::None); // default No
    input.press(hid::kA);input.press(hid::kDLeft);input.press(hid::kA);
    CHECK(ui.consumeAction().type==UIActionType::LevelConfirm);
    input.press(hid::kB);CHECK(ui.consumeAction().type==UIActionType::LevelCancel);
    d.affordable=false;ui.setLevelUp(d);input.press(hid::kA);CHECK(!ui.model().level_confirm);
    d.cost=0;d.affordable=true;ui.setLevelUp(d);input.press(hid::kA);CHECK(!ui.model().level_confirm);
    input.tap(90,70);CHECK(ui.consumeAction().type==UIActionType::None);
    CHECK(hasText(ui.lowerScreen(),"Remaining"));CHECK(hasText(ui.lowerScreen(),"Endurance"));
    CHECK(ui.lowerScreen().hitTest(90,70)==nullptr); // no hidden dashboard targets under the modal
    CHECK(g_news==allocations);
    ui.setLevelUp({});CHECK(!ui.dialogueActive());
}

static void serviceList() {
    DualScreenUI ui;CHECK(ui.initialize());Driver input(ui);
    ServiceSnapshot s;s.active=true;s.rows=6;s.total=9;s.cursor=2;
    std::snprintf(s.title,sizeof(s.title),"Attune Magic");std::snprintf(s.status,sizeof(s.status),"Slots 1/2");
    std::snprintf(s.detail,sizeof(s.detail),"Uses 30");
    for(int i=0;i<6;++i)std::snprintf(s.row[i].text,sizeof(s.row[i].text),"Row %d",i);
    s.row[0].text[0]=0;s.row[0].item=goods(3000);std::snprintf(s.row[1].value,sizeof(s.row[1].value),"Attuned");
    ui.openMenu(UiScreen::Inventory);
    const auto allocations=g_news;
    ui.setService(s);CHECK(ui.dialogueActive() && !ui.menuOpen());
    const auto revision=ui.lowerRevision();ui.setService(s);CHECK(ui.lowerRevision()==revision);
    const auto& list=ui.lowerScreen();
    CHECK(hasText(list,"Attune Magic") && hasText(list,"Slots 1/2") && hasText(list,"Row 5") && hasText(list,"Attuned") && hasText(list,"Uses 30"));
    CHECK(hasText(list,"Soul Arrow"));                       // a row without text shows its item's name
    const auto next=[&](UIActionType type,int slot){const auto a=ui.consumeAction();CHECK(a.type==type && a.slot==slot);};
    input.press(hid::kDDown);next(UIActionType::ServiceMove,kServiceDown);
    input.press(hid::kDUp);next(UIActionType::ServiceMove,kServiceUp);
    input.press(hid::kDRight);next(UIActionType::ServiceMove,kServicePageDown);
    input.press(hid::kA);next(UIActionType::ServicePick,2);
    input.tap(150,32+22*4+10);next(UIActionType::ServicePick,4);
    input.press(hid::kB);next(UIActionType::ServiceBack,0);
    CHECK(ui.consumeAction().type==UIActionType::None && ui.model().service.cursor==2); // only the owner moves the cursor
    CHECK(ui.inputMask()&kUiConfirm);
    // A question over the list takes the buttons; the list is back when it ends.
    DialogueSnapshot d;d.active=true;d.choice_count=2;ui.setDialogue(d);
    input.press(hid::kA);next(UIActionType::DialogueChoice,0);
    ui.setDialogue({});CHECK(ui.dialogueActive());
    CHECK(g_news==allocations);
    ui.clearDialogue();CHECK(!ui.dialogueActive());
}

// Task 9: the Dagger (leftHandEquipable) is offered in Left hand 1 and equips through the picker;
// the Short Bow (no left-hand melee) is not offered there, only in the right hand.
static void leftHandWeaponPicker() {
    gameplay::ProgressionState p;
    p.newGame();
    CHECK(p.initializeKnightEquipment());
    constexpr uint32_t kDagger = 100000, kBow = 1200000;
    CHECK(p.add(gameplay::inventoryKey(gameplay::ItemKind::Weapon, kDagger), 1));
    CHECK(p.add(gameplay::inventoryKey(gameplay::ItemKind::Weapon, kBow), 1));
    const ItemInfo* dagger = gameItemCatalog().find({ItemSpace::Weapon, kDagger});
    const ItemInfo* bow = gameItemCatalog().find({ItemSpace::Weapon, kBow});
    CHECK(dagger && dagger->equip_mask == (kEquipWeapon | kEquipLeftWeapon));
    CHECK(bow && bow->equip_mask == kEquipWeapon);
    DualScreenUI ui;
    CHECK(ui.initialize());
    Driver d(ui);
    auto publish = [&] {
        InventorySnapshot inv;
        inventoryFromProgression(p, &inv);
        ui.setInventory(inv);
        ui.setEquipment(equipmentFromProgression(p));
    };
    publish();
    ui.openMenu(UiScreen::Equipment);
    auto picker = [&](EquipSlot slot, bool* has_dagger, bool* has_bow, int* dagger_row) {
        while (ui.model().equip_cursor > 0) d.press(hid::kDUp);
        for (int i = 0; i < int(slot); ++i) d.press(hid::kDDown);
        CHECK(ui.model().equip_cursor == int(slot));
        d.press(hid::kA);
        CHECK(ui.model().popup == PopupKind::EquipPicker);
        *has_dagger = *has_bow = false;
        for (int i = 0; i < ui.model().popup_count; ++i) {
            const auto& e = ui.model().popup_entries[i];
            if (e.kind != CommandKind::Pick) continue;
            if (e.item == ItemRef{ItemSpace::Weapon, kDagger}) {*has_dagger = true; if (dagger_row) *dagger_row = i;}
            if (e.item == ItemRef{ItemSpace::Weapon, kBow}) *has_bow = true;
        }
    };
    bool has_dagger = false, has_bow = false;
    int row = -1;
    picker(EquipSlot::LeftHand1, &has_dagger, &has_bow, &row);
    CHECK(has_dagger && !has_bow);  // leftDaggerOffered, leftBowNotOffered
    while (ui.model().popup_cursor < row) d.press(hid::kDDown);
    CHECK(ui.model().popup_cursor == row);
    d.press(hid::kA);
    const UIAction a = ui.consumeAction();
    CHECK(a.type == UIActionType::EquipItem && a.slot == uint8_t(EquipSlot::LeftHand1) &&
          a.item == (ItemRef{ItemSpace::Weapon, kDagger}));
    CHECK(p.equip(gameplay::EquipmentSlot(a.slot), a.item.id));
    CHECK(p.shield() == kDagger);
    publish();
    CHECK(ui.model().equipment.slots[int(EquipSlot::LeftHand1)].item == (ItemRef{ItemSpace::Weapon, kDagger}));
    if (ui.model().popup != PopupKind::None) d.press(hid::kB);
    picker(EquipSlot::RightHand2, &has_dagger, &has_bow, nullptr);
    CHECK(has_bow && !has_dagger);  // the bow fits a right hand; the only Dagger is held on the left
    CHECK(!p.equip(gameplay::EquipmentSlot::LeftHand2, kBow));
    ui.shutdown();
}


// Task 10: the dashboard's two hand buttons. A tap swaps that hand between its two slots
// (ActivateHandSlot to the other slot, item 0); the runtime applies it through
// changePlayerEquipment. Refused (no action, touches_ignored + 1) while dead, climbing, rolling,
// staggered, jumping or acting, in a cutscene, with a menu or dialogue open, or when the other slot is
// empty (the equipment picker offers Activate only for a slot that holds an item). Generic views.
static void handSwapButtons() {
    gameplay::ProgressionState p;
    p.newGame();
    CHECK(p.initializeKnightEquipment());
    constexpr uint32_t kDagger = 100000, kScimitar = 400000;
    CHECK(p.add(gameplay::inventoryKey(gameplay::ItemKind::Weapon, kScimitar), 1));
    CHECK(p.equip(gameplay::EquipmentSlot::RightHand2, kScimitar));
    DualScreenUI ui;
    CHECK(ui.initialize());
    Driver d(ui);
    PlayerStatusSnapshot status;
    status.hp = {100, 100, true};
    status.activity = PlayerActivity::Idle;
    auto publish = [&] {
        InventorySnapshot inv;
        inventoryFromProgression(p, &inv);
        ui.setInventory(inv);
        ui.setEquipment(equipmentFromProgression(p));
        ui.setPlayerStatus(status);
    };
    publish();
    // The buttons are the two hand rows: right above left, each with one hit region.
    const HitRegion* rh = ui.lowerScreen().hitTest(160, 58);
    const HitRegion* lh = ui.lowerScreen().hitTest(160, 78);
    CHECK(rh && rh->kind == HitKind::SwapHand && rh->index == 0);
    CHECK(lh && lh->kind == HitKind::SwapHand && lh->index == 1);
    // The row shows the active slot and, dimmed, the other one.
    CHECK(hasText(ui.lowerScreen(), "R1") && hasText(ui.lowerScreen(), "R2"));
    auto ignored = [&] { return ui.stats().touches_ignored; };

    // tapRightHandPostsSwap: RH1 active, so the tap asks for RH2; once applied, back to RH1.
    const long news = g_news;
    d.tap(160, 58);
    UIAction a = ui.consumeAction();
    CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::RightHand2) && !a.item.valid());
    CHECK(ui.consumeAction().type == UIActionType::None);
    CHECK(g_news == news);  // no allocation in the touch path or the rebuild
    CHECK(p.activateHand(a.slot >= 2, a.slot % 2) && p.weapon() == kScimitar);
    publish();
    d.tap(160, 58);
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::RightHand1));
    CHECK(p.activateHand(false, 0));

    // tapLeftHandPostsSwap: LH2 empty -> refused; with a Dagger in LH2 the tap asks for LH2.
    uint32_t before = ignored();
    d.tap(160, 78);
    CHECK(ui.consumeAction().type == UIActionType::None && ignored() == before + 1);
    CHECK(p.add(gameplay::inventoryKey(gameplay::ItemKind::Weapon, kDagger), 1));
    CHECK(p.equip(gameplay::EquipmentSlot::LeftHand2, kDagger));
    publish();
    d.tap(160, 78);
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::LeftHand2) && !a.item.valid());
    CHECK(p.activateHand(true, 1) && p.shield() == kDagger);
    publish();
    d.tap(160, 78);
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::LeftHand1));
    // An empty active slot may swap to a held other slot (the target holds an item).
    CHECK(p.equip(gameplay::EquipmentSlot::RightHand1, 0) && p.weapon() == 0);
    publish();
    d.tap(160, 58);
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::RightHand2));

    // The grip button at the right edge, next to A/B/X/Y: only for a weapon both hands can hold.
    const auto grip = [&] { const HitRegion* h = ui.lowerScreen().hitTest(290, 187); return h && h->kind == HitKind::SwapHand && h->index == 3; };
    CHECK(!grip());
    EquipmentSnapshot held = equipmentFromProgression(p);
    held.can_two_hand = true;
    ui.setEquipment(held);
    CHECK(grip() && hasText(ui.lowerScreen(), "Two hands"));
    d.tap(290, 187);
    a = ui.consumeAction();
    CHECK(a.type == UIActionType::SwitchGrip && ui.consumeAction().type == UIActionType::None);
    held.two_hands = true;
    ui.setEquipment(held);
    CHECK(grip() && hasText(ui.lowerScreen(), "One hand"));
    status.hp.value = 0;
    ui.setPlayerStatus(status);
    d.tap(290, 187);
    CHECK(ui.consumeAction().type == UIActionType::None);
    status.hp.value = 100;
    publish();

    // tapIgnoredWhileMenuOpen: the dashboard's buttons are gone; nothing swaps.
    ui.openMenu(UiScreen::Status);
    CHECK(ui.lowerScreen().hitTest(160, 58) == nullptr || ui.lowerScreen().hitTest(160, 58)->kind != HitKind::SwapHand);
    before = ignored();
    d.tap(160, 58);
    d.tap(160, 78);
    CHECK(ui.consumeAction().type == UIActionType::None && ignored() == before + 2);
    ui.closeMenu();
    // Dialogue open: the buttons stay drawn under the panel but do nothing.
    DialogueSnapshot talk;
    talk.active = true;
    std::snprintf(talk.text, sizeof(talk.text), "Hello");
    ui.setDialogue(talk);
    before = ignored();
    d.tap(160, 58);
    CHECK(ui.consumeAction().type == UIActionType::None && ignored() == before + 1);
    ui.clearDialogue();
    // Player states the equipment change refuses, death and a cutscene.
    for (PlayerActivity busy : {PlayerActivity::Dead, PlayerActivity::Climbing, PlayerActivity::Rolling,
                                PlayerActivity::Staggered, PlayerActivity::Jumping, PlayerActivity::Acting}) {
        status.activity = busy;
        publish();
        before = ignored();
        d.tap(160, 58);
        CHECK(ui.consumeAction().type == UIActionType::None && ignored() == before + 1);
    }
    status.activity = PlayerActivity::Moving;
    status.cutscene = true;
    publish();
    before = ignored();
    d.tap(160, 58);
    CHECK(ui.consumeAction().type == UIActionType::None && ignored() == before + 1);
    status.cutscene = false;
    publish();
    d.tap(160, 58);  // walking is allowed, as in changePlayerEquipment
    CHECK(ui.consumeAction().type == UIActionType::ActivateHandSlot);
    ui.shutdown();
}

// The selected spell must survive the snapshot filter: the HUD draws its uses from the model.
static void spellSnapshot() {
    DualScreenUI ui;
    CHECK(ui.initialize());
    EquipmentSnapshot e;
    e.spell = {ItemSpace::Goods, 3000};
    e.spell_uses = 30, e.spell_max = 30, e.spell_count = 1;
    ui.setEquipment(e);
    CHECK(ui.model().equipment.spell == e.spell && ui.model().equipment.spell_max == 30 &&
          ui.model().equipment.spell_uses == 30 && ui.model().equipment.spell_count == 1);
    e.spell_uses = 29;  // a cast changes only the uses and must still reach the screen
    ui.setEquipment(e);
    CHECK(ui.model().equipment.spell_uses == 29);
    ui.setEquipment(EquipmentSnapshot());
    CHECK(!ui.model().equipment.spell.valid() && ui.model().equipment.spell_count == 0);
    ui.shutdown();
}

static void gaugeLengths() {
    using original::gaugeLength;
    // Full drb length (228) at the source caps, linear below, 1/8 floor, clamped above.
    CHECK(gaugeLength(228, 1900, original::kHpGaugeFullAt) == 228);
    CHECK(gaugeLength(228, 2500, original::kHpGaugeFullAt) == 228);
    CHECK(gaugeLength(228, 950, original::kHpGaugeFullAt) == 114);
    CHECK(gaugeLength(228, 400, original::kStaminaGaugeFullAt) == 228);
    CHECK(gaugeLength(228, 160, original::kStaminaGaugeFullAt) == 91);
    // A new character: the stamina gauge is the shorter one, as in the original.
    CHECK(gaugeLength(228, 91, original::kStaminaGaugeFullAt) < gaugeLength(228, 594, original::kHpGaugeFullAt));
    CHECK(gaugeLength(228, 10, original::kHpGaugeFullAt) == 28);
    CHECK(gaugeLength(228, 0, original::kHpGaugeFullAt) == 28);
    CHECK(gaugeLength(0, 500, original::kHpGaugeFullAt) == 0);
    CHECK(gaugeLength(228, 400, original::kHpGaugeFullAt) < gaugeLength(228, 600, original::kHpGaugeFullAt));
}

int main() {
    spellSnapshot();
    gaugeLengths();
    handSwapButtons();
    leftHandWeaponPicker();
    levelingMenu();serviceList();
    lifecycle();
    dialogueOverlay();
    inventories();
    navigationAndScroll();
    ownership();
    touch();
    equipmentAndQuickSlots();
    changesWhileOpen();
    revisionsAndAllocation();
    actionQueue();
    ammunitionCommand();
    adapter();
    viewsAndHud();
    textAndDrawList();
    atlas();
    demoScript();
    printf("ui tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
