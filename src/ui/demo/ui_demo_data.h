// DualScreenUIDemo: deterministic mock data and a mock gameplay layer, separate from the game.
// Goods (including the Dungeon Cell Key, goods 2010) live in a demo-owned
// gameplay::ProgressionState and reach the UI through the same adapter the game uses; weapons,
// armor and rings, which the game cannot store yet, are a demo-only list. Every mock item is named
// "Demo ..." and uses ids >= 900000, so none can be mistaken for game data.
#pragma once

#include "../../gameplay/progression/progression_state.h"
#include "../ui_catalog.h"
#include "../ui_system.h"

namespace ds::ui::demo {

const ItemCatalog& demoCatalog();

class DemoGame {
public:
    static constexpr int kMaxExtras = 16;

    void reset();
    // Validates and executes a UI request; posts a short message to the HUD. Returns false when
    // the request was rejected (unknown item, not carried, wrong slot ...).
    bool handle(const UIAction& action, DualScreenUI& ui);
    void tick(float dt);              // stamina regeneration
    void damage(int amount);
    void spendStamina(float amount);
    void hitBoss(int amount);
    void toggleLock() { locked_ = !locked_; }

    // Snapshots for the UI (cheap when unchanged: the UI compares them itself).
    void publish(DualScreenUI& ui, float time) const;

    InventorySnapshot inventory() const;
    const EquipmentSnapshot& equipment() const { return equipment_; }
    const gameplay::ProgressionState& progression() const { return goods_; }
    float hp() const { return hp_; }
    float stamina() const { return stamina_; }
    int bossHp() const { return boss_hp_; }
    uint32_t handled() const { return handled_; }
    uint32_t rejected() const { return rejected_; }

private:
    bool carried(ItemRef item) const;
    bool consumeGoods(uint32_t id);

    gameplay::ProgressionState goods_;
    InventoryEntry extras_[kMaxExtras];  // demo-only weapons, armor, rings
    int extra_count_ = 0;
    EquipmentSnapshot equipment_;
    float hp_ = 100, stamina_ = 100;
    int boss_hp_ = 500;
    bool locked_ = false;
    uint32_t handled_ = 0, rejected_ = 0;
};

// Scripted input for unattended runs (config autoplay=1): synthetic HID keys and touches on a fixed
// timeline, in phases with a lower-screen policy each (see phaseName()).
struct ScriptFrame {
    uint32_t down = 0, held = 0;
    int touch_x = -1, touch_y = -1;  // valid while hid::kTouch is held
    int phase = 0;
    bool every_frame = false;        // the phase's lower-screen policy
    bool done = false;
};

class DemoScript {
public:
    static constexpr int kPhases = 7;
    void reset() { time_ = 0; }
    ScriptFrame next(float dt);  // advances the clock by dt, then returns the input for this frame
    float time() const { return time_; }
    static const char* phaseName(int phase);
    static float duration();

private:
    float time_ = 0;
};

}  // namespace ds::ui::demo
