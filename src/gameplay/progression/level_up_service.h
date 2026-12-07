#pragma once
#include "progression_state.h"
namespace ds::gameplay {
// Transient, fixed-capacity transaction. Only commit mutates authoritative progression.
class LevelUpService {
public:
    enum class Result : uint8_t { Ready, Applied, Closed, Unavailable, NoChanges, InsufficientSouls, Stale, Limit };
    bool begin(const ProgressionState& state,uint32_t bonfire) {
        cancel();
        if(!BonfireController::actionsAvailable(bonfire,state) || !state.stats().valid(state.sourceClass()))return false;
        base_=pending_=state.stats();revision_=state.revision();bonfire_=bonfire;source_class_=state.sourceClass();active_=true;return true;
    }
    void cancel(){active_=false;cost_=0;}
    bool active() const{return active_;}
    const CharacterStats& preview() const{return pending_;}
    const CharacterStats& base() const{return base_;}
    uint32_t cost() const{return cost_;}
    Result adjust(Attribute attribute,int delta) {
        if(!active_)return Result::Closed;
        const unsigned i=unsigned(attribute);if(i>=8 || (delta!=1 && delta!=-1))return Result::Limit;
        if(delta>0) {
            if(pending_.values[i]>=99 || pending_.level>=creation_source::maxLevel(source_class_))return Result::Limit;
            const uint32_t next=leveling_source::kLevelCost[pending_.level+1];
            if(next>UINT32_MAX-cost_)return Result::Limit;
            ++pending_.values[i];++pending_.level;cost_+=next;
        } else {
            if(pending_.values[i]<=base_.values[i])return Result::Limit;
            cost_-=leveling_source::kLevelCost[pending_.level];--pending_.level;--pending_.values[i];
        }
        return Result::Ready;
    }
    Result commit(ProgressionState& state) {
        if(!active_)return Result::Closed;
        if(state.revision()!=revision_ || state.stats()!=base_){cancel();return Result::Stale;}
        if(!BonfireController::actionsAvailable(bonfire_,state)){cancel();return Result::Unavailable;}
        if(!pending_.valid(source_class_)){cancel();return Result::Limit;}
        uint64_t checked_cost=0;
        for(unsigned i=base_.level+1;i<=pending_.level;++i)checked_cost+=leveling_source::kLevelCost[i];
        if(checked_cost!=cost_){cancel();return Result::Stale;}
        if(!cost_)return Result::NoChanges;
        if(cost_>state.souls())return Result::InsufficientSouls;
        if(!pending_.valid(source_class_)){cancel();return Result::Limit;}
        state.state_.stats=pending_;state.state_.souls-=cost_;++state.mutation_serial_;
        cancel();return Result::Applied;
    }
private:
    CharacterStats base_{},pending_{};
    uint32_t revision_=0,bonfire_=0,cost_=0;
    uint16_t source_class_=3001;
    bool active_=false;
};
}
