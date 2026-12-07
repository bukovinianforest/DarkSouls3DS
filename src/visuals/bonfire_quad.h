#pragma once
#include "contact_shadow.h"
#include "lighting/lighting_types.h"
#include <cmath>
#include <cstring>

namespace ds::visuals {
// Bounded atlas billboard for already validated LFLM records. No allocation,
// collision query, animation event or progression mutation.
inline bool bonfireQuad(const dsl::FlameRecord& f,float seconds,Vec3 camera_right,SurfaceVertex* out) {
    if(!out || !std::isfinite(seconds) || seconds<0 || !std::isfinite(f.cycle_seconds) || f.cycle_seconds<=0 ||
       f.columns!=8 || f.rows!=8)return false;
    camera_right.y=0;
    const float n=length(camera_right);
    camera_right=n>0.001f ? camera_right*(1/n) : Vec3(1,0,0);
    const uint32_t frame=uint32_t(std::fmod(seconds,f.cycle_seconds)/f.cycle_seconds*64)%64;
    const float u0=(float(frame%8)*32+.5f)/256,u1=u0+31.0f/256;
    const float v1=1-(float(frame/8)*32+.5f)/256,v0=v1-31.0f/256;
    const Vec3 base(f.pos[0],f.pos[1],f.pos[2]),half=camera_right*(f.width*.5f),up(0,f.height,0);
    const Vec3 p[4]={base-half,base+half,base+half+up,base-half+up};
    const float uv[4][2]={{u0,v0},{u1,v0},{u1,v1},{u0,v1}};
    constexpr uint8_t indices[]={0,1,2,0,2,3};
    for(int i=0;i<6;++i) {
        auto& v=out[i];const int j=indices[i];
        v.position[0]=p[j].x;v.position[1]=p[j].y;v.position[2]=p[j].z;
        std::memcpy(v.color,f.color,4);std::memcpy(v.uv,uv[j],8);
    }
    return true;
}
} // namespace ds::visuals
