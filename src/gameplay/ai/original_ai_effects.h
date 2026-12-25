#pragma once
#include <array>
#include <cstdint>
namespace dsf { struct EncounterStance; }
namespace ds::gameplay {
// What the event script asks of an AI (EMEVD 2004[17] and [32]), by slot: the goals read them with GetEventRequest.
using AiRequests=std::array<int32_t,4>;
// SpEffectParam rows that reached a character after its placement: from its clips' TAE events and from the event script.
struct OriginalAiEffects {
    const uint32_t* ids=nullptr;
    uint8_t count=0;
    bool has(uint32_t id) const {
        for(uint8_t i=0;i<count;++i)if(ids[i]==id)return true;
        return false;
    }
};
} // namespace ds::gameplay
