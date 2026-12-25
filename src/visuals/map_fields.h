// What a map's effects spread over a whole field: banks of standing mist and small lights. Host-buildable (tests/effects).
// A bank's fill is what the console can afford least, so the shares of the view the cards cover are measured and capped.
#pragma once
#include "contact_shadow.h"
#include "engine/renderer/fog_curve.h"
#include "engine/scene/scene.h"
#include "map_effects_file.h"
#include <algorithm>
#include <cmath>

namespace ds::visuals {
constexpr uint32_t kMaxShownMist=12,kMistVertices=12,kMaxShownLights=kMaxFieldLights,kLightVertices=3;
constexpr uint32_t kMaxLightsLookedAt=2*kMaxShownLights;    // a frame's bound on the lights that turn out to be unseen
constexpr float kMistScreens=.45f,kMistGives=.15f;           // views all cards may cover; how early one gives way to that
constexpr float kMistFoot=.6f;                               // metres over the ground within which a bank comes to its strength
constexpr float kLightNear=.5f,kLightClear=1.5f;             // metres from the eye within which a light is gone, is whole

// How one picture is seen: the camera, and what the fog leaves of a thing at each depth (null: no fog).
struct FieldView {
    Mat4 view;Vec3 eye;
    float focal=1,aspect=400.f/240.f,znear=.1f,zfar=100;     // focal: half the view's height is depth/focal
    const float* visibility=nullptr;
    FogDepthMode depth_mode=FogDepthMode::Linear;
    float depth(const Vec3& p)const{return -(view.m[2][0]*p.x+view.m[2][1]*p.y+view.m[2][2]*p.z+view.m[2][3]);}
    float clear(float d)const{return visibility ? fogVisibilityAt(visibility,d,znear,zfar,depth_mode) : 1.f;}
};
inline float share(float v){return std::min(1.f,std::max(0.f,v));}
inline uint32_t fieldHash(uint32_t a,uint32_t b) {
    uint32_t h=a*0x9E3779B1u^b*0x85EBCA77u;h^=h>>15;h*=0x2C1B3C6Du;h^=h>>12;h*=0x297A2D39u;return h^h>>15;
}
inline float unitOf(uint32_t h){return float(h>>8)*(1.f/16777216.f);}
inline bool groupsMeet(const uint32_t groups[4],const VisParams& vis) {
    if(!vis.use_draw_groups)return true;
    uint32_t shared=0,any=0;for(int g=0;g<4;++g){shared|=groups[g]&vis.draw_groups[g];any|=groups[g];}
    return shared || !any;
}

// The corners of a bank: it stands upright on the slope of its ground, turned to the eye about the vertical.
inline void mistCorners(const MistCard& m,const Vec3& eye,Vec3 out[4]) {
    const Vec3 at(m.position[0],m.position[1],m.position[2]);
    Vec3 right(eye.z-at.z,0,at.x-eye.x);const float n=length(right);right=n>.001f ? right*(m.width*.5f/n) : Vec3(m.width*.5f,0,0);
    right.y=(right.x*m.slope[0]+right.z*m.slope[1])*(1/64.f);
    const Vec3 up(0,m.height,0);
    out[0]=at-right;out[1]=at+right;out[2]=out[1]+up;out[3]=out[0]+up;
}
// Share of the view a flat card covers, 0..1: the card cut at the view's five sides. This is what the GPU fills.
inline float screenShare(const Vec3 corner[4],const FieldView& v) {
    struct Point { float x,y,w; } from[9],to[9];uint32_t count=4;
    for(int i=0;i<4;++i) {
        const Vec3& p=corner[i];const auto& m=v.view.m;
        from[i]={(m[0][0]*p.x+m[0][1]*p.y+m[0][2]*p.z+m[0][3])*v.focal/v.aspect,(m[1][0]*p.x+m[1][1]*p.y+m[1][2]*p.z+m[1][3])*v.focal,v.depth(p)};
    }
    for(int side=0;side<5 && count;++side) {
        const auto inside=[&](const Point& p){return side==0 ? p.w-v.znear : side==1 ? p.w-p.x : side==2 ? p.w+p.x : side==3 ? p.w-p.y : p.w+p.y;};
        uint32_t kept=0;
        for(uint32_t i=0;i<count;++i) {
            const Point &a=from[i],&b=from[(i+1)%count];const float da=inside(a),db=inside(b);
            if(da>=0)to[kept++]=a;
            if((da>=0)!=(db>=0)){const float t=da/(da-db);to[kept++]={a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.w+(b.w-a.w)*t};}
        }
        count=kept;std::copy(to,to+count,from);
    }
    float twice=0;
    for(uint32_t i=0;i<count;++i) {
        const Point &a=from[i],&b=from[(i+1)%count];
        twice+=(a.x*b.y-b.x*a.y)/(a.w*b.w);
    }
    return std::fabs(twice)*.125f;
}

struct ShownMist { uint16_t card;float distance,seen; };
// The banks a view shows, the farthest first, and how much of each. A bank goes with the fog, is gone before the eye
// reaches it, and gives way once the nearer ones have used up kMistScreens. `screens` returns what they cover together.
inline uint32_t pickMist(const EffectsData& d,const VisParams& vis,const FieldView& v,ShownMist* out,float* screens) {
    uint32_t count=0;
    for(uint32_t i=0;i<d.mist_count;++i) {
        const MistCard& m=d.mist[i];const Vec3 at(m.position[0],m.position[1],m.position[2]),to=at-v.eye;
        const float reach=vis.draw_distance+m.width*.5f,far2=dot(to,to);
        if(far2>reach*reach || (count==kMaxShownMist && far2>=out[0].distance*out[0].distance) || !groupsMeet(m.groups,vis))continue;
        const float half=m.width*.5f,rise=half*(std::abs(int(m.slope[0]))+std::abs(int(m.slope[1])))*(1/64.f);
        const float lo[3]={at.x-half,at.y-rise,at.z-half},hi[3]={at.x+half,at.y+m.height+rise,at.z+half};
        if(!vis.frustum.intersectsAabb(lo,hi))continue;
        const float y=v.eye.y<at.y ? at.y-v.eye.y : v.eye.y>at.y+m.height ? v.eye.y-at.y-m.height : 0.f;
        const float away=std::sqrt(to.x*to.x+to.z*to.z+y*y);
        const float seen=v.clear(v.depth(at+Vec3(0,m.height*.5f,0)))*share((away-half*.4f)/(half*1.2f));
        if(seen<.02f)continue;
        if(count==kMaxShownMist){for(uint32_t k=1;k<count;++k)out[k-1]=out[k];--count;}
        const float distance=std::sqrt(far2);
        uint32_t k=count++;for(;k>0 && out[k-1].distance<distance;--k)out[k]=out[k-1];
        out[k]={uint16_t(i),distance,seen};
    }
    float used=0;
    for(uint32_t i=count;i-->0;) {                                           // the nearest takes its share first
        Vec3 corner[4];mistCorners(d.mist[out[i].card],v.eye,corner);
        const float area=screenShare(corner,v);
        out[i].seen*=share((kMistScreens-used-area)*(1/kMistGives));
        if(out[i].seen<.02f)out[i].seen=0;else used+=area;
    }
    *screens=used;return count;
}
// Two strips: out of the ground, and up from there. The cloud's middle lies on the ground and its picture turns about that
// point. `most`: a bank is no brighter than this (the fog it stands in); its colour keeps its hue.
inline void mistCard(const MistCard& m,uint32_t index,float seconds,const Vec3& eye,float seen,float most,SurfaceVertex* out) {
    Vec3 corner[4];mistCorners(m,eye,corner);
    const float foot=std::min(kMistFoot,m.height*.3f)/m.height,angle=unitOf(fieldHash(index,1))*2*float(M_PI)+m.turn*seconds;
    const float c=std::cos(angle),s=std::sin(angle),cover=seen*m.cover;
    const float bright=(.2126f*m.color[0]+.7152f*m.color[1]+.0722f*m.color[2])*(1/255.f),dim=bright>most ? most/bright : 1.f;
    const float height[3]={0,foot,1};
    SurfaceVertex row[3][2];
    for(int y=0;y<3;++y)for(int x=0;x<2;++x) {
        auto& v=row[y][x];const Vec3 p=corner[x]+(corner[3-x]-corner[x])*height[y];
        v.position[0]=p.x;v.position[1]=p.y;v.position[2]=p.z;
        const float px=x-.5f,py=height[y]*.5f,lit=y ? cover : 0.f;
        v.uv[0]=.5f+px*c-py*s;v.uv[1]=.5f+px*s+py*c;
        for(int k=0;k<3;++k)v.color[k]=uint8_t(lit*dim*m.color[k]*(1/255.f)+.5f);
        v.color[3]=uint8_t(lit+.5f);
    }
    for(int y=0;y<2;++y) {
        const SurfaceVertex* order[6]={&row[y][0],&row[y][1],&row[y+1][1],&row[y][0],&row[y+1][1],&row[y+1][0]};
        for(int i=0;i<6;++i)*out++=*order[i];
    }
}

// The lights of a field at `seconds`: `count` of them live at a time, each fades in, drifts and fades out and is then
// born anew elsewhere in the box. Nothing is stored: a life's number seeds its place. One triangle around each picture.
// Returns the vertices written; `looked` counts every light looked at.
inline uint32_t fieldLights(const LightField& f,uint32_t index,float seconds,const VisParams& vis,const FieldView& v,uint32_t room,uint32_t* looked,SurfaceVertex* out) {
    const Vec3 at(f.position[0],f.position[1],f.position[2]);
    const Vec3 axis[3]={{f.axes[0][0],f.axes[0][1],f.axes[0][2]},{f.axes[1][0],f.axes[1][1],f.axes[1][2]},{f.axes[2][0],f.axes[2][1],f.axes[2][2]}};
    const float drift=(f.speed[0]+f.speed[1])*f.life*(f.pace[0]+f.pace[1]);
    const Vec3 reach(std::fabs(axis[0].x)+std::fabs(axis[1].x)+std::fabs(axis[2].x)+drift,std::fabs(axis[0].y)+std::fabs(axis[1].y)+std::fabs(axis[2].y)+drift,
                     std::fabs(axis[0].z)+std::fabs(axis[1].z)+std::fabs(axis[2].z)+drift);
    const float lo[3]={at.x-reach.x,at.y-reach.y,at.z-reach.z},hi[3]={at.x+reach.x,at.y+reach.y,at.z+reach.z};
    if(!groupsMeet(f.groups,vis) || distanceToAabbSq(v.eye,lo,hi)>vis.draw_distance*vis.draw_distance || !vis.frustum.intersectsAabb(lo,hi))return 0;
    const auto turned=[](const Vec3& a){const float n=length(a);return n>1e-4f ? a*(1/n) : Vec3(0,1,0);};
    const Vec3 up=turned(axis[1]),side=turned(Vec3(up.y,-up.x,0)),aside=cross(up,side);
    const auto& m=v.view.m;const Vec3 right(m[0][0],m[0][1],m[0][2]),above(m[1][0],m[1][1],m[1][2]);
    uint32_t used=0;
    for(uint32_t i=0;i<f.count && used+kLightVertices<=room && *looked<kMaxLightsLookedAt;++i) {
        ++*looked;
        const uint32_t own=fieldHash(index<<8|i,3);
        const float life=f.life*(f.pace[0]+f.pace[1]*unitOf(own)),turn=seconds/life+unitOf(own*0x9E3779B1u);
        const float number=std::floor(turn),age=turn-number;
        uint32_t h=fieldHash(own,uint32_t(number));
        const auto next=[&]{h=h*0x915F77F5u+0x6D2B79F5u;return unitOf(h^h>>13);};
        const float x=2*next()-1,y=2*next()-1,z=2*next()-1,wide=next(),fast=next(),a=2*next()-1,b=2*next()-1;
        const Vec3 way=(up+(side*a+aside*b)*f.cone)*((f.speed[0]+f.speed[1]*fast)*age*life);
        const Vec3 p=at+axis[0]*x+axis[1]*y+axis[2]*z+way;
        const float deep=v.depth(p);
        if(deep<kLightNear || deep>vis.draw_distance)continue;
        const Vec3 to=p-v.eye;
        if(std::fabs(dot(to,right))*v.focal>deep*v.aspect*1.02f || std::fabs(dot(to,above))*v.focal>deep*1.02f)continue;
        const float glow=(age<f.fade[0] ? age/f.fade[0] : age>f.fade[1] ? (1-age)/std::max(1-f.fade[1],1e-3f) : 1.f)*
                         v.clear(deep)*share((deep-kLightNear)/(kLightClear-kLightNear));
        if(glow<.02f)continue;
        const float half=.5f*(f.size[0]+f.size[1]*wide);
        const Vec3 corner=p-(right+above)*half,far_x=right*(4*half),far_y=above*(4*half);   // the right triangle around the square
        for(int k=0;k<3;++k) {
            auto& o=out[used++];const Vec3 c=k==0 ? corner : k==1 ? corner+far_x : corner+far_y;
            o.position[0]=c.x;o.position[1]=c.y;o.position[2]=c.z;
            o.uv[0]=k==1 ? 2.f : 0.f;o.uv[1]=k==2 ? 2.f : 0.f;
            for(int q=0;q<4;++q)o.color[q]=uint8_t(f.color[q]*glow+.5f);
        }
    }
    return used;
}
} // namespace ds::visuals
