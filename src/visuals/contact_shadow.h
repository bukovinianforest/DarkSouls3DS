#pragma once
#include "engine/collision/collision_query.h"
#include "engine/assets/scene_file.h"

namespace ds::visuals {
struct ShadowCaster { Vec3 feet; float radius=0.65f; };
struct SurfaceVertex { float position[3]; uint8_t color[4]; float uv[2]; };
static_assert(sizeof(SurfaceVertex)==24,"surface vertex stride");
struct ContactShadowInfo {
    uint32_t vertices=0,queries=0,clipped_rays=0,rejected_sectors=0;
    uint32_t receiver_triangles=0;
    bool receiver_overflow=false;
    Vec3 ground;
    float alpha=0;
    bool grounded=false;
};
constexpr uint32_t kContactShadowSectors=12;
constexpr uint32_t kContactShadowVertices=kContactShadowSectors*9;
constexpr uint32_t kContactShadowReceivers=256;
struct ContactShadowInterval {float lo,hi;};
// A floor triangle as the rays of one footprint meet it: its sides in XZ with the inside on the positive
// side, and how far inside each of them the footprint's centre is.
struct ContactShadowFloor {float edge_x[3],edge_z[3],inside[3];};
// One CPU workspace shared by the instance's sequential casters. Allocated once at load,
// not on the main thread's per-frame stack and not in GPU linear memory.
struct ContactShadowScratch {
    ContactShadowScratch(); // fills `direction`
    Vec3 direction[kContactShadowSectors];
    ContactShadowFloor floors[kContactShadowReceivers];
    ContactShadowInterval intervals[kContactShadowReceivers];
};
// A bounded contact footprint on the supporting plane, clipped at walls and tread edges.
// mesh must be the same CollisionData backing collision. Two spatial queries per caster;
// at most 256 nearby receiver/occluder triangles, then local interval/triangle clipping.
// No allocations, collision changes, or renderer dependencies. Capacity is checked before writing.
// This is a local contact decal, not a projected silhouette over several stair treads.
ContactShadowInfo buildContactShadow(const ShadowCaster& caster,const Vec3& eye,
                                    const CollisionQuery& collision,const CollisionData& mesh,
                                    ContactShadowScratch& scratch,SurfaceVertex* out,uint32_t capacity);
} // namespace ds::visuals
