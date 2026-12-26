// Which placed effects a view shows and the cards they are drawn with. Host-buildable (tests/effects).
#pragma once
#include "contact_shadow.h"
#include "engine/scene/scene.h"
#include "map_effects_file.h"
#include <algorithm>
#include <cmath>

namespace ds::visuals {
constexpr uint32_t kMaxShownEffects=24,kEffectCardVertices=12;
struct ShownEffect { uint16_t placed;float distance; };

// The nearest placed effects in view, the farthest first. `off` has a bit per placed effect a script has put out.
inline uint32_t pickEffects(const EffectsData& d,const uint32_t* off,const VisParams& vis,ShownEffect* out) {
    uint32_t count=0;
    for(uint32_t i=0;i<d.placed_count;++i) {
        const auto& p=d.placed[i];const auto& b=d.books[p.book];
        const Vec3 at(p.position[0],p.position[1],p.position[2]),to=at-vis.eye;
        const float near2=dot(to,to),reach=vis.draw_distance+b.width;
        if(near2>reach*reach || (off && off[i/32]>>(i%32)&1))continue;
        if(count==kMaxShownEffects && near2>=out[0].distance)continue;
        if(vis.use_draw_groups) {
            uint32_t shared=0,any=0;
            for(int g=0;g<4;++g){shared|=p.groups[g]&vis.draw_groups[g];any|=p.groups[g];}
            if(!shared && any)continue;
        }
        const float lo[3]={at.x-b.width*.5f,at.y+b.bottom,at.z-b.width*.5f},hi[3]={at.x+b.width*.5f,at.y+b.bottom+b.height,at.z+b.width*.5f};
        if(!vis.frustum.intersectsAabb(lo,hi))continue;
        if(count==kMaxShownEffects){for(uint32_t k=1;k<count;++k)out[k-1]=out[k];--count;}   // the farthest gives way
        uint32_t k=count++;
        for(;k>0 && out[k-1].distance<near2;--k)out[k]=out[k-1];
        out[k]={uint16_t(i),near2};
    }
    for(uint32_t i=0;i<count;++i)out[i].distance=std::sqrt(out[i].distance);
    return count;
}

// Share of an effect the eye still sees when it comes near: the game's particles fade out before they fill the view
// (gVC_DistanceFadeInfo of its billboard shader; its distances are not known, so these are the port's own).
template<class Book> inline float effectNear(const Book& b,const PlacedEffect& p,const Vec3& eye) {
    const float x=eye.x-p.position[0],z=eye.z-p.position[2],low=p.position[1]+b.bottom,high=low+b.height;
    const float y=eye.y<low ? low-eye.y : eye.y>high ? eye.y-high : 0.f,whole=.8f*std::max(b.width,std::min(b.height,2*b.width));
    return std::min(1.f,std::max(0.f,(std::sqrt(x*x+y*y+z*z)-.2f*whole)/(.8f*whole)));
}

// The blended pixels of all cards stay below kEffectScreens views: the nearest take their share first and what no
// longer fits gives way smoothly. `focal` is the height of the view one metre away, in metres and inverted.
constexpr float kEffectScreens=1.25f;
// The clouds of spray are wider than this. Their share is measured (screenShare), or one that stands beside the view would
// count as a whole view and put out the waterfall before it. Smaller cards keep the estimate, as if in the view's middle.
constexpr float kWideEffect=12.f;
struct EffectFill {
    float left=kEffectScreens;
    template<class Book> float take(const Book& b,float distance,float focal,float aspect) {
        const float k=focal/std::max(distance,.1f);return take(std::min(1.f,b.height*k)*std::min(1.f,b.width*k/aspect));
    }
    float take(float area) {
        if(area<=0)return 0;
        const float seen=area>left ? std::max(0.f,left)/area : 1.f;
        left-=area;return seen;
    }
};

// The card turns about the vertical through the effect's point. It stands in front of that point, towards the eye and that
// much smaller: a wall right behind a torch does not cut its glow.
template<class Book> inline void effectCorners(const Book& b,const PlacedEffect& p,const Vec3& eye,Vec3 right,Vec3 corner[4]) {
    right.y=0;const float n=length(right);right=n>.001f ? right*(1/n) : Vec3(1,0,0);
    Vec3 at(p.position[0],p.position[1],p.position[2]);const Vec3 to=eye-at;const float away=length(to);
    const float ahead=std::min(b.width*.35f,away*.4f),size=away>.01f ? (away-ahead)/away : 1.f;
    if(away>.01f)at+=to*(ahead/away);
    const Vec3 half=right*(b.width*.5f*size),base=at+Vec3(0,b.bottom*size,0),up(0,b.height*size,0);
    corner[0]=base-half;corner[1]=base+half;corner[2]=base+half+up;corner[3]=base-half+up;
}
// Two crossfaded pictures of a flip book on a card, `at_frame` with its fraction; a book that goes round ends in its first.
template<class Book> inline void flipCard(const Book& b,const Vec3 corner[4],float at_frame,bool round,float seen,SurfaceVertex* out) {
    const uint32_t first=std::min(uint32_t(at_frame),uint32_t(b.frames-1));const float next=at_frame-first;
    const float w=float(b.columns*b.pixels),h=float(b.rows*b.pixels);
    constexpr uint8_t order[6]={0,1,2,0,2,3};
    for(uint32_t k=0;k<2;++k) {
        const bool gone=!round && first+k>=b.frames;                                     // past the last picture: nothing
        const uint32_t frame=(first+k)%b.frames;
        const float u0=(float(frame%b.columns*b.pixels)+.5f)/w,u1=u0+(b.pixels-1)/w;
        const float v1=1-(float(frame/b.columns*b.pixels)+.5f)/h,v0=v1-(b.pixels-1)/h;
        const float uv[4][2]={{u0,v0},{u1,v0},{u1,v1},{u0,v1}};
        const uint8_t light=gone ? 0 : uint8_t(std::min(255.f,std::max(0.f,(k ? next : 1-next)*seen*b.brightness*255+.5f)));
        for(int i=0;i<6;++i) {
            auto& v=out[k*6+i];const Vec3& c=corner[order[i]];
            v.position[0]=c.x;v.position[1]=c.y;v.position[2]=c.z;
            for(uint8_t& part:v.color)part=light;
            v.uv[0]=uv[order[i]][0];v.uv[1]=uv[order[i]][1];
        }
    }
}
inline void effectCard(const EffectBook& b,const PlacedEffect& p,uint32_t index,float seconds,const Vec3& eye,const Vec3& right,float seen,SurfaceVertex* out) {
    Vec3 corner[4];effectCorners(b,p,eye,right,corner);
    const float turn=seconds/b.seconds+float(index)*.381966f;
    flipCard(b,corner,(turn-std::floor(turn))*b.frames,true,seen,out);
}
} // namespace ds::visuals
