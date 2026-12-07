#pragma once
#include "world_object_policy.h"

namespace ds::gameplay {
// Source ObjectActivated -> WaitFrames(10) -> EnableTreasure. The event
// enables collection; it never awards an ItemLot or waits for clip completion.
class ChestLifecycle {
public:
    using Result = WorldObjectPolicy::Result;
    enum class Tick : uint8_t { None, Enabled, Failed };
    static const world_source::Chest* source(uint32_t map,uint32_t entity) {
        for(const auto& c:world_source::kChests)if(c.map==map && c.entity==entity)return &c;
        return nullptr;
    }
    static Result eligible(const world_source::Object& o,const ProgressionState& p) {
        const auto* c=source(o.map,o.entity);
        if(!c || p.currentMap()!=o.map || o.kind!=world_source::ObjectKind::Chest ||
           o.constructor_disabled || o.param!=110 || o.requirement_type || o.alternate_type)
            return Result::Unsupported;
        if(p.flag(c->opened_flag))return Result::AlreadyOpen;
        ProgressionState next=p;
        return next.setFlag(c->opened_flag)?Result::Ready:Result::Capacity;
    }
    bool begin(const world_source::Chest* c,int door) {
        if(active() || !c || door<0)return false;
        source_=c;door_=door;elapsed_=0;return true;
    }
    Tick tick(float dt,bool valid,ProgressionState& p) {
        if(!active())return Tick::None;
        if(!valid || p.currentMap()!=source_->map || !std::isfinite(dt) || dt<0) {
            clear();return Tick::Failed;
        }
        elapsed_+=dt;
        if(elapsed_+1e-6f<source_->delay)return Tick::None;
        const bool committed=p.setFlag(source_->opened_flag);
        clear();return committed?Tick::Enabled:Tick::Failed;
    }
    static ProgressionState::LotResult collect(const world_source::Chest& c,ProgressionState& p) {
        if(p.currentMap()!=c.map || !p.flag(c.opened_flag))return ProgressionState::LotResult::UnknownLot;
        return p.awardLot(c.lot);
    }
    bool active()const{return source_!=nullptr;}
    int door()const{return door_;}
    const world_source::Chest* binding()const{return source_;}
    void clear(){source_=nullptr;door_=-1;elapsed_=0;}
private:
    const world_source::Chest* source_=nullptr;
    int door_=-1;
    float elapsed_=0;
};
}
