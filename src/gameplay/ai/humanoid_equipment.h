#pragma once
#include "humanoid_motion.h"
#include <cmath>

namespace ds::gameplay {
// The NPC's authoritative hand state. The existing Action GOAL and animation
// clock drive this adapter; a queued NPC_ATK_SwitchWep never changes mode.
// c0000 machine1: 199->203 enters right-two-hand on exit199;
// 185->188 returns to one-hand on exit188. No durations come from state IDs.
class HumanoidEquipment {
public:
    enum class Result : uint8_t { None, Running, Completed, Failed };
    bool configure(float one_start,float one_end,float two_start,float two_end) {
        const float times[]={one_start,one_end,two_start,two_end};
        ready_=false;
        for(float t:times)if(!std::isfinite(t)||t<=0)return false;
        for(unsigned i=0;i<4;++i)durations_[i]=times[i];
        ready_=true;reset();return true;
    }
    void reset() { mode_=HumanoidWeaponMode::OneHand;clear(Result::None); }
    void cancel() { if(running())clear(Result::Failed); }
    bool ready()const{return ready_;}
    bool running()const{return result_==Result::Running;}
    Result result()const{return result_;}
    HumanoidWeaponMode mode()const{return ready_?mode_:HumanoidWeaponMode::Unbound;}
    uint32_t activeClip()const{return running()?expectedClip():0;}
    // Caller must have admitted a source cancel from the second transition
    // clip. ESD exit188 commits1H even when its remaining tail is cancelled.
    bool exitAfterSourceCancel(uint32_t clip) {
        if(!running() || phase_!=1 || clip!=expectedClip())return false;
        if(!to_two_)mode_=HumanoidWeaponMode::OneHand;
        clear(Result::Completed);return true;
    }
    uint32_t start(uint32_t request,float lifetime) {
        if(!ready_ || running() || request!=8 || !std::isfinite(lifetime) ||
           (lifetime<=0 && lifetime!=-1))return 0;
        if(mode_!=HumanoidWeaponMode::OneHand && mode_!=HumanoidWeaponMode::RightTwoHand)return 0;
        to_two_=mode_==HumanoidWeaponMode::OneHand;
        phase_=0;previous_=elapsed_=0;lifetime_=lifetime;result_=Result::Running;
        return expectedClip();
    }
    uint32_t sample(uint32_t clip,float time,bool finished,float dt) {
        if(!running())return 0;
        const unsigned index=(to_two_?2u:0u)+phase_;
        if(clip!=expectedClip() || !std::isfinite(time)||time<0 ||
           !std::isfinite(dt)||dt<0 || time+.0001f<previous_ ||
           time>durations_[index]+.001f || (finished && time+.001f<durations_[index])) {
            cancel();return 0;
        }
        elapsed_+=dt;previous_=time;
        if(!std::isfinite(elapsed_) || (lifetime_>0 && elapsed_>=lifetime_)) {cancel();return 0;}
        if(!finished)return 0;
        // Only the reviewed ESD exit command commits the hand state.
        if(to_two_ && phase_==0)mode_=HumanoidWeaponMode::RightTwoHand;
        if(!to_two_ && phase_==1)mode_=HumanoidWeaponMode::OneHand;
        if(phase_==1) {clear(Result::Completed);return 0;}
        phase_=1;previous_=0;return expectedClip();
    }
private:
    uint32_t expectedClip()const{return to_two_?(phase_?30u:91u):(phase_?86u:40u);}
    void clear(Result result) {result_=result;phase_=0;previous_=elapsed_=lifetime_=0;}
    float durations_[4]{},previous_=0,elapsed_=0,lifetime_=0;
    HumanoidWeaponMode mode_=HumanoidWeaponMode::Unbound;
    Result result_=Result::None;
    uint8_t phase_=0;
    bool ready_=false,to_two_=false;
};
} // namespace ds::gameplay
