#include "oscar_controller.h"

namespace ds::gameplay {

void OscarController::initializeState(ProgressionState& state) {
    // common.emevd Preconstructor: FlagRangeAllDisabled((1060, 1089)).
    // In particular, a saved dead/hollow state must not regain the default living flag.
    for (uint32_t flag = 1060; flag <= 1089; ++flag)
        if (state.flag(flag)) return;
    state.setFlag(1060);
}

OscarResult OscarController::current(OscarAction action) const {
    return {action, ProgressionState::LotResult::UnknownLot, talk_state_, line_index_};
}

OscarResult OscarController::start(uint16_t state, OscarAction action) {
    active_ = true;
    talk_state_ = state;
    line_index_ = 0;
    return current(action);
}

OscarResult OscarController::end(OscarAction action) {
    const OscarResult result = current(action);
    active_ = false;
    talk_state_ = line_index_ = 0;
    return result;
}

OscarResult OscarController::interact(ProgressionState& state) {
    if (active_) return current(talk_state_ == 20 ? OscarAction::OfferChoice : OscarAction::Dialogue);
    if (state.flag(1073) || state.flag(1061) || state.flag(1062)) return {OscarAction::Corpse};
    if (!state.flag(71810050)) return start(10);
    if (state.flag(71810052)) return start(12, OscarAction::Refused);
    if (state.flag(11810591))
        return start(state.flag(71810053) ? 25 : (state.flag(705) ? 30 : 28), OscarAction::Farewell);
    if (state.flag(11810590)) return start(14);
    if (state.flag(71810051)) return start(state.flag(705) ? 29 : 21);
    return start(20, OscarAction::OfferChoice);
}

OscarResult OscarController::choose(ProgressionState& state, int choice) {
    if (!awaitingChoice() || (choice != 0 && choice != 1)) return current(OscarAction::None);
    // The source generic dialog accepts button result 1; results 0 and 2 both refuse. The UI
    // exposes the two distinct outcomes and maps its local selection onto those source results.
    if (choice == 0) {
        if (!state.setFlag(71810051)) return current(OscarAction::None);
        return start(state.flag(705) ? 29 : 21, OscarAction::Accepted);
    }
    if (!state.setFlag(71810052) || !state.setFlag(11810592)) return current(OscarAction::None);
    return start(23, OscarAction::Refused);
}

OscarResult OscarController::advance(ProgressionState& state, uint16_t line_count) {
    if (!active_) return {};
    if (talk_state_ == 20) return current(OscarAction::OfferChoice);
    if (line_count == 0) return cancel();  // missing TalkParam rows never fabricate a line
    if (line_index_ + 1 < line_count) {
        ++line_index_;
        return current();
    }

    switch (talk_state_) {
        case 10:
            if (!state.setFlag(71810050)) return current(OscarAction::None);
            return start(20, OscarAction::OfferChoice);
        case 21: {
            const ProgressionState::LotResult reward = state.awardLot(1082);
            if (reward != ProgressionState::LotResult::Awarded && reward != ProgressionState::LotResult::AlreadyAwarded)
                return end(OscarAction::None);
            if (!state.setFlag(11810590)) return end(OscarAction::None);
            start(14);
            OscarResult result = current(OscarAction::EstusGift);
            result.reward = reward;
            return result;
        }
        case 29: {
            // Alternate source branch when flag 705 is already set: the Estus dialog is omitted,
            // then state 27 awards the key and selects farewell state 30.
            const ProgressionState::LotResult reward = state.awardLot(1080);
            if (reward != ProgressionState::LotResult::Awarded && reward != ProgressionState::LotResult::AlreadyAwarded)
                return end(OscarAction::None);
            if (!state.setFlag(11810591)) return end(OscarAction::None);
            start(30);
            OscarResult result = current(OscarAction::KeyGift);
            result.reward = reward;
            return result;
        }
        case 14: {
            const ProgressionState::LotResult reward = state.awardLot(1080);
            if (reward != ProgressionState::LotResult::Awarded && reward != ProgressionState::LotResult::AlreadyAwarded)
                return end(OscarAction::None);
            if (!state.setFlag(11810591)) return end(OscarAction::None);
            start(state.flag(705) ? 30 : 28);
            OscarResult result = current(OscarAction::KeyGift);
            result.reward = reward;
            return result;
        }
        // The refusal conversation ends here. Talk state 12 is played on a later interaction,
        // matching the source ESD's transition through state 15 back to the idle state.
        case 23: return end(OscarAction::Refused);
        case 28:
        case 30:
            state.setFlag(71810053);
            return end(OscarAction::Farewell);
        case 25:
            return end(OscarAction::Farewell);
        case 12:
            return end(OscarAction::Refused);
        case 13:
            return end(OscarAction::Farewell);
        default:
            return end(OscarAction::Farewell);
    }
}

OscarResult OscarController::cancel() {
    return end(OscarAction::Canceled);
}

bool OscarController::updateScriptedDeath(ProgressionState& state, bool in_region) {
    if (!in_region || !state.flag(1060) || state.flag(1073) || state.flag(1061) || state.flag(1062) ||
        !(state.flag(11810590) || state.flag(11810591) || state.flag(11810592))) return false;
    for (uint32_t flag = 1060; flag <= 1074; ++flag) state.setFlag(flag, false);
    state.setFlag(1073);
    state.setFlag(11810530);
    state.setFlag(11810520);
    active_ = false;
    talk_state_ = line_index_ = 0;
    return true;
}

OscarResult OscarController::lootCorpse(ProgressionState& state) {
    if (!state.flag(1073)) return {};
    return {OscarAction::Corpse, state.awardLot(6020)};
}

} // namespace ds::gameplay
