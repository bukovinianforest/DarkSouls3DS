#pragma once
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include "engine/renderer/screen_dither_3ds.h"
// Independent configured-state interpreter for the Azahar accelerated TEV model.
// Quantize BEFORE scale, as glsl_fs_shader_gen::WriteTevStage does. Input is the
// RGBA8 resolve attachment, not unquantized shader arithmetic. Not PICA proof.
namespace tev_reference {
using RGB=std::array<double,3>;
inline double clamp(double x){return std::max(0.0,std::min(1.0,x));}
inline double byte(double x){return std::floor(clamp(x)*255.0+.5)/255.0;}
inline RGB evaluate(RGB in){
    for(auto& x:in)x=byte(x);
    RGB prev{};
    for(int stage=0;stage<6;++stage){const auto& e=*C3D_GetTexEnv(stage);RGB a[3]{};
        for(int j=0;j<3;++j){
            for(int c=0;c<3;++c)a[j][c]=e.src[j]==GPU_TEXTURE0?in[c]:
                e.src[j]==GPU_PREVIOUS?prev[c]:e.src[j]==GPU_CONSTANT?double((e.color>>(8*c))&255)/255.0:0;
            const int k=e.op[j]==GPU_TEVOP_RGB_SRC_R?0:e.op[j]==GPU_TEVOP_RGB_SRC_G?1:e.op[j]==GPU_TEVOP_RGB_SRC_B?2:-1;
            if(k>=0)a[j].fill(a[j][k]);
        }
        double dot=0;for(int c=0;c<3;++c)dot+=4*(a[0][c]-.5)*(a[1][c]-.5);
        for(int c=0;c<3;++c){double v=0;switch(e.func){
            case GPU_REPLACE:v=a[0][c];break;
            case GPU_MULTIPLY_ADD:v=a[0][c]*a[1][c]+a[2][c];break;
            case GPU_DOT3_RGB:v=dot;break;
            case GPU_INTERPOLATE:v=a[0][c]*a[2][c]+a[1][c]*(1-a[2][c]);break;
            case GPU_MODULATE:v=a[0][c]*a[1][c];break;
            case GPU_SUBTRACT:v=a[0][c]-a[1][c];break;
            case GPU_ADD_SIGNED:v=a[0][c]+a[1][c]-.5;break;
            default:assert(false);
        }prev[c]=clamp(byte(v)*e.scale);}
    }return prev;
}
// Independent real-valued matrix specification: rational Rec.601 coefficients,
// source saturation, positive per-channel gain, and final [0,1] clamp.
inline RGB ideal(const ds::SourceTone& t,RGB in){
    const double y=(299*in[0]+587*in[1]+114*in[2])/1000;
    RGB out{};for(int c=0;c<3;++c)out[c]=clamp(t.brightness[c]*(t.saturation*in[c]+(1-t.saturation)*y)-t.black);return out;
}
// Error propagated from coefficient rounding (<= .5/255) and stage rounding
// (<= .5/255). Clamp is 1-Lipschitz. Integer subtraction/pass-through is exact.
// A per-sample bound retains scale: dark inputs do not inherit highlight error.
inline RGB errorBound(const ds::SourceTone& t,RGB in){
    if(t.neutral() || !t.supported())return {};
    const double a=587.0/701,b=299.0/1000,aq=byte(a),bq=byte(b),q=.5/255;
    const double inner=a*in[1]+(1-a)*in[2],y=b*in[0]+(1-b)*inner;
    const double ey=(1-bq)*(std::abs(aq-a)*std::abs(in[1]-in[2])+q)+
                    std::abs(bq-b)*std::abs(in[0]-inner)+q;
    RGB bound{};
    for(int c=0;c<3;++c){double ev,v,g;
        if(t.saturation<=1){const double sq=byte(t.saturation);
            ev=(1-sq)*ey+std::abs(sq-t.saturation)*std::abs(in[c]-y)+q;
            v=t.saturation*in[c]+(1-t.saturation)*y;g=t.brightness[c];
        }else{const double k=(t.saturation-1)/double(t.saturation),kq=byte(k);
            ev=kq*ey+std::abs(kq-k)*y+q;
            v=std::max(0.0,in[c]-k*y);g=t.brightness[c]*double(t.saturation);
        }
        const double gq=g>1?1+byte(g-1):byte(g);
        bound[c]=gq*ev+std::abs(gq-g)*v+(g==1?0:q)+(t.black>0?gq*q+std::abs(gq-g)/g*t.black:0)+1e-6;
    }return bound;
}

}
