// PICA's finite fog LUT needs a matching depth map. CPU model, not hardware acceptance.
#include "engine/renderer/fog_curve.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
using namespace ds;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"fog depth %d: %s\n",__LINE__,#x);}}while(0)
static bool near(float a,float b,float e=1e-5f){return std::fabs(a-b)<e;}

// Same base/delta quantization as citro3d FogLut_FromArray. Interpolation is
// continuous here; native float24 and rasterization precision require a capture.
static float sample(const float* vis,float depth) {
    const float x=std::clamp(depth*128,0.0f,128.0f);
    const int i=std::min(127,int(x));
    const float a=float(std::clamp(int(vis[i]*2048),0,2047))/2048;
    const float d=float(std::clamp(int((vis[i+1]-vis[i])*2048),-4096,4095))/2048;
    return 1-std::clamp(a+d*(x-i),0.0f,1.0f);
}
int main() {
    const float n=.15f;
    for(float f:{100.0f,160.0f}) {
        for(int i=0;i<=10000;++i) {
            const float z=n+(f-n)*(float(i)/10000);
            // citro3d's unchanged [-w,0] perspective projection, w=view_z.
            const double clip_z=double(n)/(f-n)*z-double(f)*n/(f-n);
            const float mapped=float((clip_z/z)*fogDepthScale(FogDepthMode::Linear,n)*z);
            const float expected=(f-z)/(f-n);
            CHECK(near(mapped,expected));
            CHECK(near(fogLutDepth(mapped,n,f,FogDepthMode::Linear),z,4e-5f));
            CHECK(mapped>=-1e-6f && mapped<=1.000001f);
            if(i) {
                const float prev=n+(f-n)*(float(i-1)/10000);
                CHECK((f-prev)/(f-n)>expected); // same near-wins order as GPU_GREATER
            }
        }
        FogCurve c;c.begin=-150;c.end=70;c.density=.65f;c.tail_begin=60;c.tail_end=80;
        float linear[kFogLutEntries],perspective[kFogLutEntries];
        fogVisibilityLut(c,n,f,linear,FogDepthMode::Linear);
        fogVisibilityLut(c,n,f,perspective);
        float linear_error=0,perspective_error=0;
        for(int i=0;i<=10000;++i) {
            const float z=n+(f-n)*(float(i)/10000);
            const float want=fogAmount(c,z);
            const float w_depth=(f-z)/(f-n);
            const float z_depth=(f*n/z-n)/(f-n);
            linear_error=std::max(linear_error,std::fabs(sample(linear,w_depth)-want));
            perspective_error=std::max(perspective_error,std::fabs(sample(perspective,z_depth)-want));
            CHECK(std::isfinite(sample(linear,w_depth)));
        }
        std::printf("far %.0f: max fog error Z=%.6f W=%.6f\n",f,perspective_error,linear_error);
        // At a ramp kink, linear interpolation error is bounded by one
        // quarter interval width times the largest slope change (tail: .05/m),
        // plus Q11 base/delta truncation. A single fixed threshold would
        // incorrectly assume equal metre spacing for far=100 and far=160.
        CHECK(linear_error<(f-n)/128*.05f/4+.001f);
        CHECK(perspective_error>.27f);
        CHECK(near(sample(linear,1),fogAmount(c,n),.001f));
        CHECK(near(sample(linear,0),1,.001f));
    }
    CHECK(fogDepthScale(FogDepthMode::Perspective,n)==-1);
    {
        FogCurve source;source.color[0]=.3f;source.color[1]=.4f;source.color[2]=.5f;
        source.begin=-150;source.end=70;source.density=.65f;source.tail_begin=60;source.tail_end=80;
        const auto gentle=distanceFogCurve(source);
        CHECK(source.begin==-150 && source.tail_end==80); // source data is untouched
        for(int c=0;c<3;++c)CHECK(source.color[c]==gentle.color[c]);
        CHECK(gentle.begin==18 && gentle.end==70 && near(gentle.density,.3575f));
        CHECK(fogAmount(gentle,18)==0 && near(fogAmount(gentle,40),.15125f));
        CHECK(gentle.tail_begin==0 && gentle.tail_end==0); // no opaque silhouette over the backdrop
        CHECK(near(fogAmount(gentle,60),.28875f)); // zone haze only up to the tail
        CHECK(near(fogAmount(gentle,80),.3575f) && near(fogAmount(gentle,1000),.3575f));
        for(float density:{0.0f,.2f,.65f,1.0f}) {
            source.density=density;
            const auto c=distanceFogCurve(source);
            CHECK(c.density>=0 && c.density<=.4f);
            float lut[kFogLutEntries];fogVisibilityLut(c,n,100,lut,FogDepthMode::Linear);
            float previous=0,max_error=0;
            for(int i=0;i<=10000;++i) {
                const float z=n+(100-n)*(float(i)/10000);
                const float fog=fogAmount(c,z);
                CHECK(fog>=previous && fog<=1);
                CHECK(fog<=.4f);
                if(z<=18)CHECK(fog==0);
                max_error=std::max(max_error,std::fabs(sample(lut,(100-z)/(100-n))-fog));
                previous=fog;
            }
            // Kink bound as above: a quarter interval times the tail's slope change (.05/m), plus Q11.
            CHECK(max_error<(100-n)/128*.05f/4+.002f);
            CHECK(sample(lut,(100-17)/(100-n))<.001f);
        }
        source.begin=55;source.end=60;
        const auto interior=distanceFogCurve(source);
        CHECK(interior.begin==55 && interior.end==95); // preserve later zone starts
        // Neither a tail nor opaque at its end: none is invented.
        FogCurve thin=source;thin.tail_begin=thin.tail_end=0;thin.density=.5f;
        CHECK(distanceFogCurve(thin).tail_end==0 && near(fogAmount(distanceFogCurve(thin),1000),.275f));
        // Fallbacks use the same bounded haze as source world/character records.
        const float grey[3]={.2f,.2f,.2f};
        const auto engine=distanceFogCurve(engineFogCurve(24,56,grey));
        CHECK(engine.begin==24 && engine.end==64 && near(engine.density,.4f));
        CHECK(engine.tail_begin==0 && engine.tail_end==0);
        CHECK(fogAmount(engine,18)==0 && fogAmount(engine,42)<=.4f && fogAmount(engine,56)<=.4f);
        // Fog wall: the haze is kept, the clear foreground stays clear, opaque from fog_far on.
        const auto wall=fogWallCurve(engine,31.6f);
        CHECK(wall.begin==engine.begin && wall.end==engine.end && near(wall.density,engine.density));
        CHECK(wall.tail_begin==18 && wall.tail_end==31.6f);
        CHECK(fogAmount(wall,17.9f)==fogAmount(engine,17.9f) && fogAmount(wall,31.6f)==1 && fogAmount(wall,60)==1);
        float last=0;
        for(float z=0;z<=40;z+=.25f){const float f=fogAmount(wall,z);CHECK(f>=last);last=f;}
        CHECK(near(fogWallCurve(engine,20).tail_begin,12)); // a short draw distance still gets a ramp
        // The source's own haze still counts where it is denser than the wall's ramp.
        FogCurve dense=engine;dense.begin=0;dense.end=10;dense.density=.9f;
        CHECK(near(fogAmount(fogWallCurve(dense,31.6f),20),.9f));
    }
    {
        // A point d away in a corner of the 400:240 screen is d*factor deep (55 degrees: 0.703).
        const float factor=fogEdgeDepthFactor(55,400.0f/240);
        const float t=std::tan(55*3.14159265f/360);
        const float corner[3]={t*400.0f/240,t,1}; // direction through the corner, depth 1
        CHECK(near(factor,1/std::sqrt(corner[0]*corner[0]+corner[1]*corner[1]+corner[2]*corner[2])));
        CHECK(near(factor,.70295f,1e-4f));
        CHECK(fogEdgeDepthFactor(30,400.0f/240)>factor); // a narrower view reaches deeper
        CHECK(fogEdgeDepthFactor(0,1)==1 && fogEdgeDepthFactor(180,1)==1 && fogEdgeDepthFactor(55,0)==1);
    }
    {
        // The owner bridge view used draw=60, fog_far=42.18. Retain texture
        // contribution on both source and fallback curves across that boundary,
        // including the quantized hardware LUT, not only the analytic curve.
        const float grey[3]={.2f,.2f,.2f};
        for(float draw:{40.0f,60.0f,80.0f,120.0f}) {
            const float zfar=draw+20;
            for(float fog_far:{draw,draw*fogEdgeDepthFactor(55,400.0f/240)}) {
                FogCurve zone;zone.begin=0;zone.end=100;zone.density=.6f;
                zone.tail_end=fog_far;zone.tail_begin=fog_far*.75f;
                for(const FogCurve& c:{distanceFogCurve(zone),distanceFogCurve(engineFogCurve(draw*.3f,fog_far,grey))}) {
                    float lut[kFogLutEntries];fogVisibilityLut(c,n,zfar,lut,FogDepthMode::Linear);
                    float previous=0;
                    for(int i=0;i<=4000;++i) {
                        const float z=n+(zfar-n)*(float(i)/4000);
                        const float amount=sample(lut,(zfar-z)/(zfar-n));
                        CHECK(amount<=.401f); // at least 59.9% texture/light remains
                        CHECK(amount+1e-5f>=previous);
                        previous=amount;
                    }
                    CHECK(previous>.1f); // actual distance haze, not fog disabled
                }
            }
        }
    }
    std::printf("fog depth: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
