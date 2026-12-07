#pragma once
#include <cstdint>
#include "engine/assets/dsm_format.h"

namespace ds {
// Source alpha blends and alpha tests use diffuse.a * vertex.a: DSR pixel
// programs alpha-test mul(gSMP_0.w, COLOR0.w) and their vertex programs pass
// the mesh COLOR0.w (out/graphics-quality-20261203, dxbc-alpha-contract).
// Blend2 uses vertex alpha as a layer weight, not surface opacity. Ordinary
// opaque meshes also contain zero vertex alpha; do not make those disappear.
inline bool worldVertexOpacity(uint8_t type, uint8_t blend) {
    return type == dsf::kMatUnlit ||
        ((blend == dsf::kBlendAlpha || blend == dsf::kBlendAlphaTest) && type != dsf::kMatLightmapBlend2);
}
// Two fixed-function RGB MODULATE stages. Divide the source gain before the
// first stage so an intermediate clamp cannot lose an unsaturated final value.
// Alpha is passed through unchanged by the renderer. Legacy gain=1 is a no-op.
struct UnlitGainStages { uint8_t factor; bool scale16; };
inline UnlitGainStages unlitGainStages(float gain) {
    const bool scale16 = gain > 8.0f;
    const float scale = scale16 ? 16.0f : 8.0f;
    return {uint8_t(gain / scale * 255.0f + 0.5f), scale16};
}
} // namespace ds
