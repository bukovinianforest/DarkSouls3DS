// The frame grid (engine/renderer/frame_pacing.h) against frames of given lengths.
#include "engine/renderer/frame_pacing.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <vector>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
constexpr double kRefresh = 1000.0 / 60;

// Starts of frames whose work takes the given times, in ms; the counter begins just before it wraps.
std::vector<double> starts(ds::FramePacer& p, const std::vector<double>& work, uint32_t base = 0xfffffff0u) {
    std::vector<double> out;
    double now = 0;
    for (double w : work) {
        const auto refresh = [&] { return base + uint32_t(std::floor(now / kRefresh + 1e-9)); };
        while (p.early(refresh())) now = (std::floor(now / kRefresh + 1e-9) + 1) * kRefresh;  // C3D_FrameSync
        p.begin(refresh());
        out.push_back(now);
        now += w;
    }
    return out;
}
double meanMs(const std::vector<double>& s, size_t from) { return (s.back() - s[from]) / double(s.size() - 1 - from); }
}  // namespace

int main() {
    CHECK(ds::refreshesPerFrame(30) == 2 && ds::refreshesPerFrame(60) == 1 && ds::refreshesPerFrame(20) == 3);
    CHECK(ds::refreshesPerFrame(25) == 0 && ds::refreshesPerFrame(0) == 0 && ds::refreshesPerFrame(-1) == 0);

    ds::FramePacer p;
    CHECK(!p.on() && p.early(7) == 0);
    p.configure(2);
    CHECK(p.on());
    // Light frames: exactly 30 a second, each on the grid.
    auto s = starts(p, std::vector<double>(40, 21.0));
    for (size_t i = 1; i < s.size(); ++i) CHECK(std::fabs(s[i] - s[i - 1] - 2 * kRefresh) < 1e-6);

    // One late frame: the next starts at once and the grid is met again, no frame is lost.
    p.configure(2);
    s = starts(p, {20, 20, 40, 20, 20, 20});
    CHECK(std::fabs(s[3] - (s[2] + 40)) < 1e-6);
    CHECK(std::fabs(s[4] - 8 * kRefresh) < 1e-6 && std::fabs(s[5] - 10 * kRefresh) < 1e-6);

    // Frames of 34 ms run at their own pace instead of falling to 15 a second.
    p.configure(2);
    s = starts(p, std::vector<double>(200, 34.0));
    CHECK(meanMs(s, 10) < 34.6);
    // A mean below the budget keeps 30 a second even when every second frame is over it.
    p.configure(2);
    std::vector<double> mixed;
    for (int i = 0; i < 200; ++i) mixed.push_back(i % 2 ? 42 : 22);
    s = starts(p, mixed);
    CHECK(std::fabs(meanMs(s, 10) - 2 * kRefresh) < 0.3);

    // After a hitch the grid starts anew: no burst of short frames.
    p.configure(2);
    s = starts(p, {20, 20, 400, 10, 10, 10, 10});
    for (size_t i = 4; i < s.size(); ++i) CHECK(s[i] - s[i - 1] > kRefresh && s[i] - s[i - 1] <= 2 * kRefresh + 1e-6);
    CHECK(std::fabs(s[6] - s[5] - 2 * kRefresh) < 1e-6);

    std::printf("frame pacing: %d failures\n", failures);
    return failures != 0;
}
