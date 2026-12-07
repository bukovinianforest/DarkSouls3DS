#pragma once
#include <cstdint>
#include "engine/math3d.h"
#include "engine/core/finite.h"

namespace ds::gameplay {
// EMEVD region + two object dummies. Runtime coordinates; basis vectors are
// columns of the source region rotation after the converter's Z reflection.
struct LineActionSource {
    uint32_t entity, region, face_entity, clip;
    float origin[3], basis[9], minimum[3], maximum[3];
    float line_a[3], line_b[3], face[3];
    float region_y, endpoint_angle, endpoint_distance_squared;
    float segment_distance, parallel_epsilon, outside_facing_angle;
    float collision_start, collision_end, gravity_start, gravity_end, body_start, body_end;
};

inline bool lineActionRegion(const LineActionSource& s,const Vec3& feet) {
    if(!isFinite(feet.x)||!isFinite(feet.y)||!isFinite(feet.z))return false;
    const Vec3 p=feet+Vec3(0,s.region_y,0)-vec3(s.origin);
    for(unsigned i=0;i<3;++i) {
        const float local=dot(p,vec3(s.basis+3*i));
        // FrpgRegionBox::Contains uses strict comparisons, including Y.
        if(!(local>s.minimum[i] && local<s.maximum[i]))return false;
    }
    return true;
}

inline bool lineActionIntersection(const LineActionSource& s,const Vec3& feet,const Vec3& facing) {
    if(!isFinite(feet.x)||!isFinite(feet.z)||!isFinite(facing.x)||!isFinite(facing.z))return false;
    const float dx=s.line_b[0]-s.line_a[0],dz=s.line_b[2]-s.line_a[2];
    const float ax=s.line_a[0]-feet.x,az=s.line_a[2]-feet.z;
    const float bx=s.line_b[0]-feet.x,bz=s.line_b[2]-feet.z;
    const float d2=dx*dx+dz*dz,f2=facing.x*facing.x+facing.z*facing.z;
    if(!(d2>0 && f2>0) || !isFinite(d2)||!isFinite(f2))return false;
    const float u=-(ax*dx+az*dz),v=bx*dx+bz*dz;
    const auto endpoint=[&](float x,float z,float projection) {
        const float distance2=x*x+z*z;
        return distance2>0 && distance2<=s.endpoint_distance_squared &&
            projection/(std::sqrt(d2)*std::sqrt(distance2))>=std::cos(s.endpoint_angle);
    };
    if(u<0) {if(!endpoint(ax,az,u))return false;}
    else if(v<0) {if(!endpoint(bx,bz,v))return false;}
    else if(std::fabs(ax*dz-az*dx)/std::sqrt(d2)>s.segment_distance)return false;
    const float determinant=facing.x*dz-facing.z*dx;
    if(!(std::fabs(determinant)>s.parallel_epsilon))return false;
    const float ray=(ax*dz-az*dx)/determinant;
    if(!(ray>0))return false;
    const float segment=(facing.z*ax-facing.x*az)/determinant;
    if(segment>=0 && segment<=1)return true;
    const float x=segment<0?ax:bx,z=segment<0?az:bz;
    const float distance2=x*x+z*z;
    return distance2>0 && (facing.x*x+facing.z*z)/(std::sqrt(f2)*std::sqrt(distance2))>=
        std::cos(s.outside_facing_angle);
}

inline bool lineActionGeometry(const LineActionSource& s,const Vec3& feet,float yaw) {
    return isFinite(yaw) && lineActionRegion(s,feet) &&
        lineActionIntersection(s,feet,Vec3(-std::sin(yaw),0,-std::cos(yaw)));
}
} // namespace ds::gameplay
