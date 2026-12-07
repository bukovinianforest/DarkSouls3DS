#pragma once
#include "progression_state.h"

namespace ds::gameplay {
// A source event is the durable entitlement. Its item-lot receipt is independent
// so capacity failures remain retryable after rest, map unload and Continue.
inline ProgressionState::LotResult settleEventLot(ProgressionState& p,uint32_t event,uint32_t lot) {
    if(!p.flag(event))return ProgressionState::LotResult::UnknownLot;
    return p.awardLot(lot);
}
// Commit a deterministic soul award and its permanent source event together.
// A save retry serializes this already-applied snapshot; it never replays it.
inline bool finishSoulEvent(ProgressionState& p,uint32_t event,uint32_t souls) {
    if(p.flag(event))return false;
    auto next=p;
    if(!next.setFlag(event))return false;
    next.addSouls(souls);
    p=next;return true;
}
}
