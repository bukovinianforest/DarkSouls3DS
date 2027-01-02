#include "screen_dither_3ds.h"
#include "screen_dither_shader_shbin.h"
#include <cstring>

namespace ds {
void configureToneTev(const SourceTone* source) {
    for(int i=0;i<6;++i)C3D_TexEnvInit(C3D_GetTexEnv(i));
    auto* env=C3D_GetTexEnv(0);
    {
        const SourceTone t=source && source->supported()?*source:SourceTone();
        if(t.neutral()) {
            C3D_TexEnvSrc(env,C3D_RGB,GPU_TEXTURE0);
            C3D_TexEnvFunc(env,C3D_RGB,GPU_REPLACE);
        } else {
        // Luma = .299*R + .701*lerp(B, G, .587/.701). Two convex
        // combinations preserve grey/black and the full input range. Mapping
        // into [.5,1] for DOT3 first loses half the 8-bit levels and adds bias.
        C3D_TexEnvSrc(env,C3D_RGB,GPU_TEXTURE0,GPU_TEXTURE0,GPU_CONSTANT);
        C3D_TexEnvOpRgb(env,GPU_TEVOP_RGB_SRC_G,GPU_TEVOP_RGB_SRC_B);
        C3D_TexEnvColor(env,toneRgb(.587f/.701f,.587f/.701f,.587f/.701f));
        C3D_TexEnvFunc(env,C3D_RGB,GPU_INTERPOLATE);
        auto* e=C3D_GetTexEnv(1);
        C3D_TexEnvSrc(e,C3D_RGB,GPU_TEXTURE0,GPU_PREVIOUS,GPU_CONSTANT);
        C3D_TexEnvOpRgb(e,GPU_TEVOP_RGB_SRC_R);
        C3D_TexEnvColor(e,toneRgb(.299f,.299f,.299f));
        C3D_TexEnvFunc(e,C3D_RGB,GPU_INTERPOLATE);
        e=C3D_GetTexEnv(2);
        if(t.saturation<=1) {
            C3D_TexEnvSrc(e,C3D_RGB,GPU_TEXTURE0,GPU_PREVIOUS,GPU_CONSTANT);
            C3D_TexEnvColor(e,toneRgb(t.saturation,t.saturation,t.saturation));
            C3D_TexEnvFunc(e,C3D_RGB,GPU_INTERPOLATE);
        } else {
            // Firelink uses saturation 1.2. A negative
            // (colour - luma*(s-1)/s) remains black after positive brightness,
            // so the SUBTRACT clamp does not discard visible values.
            const float k=(t.saturation-1)/t.saturation;
            C3D_TexEnvSrc(e,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT);
            C3D_TexEnvColor(e,toneRgb(k,k,k));
            C3D_TexEnvFunc(e,C3D_RGB,GPU_MODULATE);
            e=C3D_GetTexEnv(3);
            C3D_TexEnvSrc(e,C3D_RGB,GPU_TEXTURE0,GPU_PREVIOUS);
            C3D_TexEnvFunc(e,C3D_RGB,GPU_SUBTRACT);
        }
        const float gain=t.saturation>1?t.saturation:1;
        // Source contrast is deferred: DSR applies its colour matrix after HDR
        // and gamma, absent from this calibrated LDR path. Do not subtract a
        // black-level offset here. Brightness/saturation still use source data.
        float low[3],extra[3];
        bool attenuate=false,amplify=false;
        for(unsigned c=0;c<3;++c){
            const float g=t.brightness[c]*gain;
            low[c]=g<1?g:1;extra[c]=g>1?g-1:0;
            attenuate|=g<1;amplify|=g>1;
        }
        // TEV rounds before its scale multiplier. Multiplying by gain/2 and
        // then scaling by two therefore discards odd output codes. Use x*g
        // for attenuation and x+x*(g-1) for gain, without an intermediate clamp.
        // Mixed channel gains use both remaining stages; common zones use one.
        unsigned stage=4;
        // The black level goes off before the gain, so that the clamp at zero is the only one. A grade only raises the
        // gains; a place that still needs both gain stages keeps its blacks.
        if(t.black>0 && !(attenuate && amplify)) {
            float off[3];
            for(unsigned c=0;c<3;++c)off[c]=t.brightness[c]>0?t.black/(t.brightness[c]*gain):0;
            e=C3D_GetTexEnv(stage++);
            C3D_TexEnvSrc(e,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT);
            C3D_TexEnvColor(e,toneRgb(off[0],off[1],off[2]));
            C3D_TexEnvFunc(e,C3D_RGB,GPU_SUBTRACT);
        }
        if(attenuate){
            e=C3D_GetTexEnv(stage++);
            C3D_TexEnvSrc(e,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT);
            C3D_TexEnvColor(e,toneRgb(low[0],low[1],low[2]));
            C3D_TexEnvFunc(e,C3D_RGB,GPU_MODULATE);
        }
        if(amplify){
            e=C3D_GetTexEnv(stage);
            C3D_TexEnvSrc(e,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_PREVIOUS);
            C3D_TexEnvColor(e,toneRgb(extra[0],extra[1],extra[2]));
            C3D_TexEnvFunc(e,C3D_RGB,GPU_MULTIPLY_ADD);
        }
        }
    }
    C3D_TexEnvSrc(env,C3D_Alpha,GPU_CONSTANT);
    C3D_TexEnvFunc(env,C3D_Alpha,GPU_REPLACE);
}
bool ScreenDither::init() {
    if(!C3D_TexInitVRAM(&color_,256,512,GPU_RGBA8))return false;
    C3D_TexSetFilter(&color_,GPU_NEAREST,GPU_NEAREST);
    C3D_TexSetWrap(&color_,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    scene_=C3D_RenderTargetCreateFromTex(&color_,GPU_TEXFACE_2D,0,GPU_RB_DEPTH24_STENCIL8);
    if(!scene_ || !C3D_TexInit(&dummy_,8,8,GPU_L8))return false;
    std::memset(dummy_.data,0,8*8);  // GPU_L8: one byte per texel
    C3D_TexSetFilter(&dummy_,GPU_NEAREST,GPU_NEAREST);
    C3D_TexSetWrap(&dummy_,GPU_REPEAT,GPU_REPEAT);
    C3D_TexFlush(&dummy_);
    dvlb_=DVLB_ParseFile((u32*)screen_dither_shader_shbin,screen_dither_shader_shbin_size);
    if(!dvlb_)return false;
    shaderProgramInit(&program_);
    shaderProgramSetVsh(&program_,&dvlb_->DVLE[0]);
    corners_=static_cast<float*>(linearAlloc(8*sizeof(float)));
    if(!corners_)return false;
    const float corners[8]={-1,-1,1,-1,-1,1,1,1};
    std::memcpy(corners_,corners,sizeof(corners));
    GSPGPU_FlushDataCache(corners_,sizeof(corners));
    return true;
}
void ScreenDither::shutdown() {
    // Caller waits for GPU idle before freeing resources.
    if(scene_)C3D_RenderTargetDelete(scene_);
    scene_=nullptr;
    if(dvlb_){shaderProgramFree(&program_);DVLB_Free(dvlb_);dvlb_=nullptr;}
    if(corners_)linearFree(corners_);
    corners_=nullptr;
    if(dummy_.data)C3D_TexDelete(&dummy_);
    if(color_.data)C3D_TexDelete(&color_);
    dummy_={};color_={};frame_.pending=false;
}
void ScreenDither::begin(uint32_t clear,unsigned width,unsigned height) {
    C3D_RenderTargetClear(scene_,C3D_CLEAR_ALL,clear,0);
    C3D_FrameDrawOn(scene_);
    // Keep the established tilted 240x400 projection; the texture is power-of-two padded.
    // PicaScale passes a smaller viewport at the same origin: the projection is unchanged, the scene
    // covers texels [0,width) x [0,height).
    C3D_SetViewport(0,0,width,height);
    frame_.begin();
}
bool ScreenDither::beginResolve(C3D_RenderTarget* display,uint8_t split_flags) {
    if(!active() || !frame_.finish())return false;
    // Split flushes/invalidate the framebuffer before it becomes a sampled texture.
    // Commands stay on the GPU queue; no CPU wait or display-buffer readback.
    C3D_FrameSplit(split_flags);
    C3D_FrameDrawOn(display);
    return true;
}
bool ScreenDither::present(C3D_RenderTarget* display,const SourceTone* source,uint8_t split_flags) {
    if(!beginResolve(display,split_flags))return false;
    C3D_BindProgram(&program_);
    auto* attr=C3D_GetAttrInfo();AttrInfo_Init(attr);AttrInfo_AddLoader(attr,0,GPU_FLOAT,2);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,corners_,2*sizeof(float),1,0);
    C3D_SetScissor(GPU_SCISSOR_DISABLE,0,0,0,0);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    // citro3d 1.7.1 dereferences textures on units 1/2 even if the TEV does not
    // sample them. A small valid texture is the unused units' dummy.
    C3D_TexBind(0,&color_);C3D_TexBind(1,&dummy_);C3D_TexBind(2,&dummy_);
    configureToneTev(source);
    C3D_DrawArrays(GPU_TRIANGLE_STRIP,0,4);
    return true;
}
bool ScreenImage::init() {
    if(dvlb_)return true;
    if(!C3D_TexInit(&dummy_,8,8,GPU_L8))return false;
    std::memset(dummy_.data,0,8*8);
    C3D_TexSetFilter(&dummy_,GPU_NEAREST,GPU_NEAREST);
    C3D_TexFlush(&dummy_);
    corners_=static_cast<float*>(linearAlloc(8*sizeof(float)));
    dvlb_=corners_?DVLB_ParseFile((u32*)screen_dither_shader_shbin,screen_dither_shader_shbin_size):nullptr;
    if(!dvlb_){shutdown();return false;}
    shaderProgramInit(&program_);
    shaderProgramSetVsh(&program_,&dvlb_->DVLE[0]);
    const float corners[8]={-1,-1,1,-1,-1,1,1,1};
    std::memcpy(corners_,corners,sizeof(corners));
    GSPGPU_FlushDataCache(corners_,sizeof(corners));
    return true;
}
void ScreenImage::shutdown() {
    if(dvlb_){shaderProgramFree(&program_);DVLB_Free(dvlb_);dvlb_=nullptr;}
    if(corners_)linearFree(corners_);
    corners_=nullptr;
    if(dummy_.data)C3D_TexDelete(&dummy_);
    dummy_={};
}
bool ScreenImage::draw(const C3D_Tex& image) {
    if(!dvlb_)return false;
    C3D_BindProgram(&program_);
    auto* attr=C3D_GetAttrInfo();AttrInfo_Init(attr);AttrInfo_AddLoader(attr,0,GPU_FLOAT,2);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,corners_,2*sizeof(float),1,0);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    // citro3d 1.7.1 dereferences units 1/2 even when the TEV does not sample them (as ScreenDither).
    C3D_TexBind(0,const_cast<C3D_Tex*>(&image));C3D_TexBind(1,&dummy_);C3D_TexBind(2,&dummy_);
    for(int i=0;i<6;++i)C3D_TexEnvInit(C3D_GetTexEnv(i));
    auto* env=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(env,C3D_RGB,GPU_TEXTURE0);
    C3D_TexEnvFunc(env,C3D_RGB,GPU_REPLACE);
    C3D_TexEnvSrc(env,C3D_Alpha,GPU_CONSTANT);
    C3D_TexEnvFunc(env,C3D_Alpha,GPU_REPLACE);
    C3D_DrawArrays(GPU_TRIANGLE_STRIP,0,4);
    return true;
}
} // namespace ds
