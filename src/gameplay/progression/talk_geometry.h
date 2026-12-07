#pragma once
#include "talk_geometry_source.h"
#include "engine/core/finite.h"
#include "engine/math3d.h"
#include <cmath>

namespace ds::gameplay {
// Talk query1/8. This is a source metric, not an angle in degrees. The native
// query substitutes normalized delta.y into the facing vector before the dot.
struct TalkGeometry {
    float distance=0,metric=0;
    bool valid=false;
    static TalkGeometry sample(Vec3 player,Vec3 self,float player_yaw) {
        if(!isFinite(player.x)||!isFinite(player.y)||!isFinite(player.z)||
           !isFinite(self.x)||!isFinite(self.y)||!isFinite(self.z)||!isFinite(player_yaw))return {};
        Vec3 d=self-player;
        const float distance=std::sqrt((d.x*d.x+d.z*d.z)+d.y*d.y);
        if(!isFinite(distance))return {};
        d=distance>0?Vec3(d.x/distance,d.y/distance,d.z/distance):Vec3{};
        // CharacterController forward is (-sin(yaw),0,-cos(yaw)). Preserve the
        // source query's vertical term and its un-clamped (possibly negative) result.
        const float product=(-std::sin(player_yaw)*d.x+d.y*d.y)-std::cos(player_yaw)*d.z;
        const float metric=(1.0f-product)*talk_geometry_source::kMetricScale;
        return {distance,metric,isFinite(metric)};
    }
    bool within(float maximum_distance,float maximum_metric)const {
        return valid && isFinite(maximum_distance) && isFinite(maximum_metric) &&
            maximum_distance>=0 && distance<=maximum_distance && metric<=maximum_metric;
    }
};
}
