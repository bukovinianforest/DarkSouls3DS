// Host stand-in of the console's debris port (src/runtime/breakable_debris_port_3ds.cpp): a read copies
// from an in-memory pack at once and reports Ready at the next poll; an upload records a fake gpu_bytes
// (the block's dsa_bytes) and parses nothing.
#include "runtime/breakable_debris_port.h"

#include <cstring>
#include <new>

#include "breakable_debris_port_host.h"

namespace ds::runtime {
namespace debris_host {
const uint8_t* pack = nullptr;
uint32_t pack_size = 0;
bool refuse_open = false, refuse_request = false, fail_read = false, fail_upload = false;
uint32_t gpu_bytes_override = 0;
uint32_t requests = 0, uploads = 0, frees = 0, last_offset = 0, live = 0;
void reset() { pack = nullptr; pack_size = 0; refuse_open = refuse_request = fail_read = fail_upload = false;
               requests = uploads = frees = last_offset = live = gpu_bytes_override = 0; }
}  // namespace debris_host

struct DebrisPort { DebrisRead state = DebrisRead::Idle; };
namespace { struct Fake { uint32_t marker; }; }

DebrisPort* debrisPortOpen(const char*) { return debris_host::refuse_open ? nullptr : new DebrisPort; }
void debrisPortClose(DebrisPort* p) { delete p; }
bool debrisPortRequest(DebrisPort* p, uint32_t offset, uint32_t bytes, uint8_t* dst) {
    if (!p || debris_host::refuse_request) return false;
    ++debris_host::requests;
    debris_host::last_offset = offset;
    if (debris_host::fail_read || uint64_t(offset) + bytes > debris_host::pack_size) { p->state = DebrisRead::Failed; return true; }
    memcpy(dst, debris_host::pack + offset, bytes);
    p->state = DebrisRead::Ready;
    return true;
}
DebrisRead debrisPortState(const DebrisPort* p) { return p ? p->state : DebrisRead::Failed; }
size_t debrisResidentStorage() { return sizeof(Fake); }
bool debrisUpload(void* storage, uint8_t*, const DebrisBlock& layout, Renderer*, uint32_t* gpu_bytes) {
    if (debris_host::fail_upload) return false;
    static_cast<Fake*>(storage)->marker = 0xD3B215u;
    *gpu_bytes = debris_host::gpu_bytes_override ? debris_host::gpu_bytes_override : layout.dsa_bytes;
    ++debris_host::uploads;
    ++debris_host::live;
    return true;
}
const CharacterGpu* debrisGpu(const void* storage) { return reinterpret_cast<const CharacterGpu*>(storage); }
void debrisFree(void* storage, Renderer*) {
    if (static_cast<Fake*>(storage)->marker == 0xD3B215u) { ++debris_host::frees; --debris_host::live; }
}
}  // namespace ds::runtime
