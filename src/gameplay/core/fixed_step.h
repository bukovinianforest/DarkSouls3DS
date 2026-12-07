#pragma once

#include <cmath>

namespace ds::gameplay {

// Bounded fixed simulation clock. Discard whole overdue steps, retaining the fractional remainder.
class FixedStep {
public:
    static constexpr float kStep = 1.0f / 60.0f;
    static constexpr int kMaxSteps = 4;

    int advance(double seconds) {
        dropped_seconds_ = 0;
        if (!(seconds > 0) || !std::isfinite(seconds)) return 0;
        accumulator_ += seconds;
        double count = std::floor((accumulator_ + 1e-9) / kInterval);
        int steps = count > kMaxSteps ? kMaxSteps : int(count);
        if (count > kMaxSteps) dropped_seconds_ = (count - kMaxSteps) * kInterval;
        accumulator_ = std::fmax(0.0, accumulator_ - count * kInterval);
        return steps;
    }
    void reset() { accumulator_ = dropped_seconds_ = 0; }
    double droppedSeconds() const { return dropped_seconds_; }

private:
    static constexpr double kInterval = 1.0 / 60.0;
    double accumulator_ = 0;
    double dropped_seconds_ = 0;
};

}  // namespace ds
