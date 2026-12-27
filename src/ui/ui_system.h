// DualScreenUI: the platform-independent dual-screen UI (docs/UI_ARCHITECTURE.md).
//   initialize -> per frame: update(input) -> gameplay drains consumeAction() and masks
//   inputMask() -> set*() snapshots -> renderer replays upperHud() / lowerScreen() -> shutdown.
// One allocation (draw-list storage) in initialize(); none afterwards. Draw lists are rebuilt
// only when something they show changed (lowerRevision() / upperRevision()).
#pragma once

#include <cstddef>
#include <cstdint>

#include "ui_draw_list.h"
#include "ui_model.h"

namespace ds::ui {

struct UiAllocator {
    void* (*alloc)(size_t bytes, void* user);
    void (*release)(void* p, void* user);
    void* user;
};

struct UiConfig {
    const ItemCatalog* catalog = nullptr;  // nullptr: gameItemCatalog(); must outlive the UI
    // Original Dark Souls presentation (docs/ORIGINAL_UI_ARCHITECTURE.md): a loaded skin, which must
    // outlive the UI or be replaced with setPresentation(nullptr, ...) first. nullptr or an invalid
    // skin: the generic views.
    const UiSkin* skin = nullptr;
    HudLayout hud_layout = HudLayout::Classic;
    uint32_t lower_cmds = 768, lower_text = 4096;
    uint32_t upper_cmds = 128, upper_text = 256;
    uint32_t hits = 96;
};

struct UiStats {
    uint32_t updates = 0;
    uint32_t lower_builds = 0, upper_builds = 0;
    uint32_t actions_emitted = 0, actions_dropped = 0;
    uint32_t inventory_rejected = 0;      // entries the last setInventory() dropped
    uint32_t snapshot_changes = 0;        // set*() calls that changed what is shown
    uint32_t touches = 0, touches_ignored = 0;
    uint32_t overflows = 0;               // builds that ran out of draw-list capacity
    uint32_t allocations = 0;
    uint32_t allocated_bytes = 0;
};

class DualScreenUI {
public:
    static constexpr int kActionQueue = 8;

    DualScreenUI();
    ~DualScreenUI();
    DualScreenUI(const DualScreenUI&) = delete;
    DualScreenUI& operator=(const DualScreenUI&) = delete;

    // allocator nullptr: malloc/free. Returns false (and stays uninitialized) when the allocation
    // fails or the config is unusable. Calling it again re-initializes.
    bool initialize(const UiConfig& config = UiConfig(), const UiAllocator* allocator = nullptr);
    void shutdown();  // safe to call repeatedly and without initialize()
    bool initialized() const { return block_ != nullptr; }

    void update(const UIInput& input, float dt);

    // Read-only copies of gameplay state; cheap when nothing changed (no rebuild is triggered).
    void setPlayerStatus(const PlayerStatusSnapshot& status);
    void setInventory(const InventorySnapshot& inventory);
    void setEquipment(const EquipmentSnapshot& equipment);
    void setHud(const HudState& hud);
    void setDialogue(const DialogueSnapshot& dialogue);
    void clearDialogue();
    void setDeathPresentation(bool active,uint8_t alpha,bool sacrifice);
    void setLevelUp(const LevelUpSnapshot& snapshot);
    void setService(const ServiceSnapshot& snapshot);  // clearDialogue() ends it too
    // System page graphics options; call every frame (only a change rebuilds the lower screen).
    void setGraphics(const GraphicsSnapshot& graphics);
    void setControls(uint8_t layout, bool remastered);  // the chosen layout and what it means on this console
    void setCameraSpeed(uint8_t step);  // what the runtime applies (cameraSpeedScale)
    bool dialogueActive() const { return model_.dialogue.active || model_.leveling.active || model_.service.active; }
    void postMessage(const char* text, float seconds = 3.0f, bool warning = false);  // upper screen
    // The item's catalogue name and `suffix` as a message ("Humanity used").
    void postItemMessage(ItemRef item, const char* suffix, float seconds = 1.5f);
    // "Item obtained": the item and how many (upper screen). The generic views show it as a message.
    void postItemNotice(ItemRef item, uint32_t count, float seconds = 3.0f);
    // After the notices already on their way instead of in their place.
    void queueItemNotice(ItemRef item, uint32_t count, float seconds = 2.0f);

    // Switches between the generic views (skin nullptr or invalid) and the original skin, and where
    // the equipment slots go. Rebuilds both screens; selection and scroll positions are kept (scroll
    // is clamped to the new page size). Allocates nothing.
    void setPresentation(const UiSkin* skin, HudLayout layout);
    bool originalStyle() const { return model_.skin != nullptr; }
    const UiSkin* presentationSkin() const { return model_.skin; }  // nullptr: generic views

    UIAction consumeAction();  // type None when the queue is empty
    uint32_t pendingActions() const { return action_count_; }

    bool menuOpen() const { return model_.screen != UiScreen::Dashboard; }
    UiScreen screen() const { return model_.screen; }
    void openMenu(UiScreen tab);
    void closeMenu();

    // UiButton bits the gameplay must ignore this frame: what the current state uses plus buttons
    // the UI took that are still held (so closing the menu with B does not also roll).
    uint32_t inputMask() const;
    bool ownsTouch() const { return initialized(); }

    const UiDrawList& lowerScreen();
    const UiDrawList& upperHud();
    uint32_t lowerRevision() const { return lower_rev_; }
    uint32_t upperRevision() const { return upper_rev_; }

    const UiModel& model() const { return model_; }
    const UiStats& stats() const { return stats_; }

private:
    void touchLower(int x, int y);
    void applyPresentation(const UiSkin* skin, HudLayout layout);
    void navigateList(int delta, int count, int rows, int* cursor, int* scroll);
    void pressConfirm();
    void pressBack();
    void switchTab(int delta);
    void moveSystemCursor(int delta);
    void changeOption(int delta);
    void setFilter(InvFilter f);
    void rebuildFiltered();
    void selectInventoryRow(int row);
    void openItemCommands();
    void openEquipPicker(int row);
    void runPopupEntry(int index);
    void closePopup();
    void emit(UIActionType type, ItemRef item, uint8_t slot);
    int firstSlotFor(const ItemInfo* info) const;
    int quickSlotFor() const;
    void lowerChanged() { ++lower_rev_; }
    void upperChanged() { ++upper_rev_; }

    UiModel model_;
    struct Notice { ItemRef item; uint32_t count = 0; float seconds = 0; };
    static constexpr unsigned kNotices = 16;  // ProgressionState::LotItems::kMax
    Notice notices_[kNotices];         // queueItemNotice(): waiting, the next one first
    unsigned notice_count_ = 0;
    InventorySnapshot raw_inventory_;  // setInventory()'s last input, as given: the per-frame early out
    UiStats stats_;
    UiDrawList lower_, upper_;
    void* block_ = nullptr;
    UiAllocator allocator_{};
    uint32_t lower_rev_ = 1, upper_rev_ = 1, lower_built_ = 0, upper_built_ = 0;
    UIAction actions_[kActionQueue];
    uint32_t action_head_ = 0, action_count_ = 0, action_serial_ = 0;
    uint32_t latched_ = 0;  // buttons the UI took that are still held
};

}  // namespace ds::ui
