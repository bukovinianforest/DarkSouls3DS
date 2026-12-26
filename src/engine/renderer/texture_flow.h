// Moving textures: lava, sludge, clouds, shafts of light. A material definition of DSR gives the speed of its first texture
// (g_TexScroll_0); the converter names it by its row here (tools/asset_converter/dsconv/texture_flow.py). One clock for a map.
#pragma once
#include "../assets/dsm_format.h"
#include "../core/finite.h"

#include <cmath>
#include <cstdint>
#include <iterator>

namespace ds {

class TextureFlow {
public:
    static constexpr float kSeconds = 1000;  // every speed is a whole number of thousandths: after this all repeats

    // Once a frame, 0 while the game stands still: both eyes then see one moment.
    void advance(float dt) {
        if (isFinite(dt) && dt > 0) seconds_ = std::fmod(seconds_ + dt, kSeconds);
    }
    // What to add to the stored coordinates of the first texture (dsf::Batch::uv_scale); 0 0 for a still one.
    void shift(uint16_t material, float uv_scale, float out[2]) const {
        const uint32_t row = material >> dsf::kFlowShift;
        out[0] = out[1] = 0;
        if (!row || row > std::size(dsf::kTextureFlows) || !(uv_scale > 0)) return;
        for (int i = 0; i < 2; i++) {
            const float turns = dsf::kTextureFlows[row - 1][i] * seconds_;
            out[i] = (turns - std::floor(turns)) / uv_scale;
        }
    }

private:
    float seconds_ = 0;
};

}  // namespace ds
