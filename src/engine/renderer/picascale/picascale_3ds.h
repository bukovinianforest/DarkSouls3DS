// PicaScale GPU reconstruction pass (citro3d 1.7.1, PICA200). One draw call: a 4x4-vertex grid (18
// triangles) covering the 240x400 top-screen target, sampling the low-resolution world colour with
// texture units 0-2 and combining in the TEV. No readback, no intermediate texture, no allocation per
// frame. Depends on SourceTone only to share the project's tone combiners (configureToneTev).
#pragma once

#include <citro3d.h>
#include <cstdint>

#include "../source_tone.h"
#include "picascale_types.h"

namespace ds::picascale {

// PicaSharpen combiners (4 of the 6 TEV stages, stages 4-5 pass through). With taps A = tex1, B = tex2
// and the centre C = tex0, all bilinear:
//   S0  Blur = lerp(B, A, 128/255)                    INTERPOLATE(TEX1, TEX2, CONST)
//   S1  Bk   = lerp(C, Blur, k)                       INTERPOLATE(PREV, TEX0, CONST k)
//   S2  F    = Bk + (1 - C) - 1/2                     ADD_SIGNED(PREV, 1-TEX0)   = 1/2 - k (C - Blur)
//   S3  R    = C + (1 - F) - 1/2                      ADD_SIGNED(TEX0, 1-PREV)   = C + k (C - Blur)
// The two complemented ADD_SIGNED stages keep the signed high-pass in the unsigned 8-bit combiner
// (offset by 1/2) and cancel the 1/2 offset exactly in both 128-centred integer and 0.5-centred float
// combiner models; flat areas are reproduced exactly. Alpha = 1. See PICASCALE_ARCHITECTURE.md.
void configureSharpenTev(float strength);

class ReconstructionPass {
public:
    bool init();
    void shutdown();  // the caller waits for GPU idle first
    bool ready() const { return dvlb_ != nullptr; }
    // Draws on the current target (the display; the caller has bound it with the full viewport) the
    // reconstruction of `scene`, whose world occupies texels [0,vp.w) x [0,vp.h). Nearest/Bilinear apply
    // `tone` (nullptr: none). PicaSharpen needs four stages, so with a non-neutral tone it draws Bilinear +
    // tone and sets *sharpen_fell_back. Returns the TEV stages configured (an upper bound with tone), 0 if
    // the pass is unavailable.
    unsigned draw(const C3D_Tex& scene, Viewport vp, UpscaleMode mode, float sharpness, SharpenAxis axis,
                  const SourceTone* tone, bool* sharpen_fell_back);

    static constexpr unsigned kVertices = 16, kIndices = 54, kTriangles = 18;

private:
    C3D_Tex linear_{}, nearest_{}, dummy_{};  // linear_/nearest_: views of the caller's texture
    DVLB_s* dvlb_ = nullptr;
    shaderProgram_s program_{};
    int loc_geo_ = -1, loc_tcm_ = -1, loc_tap_ = -1;
    float* vertices_ = nullptr;   // linear memory, kVertices x float4
    uint8_t* indices_ = nullptr;  // linear memory, kIndices
};

}  // namespace ds::picascale
