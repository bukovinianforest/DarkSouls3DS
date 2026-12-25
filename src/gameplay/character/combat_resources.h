#pragma once
#include <cmath>
#include <cstdint>

namespace ds::gameplay {
// DSR RVA2dd220 (player adapter35fbd0). Queried only after the native
// pre-impact SP<=guard-cost test. These are damage-level/motion thresholds,
// not damage multipliers.
inline bool sourceGuardBreakRemovesGuard(unsigned damage_level,unsigned weapon_motion,
                                        int stamina,bool requirements_met,bool two_handed=false) {
    if(!requirements_met)return true;
    int threshold=-1000;
    if(damage_level==4)threshold=weapon_motion==47?130:weapon_motion==48?140:200;
    else if(damage_level==6 || damage_level==7)
        threshold=weapon_motion==47?115:weapon_motion==48?125:155;
    if(two_handed)threshold-=20;
    return stamina<threshold; // native setl: equality retains guard
}

// TAE225 writes an unsigned byte to the native action controller. Storage is
// bounded and copied during clip binding, never allocated during simulation.
struct StaminaTrack {
    static constexpr unsigned kMaxWindows=8;
    struct Window { float start=0,end=0; uint8_t percent=100; };
    bool bound=false;
    uint8_t count=0;
    Window windows[kMaxWindows]{};
    bool valid(float duration) const {
        if(count>kMaxWindows)return false;
        for(unsigned i=0;i<count;++i) {
            const auto& w=windows[i];
            if(!std::isfinite(w.start)||!std::isfinite(w.end)||w.start<0||w.start>=w.end||w.end>duration+0.0001f)return false;
            for(unsigned j=0;j<i;++j)
                if(w.start<windows[j].end && windows[j].start<w.end)return false;
        }
        return true;
    }
    unsigned percent(float time) const {
        for(unsigned i=0;i<count;++i)
            if(time>=windows[i].start && time<windows[i].end)return windows[i].percent;
        return 100;
    }
};

// Default native poise bucket (Chr250/258/25c/260/261). Effect overrides and
// hyperarmor are deliberately not manufactured. TAE0/71 holds the broken bucket.
class PoiseState {
public:
    void reset(float maximum) { current_=previous_max_=maximum;overflow_=0;timer_=-0.01f;broken_=false; }
    float current() const { return current_; }
    float delay() const { return timer_; }
    void update(float dt,float maximum,float recovery,bool hold_reset) {
        if(broken_) {
            if(!hold_reset){current_=maximum;broken_=false;}
        } else if(timer_>=0) {
            timer_-=dt;
            if(timer_<=0)current_=maximum;
        } else if(timer_>=-1)current_=maximum;
        else if(previous_max_!=maximum)timer_=recovery;
        previous_max_=maximum;
    }
    bool hit(float damage,float maximum,float recovery) {
        if(!std::isfinite(damage)||damage<0||!std::isfinite(maximum)||maximum<0||!std::isfinite(recovery)||recovery<0)return false;
        float value=std::fmin(maximum,current_)-damage;
        bool broke=false;
        if(value<=0 && overflow_>=0) {
            overflow_+=value;
            if(overflow_<=0){overflow_=0;value=0;broke=true;}
        }
        timer_=recovery;
        current_=std::fmax(0.f,std::fmin(maximum,value));
        if(broke){timer_=-0.01f;broken_=true;}
        return broke;
    }
private:
    float current_=0,previous_max_=0,overflow_=0,timer_=-0.01f;
    bool broken_=false;
};
} // namespace ds::gameplay
