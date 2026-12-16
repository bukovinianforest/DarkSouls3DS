// Renderer::setPicaScale at runtime (the System menu): applied at the next beginFrame, the offscreen
// target allocated on demand and released by Off when the source tone does not use it, refused when
// VRAM is short, never allocated twice. gpu_spy calls only: no rasterizer, no GPU timing.
#include "engine/renderer/renderer.h"
#include <cstdio>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x01000000u;}
namespace {
unsigned dither_inits=0,dither_live=0,pass_inits=0;
}
namespace ds {
bool ScreenDither::init(){++dither_inits;++dither_live;scene_=new C3D_RenderTarget;return true;}
void ScreenDither::shutdown(){if(scene_){delete scene_;scene_=nullptr;--dither_live;}}
void ScreenDither::begin(uint32_t,unsigned,unsigned){}
bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;}
bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}
bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}
namespace picascale {
static int pass_token=0;
void configureSharpenTev(float){}
bool ReconstructionPass::init(){++pass_inits;dvlb_=reinterpret_cast<DVLB_s*>(&pass_token);return true;}
void ReconstructionPass::shutdown(){dvlb_=nullptr;}
unsigned ReconstructionPass::draw(const C3D_Tex&,Viewport,UpscaleMode,float,SharpenAxis,const SourceTone*,bool*){return 3;}
}  // namespace picascale
}  // namespace ds
using namespace ds;using namespace ds::picascale;
static int failures=0;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"PicaScale switch line %d: %s\n",__LINE__,#x);++failures;}}while(0)
static void frame(Renderer& r){r.beginFrame();r.endFrame();}
static UpscaleConfig cfg(UpscaleMode mode,ResolutionMode res,float scale=.8f){UpscaleConfig c;c.mode=mode;c.resolutionMode=res;c.renderScale=scale;return c;}
int main(){
    {   // No source tone: PicaScale owns the target.
        spy::vram_space=4u<<20;
        Renderer r;const UpscaleConfig start=cfg(UpscaleMode::Disabled,ResolutionMode::Fixed,.7f);
        CHECK(r.init(false,false,&start));
        CHECK(!r.picaScale().active&&dither_live==0&&pass_inits==0);
        CHECK(r.picaScaleConfig().renderScale==.7f&&r.picaScaleConfig().resolutionMode==ResolutionMode::Fixed);
        r.setPicaScale(cfg(UpscaleMode::Bilinear,ResolutionMode::Fixed,.8f));
        CHECK(!r.picaScale().active);  // not before the next frame
        frame(r);
        CHECK(r.picaScale().active&&r.picaScale().mode==UpscaleMode::Bilinear&&r.picaScale().vram_bytes==ScreenDither::kVramBytes);
        CHECK(dither_inits==1&&dither_live==1&&pass_inits==1);
        r.setPicaScale(cfg(UpscaleMode::PicaSharpen,ResolutionMode::Dynamic));frame(r);
        CHECK(r.picaScale().active&&r.picaScale().resolution_mode==ResolutionMode::Dynamic);
        CHECK(dither_inits==1&&pass_inits==1);  // nothing allocated twice
        CHECK(r.dynamicResolution().scale()==1.0f);  // the controller restarts at the top of its range
        r.setPicaScale(cfg(UpscaleMode::Disabled,ResolutionMode::Dynamic));frame(r);
        CHECK(!r.picaScale().active&&dither_live==0&&r.picaScale().vram_bytes==0);  // VRAM returned
        CHECK(r.picaScaleConfig().resolutionMode==ResolutionMode::Dynamic);       // choice kept for the menu
        spy::vram_space=ScreenDither::kVramBytes-1;
        r.setPicaScale(cfg(UpscaleMode::Bilinear,ResolutionMode::Fixed));frame(r);
        CHECK(!r.picaScale().active&&r.picaScale().init_error[0]&&r.picaScale().fallback_events==1);
        CHECK(dither_inits==1&&dither_live==0);  // refused before allocating
        CHECK(r.picaScaleConfig().mode==UpscaleMode::Bilinear);  // the menu shows the request as unavailable
        spy::vram_space=4u<<20;
        r.setPicaScale(cfg(UpscaleMode::Nearest,ResolutionMode::Fixed,.6f));frame(r);
        CHECK(r.picaScale().active&&!r.picaScale().init_error[0]&&dither_inits==2&&dither_live==1);
        r.shutdown();CHECK(dither_live==0);
    }
    {   // Source tone on: the target is the tone pass's; Off keeps it, On allocates nothing.
        dither_inits=pass_inits=0;spy::vram_space=0;
        Renderer r;CHECK(r.init(false,true,nullptr));CHECK(dither_inits==1&&dither_live==1);
        r.setPicaScale(cfg(UpscaleMode::Bilinear,ResolutionMode::Fixed));frame(r);
        CHECK(r.picaScale().active&&r.picaScale().vram_bytes==0&&dither_inits==1);  // shared, no VRAM check
        r.setPicaScale(cfg(UpscaleMode::Disabled,ResolutionMode::Fixed));frame(r);
        CHECK(!r.picaScale().active&&dither_live==1);  // the tone still needs it
        r.shutdown();CHECK(dither_live==0);
    }
    std::printf("PicaScale runtime switch: %d failures\n",failures);
    return failures?1:0;
}
