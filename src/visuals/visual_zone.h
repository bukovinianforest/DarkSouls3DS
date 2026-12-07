#pragma once
#include "engine/collision/collision_world.h"

namespace ds::visuals {
// Source role, not mask emptiness alone, determines whether the probe can pass
// through a surface. The physics world and its enabled parts are not changed.
inline bool zoneOverlay(const dsf::CollPart& part) {
    if (part.flags & dsf::kCollPartObject) return true;
    if (!(part.flags & dsf::kCollPartSourceFilter)) return false; // legacy/unknown solid
    const unsigned filter=(part.flags & dsf::kCollPartFilterMask)>>dsf::kCollPartFilterShift;
    if (filter==9 || filter==16) return true; // original Water_A / Water_B
    const bool empty=!(part.display_groups[0]|part.display_groups[1]|part.display_groups[2]|part.display_groups[3]);
    return empty && (filter==20 || filter==23); // nonempty exits own their source zone
}
// Retain the previous valid map-local zone on unknown/unmarked solid floors or
// brief loss of support. Never probe through an unknown floor into a basement.
// The trailing argument is retained for existing callers; DSC2 is map-independent.
inline int visualPartBelow(const CollisionWorld& world,const Vec3& eye,bool = false) {
    if(!world.valid())return -1;
    RayHit hit;Vec3 from=eye+Vec3(0,0.5f,0);float left=80;
    for(int i=0;i<16 && world.raycastDown(from,left,&hit);++i) {
        const auto& part=world.data()->parts[hit.part];
        if(!zoneOverlay(part)) {
            const auto* g=part.display_groups;
            return (g[0]|g[1]|g[2]|g[3]) ? int(hit.part) : -1;
        }
        left-=(from.y-hit.point.y)+0.01f;from.y=hit.point.y-0.01f;
        if(left<=0)break;
    }
    return -1;
}
} // namespace ds::visuals
