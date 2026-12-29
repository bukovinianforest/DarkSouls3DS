#include "treasure_visuals.h"
#include "engine/core/finite.h"
#include <cmath>
#include <cstring>
#include <iterator>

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
        if(p.stone) {
            // The item's text names seven colours in turn; the hues, the size and the pace are the port's.
            constexpr float hue[7][3]={{1,.35f,.3f},{1,.65f,.25f},{1,.95f,.4f},{.4f,1,.45f},{.35f,.9f,1},{.4f,.5f,1},{.85f,.45f,1}};
            const float at=std::fmod(age*.7f+float(i)*1.7f,7.f);
            const unsigned from=unsigned(at)%7,to=(from+1)%7;const float t=at-std::floor(at);
            uint8_t colour[4]={0,0,0,235};
            for(unsigned k=0;k<3;++k)colour[k]=uint8_t((hue[from][k]+(hue[to][k]-hue[from][k])*t)*255);
            coreQuad(p.position,.22f,.22f,colour,right,up,out+used);used+=6;
            continue;
        }
        const float phase=std::fmod(age,s.period)/s.period;
        const float triangle=1-std::fabs(2*phase-1);
        const uint8_t color[]={uint8_t(s.r*255),uint8_t(s.g*255),uint8_t(s.b*255),
            uint8_t((s.alpha_low+(s.alpha_high-s.alpha_low)*triangle)*255)};
        coreQuad(p.position,s.width,s.height,color,right,up,out+used);used+=6;
    }
    return used;
}
unsigned signVertices(const TreasureFrame& frame,float age,SurfaceVertex* out,unsigned capacity) {
    if(!out || !isFinite(age) || age<0)return 0;
    // The port's own drawing, flat on the ground: strokes of the soft core along a hand-written line and one under it.
    // Metres, x across and z along the way the sign faces.
    constexpr float line[][2]={{-.56f,.02f},{-.47f,.20f},{-.42f,.00f},{-.33f,.13f},{-.27f,.01f},{-.17f,.11f},{-.09f,-.02f},{.00f,.22f},{.05f,.01f},
                               {.16f,.12f},{.24f,.00f},{.36f,.14f},{.55f,.05f}};
    constexpr float below[][2]={{-.34f,-.14f},{-.24f,-.05f},{-.17f,-.17f},{-.05f,-.07f},{.04f,-.18f},{.16f,-.08f},{.30f,-.17f}};
    constexpr float under[][2]={{-.48f,-.28f},{-.10f,-.24f},{.26f,-.27f},{.52f,-.22f}};
    constexpr float kWidth=.05f;
    unsigned used=0;
    for(unsigned i=0;i<frame.sign_count && i<TreasureFrame::kMaxSigns;++i) {
        const auto& s=frame.signs[i];
        if(!isFinite(s.position.x)||!isFinite(s.position.y)||!isFinite(s.position.z))continue;
        const float c=std::cos(s.yaw),n=std::sin(s.yaw);
        const auto place=[&](const float (&p)[2]){return s.position+Vec3(c*p[0]+n*p[1],0,-n*p[0]+c*p[1]);};
        const auto stroke=[&](const float (&from)[2],const float (&to)[2],float glow) {
            if(used+6>capacity)return;
            const Vec3 a=place(from),b=place(to);
            const Vec3 way=b-a;const float len=length(way);
            const Vec3 along=way*(1.f/len),across(-along.z,0,along.x);
            const uint8_t color[]={255,236,190,uint8_t(std::fmin(1.f,s.strength*glow)*255)};
            coreQuad(a+way*.5f,len+kWidth*1.6f,kWidth*2.f,color,along,across,out+used);used+=6;
        };
        const auto write=[&](const auto& points,float glow) {
            for(unsigned k=0;k+1<std::size(points);++k)stroke(points[k],points[k+1],glow+.16f*std::sin(age*2.1f+float(k)*.6f));
        };
        write(line,.8f);write(below,.66f);write(under,.5f);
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
