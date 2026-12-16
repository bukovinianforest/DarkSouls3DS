// PicaScale dynamic resolution controller: chooses the world render scale from measured frame times.
// Host-buildable, no SDK, no allocation (fixed sample rings), one call per frame.
#pragma once

#include <cstdint>

#include "picascale_types.h"

namespace ds::picascale {

// One finished frame. gpu_ms: C3D_GetDrawingTime (the GPU time of a frame that finished one or two
// frames ago; settle_frames covers that lag after a switch). cpu_ms: the CPU's own work in the frame
// (frame time minus the time blocked in C3D_FrameBegin). representative = false for frames that must not
// steer the resolution: map loading, streaming stalls, SD writes, cutscene video, menus.
struct FrameTiming {
    float frame_ms = 0, cpu_ms = 0, gpu_ms = 0;
    bool representative = true;
};

class DynamicResolution {
public:
    static constexpr uint32_t kMaxLevels = kProfileCount + 2;
    static constexpr uint32_t kRing = 1024;  // >= upscale window << kMaxBackoff
    static constexpr uint32_t kMaxBackoff = 2;

    // Levels: max_scale, every profile strictly between, min_scale (descending). Starts at `start`'s
    // nearest level (normally max_scale).
    void configure(const DynamicResolutionParams& params, float min_scale, float max_scale, float start);
    // Returns true when the level changed (applies from the next frame).
    bool observe(const FrameTiming& t);

    float scale() const { return levels_[level_]; }
    uint32_t level() const { return level_; }
    uint32_t levelCount() const { return level_count_; }
    float levelScale(uint32_t i) const { return levels_[i < level_count_ ? i : level_count_ - 1]; }
    uint32_t changes() const { return changes_; }
    SwitchReason lastReason() const { return reason_; }
    Bottleneck bottleneck() const { return bottleneck_; }
    uint32_t ignoredFrames() const { return ignored_; }
    uint32_t backoff() const { return backoff_; }
    // Medians of the current sample window (0 without samples), for the log line.
    float gpuMedian() const { return gpu_median_; }
    float cpuMedian() const { return cpu_median_; }

private:
    void switchTo(uint32_t level, SwitchReason why);
    float median(const float* ring, uint32_t last_n) const;
    float percentile(const float* ring, uint32_t last_n, float p) const;

    DynamicResolutionParams p_;
    float levels_[kMaxLevels] = {1.0f};
    uint32_t level_count_ = 1, level_ = 0;
    float gpu_[kRing] = {}, cpu_[kRing] = {};
    mutable float scratch_[kRing] = {};
    uint32_t head_ = 0, count_ = 0;          // samples since the last switch (after settling)
    uint32_t since_switch_ = 0;              // observed frames since the last switch
    uint32_t since_upscale_ = ~0u;           // frames since the last upscale (ping-pong detection)
    uint32_t backoff_ = 0;                   // upscale window = base << backoff
    uint32_t changes_ = 0, ignored_ = 0;
    SwitchReason reason_ = SwitchReason::None;
    Bottleneck bottleneck_ = Bottleneck::Unknown;
    float gpu_median_ = 0, cpu_median_ = 0;
};

}  // namespace ds::picascale
