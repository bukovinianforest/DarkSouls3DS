#include "gargoyle_sound_port.h"

#include <malloc.h>

#include <cstdio>
#include <new>

#include "engine/platform/slot_reader_3ds.h"

namespace ds::runtime {
namespace {
constexpr uint32_t kSlot = 0;
}

struct GargoyleSoundPort {
    SlotReader reader;
};

GargoyleSoundPort* gargoyleSoundPortOpen(const char* path, uint8_t* prefix, uint32_t capacity, uint32_t* prefix_bytes) {
    if (!path || !prefix || !prefix_bytes) return nullptr;
    // The prefix (a few KiB) is read at map load with plain stdio; the SDAT read goes to the reader thread.
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    *prefix_bytes = uint32_t(fread(prefix, 1, capacity, f));
    fclose(f);
    auto* p = new (std::nothrow) GargoyleSoundPort;
    if (!p) return nullptr;
    if (!p->reader.start(path)) {
        delete p;
        return nullptr;
    }
    return p;
}

void gargoyleSoundPortClose(GargoyleSoundPort* p) {
    if (!p) return;
    p->reader.stop();  // waits for the read in flight
    delete p;
}

bool gargoyleSoundPortRequest(GargoyleSoundPort* p, uint32_t offset, uint32_t bytes, uint8_t* dst) {
    if (!p || !dst || !bytes) return false;
    // No dirty CPU line of the freshly allocated block may be written back over the read
    // (Ndsp3dsBackend::overlayCommit flushes the read data for the DSP afterwards).
    GSPGPU_FlushDataCache(dst, bytes);
    return p->reader.request(kSlot, offset, bytes, dst);
}

GargoyleSoundRead gargoyleSoundPortState(GargoyleSoundPort* p) {
    if (!p) return GargoyleSoundRead::Failed;
    switch (p->reader.state(kSlot)) {
        case SlotReader::kPending: return GargoyleSoundRead::Pending;
        case SlotReader::kReady: return GargoyleSoundRead::Ready;
        case SlotReader::kFailed: return GargoyleSoundRead::Failed;
        default: return GargoyleSoundRead::Idle;
    }
}

GargoyleSoundMemory gargoyleSoundMemory() {
    const struct mallinfo m = mallinfo();
    const uint32_t heap = envGetHeapSize(), used = uint32_t(m.uordblks);
    return {uint32_t(linearSpaceFree()), heap > used ? heap - used : 0};
}

}  // namespace ds::runtime
