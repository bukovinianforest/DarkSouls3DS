#pragma once
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"

namespace ds::visuals {
// Source role, not mask emptiness alone, determines whether the probe can pass
// through a surface. The physics world and its enabled parts are not changed.
inline bool zoneOverlay(const dsf::CollPart& part) {
    if (part.flags & (dsf::kCollPartObject|dsf::kCollPartNeighbour)) return true;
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
    // One ray that passes overlays: restarting below each would step over a floor lying right under water.
    RayHit hit;
    if(!world.raycast(eye+Vec3(0,0.5f,0),Vec3(0,-1,0),80,&hit,zoneOverlay))return -1;
    const auto* g=world.data()->parts[hit.part].display_groups;
    return (g[0]|g[1]|g[2]|g[3]) ? int(hit.part) : -1;
}
// The same answer through the triangle tree. The world's grid is a flat one: in a map as tall as the Great Hollow its
// ray asks every floor of the column, on every frame.
inline int visualPartBelow(const CollisionQuery& query,const CollisionData& data,const Vec3& eye) {
    CollisionFilter floors;
    floors.include_zone_only=true;
    floors.accept=[](uint32_t triangle,void* user) {
        const auto& d=*static_cast<const CollisionData*>(user);
        return !zoneOverlay(d.parts[d.triangles[triangle].part]);
    };
    floors.user=const_cast<CollisionData*>(&data);
    CollisionHit hit;
    // The floor is nearly always right below the eye of whoever stands there: a short ray first, which stays inside the
    // window the player's collision keeps (collision_window.h). What it meets is what the long one would meet.
    const Vec3 from=eye+Vec3(0,0.5f,0),down(0,-1,0);
    if(!query.raycast(from,down,2.6f,floors,&hit) && !query.raycast(from,down,80,floors,&hit))return -1;
    const auto* g=data.parts[hit.surface.part].display_groups;
    return (g[0]|g[1]|g[2]|g[3]) ? int(hit.surface.part) : -1;
}
} // namespace ds::visuals
