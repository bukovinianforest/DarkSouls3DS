#pragma once
#include "io_activity.h"

namespace ds {
// Bounded wall-clock evidence, not CPU/card-service time. One recording thread per
// IoUser; readers only load atomics. No allocation, locks, logging or filesystem I/O.
enum IoOp : uint32_t { kIoOpen, kIoSeek, kIoRead, kIoWrite, kIoFlush, kIoClose, kIoCache, kIoCommit,
                       kIoRemove, kIoRename, kIoOps };
class IoTrace {
public:
    static constexpr unsigned kBuckets=6, kEvents=8;
    struct Stats { uint32_t count=0,failed=0,requested=0,completed=0,max_us=0,total_100us=0,buckets[kBuckets]{}; };
    struct Event { uint32_t serial=0,op=0,start_ms=0,end_ms=0,elapsed_us=0,requested=0,completed=0,overlap=0,ok=0; };
    static unsigned bucket(uint32_t us) {
        const uint32_t limit[]={1000,10000,50000,250000,1000000};unsigned b=0;
        while(b<kBuckets-1 && us>=limit[b])++b;
        return b;
    }
    static void record(IoUser user,IoOp op,uint64_t begin,uint64_t end,uint32_t requested,uint32_t completed,
                       bool ok,uint32_t overlap=0) {
        auto& owner=owners_[user];auto& s=owner.ops[op];
        const uint64_t duration=end>=begin?end-begin:0;
        const uint32_t us=duration>UINT32_MAX?UINT32_MAX:uint32_t(duration);
        s.count.fetch_add(1,relaxed);s.failed.fetch_add(!ok,relaxed);
        s.requested.fetch_add(requested,relaxed);s.completed.fetch_add(completed,relaxed);
        s.total_100us.fetch_add(uint32_t((uint64_t(us)+50)/100),relaxed);
        if(us>s.max_us.load(relaxed))s.max_us.store(us,relaxed);
        s.buckets[bucket(us)].fetch_add(1,relaxed);
        owner.last_end_ms.store(uint32_t(end/1000),relaxed);
        if(us<100000 && ok)return;
        const uint32_t serial=owner.events.fetch_add(1,relaxed)+1;
        auto& e=owner.ring[(serial-1)%kEvents];e.serial.store(0,std::memory_order_release);
        e.op.store(op,relaxed);e.start_ms.store(uint32_t(begin/1000),relaxed);e.end_ms.store(uint32_t(end/1000),relaxed);
        e.elapsed_us.store(us,relaxed);e.requested.store(requested,relaxed);e.completed.store(completed,relaxed);
        e.overlap.store(overlap,relaxed);e.ok.store(ok,relaxed);e.serial.store(serial,std::memory_order_release);
    }
    static Stats stats(IoUser user,IoOp op) {
        const auto& s=owners_[user].ops[op];Stats v;
        v.count=s.count.load(relaxed);v.failed=s.failed.load(relaxed);v.requested=s.requested.load(relaxed);
        v.completed=s.completed.load(relaxed);v.max_us=s.max_us.load(relaxed);v.total_100us=s.total_100us.load(relaxed);
        for(unsigned i=0;i<kBuckets;++i)v.buckets[i]=s.buckets[i].load(relaxed);
        return v;
    }
    static bool event(IoUser user,unsigned index,Event* out) {
        if(!out || index>=kEvents)return false;
        const auto& e=owners_[user].ring[index];
        Event v;v.serial=e.serial.load(std::memory_order_acquire);if(!v.serial)return false;
        v.op=e.op.load(relaxed);v.start_ms=e.start_ms.load(relaxed);v.end_ms=e.end_ms.load(relaxed);
        v.elapsed_us=e.elapsed_us.load(relaxed);v.requested=e.requested.load(relaxed);v.completed=e.completed.load(relaxed);
        v.overlap=e.overlap.load(relaxed);v.ok=e.ok.load(relaxed);
        if(e.serial.load(std::memory_order_acquire)!=v.serial)return false;
        *out=v;return true;
    }
    static uint32_t events(IoUser u){return owners_[u].events.load(relaxed);}
    static uint32_t lastEndMs(IoUser u){return owners_[u].last_end_ms.load(relaxed);}
    static unsigned storageBytes() { return sizeof(owners_); }
private:
    static constexpr auto relaxed=std::memory_order_relaxed;
    struct AtomicStats { std::atomic<uint32_t> count{0},failed{0},requested{0},completed{0},max_us{0},total_100us{0};
        std::atomic<uint32_t> buckets[kBuckets]{}; };
    struct AtomicEvent { std::atomic<uint32_t> serial{0},op{0},start_ms{0},end_ms{0},elapsed_us{0},requested{0},completed{0},overlap{0},ok{0}; };
    struct Owner { AtomicStats ops[kIoOps];AtomicEvent ring[kEvents];std::atomic<uint32_t> events{0},last_end_ms{0}; };
    static Owner owners_[kIoUsers];
};
inline IoTrace::Owner IoTrace::owners_[kIoUsers]{};
} // namespace ds
