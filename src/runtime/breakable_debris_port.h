// Platform half of the debris model cache (breakable_debris_cache.h). The console build is
// breakable_debris_port_3ds.cpp (SlotReader thread, parseCharacter, Renderer::loadCharacter); host tests
// link tests/runtime/breakable_debris_port_host.cpp. Same split as cinematic_video_player.h.
#pragma once
#include <cstddef>
#include <cstdint>

namespace ds {
class Renderer;
struct CharacterGpu;
namespace runtime {

struct DebrisPort;
enum class DebrisRead : uint8_t { Idle, Pending, Ready, Failed };

// Layout of one pack block (tools/asset_converter/dsconv/breakable_debris.py block_bytes): u32 dsa_bytes,
// u32 texture_bytes[texture_count], padded to 16; the DSA, padded to 16; each texture, padded to 16.
struct DebrisBlock {
    static constexpr uint32_t kMaxTextures = 8;
    uint32_t dsa_offset = 0, dsa_bytes = 0, texture_count = 0;
    uint32_t texture_offset[kMaxTextures]{}, texture_bytes[kMaxTextures]{};
};
// Pure check of a block's header against its size: false when the DSA or a texture is empty, the texture
// count is 0 or above kMaxTextures, or the sections do not fit in `block_bytes` (64-bit sums).
bool debrisBlockLayout(const uint8_t* block, uint32_t block_bytes, uint32_t texture_count, DebrisBlock* out);

// Null: file missing or reader not started. `close` waits for a read in flight.
DebrisPort* debrisPortOpen(const char* pack_path);
void debrisPortClose(DebrisPort* port);
// One read at a time. False: refused (still in flight, or stopped).
bool debrisPortRequest(DebrisPort* port, uint32_t offset, uint32_t bytes, uint8_t* dst);
DebrisRead debrisPortState(const DebrisPort* port);

// Storage of one resident model (CharacterData clone + CharacterGpu), owned by the cache's fixed array
// (`debrisResidentStorage()` bytes each, 16-aligned, zeroed); the port constructs it in place.
size_t debrisResidentStorage();
// Parse the DSA of `block` in place, clone it, upload the clone with the block's textures, set *gpu_bytes.
// The block is only read. False: nothing stays allocated and the storage stays empty.
bool debrisUpload(void* storage, uint8_t* block, const DebrisBlock& layout, Renderer* renderer, uint32_t* gpu_bytes);
const CharacterGpu* debrisGpu(const void* storage);
void debrisFree(void* storage, Renderer* renderer);

}  // namespace runtime
}  // namespace ds
