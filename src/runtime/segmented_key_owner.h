#pragma once
#include <3ds.h>
#include <cstdlib>
#include <cstdint>

namespace ds::runtime {
// A per-clip prefix records its actual allocator, so cleanup never guesses from
// pointer ranges. The budget lives only on the serial map-loading call stack.
struct AmbushKeyBlock { uint32_t linear;uint32_t reserved[3]; };
inline void* allocateAmbushKeys(size_t bytes,void* context) {
    auto& normal_remaining=*static_cast<size_t*>(context);const size_t requested=bytes+sizeof(AmbushKeyBlock);
    const bool normal=requested<=normal_remaining;
    auto* block=static_cast<AmbushKeyBlock*>(normal?std::malloc(requested):linearAlloc(requested));
    if(!block)return nullptr;
    block->linear=normal?0:1;
    if(normal)normal_remaining-=requested;
    return block+1;
}
inline void releaseAmbushKeys(void* keys) {
    if(!keys)return;
    auto* block=static_cast<AmbushKeyBlock*>(keys)-1;
    if(block->linear)linearFree(block);else std::free(block);
}
} // namespace ds::runtime
