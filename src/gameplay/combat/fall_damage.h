#pragma once
#include "engine/core/finite.h"
#include "gameplay/combat/fall_source_tables.h"
#include <cmath>
#include <cstdint>

namespace ds::gameplay {
// Native 2dda80: actual equipped weight, independent of maximum load or DEX.
inline float sourceFallWeight(float weight) {
    if(!isFinite(weight) || weight<0)return 0;
    const float value=weight>fall_source::kWeightDivisor ? fall_source::kWeightX[0] :
        std::fmax(fall_source::kWeightX[0],std::fmin(fall_source::kWeightX[4],
            (1.f-weight/fall_source::kWeightDivisor)*fall_source::kWeightDivisor));
    for(unsigned i=0;i<4;++i)if(value>=fall_source::kWeightX[i] && value<=fall_source::kWeightX[i+1])
        return (fall_source::kWeightY[i+1]-fall_source::kWeightY[i])/
            (fall_source::kWeightX[i+1]-fall_source::kWeightX[i])*(value-fall_source::kWeightX[i])+fall_source::kWeightY[i];
    return 0;
}
inline float sourceFallRate(float height,float weight) {
    if(!isFinite(height) || !isFinite(weight) || weight<0 || height<fall_source::kSafeHeight)return 0;
    if(height>=fall_source::kLethalHeight)return 1;
    return std::pow(height/fall_source::kHeightDivisor,fall_source::kExponent)*sourceFallWeight(weight);
}
inline uint32_t sourceFallHpLoss(float height,float weight,uint32_t maximum) {
    const float rate=sourceFallRate(height,weight);
    if(rate>=1)return maximum;
    const float loss=float(maximum)*rate;
    return loss>0?uint32_t(loss):0; // source cvttss2si, before runtime HP scaling
}
} // namespace ds::gameplay
