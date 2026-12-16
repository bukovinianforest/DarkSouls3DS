#pragma once
#include <3ds.h>
#include <cstdlib>
#include <cstdint>
#include <cstring>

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
// The player's weapon pack keys (WeaponPackAllocator, loadPlayerWeaponPacks): the normal heap while
// `limit` bytes last, then linear memory, block by block in load order (a block that does not fit
// what is left goes linear; a smaller later one may still fit). A released normal block gives its
// bytes back, so loading the same pack again places its keys the same way. The budget must outlive
// every block it placed (Actors holds it beside the packs). Counts include each block's prefix.
struct PackKeyBudget {
    size_t limit = 0, remaining = 0;           // remaining = limit - normal_bytes
    size_t normal_bytes = 0, linear_bytes = 0; // live blocks
};
inline void* allocatePackKeys(size_t bytes,void* context) {
    auto* budget=static_cast<PackKeyBudget*>(context);const size_t requested=bytes+sizeof(AmbushKeyBlock);
    const bool normal=requested<=budget->remaining;
    auto* block=static_cast<AmbushKeyBlock*>(normal?std::malloc(requested):linearAlloc(requested));
    if(!block)return nullptr;
    static_assert(sizeof(PackKeyBudget*)<=2*sizeof(uint32_t),"budget pointer in the block prefix");
    block->linear=normal?0:1;block->reserved[2]=uint32_t(requested);
    std::memcpy(block->reserved,&budget,sizeof(budget));
    if(normal){budget->remaining-=requested;budget->normal_bytes+=requested;}
    else budget->linear_bytes+=requested;
    return block+1;
}
inline void releasePackKeys(void* keys) {
    if(!keys)return;
    auto* block=static_cast<AmbushKeyBlock*>(keys)-1;
    PackKeyBudget* budget=nullptr;std::memcpy(&budget,block->reserved,sizeof(budget));
    const size_t requested=block->reserved[2];
    if(block->linear){budget->linear_bytes-=requested;linearFree(block);}
    else{budget->normal_bytes-=requested;budget->remaining+=requested;std::free(block);}
}
} // namespace ds::runtime
