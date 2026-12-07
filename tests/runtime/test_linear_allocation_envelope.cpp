// Serial, synthetic SDK boundary for the real allocation observer. This verifies
// diagnostic arithmetic/failure ownership, not physical allocator performance.
#include "engine/platform/linear_memory_observer.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
extern "C" {
uint32_t __ctru_linear_heap=0x10000,__ctru_linear_heap_size=1024;
void* __wrap_linearAlloc(size_t);
void* __wrap_linearMemAlign(size_t,size_t);
void __wrap_linearFree(void*);
void* __wrap_malloc(size_t);
}
namespace {struct Slot{uintptr_t address=0;uint32_t bytes=0;}slots[16];bool malloc_fail=false;}
size_t linearGetSize(void* p){for(const auto& s:slots)if(s.address==reinterpret_cast<uintptr_t>(p))return s.bytes;return 0;}
uint32_t linearSpaceFree(){uint32_t n=__ctru_linear_heap_size;for(const auto& s:slots)n-=s.bytes;return n;}
extern "C" void* __real_linearMemAlign(size_t bytes,size_t alignment){
 if(!bytes || !alignment || (alignment&(alignment-1)))return nullptr;
 const size_t committed=(bytes+15)&~size_t(15);uintptr_t address=__ctru_linear_heap;
 for(unsigned attempt=0;attempt<32;++attempt){
  address=(address+alignment-1)&~uintptr_t(alignment-1);bool overlap=false;
  for(const auto& s:slots)if(s.address && address<s.address+s.bytes && s.address<address+committed){address=s.address+s.bytes;overlap=true;break;}
  if(overlap)continue;
  if(address+committed>__ctru_linear_heap+__ctru_linear_heap_size)return nullptr;
  for(auto& s:slots)if(!s.address){s={address,uint32_t(committed)};return reinterpret_cast<void*>(address);}
  return nullptr;
 }
 return nullptr;
}
extern "C" void __real_linearFree(void* p){if(!p)return;for(auto& s:slots)if(s.address==reinterpret_cast<uintptr_t>(p)){s={};return;}assert(false);}
extern "C" void* __real_malloc(size_t n){return malloc_fail?nullptr:std::malloc(n);}
__attribute__((noinline)) void* viaShared(size_t n){return __wrap_linearAlloc(n);}
int main(){
 // Boot phase: the first observed call opens it; markLinearPhase closes it and opens the next.
 void* a=__wrap_linearAlloc(100);assert(a && linearGetSize(a)==112);
 auto e=ds::observeLinearAllocationStats();assert(e.attempts==1 && e.min_free==912 && e.complete_at_min);
 assert(e.largest16_at_min==912 && e.largest128_at_min==896 && e.min_alignment==128 && e.min_caller);
 void* b=__wrap_linearMemAlign(256,256);assert(b);
 e=ds::observeLinearAllocationStats();assert(e.min_free==656 && e.largest16_at_min==512 && e.largest128_at_min==512);
 assert(!__wrap_linearMemAlign(600,16));e=ds::observeLinearAllocationStats();
 assert(e.attempts==3 && e.failures==1 && e.failed_request==600 && e.failed_alignment==16 && e.failed_caller);
 assert(e.min_free>=600 && e.largest16_at_min<600); // proved fragmentation, not aggregate exhaustion
 __wrap_linearFree(b);void* c=__wrap_linearMemAlign(600,16);assert(c && linearGetSize(c)==608);
 e=ds::observeLinearAllocationStats();assert(e.attempts==4 && e.min_free==304 && e.complete_at_min);
 assert(e.min_request==600 && e.min_alignment==16 && e.largest16_at_min==304 && e.largest128_at_min==256);
 const auto boot=ds::markLinearPhase(5);
 assert(boot.sequence==0 && boot.id==0 && boot.attempts==4 && boot.failures==1 && boot.allocated_bytes==112+256+608);
 assert(boot.releases==1 && boot.released_bytes==256 && boot.start_free==1024 && boot.end_free==304);
 assert(boot.min_free==304 && boot.largest16_at_min==304 && boot.complete_at_min && boot.max_request==600 && boot.callers==4);
 assert(boot.end_live==720 && boot.peak_live==720);
 void* d=viaShared(32);void* e2=viaShared(32);__wrap_linearFree(d);
 const auto admission=ds::markLinearPhase(6);
 assert(admission.sequence==1 && admission.id==5 && admission.attempts==2 && admission.callers==1);
 // Two 32-byte linearAlloc calls (128-aligned) from one site; the first is released again.
 assert(admission.use[0].count==2 && admission.use[0].bytes==64 && admission.releases==1 && admission.released_bytes==32);
 assert(admission.start_free==304 && admission.end_free==272 && admission.min_free==240 && admission.peak_live==784);
 ds::LinearCallerUse live[8];ds::LinearCallerUse other;
 const uint32_t groups=ds::observeLinearLive(live,8,&other);
 assert(groups==3 && live[0].bytes==608 && live[1].bytes==112 && live[2].bytes==32 && !other.count);
 assert(live[2].caller==admission.use[0].caller); // the shared site of e2
 __wrap_linearFree(e2);
 __wrap_linearFree(a);__wrap_linearFree(c);__wrap_linearFree(nullptr);
 const auto empty=ds::observeLinearMemory();assert(empty.complete && empty.free==1024 && !empty.live_bytes && !empty.live_allocations && !empty.errors);
 assert(ds::observeLinearAllocationStats().min_free==240); // retained transient peak (the phase test's two blocks), not final free space
 malloc_fail=true;assert(!__wrap_malloc(99));const auto failed=ds::observeMallocFailure();
 assert(failed.sequence==1 && failed.bytes==99 && failed.caller);
 const auto steady=ds::markLinearPhase(7);
 assert(steady.sequence==2 && steady.id==6 && steady.attempts==0 && steady.releases==3 && steady.released_bytes==32+112+608);
 assert(steady.end_free==1024 && steady.end_live==0 && steady.min_free==~uint32_t(0));
 std::puts("public allocation envelope: transient minimum,16/128 alignment, exact commit sizes, fragmentation failure/caller, recovery and releases PASS");
 std::puts("phase records: boot/admission/steady attempts, releases, per-phase minimum, shared call site and live census PASS");
}
