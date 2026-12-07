#include "engine/renderer/render_style.h"
#include "engine/renderer/screen_dither.h"
#include <cstdio>
#include <initializer_list>
#include <cstdlib>
#include <cstring>
using namespace ds;
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main() {
    RenderStyleConfig c;auto standard=c.resolve();CHECK(!standard.enabled() && !standard.snap && !standard.nearest && standard.color_depth==24);
    CHECK(!standard.screenDither());
    bool texels[64]={};unsigned threshold_sum=0;
    for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x) {
        const unsigned at=screenDitherTexelOffset(x,y);
        CHECK(at<64 && !texels[at]);texels[at]=true;
        const auto t=screenDitherThreshold(x,y);CHECK(t>=124 && t<=131);
        CHECK(t==screenDitherThreshold(x+4,y+4));threshold_sum+=t;
    }
    CHECK(threshold_sum==64*255/2); // zero-mean signed-add bias
    for(unsigned value=0;value<256;++value) {
        unsigned sum=0;
        for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x) {
            auto q=screenDitherReference(uint8_t(value),x,y);sum+=q;
            // Truncation to five bits can lose up to 7 plus the 3.5-unit bias.
            CHECK(std::abs(int(q)-int(value))<=11);
            if(value)CHECK(q>=screenDitherReference(uint8_t(value-1),x,y));
        }
        CHECK(std::abs(int(sum/16)-int(value))<=5);
    }
    CHECK(screenDitherReference(0,0,0)==0 && screenDitherReference(255,3,3)==255);
    CHECK(screenDitherReference(128,0,0)!=screenDitherReference(128,1,0));
    DitherFrameState frame;CHECK(!frame.finish());frame.begin();CHECK(frame.finish());CHECK(!frame.finish());
    frame.begin();CHECK(frame.finish());
    CHECK(c.option("psx_snap_pixels","1.25"));CHECK(c.option("render_style","psx"));
    auto s=c.resolve();CHECK(s.snap && s.snap_pixels==1.25f && s.color_depth==15 && s.dither);
    CHECK(!s.screenDither()); // Legacy presets must not opt into the unvalidated screen pass.
    CHECK(!strcmp(s.textureVariant(),"psx15d"));
    RenderStyleConfig experimental=c;CHECK(experimental.option("psx_screen_dither","1"));
    CHECK(experimental.resolve().screenDither());
    auto disabled=experimental;CHECK(disabled.option("psx_screen_dither","0"));
    CHECK(!disabled.resolve().screenDither() && !strcmp(disabled.resolve().textureVariant(),"psx15d"));
    const unsigned before_error=experimental.errors;
    CHECK(experimental.option("psx_screen_dither","yes"));CHECK(experimental.errors==before_error+1);
    auto full=experimental;full.option("render_style","standard");CHECK(!full.resolve().screenDither());
    auto full_color=experimental;full_color.option("psx_color_depth","24");CHECK(!full_color.resolve().screenDither());
    auto no_texture_dither=experimental;no_texture_dither.option("psx_dither","0");CHECK(!no_texture_dither.resolve().screenDither());
    RenderStyleConfig no_dither=c;no_dither.option("psx_dither","0");CHECK(!no_dither.resolve().screenDither());
    no_dither=c;no_dither.option("psx_color_depth","24");CHECK(!no_dither.resolve().screenDither());
    c.option("render_style","psx_strong");s=c.resolve();CHECK(s.color_depth==12);
    c.option("psx_vertex_snap","0");CHECK(!c.resolve().snap);
    c.option("psx_snap_pixels","100");CHECK(c.resolve().snap_pixels==2);
    c.option("psx_snap_pixels","0.001");CHECK(c.resolve().snap_pixels==.25f);
    for(const char* x:{"nan","inf","-1","0","a","1foo",""}){auto n=c.errors;c.option("psx_snap_pixels",x);CHECK(c.errors==n+1);}
    auto n=c.errors;c.option("psx_affine_uv","1");c.option("psx_color_depth","16");c.option("psx_fog","foo");CHECK(c.errors==n+3);
    CHECK(!c.option("game","1"));c.option("render_style","standard");CHECK(!c.resolve().enabled());
    c.option("psx_fog_color","0.1,0.2,0.3");c.option("psx_fog_strength","2");
    CHECK(c.fog_color_set && c.fog_strength==2);
    n=c.errors;c.option("psx_fog_color","nan,0,0");c.option("psx_fog_color","1,2,3foo");CHECK(c.errors==n+2);
    for(float w:{-10.f,-.1f,0.f,.001f,.15f,1.f,20.f,7000.f})for(float step:{.25f,.75f,1.f,1.5f,2.f})
        for(int i=-100;i<=100;++i) {
            float clip[4]={i*.013f*w,i*.019f*w,-w*.3f,w};float z=clip[2];float x=clip[0],y=clip[1];snapClipReference(clip,step);
            CHECK(clip[2]==z && clip[3]==w);CHECK(finiteRenderFloat(clip[0]) && finiteRenderFloat(clip[1]));
            if(w<=1.f/255)CHECK(clip[0]==x && clip[1]==y);
            else {CHECK(std::fabs(clip[0]-x)<=w*step/240.f+1e-3f);CHECK(std::fabs(clip[1]-y)<=w*step/400.f+1e-3f);}
        }
    float sh[3][4]={{.1f,.2f,.3f,.4f},{.2f,.1f,.2f,.3f},{.1f,.1f,.2f,.2f}},out[3][4];
    styleSh(standard,sh,out);CHECK(memcmp(sh,out,sizeof(sh))==0);
    c.option("render_style","psx");styleSh(c.resolve(),sh,out);CHECK(out[0][3]<sh[0][3] && out[0][0]>sh[0][0]);
    FogOverride fog;for(int i=0;i<kFogLutEntries;++i)fog.visibility[i]=float(i)/128;FogOverride styled;
    styleFog(standard,fog,&styled);CHECK(memcmp(&fog,&styled,sizeof(fog))==0);
    styleFog(c.resolve(),fog,&styled);for(int i=0;i<kFogLutEntries;++i)CHECK(styled.visibility[i]<=fog.visibility[i] && finiteRenderFloat(styled.visibility[i]));
    CHECK(styled.color[0]==.1f && styled.color[1]==.2f && styled.color[2]==.3f);
    for(float strength:{.5f,1.f,1.2f,1.65f,2.f,3.f}) {
        auto cfg=c.resolve();cfg.fog_strength=strength;styleFog(cfg,fog,&styled);
        CHECK(styled.visibility[0]==0 && styled.visibility[128]==1);
        for(int i=1;i<kFogLutEntries;++i)CHECK(styled.visibility[i]>=styled.visibility[i-1] && finiteRenderFloat(styled.visibility[i]));
    }
    printf("render style: %u checks, 0 failures\n",checks);
}
