#include "breakable_debris_port.h"

#include <new>

#include "engine/anim/character.h"
#include "engine/platform/slot_reader_3ds.h"
#include "engine/renderer/renderer.h"

namespace ds::runtime {
namespace {
constexpr uint32_t kSlot = 0;
struct Resident {
    CharacterData clone;
    CharacterGpu gpu;
};
}  // namespace

struct DebrisPort {
    SlotReader reader;
};

DebrisPort* debrisPortOpen(const char* path) {
    auto* p = new (std::nothrow) DebrisPort;
    if (!p) return nullptr;
    if (!p->reader.start(path)) {
        delete p;
        return nullptr;
    }
    return p;
}

void debrisPortClose(DebrisPort* p) {
    if (!p) return;
    p->reader.stop();  // waits for the read in flight
    delete p;
}

bool debrisPortRequest(DebrisPort* p, uint32_t offset, uint32_t bytes, uint8_t* dst) {
    if (!p || !dst || !bytes) return false;
    GSPGPU_FlushDataCache(dst, bytes);  // no dirty CPU line of this memory may be written back over the read
    return p->reader.request(kSlot, offset, bytes, dst);
}

DebrisRead debrisPortState(const DebrisPort* p) {
    if (!p) return DebrisRead::Failed;
    switch (p->reader.state(kSlot)) {
        case SlotReader::kPending: return DebrisRead::Pending;
        case SlotReader::kReady: return DebrisRead::Ready;
        case SlotReader::kFailed: return DebrisRead::Failed;
        default: return DebrisRead::Idle;
    }
}

size_t debrisResidentStorage() { return sizeof(Resident); }

bool debrisUpload(void* storage, uint8_t* block, const DebrisBlock& layout, Renderer* renderer, uint32_t* gpu_bytes) {
    if (!storage || !block || !renderer || !gpu_bytes) return false;
    auto* res = new (storage) Resident{};
    CharacterData parsed;  // points into `block`; never freed (the block is not ours to release)
    if (parseCharacter(block + layout.dsa_offset, layout.dsa_bytes, &parsed) != LoadError::None) return false;
    if (parsed.texture_count != layout.texture_count) return false;
    if (cloneSegmentedCharacter(parsed, &res->clone) != LoadError::None) return false;
    const uint8_t* data[DebrisBlock::kMaxTextures];
    for (uint32_t i = 0; i < layout.texture_count; ++i) data[i] = block + layout.texture_offset[i];
    if (!renderer->loadCharacter(res->clone, data, layout.texture_bytes, layout.texture_count, &res->gpu)) {
        freeCharacter(&res->clone);
        res->gpu = CharacterGpu{};
        return false;
    }
    res->gpu.data = &res->clone;
    *gpu_bytes = res->gpu.gpu_bytes;
    return true;
}

const CharacterGpu* debrisGpu(const void* storage) {
    return storage ? &static_cast<const Resident*>(storage)->gpu : nullptr;
}

void debrisFree(void* storage, Renderer* renderer) {
    if (!storage) return;
    auto* res = static_cast<Resident*>(storage);
    if (renderer && res->gpu.data) renderer->freeCharacter(&res->gpu);
    if (res->clone.data || res->clone.clip_keys) freeCharacter(&res->clone);
    new (storage) Resident{};  // empty again
}
}  // namespace ds::runtime
