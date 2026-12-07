#pragma once
#include <cmath>

namespace ds::gameplay {
// Default physical stat factor of DSR 0x1402d91d0, not a hand-tuned fixed penalty.
// limit/target are the pinned source floats; the live debug sign override is unsupported.
inline float requirementFactor(unsigned required,unsigned actual,float positive_scaling,
                               float limit,float target) {
    if(actual>=required || !required)return positive_scaling;
    const float coefficient=(target-100.0f)/(1.0f-limit*limit);
    const float deficit=std::fmin((1.0f-float(actual)/float(required))*100.0f,limit);
    const float delta=deficit-limit;
    const float base=100.0f-limit*coefficient*limit;
    return (delta*coefficient*delta+base)/100.0f;
}
inline float combineRequirementFactors(float strength,float dexterity) {
    return strength<1.0f || dexterity<1.0f ? std::fmin(strength,dexterity) : strength+dexterity-1.0f;
}
} // namespace ds::gameplay
