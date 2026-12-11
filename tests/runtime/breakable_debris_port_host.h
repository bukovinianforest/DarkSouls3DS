#pragma once
#include <cstdint>
// Controls and observations of the host debris port (breakable_debris_port_host.cpp).
namespace ds::runtime::debris_host {
extern const uint8_t* pack;     // the pack the "file" holds
extern uint32_t pack_size;
extern bool refuse_open, refuse_request, fail_read, fail_upload;
extern uint32_t requests, uploads, frees, last_offset;
extern uint32_t gpu_bytes_override;  // nonzero: every upload reports this gpu_bytes (else the block's dsa_bytes)
extern uint32_t live;           // uploaded and not yet freed
void reset();
}
