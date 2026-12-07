#pragma once
#include "engine/core/finite.h"
#include <cmath>

namespace ds::gameplay {
// Consumes the existing normalized right axis. Port hysteresis, not a new device
// calibration: one tilt per neutral, no repeat timer or per-frame target search.
class LockSwitchInput {
public:
    void reset() { armed_=false; }
    int sample(bool enabled,float horizontal,bool left_press,bool right_press) {
        if(!enabled || !ds::isFinite(horizontal)){reset();return 0;}
        const float magnitude=std::fabs(horizontal);
        if(magnitude<=.25f)armed_=true;
        int analog=0;
        if(magnitude>=.65f && armed_) {
            analog=horizontal<0?-1:1;armed_=false;
        }
        // D-pad wins, including an opposite analog edge. Consume both so an
        // accessory hold cannot produce a delayed second switch next frame.
        if(left_press || right_press) {
            if(magnitude>.25f)armed_=false;
            return left_press==right_press?0:left_press?-1:1;
        }
        return analog;
    }
private:
    bool armed_=false;
};
} // namespace ds::gameplay
