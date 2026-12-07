#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ds {
struct LinearMemorySnapshot {
    uint32_t free=0, largest=0, live_bytes=0, live_allocations=0, errors=0;
    bool complete=false;
};
// Bounded observations at public allocation calls, including transient loading
// peaks between frame samples. No allocation probe or per-frame sampler.
struct LinearAllocationStats {
    uint32_t attempts=0,failures=0,min_free=~uint32_t(0),largest16_at_min=0,largest128_at_min=0;
    uint32_t min_request=0,min_alignment=0,failed_request=0,failed_alignment=0;
    uintptr_t min_caller=0,failed_caller=0;
    bool complete_at_min=false;
};
struct MallocFailureSnapshot { uint32_t sequence=0,bytes=0;uintptr_t caller=0; };
// Allocations of one call site (return address of the public allocator call). In a live
// census `max_request` is the largest live block of that caller.
struct LinearCallerUse { uintptr_t caller=0; uint32_t count=0,bytes=0,max_request=0,failures=0; };
// One phase between two runtime markers: fixed size, filled at public allocator calls
// under the observer lock. Call sites beyond kCallers are summed into other_*.
struct LinearPhaseStats {
    static constexpr uint32_t kCallers=16;
    uint32_t sequence=0,id=0,attempts=0,failures=0,allocated_bytes=0,releases=0,released_bytes=0;
    uint32_t start_free=0,end_free=0,start_live=0,end_live=0,peak_live=0;
    uint32_t min_free=~uint32_t(0),largest16_at_min=0,min_request=0,max_request=0;
    uint32_t callers=0,other_count=0,other_bytes=0,other_failures=0;
    uintptr_t min_caller=0,max_caller=0;
    bool complete_at_min=false;
    LinearCallerUse use[kCallers]{};
    void begin(uint32_t seq,uint32_t phase,uint32_t free,uint32_t live) {
        *this=LinearPhaseStats();sequence=seq;id=phase;start_free=end_free=free;start_live=end_live=peak_live=live;
    }
    // committed: bytes recorded for the block, 0 when the call failed.
    void allocation(uintptr_t caller,uint32_t request,uint32_t committed,uint32_t live) {
        const bool failed=!committed && request;
        ++attempts;failures+=failed;allocated_bytes+=committed;
        if(live>peak_live)peak_live=live;
        if(request>max_request){max_request=request;max_caller=caller;}
        LinearCallerUse* u=nullptr;
        for(uint32_t i=0;i<callers && !u;++i)if(use[i].caller==caller)u=&use[i];
        if(!u && callers<kCallers){u=&use[callers++];u->caller=caller;}
        if(!u){++other_count;other_bytes+=committed;other_failures+=failed;return;}
        ++u->count;u->bytes+=committed;u->failures+=failed;
        if(request>u->max_request)u->max_request=request;
    }
    void release(uint32_t bytes){++releases;released_bytes+=bytes;}
    void minimum(uint32_t free,uint32_t largest16,bool complete,uint32_t request,uintptr_t caller) {
        min_free=free;largest16_at_min=largest16;complete_at_min=complete;min_request=request;min_caller=caller;
    }
};
// Main-thread stack depth from a painted pattern (3DS builds); valid=false elsewhere.
struct StackWatermark { uint32_t size=0,painted=0,used=0;bool valid=false; };
// Independent allocation-address observation. No allocator probes, allocations,
// I/O, or dependence on libctru's private free-list layout. A gap is authoritative
// only when its sum agrees with the actual allocator's free-space observation.
template <size_t Capacity> class LinearMemoryLedger {
public:
    void allocated(uintptr_t address,uint32_t bytes,uintptr_t caller=0) {
        if(!address)return;
        size_t i=0;while(i<count_ && entries_[i].address<address)++i;
        if(i<count_ && entries_[i].address==address){++errors_;return;}
        if(count_==Capacity || !bytes){++errors_;return;}
        std::memmove(entries_+i+1,entries_+i,(count_-i)*sizeof(Entry));
        entries_[i]={address,bytes,caller};++count_;live_+=bytes;
    }
    // Returns the recorded size, 0 for an unknown address.
    uint32_t released(uintptr_t address) {
        if(!address)return 0;
        size_t i=0;while(i<count_ && entries_[i].address!=address)++i;
        if(i==count_){++errors_;return 0;}
        const uint32_t bytes=entries_[i].bytes;live_-=bytes;
        --count_;std::memmove(entries_+i,entries_+i+1,(count_-i)*sizeof(Entry));
        return bytes;
    }
    uint32_t liveBytes() const {return live_;}
    uint32_t errors() const {return errors_;}
    // Recorded live blocks grouped by call site, largest total first. Call sites beyond
    // `capacity` are summed into *other. Returns the number of groups written.
    uint32_t census(LinearCallerUse* out,uint32_t capacity,LinearCallerUse* other) const {
        uint32_t n=0;if(other)*other=LinearCallerUse();
        for(size_t i=0;i<count_;++i) {
            const auto& e=entries_[i];uint32_t k=0;while(k<n && out[k].caller!=e.caller)++k;
            if(k==n) {
                if(n==capacity){if(other){++other->count;other->bytes+=e.bytes;}continue;}
                out[n++]=LinearCallerUse();out[k].caller=e.caller;
            }
            ++out[k].count;out[k].bytes+=e.bytes;if(e.bytes>out[k].max_request)out[k].max_request=e.bytes;
        }
        for(uint32_t a=1;a<n;++a){const auto v=out[a];uint32_t b=a;while(b && out[b-1].bytes<v.bytes){out[b]=out[b-1];--b;}out[b]=v;}
        return n;
    }
    LinearMemorySnapshot snapshot(uintptr_t base,uint32_t bytes,uint32_t actual_free,uint32_t alignment=16)const {
        LinearMemorySnapshot s;s.free=actual_free;s.live_allocations=uint32_t(count_);s.errors=errors_;
        if(!base || !bytes || !alignment || (alignment&(alignment-1)))return s;
        const uint64_t end=uint64_t(base)+bytes;uint64_t next=base,free=0,largest=0;
        auto gap=[&](uint64_t a,uint64_t b){free+=b-a;const uint64_t aligned=(a+alignment-1)&~uint64_t(alignment-1);
            if(b>aligned){const uint64_t usable=(b-aligned)&~uint64_t(alignment-1);if(usable>largest)largest=usable;}};
        for(size_t i=0;i<count_;++i) {
            const auto& e=entries_[i];const uint64_t eend=uint64_t(e.address)+e.bytes;
            if(e.address<next || eend>end){++s.errors;return s;}
            gap(next,e.address);next=eend;s.live_bytes+=e.bytes;
        }
        gap(next,end);s.complete=s.errors==0 && free==actual_free;
        if(s.complete)s.largest=uint32_t(largest);
        return s;
    }
    // For each of `count` recorded blocks: usable bytes at `alignment` of the free block it would
    // join once released, nothing else changing (0 for an unknown address). False, with nothing
    // written, when the recorded gaps do not sum to the allocator's free space (not authoritative).
    bool releaseBlocks(const void* const* blocks,uint32_t count,uint32_t* out,uintptr_t base,uint32_t bytes,
                       uint32_t actual_free,uint32_t alignment=16)const {
        if(errors_ || !base || !alignment || (alignment&(alignment-1)) || live_>bytes || bytes-live_!=actual_free)
            return false;
        for(uint32_t k=0;k<count;++k) {
            const uintptr_t address=reinterpret_cast<uintptr_t>(blocks[k]);
            size_t lo=0,hi=count_;
            while(lo<hi){const size_t mid=(lo+hi)/2;if(entries_[mid].address<address)lo=mid+1;else hi=mid;}
            out[k]=0;
            if(!address || lo==count_ || entries_[lo].address!=address)continue;
            const uint64_t start=lo?uint64_t(entries_[lo-1].address)+entries_[lo-1].bytes:uint64_t(base);
            const uint64_t end=lo+1<count_?uint64_t(entries_[lo+1].address):uint64_t(base)+bytes;
            const uint64_t aligned=(start+alignment-1)&~uint64_t(alignment-1);
            if(end>aligned)out[k]=uint32_t((end-aligned)&~uint64_t(alignment-1));
        }
        return true;
    }
private:
    struct Entry {uintptr_t address;uint32_t bytes;uintptr_t caller;};
    Entry entries_[Capacity]{};size_t count_=0;uint32_t errors_=0,live_=0;
};
#ifdef DS_LINEAR_OBSERVER
LinearMemorySnapshot observeLinearMemory(uint32_t alignment=16);
// LinearMemoryLedger::releaseBlocks over the live linear blocks (false: not authoritative).
bool observeLinearReleaseBlocks(const void* const* blocks,uint32_t count,uint32_t* out,uint32_t alignment=16);
MallocFailureSnapshot observeMallocFailure();
LinearAllocationStats observeLinearAllocationStats();
// Closes the current phase and opens `next_phase`; returns the closed phase.
LinearPhaseStats markLinearPhase(uint32_t next_phase);
// Live recorded blocks by call site (see LinearMemoryLedger::census).
uint32_t observeLinearLive(LinearCallerUse* out,uint32_t capacity,LinearCallerUse* other);
// Paint once, early on the main thread; observe from the main thread.
void paintMainStack();
StackWatermark observeMainStack();
#else
inline LinearMemorySnapshot observeLinearMemory(uint32_t=16){return {};}
inline bool observeLinearReleaseBlocks(const void* const*,uint32_t,uint32_t*,uint32_t=16){return false;}
inline MallocFailureSnapshot observeMallocFailure(){return {};}
inline LinearAllocationStats observeLinearAllocationStats(){return {};}
inline LinearPhaseStats markLinearPhase(uint32_t){return {};}
inline uint32_t observeLinearLive(LinearCallerUse*,uint32_t,LinearCallerUse* other){if(other)*other={};return 0;}
inline void paintMainStack(){}
inline StackWatermark observeMainStack(){return {};}
#endif
}
