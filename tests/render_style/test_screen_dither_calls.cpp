#include "engine/renderer/screen_dither_3ds.h"
#include <cassert>
#include <cstdio>
#include <cmath>
#include <limits>
#include <algorithm>
#include "tev_reference.h"
static void evaluate(const float in[3],float out[3]) {
    const auto v=tev_reference::evaluate({in[0],in[1],in[2]});
    for(int c=0;c<3;++c)out[c]=float(v[c]);
}
int main() {
    using namespace ds;
    DitherFrameState frame;assert(!frame.finish());frame.begin();assert(frame.finish());assert(!frame.finish());
    for(unsigned fail=1;fail<=5;++fail) {
        mock_gpu::reset(fail);ScreenDither pass;
        assert(!pass.init());pass.shutdown();pass.shutdown();assert(!mock_gpu::live);
    }
    mock_gpu::reset();ScreenDither pass;C3D_RenderTarget display;
    assert(!pass.active() && !pass.present(&display));assert(pass.init());
    const unsigned allocation_count=mock_gpu::allocs;
    for(unsigned frame=0;frame<100;++frame) {
        mock_gpu::binds.clear();pass.begin(0xFFFFFFFF);
        assert(mock_gpu::viewport_w==240 && mock_gpu::viewport_h==400);
        auto* source=mock_gpu::target;assert(source && source!=&display);
        assert(pass.present(&display));assert(!pass.present(&display));
        assert(mock_gpu::target==&display && mock_gpu::binds.size()==3);
        assert(mock_gpu::binds[0].first==0 && mock_gpu::binds[0].second==source->color);
        assert(mock_gpu::binds[1].first==1 && mock_gpu::binds[2].first==2);
        assert(mock_gpu::binds[1].second==mock_gpu::binds[2].second);
        assert(mock_gpu::allocs==allocation_count); // no allocation in begin/present
    }
    assert(mock_gpu::splits==100 && mock_gpu::draws==100);
    pass.shutdown();assert(!pass.active() && !mock_gpu::live);
    mock_gpu::reset();ScreenDither tonePass;assert(tonePass.init());
    SourceTone tone;tone.saturation=.83f;for(unsigned c=0;c<3;++c){tone.brightness[c]=1.06f;tone.contrast[c]=1.14f;}
    const auto count=mock_gpu::allocs;
    for(unsigned frame=0;frame<100;++frame){mock_gpu::binds.clear();tonePass.begin(0);
        assert(tonePass.present(&display,&tone));assert(!tonePass.present(&display,&tone));assert(mock_gpu::allocs==count);}
    // Burg bonfire h1064B1 / ToneCorrectBank11: the old centred contrast
    // clipped 13/255 grey to black. This calibrated LDR renderer has no DSR
    // HDR + gamma stage, so defer contrast instead of erasing shadow detail.
    tone.saturation=.9f;
    for(int c=0;c<3;++c){tone.brightness[c]=1.05f;tone.contrast[c]=c==1?1.14f:1.15f;}
    mock_gpu::binds.clear();tonePass.begin(0);assert(tonePass.present(&display,&tone));
    float previous[3]={};
    for(int grey=8;grey<=32;++grey){
        const float in[3]={grey/255.f,grey/255.f,grey/255.f};float actual[3];evaluate(in,actual);
        for(int c=0;c<3;++c){
            assert(actual[c]>0 && actual[c]>=previous[c]);
            assert(std::fabs(actual[c]-in[c]*1.05f)<=.501f/255);previous[c]=actual[c];
        }
    }
    float max_error=0;
    for(float sat:{0.f,.8f,.83f,1.f,1.2f}){
        tone.saturation=sat;assert(tone.supported());
        mock_gpu::binds.clear();tonePass.begin(0);assert(tonePass.present(&display,&tone));
        for(int r=0;r<256;r+=17)for(int g=0;g<256;g+=17)for(int b=0;b<256;b+=17){
            const float in[3]={r/255.f,g/255.f,b/255.f};float actual[3],want[3];
            evaluate(in,actual);const auto reference=tev_reference::ideal(tone,{in[0],in[1],in[2]});
            const auto bound=tev_reference::errorBound(tone,{in[0],in[1],in[2]});
            for(int c=0;c<3;++c)want[c]=float(reference[c]);
            for(int c=0;c<3;++c){max_error=std::max(max_error,std::fabs(actual[c]-want[c]));assert(std::fabs(actual[c]-want[c])<=bound[c]);}
        }
    }
    tone=SourceTone();mock_gpu::binds.clear();tonePass.begin(0);assert(tonePass.present(&display,&tone));
    for(int i=0;i<256;++i){float in[3]={i/255.f,(255-i)/255.f,127/255.f},actual[3];evaluate(in,actual);
        for(int c=0;c<3;++c)assert(actual[c]==in[c]);}
    tone.hue=1;assert(!tone.supported());tone.hue=0;tone.saturation=std::numeric_limits<float>::quiet_NaN();assert(!tone.supported());
    tone=SourceTone();tone.contrast[0]=1.15f;
    assert(tone.supported() && tone.deferredContrast() && tone.neutral());
    mock_gpu::binds.clear();tonePass.begin(0);assert(tonePass.present(&display,&tone));
    for(int grey=0;grey<256;++grey){float in[3]={grey/255.f,grey/255.f,grey/255.f},actual[3];evaluate(in,actual);
        for(int c=0;c<3;++c)assert(actual[c]==in[c]);}
    tone.saturation=1.2f;tone.brightness[0]=2;assert(!tone.supported());
    std::printf("source tone: 20480 RGB samples, max 8-bit stage error %.6f; neutral exact\n",max_error);
    tonePass.shutdown();assert(!mock_gpu::live);
    std::puts("screen dither API contracts: 100 frames, non-null texture units, one resolve/frame, all 5 allocation failures cleaned up");
}
