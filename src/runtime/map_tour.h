#pragma once
#include <cstdint>
#include <cstdio>

#include "engine/core/finite.h"
#include "engine/math3d.h"

namespace ds::runtime {
// Unattended measuring tour (config dev_tour=<seconds per point>): the ordinary game, with its enemies, AI and
// streaming, places the player at every point of maps/<map>/tour.txt ("x y z" of the feet per line, written by
// tests/roadmap/walk.cpp), waits for streaming to settle and turns the camera once around. The profile CSV carries
// the point (from 1) and the phase of every frame. Developer runs only; it holds no game rule.
class MapTour {
public:
    static constexpr uint32_t kMaxPoints = 64;
    static constexpr float kMinSettle = 2.0f;    // enemies near the point wake and start their goals
    static constexpr float kQuiet = 1.0f;        // streaming idle for this long
    static constexpr float kMaxSettle = 15.0f;
    enum class Phase : uint8_t { Off, Settling, Measuring };
    enum class Step : uint8_t { None, Place, Measure, Finished };

    bool load(const char* path, float seconds) {
        *this = MapTour();
        FILE* f = seconds > 0 ? std::fopen(path, "r") : nullptr;
        if (!f) return false;
        Vec3 p;
        while (count_ < kMaxPoints && std::fscanf(f, "%f %f %f", &p.x, &p.y, &p.z) == 3)
            if (isFinite(p.x) && isFinite(p.y) && isFinite(p.z)) points_[count_++] = p;
        std::fclose(f);
        seconds_ = seconds;
        return count_ > 0;
    }

    // One call per frame. Place: put the player at point(); Measure: the turn starts; Finished: end the run.
    Step update(float dt, bool streaming) {
        if (!count_ || finished_) return finished_ ? Step::Finished : Step::None;
        if (phase_ == Phase::Off) return begin(0);
        time_ += dt;
        if (phase_ == Phase::Settling) {
            quiet_ = streaming ? 0.0f : quiet_ + dt;
            if ((time_ < kMinSettle || quiet_ < kQuiet) && time_ < kMaxSettle) return Step::None;
            settle_ = time_;
            phase_ = Phase::Measuring;
            time_ = 0;
            return Step::Measure;
        }
        if (time_ < seconds_) return Step::None;
        if (index_ + 1 < count_) return begin(index_ + 1);
        phase_ = Phase::Off;
        finished_ = true;
        return Step::Finished;
    }

    bool active() const { return phase_ != Phase::Off; }
    Phase phase() const { return phase_; }
    uint32_t number() const { return active() ? index_ + 1 : 0; }  // 1-based, as in the CSV
    uint32_t count() const { return count_; }
    const Vec3& point() const { return points_[index_]; }
    float settleSeconds() const { return settle_; }
    // Share of the manual orbit rate (rad/s) that makes one full turn while measuring.
    float turn(float orbit_rate) const {
        return phase_ == Phase::Measuring && orbit_rate > 0 ? 6.2831853f / (seconds_ * orbit_rate) : 0.0f;
    }

private:
    Step begin(uint32_t index) {
        index_ = index;
        phase_ = Phase::Settling;
        time_ = quiet_ = 0;
        return Step::Place;
    }
    Vec3 points_[kMaxPoints]{};
    uint32_t count_ = 0, index_ = 0;
    Phase phase_ = Phase::Off;
    bool finished_ = false;
    float seconds_ = 0, time_ = 0, quiet_ = 0, settle_ = 0;
};
}  // namespace ds::runtime
