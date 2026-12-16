#pragma once
#include <citro3d.h>
#include "screen_dither.h"
#include "source_tone.h"

namespace ds {
// Source-tone combiners for a colour pass that samples the final scene colour on texture unit 0
// (ScreenDither; PicaScale's bilinear reconstruction). Resets all six TEV stages; nullptr, unsupported
// or neutral tones copy texture 0. Alpha = the stage-0 constant.
void configureToneTev(const SourceTone* tone);
// Optional GPU-only final colour pass (SourceTone): the world is drawn into an offscreen target and
// copied to the display through the tone combiners. No readback or per-frame allocations.
class ScreenDither {
public:
    bool init();
    void shutdown();
    bool active()const{return scene_!=nullptr;}
    // Clears the offscreen target and draws the world into its [0,width) x [0,height) corner
    // (tilted axes; PicaScale passes less than the native 240x400).
    void begin(uint32_t clear,unsigned width=240,unsigned height=400);
    // True between begin and the present that resolves it.
    bool pending()const{return frame_.pending;}
    // split_flags: the C3D_FrameSplit flags that hand the scene list to the GX queue. While the queue
    // already runs (Renderer early submit, stereo overlap) the list starts at once and must flush
    // itself (GX_CMDLIST_FLUSH); otherwise C3D_FrameEnd(0) flushes it before the queue runs.
    bool present(C3D_RenderTarget* display,const SourceTone* tone=nullptr,uint8_t split_flags=0);
    // The first half of present: ends this frame's offscreen drawing (once per begin) and makes
    // `display` the target. False when nothing is pending. The caller then draws its own pass.
    bool beginResolve(C3D_RenderTarget* display,uint8_t split_flags=0);
    // The offscreen scene colour (256x512 RGBA8, nearest filtering, clamp to edge).
    const C3D_Tex& color()const{return color_;}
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
