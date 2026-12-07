#pragma once
#include "engine/math3d.h"
#include "gameplay/progression/world_maps.h"
#include "gameplay/progression/burg_source_tables.h"
#include "gameplay/core/world_collision.h"
#include <cmath>
namespace ds::runtime {
// A last movement frame may already overhang the old map's floor edge. Retain
// an actually ray-supported anchor before unloading, using the destination
// admission query and unchanged distances. Only a failed load uses it.
class BurgDepartureAnchor {
public:
    void observe(const Vec3& feet,const gameplay::WorldCollision& collision) {
        gameplay::SurfaceHit floor;
        if(collision.ground(feet+Vec3(0,.4f,0),.8f,&floor) && floor.normal.y>=.65f) {
            position_=feet;valid_=true;
        }
    }
    bool valid()const{return valid_;}
    const Vec3& position()const{return position_;}
private:
    Vec3 position_{};bool valid_=false;
};
// The aperture is the continuous source HKX floor edge. Its small vertical margin admits
// HKX stair-height differences, not arbitrary floors above/below the passage.
inline float burgSeamSide(const Vec3& p) {
    using namespace gameplay::burg_source;
    return dot(p-(vec3(kSeamA)+vec3(kSeamB))*.5f,vec3(kIntoBurg));
}
inline bool crossesBurgSeam(uint32_t map,const Vec3& from,const Vec3& to) {
    using namespace gameplay;
    if(map!=world_maps::Firelink && map!=world_maps::Burg)return false;
    // Source HKX floors overlap in navigation, but their physical edges have
    // a small gap. Admit the receiving floor in each direction, rather than
    // request Firelink while the feet centre is still outside its triangles.
    // This changes the handoff predicate only: position and collision stay live.
    const Vec3 start=map==world_maps::Burg?vec3(burg_source::kFirelinkSeamA):vec3(burg_source::kSeamA);
    const Vec3 end=map==world_maps::Burg?vec3(burg_source::kFirelinkSeamB):vec3(burg_source::kSeamB);
    const Vec3 edge=end-start;
    Vec3 normal=normalize(Vec3(-edge.z,0,edge.x));
    if(dot(normal,vec3(burg_source::kIntoBurg))<0)normal=normal*-1.f;
    const float a=dot(from-start,normal),b=dot(to-start,normal);
    if(map==world_maps::Firelink ? !(a<=0 && b>0) : !(a>=0 && b<0))return false;
    if(length(to-from)>1.0f)return false; // not a normal movement step
    const Vec3 hit=from+(to-from)*(a/(a-b));
    const float fraction=dot(hit-start,edge)/dot(edge,edge);
    return fraction>=0 && fraction<=1 && std::fabs(hit.y-(start.y+end.y)*.5f)<=.75f;
}
// Second existing MSB connection: Firelink h0031B2_0001 -> map10_01,
// joining its h0031B2 floor to Burg h1127B1. The aperture is the original
// H-bank triangle39737 outer edge; no geometry or new route is synthesized.
inline float merchantSeamSide(const Vec3& p) {
    const Vec3 a(-103.99468994f,-33.70009613f,41.30539703f);
    const Vec3 n(-.52991823f,0,-.84804874f);
    return dot(p-a,n);
}
inline bool crossesMerchantSeam(uint32_t map,const Vec3& from,const Vec3& to) {
    using namespace gameplay;
    if(map!=world_maps::Firelink && map!=world_maps::Burg)return false;
    const Vec3 a(-103.99468994f,-33.70009613f,41.30539703f);
    const Vec3 b(-105.00354004f,-33.70009995f,41.93579483f);
    const Vec3 n(-.52991823f,0,-.84804874f);
    // Return only after the feet centre is inside Firelink's existing floor.
    const Vec3 start=map==world_maps::Burg?a-n*.12f:a;
    const Vec3 edge=b-a;
    const float before=dot(from-start,n),after=dot(to-start,n);
    if(map==world_maps::Firelink?!(before<=0 && after>0):!(before>=0 && after<0))return false;
    if(length(to-from)>1.f)return false;
    const Vec3 hit=from+(to-from)*(before/(before-after));
    const float fraction=dot(hit-start,edge)/dot(edge,edge);
    return fraction>=0 && fraction<=1 && std::fabs(hit.y-a.y)<=.75f;
}

}
