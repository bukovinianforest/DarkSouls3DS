#pragma once
#include <citro3d.h>
#include "screen_dither.h"
#include "source_tone.h"

namespace ds {
// Optional GPU-only final colour pass; no readback or per-frame allocations.
class ScreenDither {
public:
    bool init(bool dither=true);
    void shutdown();
    bool active()const{return scene_!=nullptr;}
    void begin(uint32_t clear);
    bool present(C3D_RenderTarget* display,const SourceTone* tone=nullptr);
    static constexpr unsigned kVramBytes=256*512*8; // RGBA8 + depth24/stencil8
private:
    C3D_Tex color_{},pattern_{};
    C3D_RenderTarget* scene_=nullptr;
    DVLB_s* dvlb_=nullptr;
    shaderProgram_s program_{};
    float* corners_=nullptr;
    DitherFrameState frame_;
    bool dither_=true;
};
} // namespace ds
