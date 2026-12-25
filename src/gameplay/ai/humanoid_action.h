#pragma once
#include <cmath>
#include <cstdint>

namespace ds::gameplay {
// One-clip actions of an assembled human (combat/people_source.h) besides its strikes and the change of hands: a cast
// and the change of the right-hand weapon. What the action does happens once, at `cue` seconds of its clip.
class HumanoidAction {
public:
    enum class Kind : uint8_t { None, ChangeWeapon, Cast };
    enum class Result : uint8_t { None, Running, Completed, Failed };
    bool start(Kind kind,uint32_t clip,float seconds,float cue,float lifetime,uint8_t choice) {
        if(running() || kind==Kind::None || !clip || !(seconds>0) || !(cue>=0) || !(cue<seconds))return false;
        kind_=kind;clip_=clip;seconds_=seconds;cue_=cue;lifetime_=lifetime;choice_=choice;
        previous_=elapsed_=0;fired_=false;result_=Result::Running;
        return true;
    }
    // Nothing to do: the queued request is over at once.
    void skip() { reset();result_=Result::Completed; }
    // True once, when the clip passes its cue.
    bool sample(uint32_t clip,float time,bool finished,float dt) {
        if(!running())return false;
        elapsed_+=dt;
        if(clip!=clip_ || !(time+.0001f>=previous_) || (lifetime_>0 && elapsed_>=lifetime_)){cancel();return false;}
        previous_=time;
        const bool cue=!fired_ && (time>=cue_ || finished);
        fired_|=cue;
        if(finished)result_=Result::Completed;
        return cue;
    }
    void cancel() { if(running())result_=Result::Failed; }
    void reset() { kind_=Kind::None;result_=Result::None;clip_=0; }
    bool running()const { return result_==Result::Running; }
    Result result()const { return result_; }
    Kind kind()const { return kind_; }
    uint8_t choice()const { return choice_; }   // the weapon slot, or the spell slot
private:
    float seconds_=0,cue_=0,lifetime_=0,previous_=0,elapsed_=0;
    uint32_t clip_=0;
    Kind kind_=Kind::None;
    Result result_=Result::None;
    uint8_t choice_=0;
    bool fired_=false;
};
} // namespace ds::gameplay
