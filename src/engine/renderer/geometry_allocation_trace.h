#pragma once
#include <cstdint>
#include "engine/platform/linear_memory_observer.h"

namespace ds {
// Failure-only bounded observations. No allocation, I/O or allocator probing.
// Largest free block is known only when the independent observer is complete.
struct GeometryAllocationFailure {
    uint32_t sequence=0,frame=0,requested=0,linear_free=0;
    uint32_t heap_used=0,arena_free=0,resident=0,deferred=0;
    uint32_t largest=0,cell=~0u;int32_t lod=-1;bool complete=false;
};
class GeometryAllocationTrace {
public:
    static constexpr uint32_t kCapacity=8;
    struct Class {
        GeometryAllocationFailure first{},last{};uint32_t count=0;
        uint32_t episode_frame=0,allocated_frame=0,ready_frame=0,resolved=0;
        uint32_t max_allocate_delay=0,max_ready_delay=0;
        uint32_t gpu_waits=0,pressure_waits=0,cancelled=0,cancel_reason=0,max_cancel_delay=0;
        bool pending=false,allocated=false;
    };
    void clear(){count_=classes_count_=class_overflow_=0;}
    void request(uint32_t cell,int lod){cell_=cell;lod_=lod;}
    void push(GeometryAllocationFailure failure,uint32_t kind=0){
        failure.cell=cell_;failure.lod=lod_;entries_[count_%kCapacity]=failure;++count_;
        uint32_t i=0;for(;i<classes_count_;++i)if(classes_[i].first.cell==cell_ && classes_[i].first.lod==lod_)break;
        if(i==classes_count_){if(i==32){++class_overflow_;return;}++classes_count_;classes_[i]={};classes_[i].first=failure;}
        auto& c=classes_[i];
        if(!c.pending){c.episode_frame=failure.frame;c.pending=true;c.allocated=false;}
        if(kind==1)++c.gpu_waits;
        if(kind==2)++c.pressure_waits;
        c.last=failure;++c.count;
    }
    bool observedThisOrPreviousFrame(uint32_t cell,int lod,uint32_t frame)const {
        for(uint32_t i=0;i<classes_count_;++i)
            if(classes_[i].last.cell==cell && classes_[i].last.lod==lod && uint32_t(frame-classes_[i].last.frame)<=1)return true;
        return false;
    }
    void allocated(uint32_t cell,int lod,uint32_t frame){
        for(uint32_t i=0;i<classes_count_;++i){auto& c=classes_[i];
            if(c.last.cell!=cell || c.last.lod!=lod || !c.pending || c.allocated)continue;
            c.allocated=true;c.allocated_frame=frame;
            const uint32_t delay=frame-c.episode_frame;if(delay>c.max_allocate_delay)c.max_allocate_delay=delay;
        }
    }
    void ready(uint32_t cell,int lod,uint32_t frame){
        for(uint32_t i=0;i<classes_count_;++i){auto& c=classes_[i];
            if(c.last.cell!=cell || c.last.lod!=lod || !c.pending || !c.allocated)continue;
            c.ready_frame=frame;c.resolved=c.count-c.cancelled;c.pending=false;
            const uint32_t delay=frame-c.episode_frame;if(delay>c.max_ready_delay)c.max_ready_delay=delay;
        }
    }
    void cancel(uint32_t cell,int lod,uint32_t frame,uint32_t reason,bool include_allocated=false){
        for(uint32_t i=0;i<classes_count_;++i){auto& c=classes_[i];
            if(c.last.cell!=cell || c.last.lod!=lod || !c.pending || (c.allocated && !include_allocated))continue;
            c.cancelled=c.count-c.resolved;c.cancel_reason=reason;c.pending=false;
            const uint32_t delay=frame-c.episode_frame;if(delay>c.max_cancel_delay)c.max_cancel_delay=delay;
        }
    }
    void closeScope(uint32_t frame){for(uint32_t i=0;i<classes_count_;++i)cancel(classes_[i].last.cell,classes_[i].last.lod,frame,3,true);}
    uint32_t unresolved()const{uint32_t result=0;for(uint32_t i=0;i<classes_count_;++i)result+=classes_[i].count-classes_[i].resolved-classes_[i].cancelled;return result;}
    uint32_t count() const{return count_<kCapacity?count_:kCapacity;}
    uint32_t overwritten() const{return count_>kCapacity?count_-kCapacity:0;}
    const GeometryAllocationFailure& at(uint32_t i)const{return entries_[(overwritten()+i)%kCapacity];}
    uint32_t classesCount()const{return classes_count_;}
    uint32_t classOverflow()const{return class_overflow_;}
    const Class& failureClass(uint32_t i)const{return classes_[i];}
private:
    GeometryAllocationFailure entries_[kCapacity]{};uint32_t count_=0;
    Class classes_[32]{};uint32_t classes_count_=0,class_overflow_=0,cell_=~0u;int32_t lod_=-1;
};
// An allocation that was deferred once must still attempt on the next update.
// Unknown observations never change the original allocator/error path.
inline bool shouldDeferGeometry(uint32_t requested,uint32_t pending_frees,
                                const LinearMemorySnapshot& memory,bool waited_recently){
    return requested && pending_frees && memory.complete && requested>memory.largest && !waited_recently;
}
}
