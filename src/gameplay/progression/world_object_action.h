#pragma once
#include <cmath>
#include <cstdint>
namespace ds::gameplay {
// One map-owned source event action, borrowing the existing AnimationSystem.
// The source delay admits object playback; only real animation completion
// registers the ladder. No guessed duration completes the event.
class WorldObjectAction {
public:
    enum class Phase:uint8_t {Dormant,Delay,Playing,Complete,Failed};
    void load(bool completed){phase_=completed?Phase::Complete:Phase::Dormant;elapsed_=0;}
    bool begin(){if(phase_!=Phase::Dormant)return false;phase_=Phase::Delay;elapsed_=0;return true;}
    bool tick(float dt,float source_delay,bool available,bool finished){
        if(!std::isfinite(dt)||dt<0||!std::isfinite(source_delay)||source_delay<0)return false;
        if(!active())return false;
        if(!available){phase_=Phase::Failed;return false;}
        if(phase_==Phase::Delay){elapsed_+=dt;if(elapsed_+1e-6f>=source_delay){phase_=Phase::Playing;return true;}}
        else if(finished)phase_=Phase::Complete;
        return false;
    }
    void fail(){phase_=Phase::Failed;}
    bool active()const{return phase_==Phase::Delay||phase_==Phase::Playing;}
    bool complete()const{return phase_==Phase::Complete;}
    Phase phase()const{return phase_;}
private:Phase phase_=Phase::Dormant;float elapsed_=0;
};
}
