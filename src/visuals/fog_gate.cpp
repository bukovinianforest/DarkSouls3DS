#include "fog_gate.h"
#include "fog_veil_source_tables.h"
#include "engine/core/finite.h"
#include <cmath>
#include <cstring>
namespace ds::visuals {
LoadError loadFogGates(const char* path,FogGateData* out) {
    if(!out)return LoadError::BadReference;
    *out={};FILE* f=fopen(path,"rb");if(!f)return LoadError::FileNotFound;
    uint32_t h[6]{};FogGateData d;auto e=readAt(f,0,h,sizeof(h));
    if(e==LoadError::None && h[0]==dsf::fourcc('F','G','X','1'))e=LoadError::BadVersion;
    if(e==LoadError::None && h[0]!=dsf::fourcc('F','G','X','2'))e=LoadError::BadMagic;
    if(e==LoadError::None && h[1]!=2)e=LoadError::BadVersion;
    if(e==LoadError::None && (h[2]>kMaxFogGates || h[3]>kMaxFogGates || bool(h[2])!=bool(h[3])))e=LoadError::BadReference;
    if(e==LoadError::None) {
        d.count=h[2];d.profile_count=h[3];
        const unsigned profiles=d.profile_count*sizeof(FogProfile),gates=d.count*sizeof(FogGateSource);
        if(h[4]!=profiles+gates)e=LoadError::BadSectionTable;
        if(e==LoadError::None && profiles)e=readAt(f,sizeof(h),d.profiles,profiles);
        if(e==LoadError::None && gates)e=readAt(f,sizeof(h)+profiles,d.gates,gates);
        if(e==LoadError::None && fgetc(f)!=EOF)e=LoadError::BadSectionTable;
        if(e==LoadError::None && crc32(d.gates,gates,crc32(d.profiles,profiles))!=h[5])e=LoadError::CrcMismatch;
    }
    fclose(f);
    for(unsigned i=0;e==LoadError::None && i<d.profile_count;++i) {
        const auto& p=d.profiles[i];const auto& v=p.veil;
        float fields[5];memcpy(fields,&v,sizeof(fields));
        for(float x:fields)if(!isFinite(x))e=LoadError::BadReference;
        // Supported family: five repeating triangular-alpha layers. Bounds keep
        // the source cap/lifetime coherent; colour/scroll are profile parameters.
        if(!p.id || p.family!=fog_source::kFamily || v.life<=0 || v.life>60 ||
           v.interval<=0 || std::fabs(v.life/v.interval-5)>1e-4f ||
           v.shade<0 || v.shade>1 || std::fabs(v.scroll1)>1 || std::fabs(v.scroll2)>1)e=LoadError::BadReference;
        for(unsigned j=0;j<i;++j)if(d.profiles[j].id==p.id)e=LoadError::BadReference;
    }
    for(unsigned i=0;e==LoadError::None && i<d.count;++i) {
        const auto& g=d.gates[i];
        if(!g.entity || !g.fxr || !d.profile(g.profile))e=LoadError::BadReference;
        for(unsigned j=0;j<i;++j)if(d.gates[j].entity==g.entity)e=LoadError::BadReference;
        float v[38];memcpy(v,reinterpret_cast<const uint8_t*>(&g)+8,sizeof(v));
        for(float x:v)if(!isFinite(x)||std::fabs(x)>10000)e=LoadError::BadReference;
        if(g.width<=0||g.width>kMaxFogSide||g.height<=0||g.height>kMaxFogSide||g.life!=5||g.interval!=1||
           g.smoke_life!=5||g.smoke_interval<.0833f||g.smoke_interval>1||g.smoke_scale<=0||g.smoke_scale>2||
           g.shade<0||g.shade>1||g.smoke_shade<0||g.smoke_shade>1||g.smoke_alpha_time<=0||g.smoke_alpha_time>g.smoke_life||
           g.alpha_time[0]!=0||g.alpha_time[3]!=g.life)e=LoadError::BadReference;
        for(unsigned j=0;j<4;++j)if(g.alpha_value[j]<0||g.alpha_value[j]>1||
            (j && g.alpha_time[j]<=g.alpha_time[j-1]))e=LoadError::BadReference;
        for(float x:g.smoke_size)if(x<0||x>10)e=LoadError::BadReference;
        for(float x:g.smoke_growth)if(x<0||x>10)e=LoadError::BadReference;
    }
    if(e==LoadError::None)*out=d;return e;
}
namespace {
float random(uint32_t& n){n=n*1664525u+1013904223u;return float(n>>8)*(1.f/16777216.f);}
float range(const float v[3],float r){return v[0]*(v[1]+v[2]*r);}
uint8_t byte(float x){return uint8_t(std::fmax(0.f,std::fmin(255.f,x*255.f)));}
float alpha(const FogGateSource& g,float t) {
    for(unsigned i=1;i<4;++i)if(t<=g.alpha_time[i]) {
        const float f=(t-g.alpha_time[i-1])/(g.alpha_time[i]-g.alpha_time[i-1]);
        return g.alpha_value[i-1]+f*(g.alpha_value[i]-g.alpha_value[i-1]);
    }
    return g.alpha_value[3];
}
}
unsigned fogGateVertices(const FogGateSource& g,float age,bool smoke,Vec3 right,Vec3 up,SurfaceVertex* out,unsigned cap) {
    if(!out||!isFinite(age)||age<0)return 0;
    const float life=smoke?g.smoke_life:g.life,interval=smoke?g.smoke_interval:g.interval;
    const unsigned count=smoke?60:1;unsigned used=0;
    const float cy=std::cos(g.yaw),sy=std::sin(g.yaw);
    const Vec3 plane_right(cy,0,-sy);
    for(unsigned i=0;i<count && used+6<=cap;++i) {
        float t=age-i*interval;if(t<0)continue;
        const unsigned cycle=unsigned(t/life);t=std::fmod(t,life);
        uint32_t seed=0x918u+g.fxr*31u+i*797u+cycle*977u;
        Vec3 p(0,g.sheet_y,0);float w=g.width,h=g.height,rotation=0,opacity=alpha(g,t),shade=g.shade;
        if(!smoke) {
            // Five coincident uniform-white source sheets, same RGB and no depth
            // writes: source-over composes exactly to 1-product(1-alpha).
            float transmission=1;
            for(unsigned j=0;j<5;++j)if(age>=j*g.interval)
                transmission*=1-alpha(g,std::fmod(age-j*g.interval,g.life));
            opacity=1-transmission;
        }
        unsigned frame=0,cols=1;
        if(smoke) {
            p={ (random(seed)-.5f)*g.smoke_size[0],g.smoke_y+(random(seed)-.5f)*g.smoke_size[1],(random(seed)-.5f)*g.smoke_size[2]};
            const float r=random(seed),speed=range(g.smoke_speed,r);
            const float angle=random(seed)*6.28318530718f,polar=random(seed)*1.57079632679f;
            p+=Vec3(std::sin(polar)*std::cos(angle),std::cos(polar),std::sin(polar)*std::sin(angle))*speed*t;
            w=h=g.smoke_scale*(g.smoke_growth[0]+(g.smoke_growth[1]-g.smoke_growth[0])*t/life);
            rotation=range(g.smoke_rotation,r)+range(g.smoke_spin,r)*t;
            opacity=std::fmin(1.f,t/g.smoke_alpha_time);shade=g.smoke_shade;cols=8;
            // Source AnimFrameTimeline is 0 -> 63 at 0 -> 5 seconds.
            // Original cluster fill floors this value (DSR 0x140f26a0f).
            // We sample that frame only; native interpolation to the next is omitted.
            frame=unsigned(t/life*63.f);if(frame>63)frame=63;
        }
        p=vec3(g.position)+Vec3(cy*p.x+sy*p.z,p.y,-sy*p.x+cy*p.z);
        const float c=std::cos(rotation),s=std::sin(rotation);
        const Vec3 x=((smoke?right:plane_right)*c+up*s)*(w*.5f);
        const Vec3 y=(up*c-(smoke?right:plane_right)*s)*(h*.5f);
        const Vec3 points[]={p-x-y,p+x-y,p+x+y,p-x+y};
        const float size=smoke?256.f:128.f,cell=size/cols;
        const float u0=(frame%cols*cell+.5f)/size,u1=u0+(cell-1)/size;
        const float v1=1-(frame/cols*cell+.5f)/size,v0=v1-(cell-1)/size;
        const float uv[4][2]={{u0,v0},{u1,v0},{u1,v1},{u0,v1}};const unsigned ix[]={0,1,2,0,2,3};
        for(unsigned k:ix) {auto& v=out[used++];v.position[0]=points[k].x;v.position[1]=points[k].y;v.position[2]=points[k].z;
            v.color[0]=v.color[1]=v.color[2]=byte(shade);v.color[3]=byte(opacity);v.uv[0]=uv[k][0];v.uv[1]=uv[k][1];}
    }
    return used;
}
bool fogGateInView(const FogGateSource& g,const Mat4& view,float zfar) {
    const float* p=g.position;const auto& m=view.m[2]; // the camera looks along -z
    const float depth=-(m[0]*p[0]+m[1]*p[1]+m[2]*p[2]+m[3]);
    const float sheet=std::fabs(g.sheet_y)+(g.width+g.height)*.5f;
    const float speed=std::fabs(g.smoke_speed[0])*(std::fabs(g.smoke_speed[1])+std::fabs(g.smoke_speed[2])); // see range()
    const float smoke=std::fabs(g.smoke_y)+(g.smoke_size[0]+g.smoke_size[1]+g.smoke_size[2])*.5f+speed*g.smoke_life+
        g.smoke_scale*std::fmax(g.smoke_growth[0],g.smoke_growth[1]);
    const float reach=std::fmax(sheet,smoke);
    return depth>-reach && depth<zfar+reach;
}
unsigned fogVeilVertices(const FogGateSource& g,const FogProfile& profile,float age,unsigned layer,SurfaceVertex* out,unsigned capacity,float flow[4]) {
    if(!out || !flow || capacity<6 || layer>=5 || !isFinite(age) || age<0)return 0;
    const auto* source=&profile.veil;
    if(age<layer*source->interval)return 0;
    const float elapsed=age-layer*source->interval,t=std::fmod(elapsed,source->life);
    uint32_t seed=0x918u+g.fxr*31u+layer*797u+unsigned(elapsed/source->life)*977u;
    // Original offsets FloatRandom(1,0,2); deterministic RNG is port policy.
    flow[0]=2*random(seed);flow[1]=-source->scroll1*t;
    flow[2]=2*random(seed);flow[3]=-source->scroll2*t;
    const Vec3 p=vec3(g.position)+Vec3(0,g.sheet_y,0);
    const Vec3 x=Vec3(std::cos(g.yaw),0,-std::sin(g.yaw))*(g.width*.5f),y(0,g.height*.5f,0);
    const Vec3 points[]={p-x-y,p+x-y,p+x+y,p-x+y};
    constexpr float uv[][2]={{0,0},{1,0},{1,1},{0,1}};constexpr unsigned ix[]={0,1,2,0,2,3};
    const uint8_t shade=byte(source->shade),opacity=byte(1-std::fabs(2*t/source->life-1));
    unsigned used=0;
    for(unsigned k:ix){auto& v=out[used++];v.position[0]=points[k].x;v.position[1]=points[k].y;v.position[2]=points[k].z;
        v.color[0]=v.color[1]=v.color[2]=shade;v.color[3]=opacity;v.uv[0]=uv[k][0];v.uv[1]=uv[k][1];}
    return used;
}
}
