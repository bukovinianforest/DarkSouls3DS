#pragma once
#include <cstdint>
#include <cstddef>

namespace ds::gameplay {
// A source event partitions a bounded random flag range into action intervals.
// The caller supplies an unbiased ticket. No RNG, timer or allocation is hidden
// in the selector; simultaneous contradictory conditions fail closed.
struct EventChoice {
    uint8_t condition, first, last;
    uint16_t action, frames;
};
template<size_t N>
const EventChoice* selectEventChoice(const EventChoice (&rows)[N],unsigned conditions,unsigned ticket) {
    const EventChoice* selected=nullptr;
    for(const auto& row:rows) {
        if(!(conditions&row.condition) || ticket<row.first || ticket>row.last)continue;
        if(selected && (selected->action!=row.action || selected->frames!=row.frames))return nullptr;
        selected=&row;
    }
    return selected;
}
} // namespace ds::gameplay
