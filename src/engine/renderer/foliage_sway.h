// Wind in plants, from DSR's own foliage and ivy vertex shaders. The converter keeps how far a vertex goes and along which
// level axis (tools/asset_converter/dsconv/foliage_sway.py); this is the clock and the cosines. One phase for the whole map.
#pragma once
#include "../assets/dsm_format.h"
#include "../core/finite.h"

#include <cmath>
#include <cstdint>

namespace ds {

class FoliageSway {
public:
    static constexpr float kSpeed = 0.3f, kStrength = 0.1f, kVerticality = 0.4f;  // of every material of the game that sways
    static constexpr float kSeconds = 2 * float(M_PI) / kSpeed;                   // after which everything repeats
    static constexpr uint32_t kAxes = 8;

    // Once a frame, 0 while the game stands still: both eyes then see one moment.
    void advance(float dt) {
        if (!isFinite(dt) || dt <= 0) return;
        seconds_ = std::fmod(seconds_ + dt, kSeconds);
        const float p = kSpeed * seconds_;
        level_ = kStrength * std::cos(p) * std::cos(3 * p) * std::cos(5 * p) * std::cos(7 * p);
        up_ = kStrength * kVerticality * std::cos(.5f * p) * std::cos(1.5f * p) * std::cos(2.5f * p) * std::cos(3.5f * p);
    }
    float seconds() const { return seconds_; }
    // Where a vertex with the full amount goes, in the units of a chunk's positions (dsf::Chunk::dq_scale).
    void shift(uint16_t material, const float scale[3], float out[3]) const {
        static constexpr float kAxis[kAxes][2] = {{1, 0}, {.923879533f, .382683432f}, {.707106781f, .707106781f}, {.382683432f, .923879533f},
            {0, 1}, {-.382683432f, .923879533f}, {-.707106781f, .707106781f}, {-.923879533f, .382683432f}};
        const float* axis = kAxis[material & (kAxes - 1)];
        out[0] = level_ * axis[0] / scale[0];
        out[1] = material & dsf::kSwayVertical ? up_ / scale[1] : 0;
        out[2] = level_ * axis[1] / scale[2];
    }

private:
    float seconds_ = 0, level_ = kStrength, up_ = kStrength * kVerticality;
};

}  // namespace ds
