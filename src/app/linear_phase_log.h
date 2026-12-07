#pragma once
// Bounded, read-only memory ledger at runtime phase boundaries (DS_LINEAR_OBSERVER builds):
// linear allocations of the closed phase by call site, its minimum free space and largest
// block, normal-heap and VRAM context, and optionally the live linear blocks by call site.
// Called a few times per map session, never per frame. Call sites are return addresses;
// symbolize them with addr2line against the same ELF.
#include <cstdint>
#include "app/app_log.h"
#include "engine/platform/linear_memory_observer.h"
#ifdef DS_LINEAR_OBSERVER
#include <3ds.h>
#include <malloc.h>
#endif

namespace ds::app {
enum class LinearPhase : uint32_t {
    Boot, WorldLoad, Required, Preload, Effects, Admission, Steady, Teardown, Released, AppEnd
};
inline const char* linearPhaseName(uint32_t id) {
    static const char* const names[] = {"boot", "world-load", "required", "preload", "effects",
                                        "admission", "steady", "teardown", "released", "app-end"};
    return id < sizeof(names) / sizeof(names[0]) ? names[id] : "unknown";
}
// Closes the current phase, logs it, then opens `next`. With live_census, also logs the
// recorded live linear blocks by call site at this boundary.
inline void logLinearPhase(LinearPhase next, const char* map, bool live_census) {
#ifdef DS_LINEAR_OBSERVER
    const auto p = ds::markLinearPhase(uint32_t(next));
    const auto heap = mallinfo();
    const auto stack = ds::observeMainStack();
    const char* name = linearPhaseName(p.id);
    logf("memory phase: seq=%lu phase=%s next=%s map=%s attempts=%lu failures=%lu alloc_bytes=%lu releases=%lu "
         "released_bytes=%lu start_free=%lu end_free=%lu min_free=%lu largest16_at_min=%lu complete_at_min=%u "
         "min_request=%lu min_caller=0x%08lx max_request=%lu max_caller=0x%08lx start_live=%lu end_live=%lu "
         "peak_live=%lu normal_used=%lu normal_arena=%lu normal_capacity=%lu VRAM_free=%lu stack_used=%lu "
         "stack_size=%lu stack_valid=%u",
         (unsigned long)p.sequence, name, linearPhaseName(uint32_t(next)), map ? map : "",
         (unsigned long)p.attempts, (unsigned long)p.failures, (unsigned long)p.allocated_bytes,
         (unsigned long)p.releases, (unsigned long)p.released_bytes, (unsigned long)p.start_free,
         (unsigned long)p.end_free, (unsigned long)(p.attempts ? p.min_free : p.end_free),
         (unsigned long)p.largest16_at_min, unsigned(p.complete_at_min), (unsigned long)p.min_request,
         (unsigned long)p.min_caller, (unsigned long)p.max_request, (unsigned long)p.max_caller,
         (unsigned long)p.start_live, (unsigned long)p.end_live, (unsigned long)p.peak_live,
         (unsigned long)heap.uordblks, (unsigned long)heap.arena, (unsigned long)envGetHeapSize(),
         (unsigned long)vramSpaceFree(), (unsigned long)stack.used, (unsigned long)stack.size,
         unsigned(stack.valid));
    for (uint32_t i = 0; i < p.callers; ++i) {
        const auto& u = p.use[i];
        logf("memory phase use: seq=%lu phase=%s caller=0x%08lx count=%lu bytes=%lu max_request=%lu failures=%lu",
             (unsigned long)p.sequence, name, (unsigned long)u.caller, (unsigned long)u.count,
             (unsigned long)u.bytes, (unsigned long)u.max_request, (unsigned long)u.failures);
    }
    if (p.other_count)
        logf("memory phase use: seq=%lu phase=%s caller=other count=%lu bytes=%lu max_request=0 failures=%lu",
             (unsigned long)p.sequence, name, (unsigned long)p.other_count, (unsigned long)p.other_bytes,
             (unsigned long)p.other_failures);
    if (!live_census) return;
    static LinearCallerUse live[48];
    LinearCallerUse other;
    const uint32_t n = ds::observeLinearLive(live, 48, &other);
    const auto s = ds::observeLinearMemory();
    logf("memory live: seq=%lu at=%s map=%s callers=%lu live_bytes=%lu allocations=%lu free=%lu largest16=%lu "
         "complete=%u errors=%lu",
         (unsigned long)p.sequence, linearPhaseName(uint32_t(next)), map ? map : "", (unsigned long)n,
         (unsigned long)s.live_bytes, (unsigned long)s.live_allocations, (unsigned long)s.free,
         (unsigned long)s.largest, unsigned(s.complete), (unsigned long)s.errors);
    for (uint32_t i = 0; i < n; ++i)
        logf("memory live use: seq=%lu at=%s caller=0x%08lx count=%lu bytes=%lu largest=%lu",
             (unsigned long)p.sequence, linearPhaseName(uint32_t(next)), (unsigned long)live[i].caller,
             (unsigned long)live[i].count, (unsigned long)live[i].bytes, (unsigned long)live[i].max_request);
    if (other.count)
        logf("memory live use: seq=%lu at=%s caller=other count=%lu bytes=%lu largest=0",
             (unsigned long)p.sequence, linearPhaseName(uint32_t(next)), (unsigned long)other.count,
             (unsigned long)other.bytes);
#else
    (void)next; (void)map; (void)live_census;
#endif
}
}  // namespace ds::app
