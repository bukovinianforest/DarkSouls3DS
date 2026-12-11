#pragma once
#include <cstdint>
// Controls and observations of the host gargoyle sound port (gargoyle_sound_port_host.cpp).
namespace ds::runtime::gargoyle_sound_host {
extern uint32_t polls_before_ready;  // a request is read (synchronously) at this many state polls
extern bool refuse_request, fail_read;
extern uint32_t requests, closes, last_offset, last_bytes, linear_free, heap_free;
extern bool pending;                 // a request not yet read
void reset();
}  // namespace ds::runtime::gargoyle_sound_host
