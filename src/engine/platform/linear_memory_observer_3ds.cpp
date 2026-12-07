#include "linear_memory_observer.h"
#include <3ds.h>

extern "C" {
extern u32 __ctru_linear_heap,__ctru_linear_heap_size;
void* __real_linearMemAlign(size_t,size_t);
void __real_linearFree(void*);
void* __real_malloc(size_t);
}
namespace {
// libctru's allocator is not reentrant. Observe its public entries under the
// same lock as the operation so concurrent audio/resource activity cannot create
// a false largest-block result. No allocation or logging occurs in these hooks.
LightLock observer_lock=1; // installed libctru LightLock_Init's unlocked value
ds::LinearMemoryLedger<2048> ledger;
ds::LinearAllocationStats allocation_stats;
// Current runtime phase (markLinearPhase). Opened lazily at the first observed call.
ds::LinearPhaseStats phase;
uint32_t phase_sequence=0;
bool phase_open=false;
// Separate lock: linearMemAlign can itself need malloc metadata while holding
// observer_lock. Failure observation must never acquire that lock recursively.
LightLock failure_lock=1;
ds::MallocFailureSnapshot malloc_failure;
}
extern "C" void* __wrap_malloc(size_t bytes) {
    void* p=__real_malloc(bytes);
    if(!p && bytes){LightLock_Lock(&failure_lock);++malloc_failure.sequence;
        malloc_failure.bytes=uint32_t(bytes);malloc_failure.caller=reinterpret_cast<uintptr_t>(__builtin_return_address(0));
        LightLock_Unlock(&failure_lock);}
    return p;
}
ds::MallocFailureSnapshot ds::observeMallocFailure() {
    LightLock_Lock(&failure_lock);const auto s=malloc_failure;LightLock_Unlock(&failure_lock);return s;
}
namespace {
void openPhase() {
    if(!phase_open){phase_open=true;phase.begin(0,0,linearSpaceFree(),ledger.liveBytes());}
}
void* allocateObserved(size_t bytes,size_t alignment,uintptr_t caller) {
    LightLock_Lock(&observer_lock);
    openPhase();
    void* p=__real_linearMemAlign(bytes,alignment);
    const uint32_t committed=p?uint32_t(linearGetSize(p)):0;
    if(p)ledger.allocated(reinterpret_cast<uintptr_t>(p),committed,caller);
    ++allocation_stats.attempts;
    if(!p && bytes){++allocation_stats.failures;allocation_stats.failed_request=uint32_t(bytes);
        allocation_stats.failed_alignment=uint32_t(alignment);allocation_stats.failed_caller=caller;}
    phase.allocation(caller,uint32_t(bytes),committed,ledger.liveBytes());
    const uint32_t available=linearSpaceFree();
    const bool global_min=available<allocation_stats.min_free,phase_min=available<phase.min_free;
    if(global_min || phase_min) {
        const auto gap=ledger.snapshot(__ctru_linear_heap,__ctru_linear_heap_size,available,16);
        if(phase_min)phase.minimum(available,gap.largest,gap.complete,uint32_t(bytes),caller);
        if(global_min) {
            const auto aligned=ledger.snapshot(__ctru_linear_heap,__ctru_linear_heap_size,available,128);
            allocation_stats.min_free=available;allocation_stats.largest16_at_min=gap.largest;
            allocation_stats.largest128_at_min=aligned.largest;
            allocation_stats.complete_at_min=gap.complete && aligned.complete;
            allocation_stats.min_request=uint32_t(bytes);allocation_stats.min_alignment=uint32_t(alignment);
            allocation_stats.min_caller=caller;
        }
    }
    LightLock_Unlock(&observer_lock);return p;
}
}
extern "C" void* __wrap_linearMemAlign(size_t bytes,size_t alignment) {
    return allocateObserved(bytes,alignment,reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
}
extern "C" void* __wrap_linearAlloc(size_t bytes) {
    // Same libctru default alignment; retain the original caller in diagnostics.
    return allocateObserved(bytes,0x80,reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
}
ds::LinearAllocationStats ds::observeLinearAllocationStats() {
    LightLock_Lock(&observer_lock);const auto s=allocation_stats;LightLock_Unlock(&observer_lock);return s;
}
extern "C" void __wrap_linearFree(void* p) {
    LightLock_Lock(&observer_lock);
    openPhase();
    const uint32_t bytes=ledger.released(reinterpret_cast<uintptr_t>(p));
    if(p)phase.release(bytes);
    __real_linearFree(p);
    LightLock_Unlock(&observer_lock);
}
ds::LinearMemorySnapshot ds::observeLinearMemory(uint32_t alignment) {
    LightLock_Lock(&observer_lock);
    const auto s=ledger.snapshot(__ctru_linear_heap,__ctru_linear_heap_size,linearSpaceFree(),alignment);
    LightLock_Unlock(&observer_lock);return s;
}
bool ds::observeLinearReleaseBlocks(const void* const* blocks,uint32_t count,uint32_t* out,uint32_t alignment) {
    LightLock_Lock(&observer_lock);
    const bool known=ledger.releaseBlocks(blocks,count,out,__ctru_linear_heap,__ctru_linear_heap_size,linearSpaceFree(),
                                          alignment);
    LightLock_Unlock(&observer_lock);return known;
}
ds::LinearPhaseStats ds::markLinearPhase(uint32_t next_phase) {
    LightLock_Lock(&observer_lock);
    openPhase();
    phase.end_free=linearSpaceFree();phase.end_live=ledger.liveBytes();
    const auto closed=phase;
    phase.begin(++phase_sequence,next_phase,closed.end_free,closed.end_live);
    LightLock_Unlock(&observer_lock);return closed;
}
uint32_t ds::observeLinearLive(LinearCallerUse* out,uint32_t capacity,LinearCallerUse* other) {
    LightLock_Lock(&observer_lock);
    const uint32_t n=ledger.census(out,capacity,other);
    LightLock_Unlock(&observer_lock);return n;
}
#ifdef __3DS__
extern "C" { extern char* fake_heap_start; extern u32 __stacksize__; }
namespace {
// libctru's initSystem carves the main stack from the start of the heap: SP starts at
// the original fake_heap_start + __stacksize__ (8-aligned) and fake_heap_start is then
// moved to that address. Paint only that range, below the live frame of the caller.
constexpr uint32_t kStackPattern=0x5AFEC0DEu;
uintptr_t stack_bottom=0,stack_top=0,stack_painted=0;
}
void ds::paintMainStack() {
    uintptr_t sp;asm volatile("mov %0, sp":"=r"(sp));
    const uintptr_t top=reinterpret_cast<uintptr_t>(fake_heap_start);
    if(!top || __stacksize__<4096 || top<__stacksize__)return;
    const uintptr_t bottom=(top-__stacksize__+7)&~uintptr_t(7);
    if(sp<=bottom || sp>top)return; // not the heap-carved libctru stack: observe nothing
    const uintptr_t end=(sp-1024)&~uintptr_t(3);
    if(end<=bottom)return;
    for(auto* w=reinterpret_cast<volatile uint32_t*>(bottom);reinterpret_cast<uintptr_t>(w)<end;++w)*w=kStackPattern;
    stack_bottom=bottom;stack_top=top;stack_painted=end;
}
ds::StackWatermark ds::observeMainStack() {
    StackWatermark s;
    if(!stack_bottom)return s;
    auto* w=reinterpret_cast<const volatile uint32_t*>(stack_bottom);
    while(reinterpret_cast<uintptr_t>(w)<stack_painted && *w==kStackPattern)++w;
    s.size=uint32_t(stack_top-stack_bottom);s.painted=uint32_t(stack_painted-stack_bottom);
    s.used=uint32_t(stack_top-reinterpret_cast<uintptr_t>(w));s.valid=true;
    return s;
}
#else
void ds::paintMainStack() {}
ds::StackWatermark ds::observeMainStack() { return {}; }
#endif
