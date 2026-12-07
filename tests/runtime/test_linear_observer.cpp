#include "engine/platform/linear_memory_observer.h"
#include "../renderer/linear_pool_model.h"
#include <cassert>
#include <cstdio>
int main(){
    ds::LinearMemoryLedger<4> l;
    auto s=l.snapshot(0x1000,1024,1024);assert(s.complete&&s.largest==1024);
    l.allocated(0x1100,256);s=l.snapshot(0x1000,1024,768);assert(s.complete&&s.largest==512&&s.live_bytes==256);
    l.allocated(0x1300,128);s=l.snapshot(0x1000,1024,640);assert(s.complete&&s.largest==256);
    l.released(0x1100);s=l.snapshot(0x1000,1024,896);assert(s.complete&&s.largest==768);
    l.released(0x1300);s=l.snapshot(0x1000,1024,1024);assert(s.complete&&s.largest==1024&&s.live_allocations==0);
    assert(!l.snapshot(0x1000,1024,1000).complete); // missed allocation/allocator metadata failure
    assert(!l.snapshot(0,1024,1024).complete);assert(!l.snapshot(0x1000,1024,1024,24).complete);
    l.allocated(0x1001,31);s=l.snapshot(0x1000,1024,993,128);assert(s.complete&&s.largest==896);
    l.released(0x1001);l.released(0);l.allocated(0,64);assert(l.snapshot(0x1000,1024,1024).complete);
    l.released(0x1001);assert(!l.snapshot(0x1000,1024,1024).complete);
    ds::LinearMemoryLedger<1> overflow;overflow.allocated(0x1000,16);overflow.allocated(0x1020,16);
    assert(!overflow.snapshot(0x1000,1024,992).complete);
    ds::LinearMemoryLedger<4> bad;bad.allocated(0x1000,32);bad.allocated(0x1010,32);assert(!bad.snapshot(0x1000,1024,960).complete);
    ds::LinearMemoryLedger<4> duplicate;duplicate.allocated(0x1000,16);duplicate.allocated(0x1000,16);assert(!duplicate.snapshot(0x1000,1024,1008).complete);
    for(int n=0;n<1000;++n){ds::LinearMemoryLedger<4> cycle;cycle.allocated(0x1100,256);cycle.released(0x1100);assert(cycle.snapshot(0x1000,1024,1024).complete);}
    // Largest allocatable payload depends on the caller alignment; total free
    // cannot identify fragmentation. No destructive allocation probe is used.
    ds::LinearMemoryLedger<4> aligned;aligned.allocated(0x1000,17);aligned.allocated(0x1080,128);
    const auto a16=aligned.snapshot(0x1000,1024,879,16),a128=aligned.snapshot(0x1000,1024,879,128);
    assert(a16.complete && a128.complete && a16.free==a128.free);
    assert(a16.largest==768 && a128.largest==768);
    ds::LinearMemoryLedger<4> fragments;fragments.allocated(0x1100,256);fragments.allocated(0x1300,128);
    const auto f=fragments.snapshot(0x1000,1024,640,128);assert(f.complete && f.free==640 && f.largest==256);
    assert(f.free>=512 && f.largest<512); // demonstrable fragmentation, not total exhaustion
    // Live census by call site: grouped, largest total first, overflow summed, sizes returned on release.
    ds::LinearMemoryLedger<8> owners;
    owners.allocated(0x1000,64,0xA);owners.allocated(0x1040,512,0xB);owners.allocated(0x1240,96,0xA);
    owners.allocated(0x12a0,32,0xC);owners.allocated(0x12c0,16,0xD);
    assert(owners.liveBytes()==720);
    ds::LinearCallerUse groups[2];ds::LinearCallerUse other;
    uint32_t n=owners.census(groups,2,&other);
    assert(n==2 && groups[0].caller==0xB && groups[0].bytes==512 && groups[0].count==1);
    assert(groups[1].caller==0xA && groups[1].bytes==160 && groups[1].count==2 && groups[1].max_request==96);
    assert(other.count==2 && other.bytes==48); // 0xC and 0xD did not fit the two groups
    assert(owners.released(0x1040)==512 && owners.liveBytes()==208 && owners.released(0x9999)==0 && owners.errors()==1);
    n=owners.census(groups,2,nullptr);assert(n==2 && groups[0].caller==0xA && groups[0].bytes==160);
    // Phase record: attempts, failures, committed bytes, per-site totals, overflow and peak live.
    ds::LinearPhaseStats phase;phase.begin(3,6,1000,200);
    phase.allocation(0x10,100,112,312);phase.allocation(0x10,40,48,360);phase.allocation(0x20,600,0,360);
    phase.release(112);
    assert(phase.sequence==3 && phase.id==6 && phase.attempts==3 && phase.failures==1 && phase.allocated_bytes==160);
    assert(phase.callers==2 && phase.use[0].count==2 && phase.use[0].bytes==160 && phase.use[0].max_request==100);
    assert(phase.use[1].failures==1 && phase.max_request==600 && phase.max_caller==0x20 && phase.peak_live==360);
    assert(phase.releases==1 && phase.released_bytes==112 && phase.min_free==~uint32_t(0));
    phase.minimum(300,256,true,40,0x10);assert(phase.min_free==300 && phase.largest16_at_min==256 && phase.min_caller==0x10);
    for(uintptr_t c=0;c<ds::LinearPhaseStats::kCallers+3;++c)phase.allocation(0x100+c,16,16,0);
    assert(phase.callers==ds::LinearPhaseStats::kCallers && phase.other_count==5 && phase.other_bytes==80);
    // Release blocks: the free block a live block would join once released, nothing else changing.
    ds::LinearMemoryLedger<8> rel;rel.allocated(0x1000,64);rel.allocated(0x1100,256);rel.allocated(0x1300,128);
    const void* probe[4]={reinterpret_cast<void*>(0x1000),reinterpret_cast<void*>(0x1100),
                          reinterpret_cast<void*>(0x1300),reinterpret_cast<void*>(0x1200)};
    uint32_t block[4]={1,1,1,1};
    const bool rel_known=rel.releaseBlocks(probe,4,block,0x1000,1024,576);assert(rel_known);(void)rel_known;
    assert(block[0]==256 && block[1]==704 && block[2]==512 && block[3]==0); // 0x1200: no live block there
    assert(!rel.releaseBlocks(probe,4,block,0x1000,1024,560)); // gaps disagree with the allocator: not authoritative
    // Differential: the ledger agrees with the HOST first-fit model (linear_pool_model.h) for every live
    // block over a deterministic allocate/release sequence with coalescing and alignment waste.
    ds::test::LinearPoolModel pool(1u<<16,0x14000000u);ds::LinearMemoryLedger<256> mirror;
    uint32_t live[200]={},count=0,seed=12345,checked=0;
    for(int step=0;step<3000;++step) {
        seed=seed*1103515245u+12345u;
        if(count<200 && (count==0 || (seed>>16)%3)) {
            const uint32_t align=(seed>>8)%4==0?128:16,a=pool.allocate(16+(seed>>20)%1500,align);
            if(a){mirror.allocated(a,pool.liveBytes()-mirror.liveBytes());live[count++]=a;}
        } else {
            const uint32_t k=(seed>>16)%count;const bool freed=pool.release(live[k]) && mirror.released(live[k]);assert(freed);(void)freed;
            live[k]=live[--count];
        }
        if(step%97)continue;
        const void* blobs[200];uint32_t got[200];
        for(uint32_t k=0;k<count;++k)blobs[k]=reinterpret_cast<void*>(uintptr_t(live[k]));
        const bool known=mirror.releaseBlocks(blobs,count,got,0x14000000u,1u<<16,pool.freeBytes());assert(known);(void)known;
        for(uint32_t k=0;k<count;++k,++checked)assert(got[k]==pool.releaseBlock(live[k]));
    }
    assert(checked>500);
    std::puts("linear observer: release blocks (gap join, unknown block, non-authoritative), differential vs first-fit model PASS");
    std::puts("linear observer: aligned gap, independent total, overflow, unknown free, overlap, duplicate and1000 lifecycle cycles PASS");
    std::puts("linear observer: live census by call site, release sizes, phase records and bounded call-site overflow PASS");
}
