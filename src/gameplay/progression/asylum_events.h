#pragma once

#include <cstdint>
#include "../../engine/math3d.h"
#include "asylum_source_tables.h"
#include "progression_state.h"

namespace ds::gameplay {

// MSB region of m18_01_00_00 by entity id (asylum_source::kRegions), nullptr if unknown.
const asylum_source::Region* asylumRegion(uint32_t id);
// Containment with the base-anchored box convention; false for unknown ids and non-finite points.
bool insideAsylumRegion(uint32_t id, Vec3 runtime);
// The region's translate and the runtime yaw of a character placed there.
bool asylumRegionAnchor(uint32_t id, Vec3* position, float* yaw);

struct AsylumFogVisibility { bool boss, cp1; };
// Presentation reads the existing event flags and entrance clip; owns no flags.
inline AsylumFogVisibility asylumFogVisibility(const ProgressionState& state,uint32_t boss_clip) {
    const bool entered=state.flag(11810312)||(state.flag(11810310)&&boss_clip!=9060);
    return {!state.flag(16)&&entered,!state.flag(11810090)};
}

// What the coordinator asks the application to do. The application owns doors, the boss actor, the
// player and the save file; the coordinator owns the event state and the progression mutations.
enum class AsylumEffectKind : uint8_t {
    DoorState,       // object a: b = 1 open / 0 closed; c = 1 instant (map load state), 0 event animation
    BossEntrance,    // EMEVD 11810310: leave standby 1812305, clip 9060 down to nest 1812300
    BossAiEnabled,   // EMEVD 11815392
    BossMove,        // EMEVD 11815390: Move(1810800, region a, short_move)
    BattleStart,     // EMEVD 11815393: NotifyBossBattleStart
    PlayerFace,      // FaceEntity(PLAYER, region a)
    PlayerAnimation, // ForceAnimation(PLAYER, a)
    RespawnPoint,    // SetRespawnPoint(a)
    Save,            // SaveRequest
    LotAwarded,      // AwardItemLot(a); b = ProgressionState::LotResult
    Escaped,         // EMEVD 11810312 finished
    BossDefeated,    // EMEVD 11810001: flag 16
    LevelComplete,   // EMEVD 11810000: flag 11810000 (cutscenes 180125 / 100225 are not played)
    Dialog,          // DisplayDialog: Event_text FMG id a (the text itself stays in local assets)
};

struct AsylumEffect {
    AsylumEffectKind kind = AsylumEffectKind::Save;
    uint32_t a = 0, b = 0, c = 0;
};

struct AsylumFrame {
    float dt = 0.0f;
    Vec3 player_feet;
    bool player_alive = true;
    bool on_escape_collision = false; // PlayerStandingOnCollision(1813120)
    bool boss_hp_zero = false;        // HealthRatio(1810800) <= 0
    bool boss_dead = false;           // CharacterDead(1810800): the death clip has finished
};

// The Undead Asylum boss-area and exit events, written against the decompiled m18_01_00_00 EMEVD
// (see docs/reports/complete-undead-asylum-gameplay.md). This is not an EMEVD interpreter: each
// event is a small fixed state machine over ProgressionState plus per-load temporary state
// (the 1181539x flags, which the original resets on every map load). Effects are queued in a fixed
// array and drained by the application each frame; nothing allocates.
class AsylumEventCoordinator {
public:
    static constexpr uint8_t kMaxEffects = 24;
    static constexpr uint32_t kBoss = 1810800;

    // Event 0 and the events that restart with the map. `new_session` is a New Game or a save
    // load; false after a death or a bonfire rest, which reload the map in the original.
    void onMapLoad(ProgressionState& state, bool new_session);
    // A bonfire rest: only the RestartOnRest events restart.
    void onRest();
    void update(const AsylumFrame& frame, ProgressionState& state);
    // EMEVD 11815390: ActionButton(10010403) anchored on region 1812998, line through fog 1811990.
    bool fogPromptAvailable(Vec3 feet, Vec3 facing, const ProgressionState& state) const;
    bool traverseFog(ProgressionState& state);
    // A player ObjAct that the door code accepted (its animation started): the event flags of
    // 11810100 (slots), 11810110 (exit door) and 11810111 (front gate).
    void onObjectActivated(uint32_t object, ProgressionState& state);

    bool bossAiEnabled() const { return ai_enabled_; }
    // AI enabled and the player where the original keeps the fight (1812990 or the balcony 1812350).
    bool bossEngages(Vec3 feet) const;
    // EMEVD 11815394 / 11815395: the boss health bar.
    bool bossHudVisible() const { return hud_; }
    bool fogUsed() const { return fog_used_; }
    bool humanityPending() const { return humanity_timer_ >= 0.0f; }

    uint8_t effectCount() const { return effect_count_; }
    const AsylumEffect& effect(uint8_t i) const { return effects_[i]; }
    void clearEffects() { effect_count_ = 0; }
    uint32_t droppedEffects() const { return dropped_; }

private:
    void push(AsylumEffectKind kind, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0);
    void award(uint32_t lot, ProgressionState& state);

    AsylumEffect effects_[kMaxEffects];
    uint8_t effect_count_ = 0;
    uint32_t dropped_ = 0;
    bool loaded_ = false;
    bool battle_started_ = false;  // 11815393
    bool ai_enabled_ = false;      // 11815392
    bool hud_ = false;             // 11815396
    bool fog_used_ = false;        // 11815390 fired during this load
    float humanity_timer_ = -1.0f; // common 970 slot 21: lot 9000 five seconds after flag 16
};

}  // namespace ds::gameplay
