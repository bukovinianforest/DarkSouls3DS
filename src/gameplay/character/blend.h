#pragma once
#include "blend_source_tables.h"
#include <algorithm>
#include <iterator>

namespace ds::gameplay {
// Seconds until the pose is the clip's own, from the pose shown when it starts (TAE event 16 of the player's clips).
inline float blendSeconds(uint32_t clip) {
    using namespace blend_source;
    const auto* row=std::lower_bound(std::begin(kBlends),std::end(kBlends),clip,[](const Blend& b,uint32_t id){return b.clip<id;});
    return float(row!=std::end(kBlends) && row->clip==clip?unsigned(row->frames):kUsual)/30.f;
}
}  // namespace ds::gameplay
