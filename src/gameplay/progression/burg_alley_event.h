#pragma once
#include "progression_state.h"
#include "burg_ambush_source_tables.h"
namespace ds::gameplay {
// Narrow adapter for m10_01_00_00 EMEVD11010111. Uses the existing source
// region query, actor/animation owners and persistent flag store, not an interpreter.
class BurgAlleyEvent {
public:
    static constexpr uint32_t kEvent=burg_ambush_source::kEvent,kActor=burg_ambush_source::kActor,
        kObject=burg_ambush_source::kObject,kTrigger=burg_ambush_source::kTrigger,
        kAnchor=burg_ambush_source::kAnchor,kObjectState=burg_ambush_source::kObjectState;
    enum class Phase : uint8_t { Waiting,Kick,Opening,AfterOpen,Complete,Failed };
    enum Command : uint8_t { None=0,ActorKick=1,ObjectKick=2,Opened=4,ObjActRestored=8 };
    void load(const ProgressionState& p) {
        phase_=p.flag(kEvent)?Phase::Complete:Phase::Waiting;elapsed_=0;
        restored_open_=p.flag(kObjectState);
    }
    bool restoreOpen() const { return restored_open_; }
    bool aiEnabled() const { return phase_!=Phase::Waiting && phase_!=Phase::Failed; }
    Phase phase() const { return phase_; }
    uint8_t tick(float dt,bool inside,bool attacked,bool bindings_ready,bool door_finished,ProgressionState& p) {
        if(!std::isfinite(dt)||dt<0 || !bindings_ready)return None;
        if(phase_==Phase::Complete && door_finished && !p.flag(kObjectState)) {
            // The attacked branch leaves ObjAct enabled. Persist only an actual
            // completed ordinary object animation, never a pre-open shortcut.
            if(!p.setFlag(kObjectState)){phase_=Phase::Failed;return None;}
            restored_open_=true;return Opened;
        }
        if(phase_==Phase::Waiting) {
            if(!inside && !attacked)return None;
            if(!p.setFlag(kEvent)){phase_=Phase::Failed;return None;}
            // LastResult(AND_1) takes precedence when both conditions pass.
            if(attacked){phase_=Phase::Complete;return None;}
            phase_=Phase::Kick;elapsed_=0;return ActorKick;
        }
        if(phase_==Phase::Kick) {
            elapsed_+=dt;
            if(elapsed_>=burg_ambush_source::kDoorDelay){phase_=Phase::Opening;return ObjectKick;}
        } else if(phase_==Phase::Opening && door_finished) {
            if(!p.setFlag(kObjectState)){phase_=Phase::Failed;return None;}
            restored_open_=true;phase_=Phase::AfterOpen;elapsed_=0;return Opened;
        } else if(phase_==Phase::AfterOpen) {
            elapsed_+=dt;if(elapsed_>=burg_ambush_source::kObjActDelay){phase_=Phase::Complete;return ObjActRestored;}
        }
        return None;
    }
    void fail() { phase_=Phase::Failed; }
private:
    Phase phase_=Phase::Waiting;float elapsed_=0;bool restored_open_=false;
};
}
