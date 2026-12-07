#pragma once

#include "progression_state.h"

namespace ds::gameplay {

enum class OscarAction : uint8_t { None, Dialogue, OfferChoice, Accepted, Refused, EstusGift, KeyGift, Farewell, Corpse, Canceled };

struct OscarResult {
    OscarAction action = OscarAction::None;
    ProgressionState::LotResult reward = ProgressionState::LotResult::UnknownLot;
    uint16_t talk_state = 0;
    uint16_t line_index = 0;
};

// Event-specific dialogue progression for source talk script t181602. Text remains in the compact
// FMG-derived OscarDialogueBank; this controller owns flags, reward timing and the current line.
class OscarController {
public:
    static void initializeState(ProgressionState& state); // common Preconstructor, preserves saved NPC state
    bool awaitingChoice() const { return active_ && talk_state_ == 20; }
    bool dialogueActive() const { return active_; }
    uint16_t talkState() const { return talk_state_; }
    uint16_t lineIndex() const { return line_index_; }

    OscarResult interact(ProgressionState& state);
    OscarResult advance(ProgressionState& state, uint16_t line_count);
    OscarResult choose(ProgressionState& state, int choice); // 0 accept, 1 refuse
    OscarResult cancel();
    bool updateScriptedDeath(ProgressionState& state, bool in_source_death_region);
    OscarResult lootCorpse(ProgressionState& state);

private:
    OscarResult start(uint16_t state, OscarAction action = OscarAction::Dialogue);
    OscarResult current(OscarAction action = OscarAction::Dialogue) const;
    OscarResult end(OscarAction action);
    bool active_ = false;
    uint16_t talk_state_ = 0;
    uint16_t line_index_ = 0;
};

} // namespace ds::gameplay
