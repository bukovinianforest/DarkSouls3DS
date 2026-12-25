// When a frame may start. Host-buildable, no SDK.
//
// Frames start on a grid of screen refreshes, `every` apart (2 = 30 FPS). citro3d's own limiter counts only every second
// refresh at 30 FPS, so a frame that is ready 1 ms late waits another 33 ms. Here a late frame starts at once and the
// next ones catch up with the grid; after a hitch longer than kCatchUp refreshes the grid starts anew, so a loading
// pause is not followed by a burst of short frames.
#pragma once
#include <cstdint>

namespace ds {
class FramePacer {
public:
    static constexpr int32_t kCatchUp = 2;

    // every = 0 switches the pacer off: the caller then relies on citro3d's limiter.
    void configure(uint32_t every) { every_ = every; set_ = false; }
    bool on() const { return every_ != 0; }

    // Refreshes left until the next frame is due, seen at refresh `now`. 0 = it may start at once.
    uint32_t early(uint32_t now) const {
        const int32_t left = set_ ? int32_t(due_ - now) : 0;
        return left > 0 ? uint32_t(left) : 0;
    }
    // A frame has started at refresh `now`.
    void begin(uint32_t now) {
        const int32_t late = set_ ? int32_t(now - due_) : 0;
        due_ = (!set_ || late < 0 || late > kCatchUp ? now : due_) + every_;
        set_ = true;
    }

private:
    uint32_t every_ = 0, due_ = 0;  // refresh counters wrap; only their differences are used
    bool set_ = false;
};

// The refreshes between two frames at `fps`, 0 when a 60 Hz screen has no whole number of them.
inline uint32_t refreshesPerFrame(float fps) {
    if (!(fps > 0)) return 0;
    const uint32_t every = uint32_t(60.0f / fps + 0.5f);
    const float off = float(every) * fps - 60.0f;
    return every && off < 0.01f && off > -0.01f ? every : 0;
}
}  // namespace ds
