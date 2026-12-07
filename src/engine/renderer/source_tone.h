#pragma once
#include "engine/core/finite.h"
#include <cstdint>
namespace ds {
// LDR brightness/saturation subset of ToneCorrectBank, after scene fog, before HUD.
// Retain source contrast for provenance/blending, but defer its application until
// the preceding original HDR/gamma transform is supported. A .5-centred affine
// offset on our calibrated LDR lighting destroys existing shadow detail.
struct SourceTone {
    float brightness[3]={1,1,1},contrast[3]={1,1,1};
    float saturation=1,hue=0,sfx=1;
    bool neutral()const {
        return saturation==1 && brightness[0]==1 && brightness[1]==1 && brightness[2]==1 &&
            hue==0;
    }
    bool deferredContrast()const {return contrast[0]!=1 || contrast[1]!=1 || contrast[2]!=1;}
    bool supported()const {
        if(!isFinite(saturation)||saturation<0||saturation>2||!isFinite(hue)||hue!=0||!isFinite(sfx))return false;
        for(unsigned c=0;c<3;++c)
            if(!isFinite(brightness[c])||!isFinite(contrast[c])||brightness[c]<0||contrast[c]<0||
               brightness[c]*(saturation>1?saturation:1)>2)return false;
        return true;
    }
};
inline float toneClamp(float x){return x<0?0:(x>1?1:x);}
inline uint32_t toneRgb(float r,float g,float b){
    return 0xff000000u|uint32_t(toneClamp(r)*255+.5f)|
        (uint32_t(toneClamp(g)*255+.5f)<<8)|(uint32_t(toneClamp(b)*255+.5f)<<16);
}
inline SourceTone blendTone(const SourceTone& a,const SourceTone& b,float t){
    SourceTone o;
    for(unsigned c=0;c<3;++c){o.brightness[c]=a.brightness[c]+(b.brightness[c]-a.brightness[c])*t;
        o.contrast[c]=a.contrast[c]+(b.contrast[c]-a.contrast[c])*t;}
    o.saturation=a.saturation+(b.saturation-a.saturation)*t;
    o.hue=a.hue+(b.hue-a.hue)*t;o.sfx=a.sfx+(b.sfx-a.sfx)*t;return o;
}
// CPU reference for the supported LDR subset; contrast is intentionally deferred.
inline void sourceToneColor(const SourceTone& t,const float in[3],float out[3]){
    const float l=.299f*in[0]+.587f*in[1]+.114f*in[2];
    for(unsigned c=0;c<3;++c){const float v=l+(in[c]-l)*t.saturation;
        out[c]=toneClamp(v*t.brightness[c]);}
}
}
