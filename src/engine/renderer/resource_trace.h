#pragma once
#include <cstdint>

namespace ds {
// Render-thread observations only: no allocator probing, locks, I/O or allocation.
// Pointer + serial disambiguates reused addresses; callers supply map-local IDs.
// Byte totals are requested payload, not allocator metadata or total process memory.
enum class ResourceOwner : uint8_t { Geometry, Texture };
enum class ResourceOp : uint8_t { Request, Allocated, Ready, Retire, Released, Failed, Deferred,
    CapacityPressure, CapacitySkipped, Cancelled, ScopeClosed };
struct ResourceEvent {
    uint64_t tick=0;
    uintptr_t address=0;
    uint32_t serial=0,frame=0,id=~0u,size=0,linear_free=0,live=0,deferred=0;
    ResourceOwner owner=ResourceOwner::Geometry;
    ResourceOp op=ResourceOp::Request;
    int8_t lod=-1;
};
class ResourceTrace {
public:
    static constexpr uint32_t kCapacity=512;
    struct Totals { uint32_t live=0,deferred=0,peak=0,allocations=0,frees=0,failures=0; };
    void clear(){count_=0;totals_[0]={};totals_[1]={};}
    void record(ResourceEvent e) {
        auto& t=totals_[unsigned(e.owner)];
        if(e.op==ResourceOp::Allocated){t.live+=e.size;++t.allocations;}
        if(e.op==ResourceOp::Retire){t.live-=e.size;t.deferred+=e.size;}
        if(e.op==ResourceOp::Released){t.deferred-=e.size;++t.frees;}
        if(e.op==ResourceOp::Failed)++t.failures;
        if(t.live+t.deferred>t.peak)t.peak=t.live+t.deferred;
        e.live=t.live;e.deferred=t.deferred;
        const uint32_t threshold=e.owner==ResourceOwner::Geometry ? 128u<<10 : 32u<<10;
        if(e.size<threshold && e.op!=ResourceOp::Failed)return;
        e.serial=++count_;events_[(count_-1)%kCapacity]=e;
    }
    uint32_t count()const{return count_<kCapacity?count_:kCapacity;}
    uint32_t overwritten()const{return count_>kCapacity?count_-kCapacity:0;}
    const ResourceEvent& at(uint32_t i)const{return events_[(overwritten()+i)%kCapacity];}
    const Totals& totals(ResourceOwner owner)const{return totals_[unsigned(owner)];}
    uint32_t frame=0;
private:
    ResourceEvent events_[kCapacity]{};
    Totals totals_[2]{};
    uint32_t count_=0;
};
}
