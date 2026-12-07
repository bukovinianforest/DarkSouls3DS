#pragma once
#include "character_controller.h"
#include "../progression/progression_state.h"

namespace ds::gameplay {
// c0000 action ESD machine 1: states 16 -> 18 -> 19, clips 7585 -> 7586 -> 7587.
// Consumption/heal is the TAE 65 event in 7586. One use per press; interruption before that
// event consumes nothing, after it never refunds. HP remains on the existing normalized scale.
class EstusUse {
public:
    enum class End : uint8_t { None, Completed, Interrupted };
    bool configure(const CharacterController::ActionClip* phases, float consume_time, float heal_amount = 40.0f);
    bool begin(CharacterController& player, const ProgressionState& inventory);
    // Call immediately after each CharacterController fixed step, before sampling animation.
    float update(float dt, CharacterController& player, ProgressionState& inventory);
    void cancel() { if(active())end_=End::Interrupted;phase_ = -1; elapsed_ = 0; consumed_ = false; }
    bool active() const { return phase_ >= 0; }
    End outcome() const { return end_; }
private:
    CharacterController::ActionClip clips_[3]{};
    float consume_time_ = 0, heal_amount_ = 0, elapsed_ = 0;
    int phase_ = -1;
    bool ready_ = false, consumed_ = false;
    End end_=End::None;
};

// Supported source ESD item type 9 (soul, Humanity, Twin Humanities): one action at TAE65.
// The selected item is captured at begin; changing quick slots cannot redirect an active use.
class SoulItemUse {
public:
    struct Result { bool consumed=false; uint32_t goods=0, souls=0, humanity=0; float healed=0; };
    bool configure(const CharacterController::ActionClip& clip, float consume_time);
    bool begin(CharacterController& player, const ProgressionState& inventory, uint32_t goods);
    uint32_t update(float dt, CharacterController& player, ProgressionState& inventory);
    Result updateItem(float dt, CharacterController& player, ProgressionState& inventory);
    void cancel() { active_ = consumed_ = false; elapsed_ = 0; goods_ = 0; }
    bool active() const { return active_; }
private:
    CharacterController::ActionClip clip_{};
    float consume_time_ = 0, elapsed_ = 0;
    uint32_t goods_ = 0;
    bool ready_ = false, active_ = false, consumed_ = false;
};

// One latched action for source effect items. The controller owns the copied
// action windows; this value only owns identity, timing and one commit attempt.
// The caller supplies a reviewed source profile and performs its transaction.
class EffectItemUse {
public:
    struct Commit { uint32_t goods=0, target=0; uint8_t target_slot=0; };
    bool begin(CharacterController& player,const ProgressionState& inventory,uint32_t goods,
               const CharacterController::ActionClip& clip,float commit_time,uint32_t target=0,unsigned target_slot=0);
    void update(float dt,const CharacterController& player);
    Commit takeCommit();
    void cancel(){active_=pending_=emitted_=false;goods_=target_=clip_=serial_=0;target_slot_=0;elapsed_=0;}
    bool active()const{return active_;}
private:
    uint32_t goods_=0,target_=0,clip_=0,serial_=0;
    float elapsed_=0,duration_=0,commit_time_=0;
    bool active_=false,pending_=false,emitted_=false;
    uint8_t target_slot_=0;
};
bool consumePurpleMoss(ProgressionState& inventory,PlayerEffects& effects,uint32_t goods);
bool consumeWeaponResin(ProgressionState& inventory,PlayerEffects& effects,uint32_t goods,
                        uint32_t weapon,unsigned slot);

// c0000 ESD machine1 state4 (goods animation type 3, Lob) or state3 (type 2, Throw); TAE65
// emits the selected source Bullet at the style's dummy (bomb_source::kStyles).
class BombUse {
public:
    static constexpr unsigned kStyles = 2;
    bool configure(const CharacterController::ActionClip& clip, float release_time, unsigned style = 0);
    bool ready(unsigned style) const { return style<kStyles && ready_[style]; }
    bool begin(CharacterController& player, const ProgressionState& inventory, uint32_t goods);
    void update(float dt, const CharacterController& player);
    uint32_t goods() const { return goods_; }
    unsigned style() const { return style_; } // style of the action in progress
    float elapsed() const { return elapsed_; }
    uint32_t takeRelease(); // one attempt; runtime consumes only after successful pool admission
    void cancel() { active_=pending_=released_=false;elapsed_=0;goods_=0;style_=0; }
    bool active() const { return active_; }
private:
    CharacterController::ActionClip clips_[kStyles]{};
    float release_[kStyles]{},elapsed_=0;
    uint32_t goods_=0;
    unsigned style_=0;
    bool ready_[kStyles]{},active_=false,pending_=false,released_=false;
};

// ESD machine 1 states 65 -> 66 -> 67. Uses the same fixed-step action clock as
// consumables, with no separate skeletal player or inventory. Captures the supported
// ammo selection so UI changes cannot redirect a drawn shot.
class BowUse {
public:
    enum class Phase : uint8_t { Idle, Draw, Hold, Fire, Empty };
    bool configure(const CharacterController::ActionClip* clips, bool under_stats);
    bool begin(CharacterController& player, const ProgressionState& inventory, float yaw);
    void update(float dt, bool held, CharacterController& player, const ProgressionState& inventory);
    bool takeShot(const CharacterController& player, const ProgressionState& inventory);
    void cancel() { phase_=Phase::Idle; elapsed_=0; emitted_=false;ammo_=0; }
    bool active() const { return phase_!=Phase::Idle; }
    Phase phase() const { return phase_; }
    bool ready() const { return ready_; }
    uint32_t ammo() const { return ammo_; }
private:
    bool start(Phase phase, CharacterController& player);
    unsigned index() const;
    CharacterController::ActionClip clips_[5]{}; // draw, hold, fire, under-stat fire, empty
    Phase phase_=Phase::Idle;
    float elapsed_=0;
    uint32_t ammo_=0;
    bool ready_=false,under_stats_=false,emitted_=false;
};

// A bloodstain cannot be used from another floor or through a wall.
bool canInteractAt(const CharacterController& player, const WorldCollision& collision, Vec3 position);
bool canRecoverSouls(const ProgressionState& state, const CharacterController& player,
                     const WorldCollision& collision);
} // namespace ds::gameplay
