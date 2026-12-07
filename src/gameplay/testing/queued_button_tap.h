#pragma once
#include <cstdint>
#include "button_tap.h"
namespace ds::gameplay {
// Input-only adapter: reuse the existing two-poll tap. Keep requests made on a
// release/physical-input frame until a fresh press is possible. Physical events
// own their frame; this adapter never removes or rewrites their masks.
class QueuedButtonTap {
public:
    ButtonTap::Edges tick(bool request,bool physical_event,bool cancel=false) {
        if(cancel)pending_=0;
        else if(request) {
            if(pending_<kPending)++pending_;
            else ++rejected_; // bounded input queue, never silently lose overflow
        }
        const auto edge=tap_.tick(pending_!=0 && !cancel,physical_event);
        if(edge.down)--pending_;
        return edge;
    }
    uint32_t rejected()const{return rejected_;}
    // One button owner for a queued tap and a continuous run hold. A tap during
    // a hold first releases that hold, then emits down/up, then starts a fresh
    // hold with a new down edge. Never report held+up or down+up together.
    ButtonTap::Edges tickHeld(bool request,bool hold,bool physical_event,bool cancel=false) {
        const auto edge=tick(request,physical_event || held_,cancel);
        if(physical_event){held_=false;return {};}
        if(held_) {
            if(!hold || pending_ || cancel){held_=false;return {false,false,true};}
            return {false,true,false};
        }
        if(edge.down || edge.up)return edge;
        if(hold && !pending_ && !cancel){held_=true;return {true,true,false};}
        return {};
    }
    static constexpr uint8_t kPending=8;
private:
    ButtonTap tap_;
    uint8_t pending_=0;
    uint32_t rejected_=0;
    bool held_=false;
};
}
