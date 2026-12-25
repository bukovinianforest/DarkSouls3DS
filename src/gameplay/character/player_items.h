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
    // clip: 7501 (souls, Humanity) or 7570 (a Fire Keeper Soul); without the second its goods are refused.
    bool configure(const CharacterController::ActionClip& clip, float consume_time);
    bool begin(CharacterController& player, const ProgressionState& inventory, uint32_t goods);
    uint32_t update(float dt, CharacterController& player, ProgressionState& inventory);
    Result updateItem(float dt, CharacterController& player, ProgressionState& inventory);
    void cancel() { active_ = consumed_ = false; elapsed_ = 0; goods_ = 0; }
    bool active() const { return active_; }
private:
    CharacterController::ActionClip clips_[2]{};
    float consume_time_[2]{}, elapsed_ = 0;
    uint32_t goods_ = 0;
    unsigned index_ = 0;
    bool ready_[2]{}, active_ = false, consumed_ = false;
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
// The instant part of an effect on the player (HP, cleared ailments) and the start of its timed part;
// power: the catalyst's spell power for a spell, 1 for a good. Returns the HP restored.
// Purging Stone and Resist Curse: beside the build-up they end the curse itself (their item texts; the native rule that
// removes SpEffect 71 was not found).
void liftCurse(const effect_source::Effect& effect,ProgressionState& progression);
float applySelfEffect(const effect_source::Effect& effect,float power,CharacterController& player,PlayerEffects& effects,uint32_t left_item=0);
// One use of an effect_source good: debits it and applies the effect, or changes nothing.
bool consumeEffectGoods(ProgressionState& inventory,PlayerEffects& effects,CharacterController& player,
                        uint32_t goods,float* healed=nullptr);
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

// A bow or crossbow in use, by the stance of its launcher (bow_source::Stance, chr/c0000 ESD machine 1). A bow is
// drawn, held while the button is held, and released; a crossbow shoots and reloads in one go. The shots leave at
// their TAE2 times: the caller launches each one and takes the ammunition.
class BowUse {
public:
    enum class Phase : uint8_t { Idle, Draw, Hold, Fire, Reload, Empty };
    enum class Hand : uint8_t { Both, Right, Left };  // index into Launcher::stance
    static constexpr unsigned kClips=5;               // draw, hold, fire, reload, empty; the stance may lack hold or reload
    static void clipIds(const bow_source::Stance& stance, bool under_stats, uint32_t (&ids)[kClips]);
    // `clips` as clipIds() lists them, the firing and the reload clip with their source windows.
    bool configure(const bow_source::Launcher& launcher, Hand hand, bool under_stats, const CharacterController::ActionClip* clips);
    bool begin(CharacterController& player, const ProgressionState& inventory, float yaw);
    void update(float dt, bool held, CharacterController& player, const ProgressionState& inventory);
    // The next shot that is due, once each while there is ammunition: call until it returns null.
    const bow_source::Shot* takeShot(const CharacterController& player, const ProgressionState& inventory);
    void cancel() { phase_=Phase::Idle; elapsed_=0; emitted_=0; ammo_=0; }
    bool active() const { return phase_!=Phase::Idle; }
    Phase phase() const { return phase_; }
    bool ready() const { return launcher_!=nullptr; }
    const bow_source::Launcher* launcher() const { return launcher_; }
    Hand hand() const { return hand_; }
    bool underStats() const { return under_stats_; }
    uint32_t ammo() const { return ammo_; }
private:
    bool start(Phase phase, CharacterController& player);
    bool wielded(const ProgressionState& inventory) const;
    const CharacterController::ActionClip& clip() const { return clips_[unsigned(phase_)-1]; }
    CharacterController::ActionClip clips_[kClips]{};
    const bow_source::Launcher* launcher_=nullptr;
    Hand hand_=Hand::Both;
    Phase phase_=Phase::Idle;
    uint8_t emitted_=0;
    float elapsed_=0;
    uint32_t ammo_=0;
    bool under_stats_=false;
};

// A bloodstain cannot be used from another floor or through a wall.
bool canInteractAt(const CharacterController& player, const WorldCollision& collision, Vec3 position);
bool canRecoverSouls(const ProgressionState& state, const CharacterController& player,
                     const WorldCollision& collision);
} // namespace ds::gameplay
