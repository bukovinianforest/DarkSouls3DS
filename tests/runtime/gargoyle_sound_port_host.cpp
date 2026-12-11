// Host stand-in of the console's gargoyle sound port (src/runtime/gargoyle_sound_port_3ds.cpp): the file
// is read with stdio; a request is read synchronously at the polls_before_ready-th state poll.
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#include "gargoyle_sound_port_host.h"
#include "runtime/gargoyle_sound_port.h"

namespace ds::runtime {
namespace gargoyle_sound_host {
uint32_t polls_before_ready = 2;
bool refuse_request = false, fail_read = false, pending = false;
uint32_t requests = 0, closes = 0, last_offset = 0, last_bytes = 0, linear_free = 0, heap_free = 0;
void reset() {
    polls_before_ready = 2;
    refuse_request = fail_read = pending = false;
    requests = closes = last_offset = last_bytes = linear_free = heap_free = 0;
}
}  // namespace gargoyle_sound_host
namespace host = gargoyle_sound_host;

struct GargoyleSoundPort {
    FILE* file = nullptr;
    GargoyleSoundRead state = GargoyleSoundRead::Idle;
    uint32_t offset = 0, bytes = 0, polls = 0;
    uint8_t* dst = nullptr;
};

GargoyleSoundPort* gargoyleSoundPortOpen(const char* path, uint8_t* prefix, uint32_t capacity, uint32_t* prefix_bytes) {
    FILE* f = path ? std::fopen(path, "rb") : nullptr;
    if (!f) return nullptr;
    auto* p = new (std::nothrow) GargoyleSoundPort;
    if (!p) {
        std::fclose(f);
        return nullptr;
    }
    p->file = f;
    *prefix_bytes = uint32_t(std::fread(prefix, 1, capacity, f));
    return p;
}

void gargoyleSoundPortClose(GargoyleSoundPort* p) {
    if (!p) return;
    ++host::closes;
    // Like the console's SlotReader::stop(), the read in flight completes into its buffer first (ASan sees a
    // block freed before close).
    if (p->state == GargoyleSoundRead::Pending) {
        std::vector<uint8_t> data(p->bytes);
        if (std::fseek(p->file, long(p->offset), SEEK_SET) == 0 && std::fread(data.data(), 1, p->bytes, p->file) == p->bytes)
            std::memcpy(p->dst, data.data(), p->bytes);
    }
    host::pending = false;
    std::fclose(p->file);
    delete p;
}

bool gargoyleSoundPortRequest(GargoyleSoundPort* p, uint32_t offset, uint32_t bytes, uint8_t* dst) {
    if (!p || !dst || !bytes || host::refuse_request || p->state == GargoyleSoundRead::Pending) return false;
    ++host::requests;
    host::last_offset = offset;
    host::last_bytes = bytes;
    host::pending = true;
    p->offset = offset;
    p->bytes = bytes;
    p->dst = dst;
    p->polls = 0;
    p->state = GargoyleSoundRead::Pending;
    return true;
}

GargoyleSoundRead gargoyleSoundPortState(GargoyleSoundPort* p) {
    if (!p) return GargoyleSoundRead::Failed;
    if (p->state == GargoyleSoundRead::Pending && ++p->polls >= host::polls_before_ready) {
        const bool ok = !host::fail_read && std::fseek(p->file, long(p->offset), SEEK_SET) == 0 &&
                        std::fread(p->dst, 1, p->bytes, p->file) == p->bytes;
        p->state = ok ? GargoyleSoundRead::Ready : GargoyleSoundRead::Failed;
        host::pending = false;
    }
    return p->state;
}

GargoyleSoundMemory gargoyleSoundMemory() { return {host::linear_free, host::heap_free}; }

}  // namespace ds::runtime
