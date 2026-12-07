#include "treasure_visuals.h"
#include "engine/core/finite.h"
#include <cmath>
#include <cstring>

namespace ds::visuals {
static void coreQuad(Vec3 position,float width,float height,const uint8_t* color,Vec3 right,Vec3 up,SurfaceVertex* out) {
    constexpr unsigned indices[]={0,1,2,0,2,3};
    constexpr float low=0.5f/128,high=1-low;
    constexpr float uv[][2]={{low,low},{high,low},{high,high},{low,high}};
    const Vec3 x=right*(width*.5f),y=up*(height*.5f);
    const Vec3 corners[]={position-x-y,position+x-y,position+x+y,position-x+y};
    for(unsigned i=0;i<6;++i) {
        const unsigned j=indices[i];auto& v=out[i];
        v.position[0]=corners[j].x;v.position[1]=corners[j].y;v.position[2]=corners[j].z;
        std::memcpy(v.color,color,4);v.uv[0]=uv[j][0];v.uv[1]=uv[j][1];
    }
}
unsigned treasureVertices(const TreasureFrame& frame,float age,Vec3 right,Vec3 up,SurfaceVertex* out,unsigned capacity) {
    if(!out || !isFinite(age) || age<0)return 0;
    unsigned used=0;
    // Original core is a single frame; half-texel inset avoids sampling outside
    // the image. Native depth bias/soft intersection is deliberately not mimicked.
    for(unsigned i=0;i<frame.count && i<TreasureFrame::kCapacity;++i) {
        const auto& p=frame.points[i];const auto& s=treasure_source::kCores[p.recovery?1:0];
        if(!isFinite(p.position.x)||!isFinite(p.position.y)||!isFinite(p.position.z))continue;
        if(used+6>capacity)break;
        const float phase=std::fmod(age,s.period)/s.period;
        const float triangle=1-std::fabs(2*phase-1);
        const uint8_t color[]={uint8_t(s.r*255),uint8_t(s.g*255),uint8_t(s.b*255),
            uint8_t((s.alpha_low+(s.alpha_high-s.alpha_low)*triangle)*255)};
        coreQuad(p.position,s.width,s.height,color,right,up,out+used);used+=6;
    }
    return used;
}
unsigned coatingVertices(const CoatingFrame& frame,Vec3 right,Vec3 up,SurfaceVertex* out,unsigned capacity) {
    const auto* core=weapon_fx_source::core(frame.goods);
    if(!out || !core || !isFinite(frame.age) || frame.age<0)return 0;
    const uint8_t color[]={uint8_t(core->r*255),uint8_t(core->g*255),uint8_t(core->b*255),
        uint8_t(std::fmin(1.f,frame.age/core->fade)*255)};
    unsigned used=0;
    for(unsigned i=0;i<frame.count && i<CoatingFrame::kCapacity;++i) {
        const auto& p=frame.points[i];
        if(!isFinite(p.x)||!isFinite(p.y)||!isFinite(p.z))continue;
        if(used+6>capacity)break;
        coreQuad(p,core->width,core->height,color,right,up,out+used);used+=6;
    }
    return used;
}
} // namespace ds::visuals
