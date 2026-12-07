#pragma once
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include "../core/finite.h"
#include "fog_curve.h"

namespace ds {
// The 3DS renderer is built with -ffast-math: std::isfinite may be optimized away (core/finite.h).
inline bool finiteRenderFloat(float value) { return isFinite(value); }
enum class RenderStyle { Standard, PsxSubtle, PsxStrong };
struct RenderStyleSettings {
    RenderStyle style=RenderStyle::Standard;
    bool snap=false,nearest=false,dither=false,fog=true;
    // Experimental render-to-texture resolve: the first native run hung in frame 0.
    // Keep this separate from the established offline texture dithering option.
    bool experimental_screen_dither=false;
    float snap_pixels=1;
    int color_depth=24;
    float fog_strength=1.2f;
    bool fog_color_override=false;
    float fog_color[3]={0,0,0};
    bool enabled()const{return style!=RenderStyle::Standard;}
    bool screenDither()const{return enabled() && experimental_screen_dither && dither && color_depth!=24;}
    const char* name()const{return !enabled() ? "Standard" : (style==RenderStyle::PsxStrong ? "PSX Strong" : "PSX Subtle");}
    const char* textureVariant()const {
        if(!enabled() || color_depth==24)return "";
        return color_depth==12 ? (dither ? "psx12d" : "psx12") : (dither ? "psx15d" : "psx15");
    }
};
// Parse independently of key order. No gameplay/platform dependencies.
struct RenderStyleConfig {
    RenderStyle style=RenderStyle::Standard;
    int preset=-1,snap=-1,nearest=-1,depth=-1,dither=-1,fog=-1,screen_dither=-1;
    float pixels=-1;
    float fog_strength=-1;
    bool fog_color_set=false;
    float fog_color[3]={0,0,0};
    unsigned errors=0;
    bool option(const char* key,const char* value) {
        auto boolean=[&](int& v){if(!strcmp(value,"0"))v=0;else if(!strcmp(value,"1"))v=1;else ++errors;};
        if(!strcmp(key,"render_style")) {
            if(!strcmp(value,"standard"))style=RenderStyle::Standard;
            else if(!strcmp(value,"psx") || !strcmp(value,"psx_subtle"))style=RenderStyle::PsxSubtle;
            else if(!strcmp(value,"psx_strong"))style=RenderStyle::PsxStrong;
            else ++errors;
        } else if(!strcmp(key,"psx_preset")) {
            if(!strcmp(value,"subtle"))preset=0;else if(!strcmp(value,"strong"))preset=1;else ++errors;
        } else if(!strcmp(key,"psx_vertex_snap"))boolean(snap);
        else if(!strcmp(key,"psx_dither"))boolean(dither);
        else if(!strcmp(key,"psx_screen_dither"))boolean(screen_dither);
        else if(!strcmp(key,"psx_fog"))boolean(fog);
        else if(!strcmp(key,"psx_texture_filter")) {
            if(!strcmp(value,"nearest"))nearest=1;else if(!strcmp(value,"linear"))nearest=0;else ++errors;
        } else if(!strcmp(key,"psx_snap_pixels")) {
            char* end=nullptr;float f=strtof(value,&end);
            if(!end || end==value || *end || !finiteRenderFloat(f) || f<=0)++errors;
            else pixels=f<0.25f ? 0.25f : (f>2 ? 2 : f);
        } else if(!strcmp(key,"psx_color_depth")) {
            if(!strcmp(value,"12"))depth=12;else if(!strcmp(value,"15"))depth=15;
            else if(!strcmp(value,"24"))depth=24;else ++errors;
        } else if(!strcmp(key,"psx_fog_color")) {
            float color[3];char extra;
            if(sscanf(value,"%f,%f,%f%c",&color[0],&color[1],&color[2],&extra)!=3 ||
               !finiteRenderFloat(color[0]) || !finiteRenderFloat(color[1]) || !finiteRenderFloat(color[2]))++errors;
            else {for(int i=0;i<3;++i)fog_color[i]=std::fmax(0.0f,std::fmin(1.0f,color[i]));fog_color_set=true;}
        } else if(!strcmp(key,"psx_fog_strength")) {
            char* end=nullptr;float f=strtof(value,&end);
            if(!end || end==value || *end || !finiteRenderFloat(f) || f<=0)++errors;
            else fog_strength=std::fmax(.5f,std::fmin(3.0f,f));
        } else if(!strcmp(key,"psx_affine_uv")) {if(strcmp(value,"0"))++errors;}
        else if(!strcmp(key,"psx_lighting")) {if(strcmp(value,"vertex"))++errors;}
        else return false;
        return true;
    }
    RenderStyleSettings resolve()const {
        RenderStyleSettings s;s.style=style;
        if(!s.enabled())return s;
        if(preset>=0)s.style=preset ? RenderStyle::PsxStrong : RenderStyle::PsxSubtle;
        const bool strong=s.style==RenderStyle::PsxStrong;
        s.snap=snap!=0;s.nearest=nearest!=0;s.dither=dither!=0;s.fog=fog!=0;
        s.snap_pixels=pixels>0 ? pixels : (strong ? 1.5f : 0.75f);
        s.color_depth=depth<0 ? (strong ? 12 : 15) : depth;
        s.dither=s.dither && s.color_depth!=24;
        s.experimental_screen_dither=screen_dither==1;
        s.fog_strength=fog_strength>0 ? fog_strength : (strong ? 1.65f : 1.2f);
        s.fog_color_override=fog_color_set;
        for(int i=0;i<3;++i)s.fog_color[i]=fog_color[i];
        return s;
    }
};
// Mtx_PerspTilt uses a 240 x 400 tilted GPU viewport, not display 400 x 240.
inline void snapClipReference(float clip[4],float step) {
    if(!(clip[3]>1.0f/255) || !finiteRenderFloat(clip[3]) || !(step>0) || !finiteRenderFloat(step))return;
    for(int k=0;k<2;++k) {
        const float grid=(k==0 ? 120.0f : 200.0f)/step;
        float p=clip[k]/clip[3]*grid+grid;
        clip[k]=(std::floor(p+0.5f)-grid)/grid*clip[3];
    }
}
inline void styleSh(const RenderStyleSettings& s,const float in[3][4],float out[3][4]) {
    const bool strong=s.style==RenderStyle::PsxStrong;
    const float ambient=strong ? 0.72f : 0.88f;
    const float contrast=strong ? 1.18f : 1.08f;
    const float cool[3]={0.94f,0.97f,1.0f};
    for(int c=0;c<3;++c)for(int k=0;k<4;++k)
        out[c][k]=in[c][k]*(s.enabled() ? (k==3 ? ambient*cool[c] : contrast) : 1.0f);
}
inline void styleFog(const RenderStyleSettings& s,const FogOverride& in,FogOverride* out) {
    *out=in;if(!s.enabled())return;
    const float strength=s.fog_strength;
    // Cheap monotonic density remap; no libm power calls during source zone transitions.
    for(int i=0;i<kFogLutEntries;++i) {
        float v=in.visibility[i];
        v=v*(1.0f-(strength-1.0f)*(1.0f-v));
        out->visibility[i]=v<0 ? 0 : (v>1 ? 1 : v);
    }
    if(s.fog_color_override)for(int i=0;i<3;++i)out->color[i]=s.fog_color[i];
    // Retain the source zone hue; stronger fog rather than removing scene content.
}
} // namespace ds
