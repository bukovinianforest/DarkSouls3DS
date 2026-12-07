#pragma once
#include <cmath>
#include "equipment_source_tables.h"

namespace ds::gameplay {
// Default per-channel kernel recovered from pinned DSR executable RVA 0x2d7d90.
// Later modifiers/rounding and optional native debug overrides are outside this function.
inline float damageAfterDefense(float attack,float defense) {
    if(!std::isfinite(attack)||!std::isfinite(defense)||attack<=0)return 0;
    const float* x=combat_source::kDamageRatio;
    const float* y=combat_source::kDamageReduction;
    const float ratio=defense>0 ? attack/defense : x[3];
    float reduction;
    if(ratio<x[1]) {
        const float d=ratio-x[0],span=x[1]-x[0];
        reduction=ratio<=x[0] ? y[0] : d*((y[1]-y[0])/(span*span))*d+y[0];
    } else if(ratio<=x[2]) {
        const float d=ratio-x[2],span=x[1]-x[2];
        reduction=d*((y[1]-y[2])/(span*span))*d+y[2];
    } else if(ratio<x[3]) {
        const float d=ratio-x[3],span=x[2]-x[3];
        reduction=d*((y[2]-y[3])/(span*span))*d+y[3];
    } else reduction=y[3];
    return attack*(1-reduction/100);
}
// AtkParam attribute: Neutral4; Slash1, Strike2, Thrust3 (Soulstruct enum).
inline unsigned physicalDefenseIndex(unsigned attribute) {
    return attribute==1 ? 2u : attribute==2 ? 1u : attribute==3 ? 3u : 0u;
}
} // namespace ds::gameplay
