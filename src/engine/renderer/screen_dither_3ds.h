#pragma once
#include <citro3d.h>
#include "screen_dither.h"
#include "source_tone.h"

namespace ds {
// Optional GPU-only final colour pass (SourceTone): the world is drawn into an offscreen target and
// copied to the display through the tone combiners. No readback or per-frame allocations.
class ScreenDither {
public:
    bool init();
    void shutdown();
    bool active()const{return scene_!=nullptr;}
    void begin(uint32_t clear);
    bool present(C3D_RenderTarget* display,const SourceTone* tone=nullptr);
    static constexpr unsigned kVramBytes=256*512*8; // RGBA8 + depth24/stencil8
private:
    C3D_Tex color_{},dummy_{};
    C3D_RenderTarget* scene_=nullptr;
    DVLB_s* dvlb_=nullptr;
    shaderProgram_s program_{};
    float* corners_=nullptr;
    DitherFrameState frame_;
};
// A 240x400 image over the current top-screen target, in the ScreenDither texture layout (a 256x512
// texture, texel column = 239 - screen row, texel row from v=0 = 399 - screen column): pre-rendered
// cutscene frames. The same vertex shader as ScreenDither; nearest sampling at 1:1, no depth, fog or
// blending. Draws on whatever target the frame draws on (ScreenDither's offscreen one included).
class ScreenImage {
public:
    bool init();
    void shutdown();  // caller waits for GPU idle first
    bool ready()const{return dvlb_!=nullptr;}
    bool draw(const C3D_Tex& image);
private:
    C3D_Tex dummy_{};
    DVLB_s* dvlb_=nullptr;
    shaderProgram_s program_{};
    float* corners_=nullptr;
};
} // namespace ds
