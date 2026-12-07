#pragma once
#include <cmath>
#include <cstdint>

namespace ds::gameplay {
// Observes an existing TAE melee window and CombatWorld's actual sweep results. This does not
// choose attacks or deal damage. A cancelled/unevaluated window is never reported as a miss.
class AttackWindowFeedback {
public:
    void cancel() {resolved_=true;}
    void sample(float time,float start,float end,uint32_t contacts) {
        if(resolved_ || !valid(time,end) || !std::isfinite(start) || start<0 || start>end ||
           time<start || time>end)return;
        sampled_=true;contact_=contact_ || contacts!=0;
    }
    // Exactly one edge, after the last active frame. A block or contact with another target
    // conservatively suppresses MissSwing; native per-opponent miss semantics remain unknown.
    bool resolveMiss(float time,float end) {
        if(resolved_ || !valid(time,end) || time<=end)return false;
        resolved_=true;
        return sampled_ && !contact_;
    }
private:
    static bool valid(float time,float end) {
        return std::isfinite(time)&&std::isfinite(end)&&time>=0&&end>=0;
    }
    bool sampled_=false,contact_=false,resolved_=false;
};
} // namespace ds::gameplay
