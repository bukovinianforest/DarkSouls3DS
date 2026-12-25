// MapTour (config dev_tour): the order of placing, settling and measuring, and what a broken tour file does.
#include <cstdio>
#include <string>

#include "runtime/map_tour.h"

using ds::runtime::MapTour;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static std::string file(const char* text) {
    const std::string path = "map_tour_test.txt";
    FILE* f = std::fopen(path.c_str(), "w");
    std::fputs(text, f);
    std::fclose(f);
    return path;
}

int main() {
    constexpr float dt = 1.0f / 30.0f;
    MapTour off;
    CHECK(!off.load("no such file", 6) && off.count() == 0);
    CHECK(off.update(dt, false) == MapTour::Step::None && !off.active() && off.turn(1.8f) == 0);
    CHECK(!off.load(file("1 2 3\n").c_str(), 0));  // the option is off

    MapTour tour;
    CHECK(tour.load(file("1 2 3\nnan 0 0\n4 5 6\nbroken\n7 8 9\n").c_str(), 6));
    CHECK(tour.count() == 2);  // a bad number is skipped, a broken line ends the list
    CHECK(tour.update(dt, false) == MapTour::Step::Place && tour.number() == 1 && tour.point().x == 1);
    CHECK(tour.turn(1.8f) == 0);  // the camera waits while the place loads

    int frames = 0;
    MapTour::Step step = MapTour::Step::None;
    // Streaming keeps running for three seconds: measuring starts one quiet second later.
    while (step == MapTour::Step::None && frames < 1000) step = tour.update(dt, ++frames <= 90);
    CHECK(step == MapTour::Step::Measure && frames >= 119 && frames <= 122);
    CHECK(tour.phase() == MapTour::Phase::Measuring && uint32_t(tour.phase()) == 2);  // check_map.py reads this value

    float angle = 0;
    frames = 0;
    do {
        angle += tour.turn(1.8f) * 1.8f * dt;
        step = tour.update(dt, true);
        ++frames;
    } while (step == MapTour::Step::None && frames < 1000);
    CHECK(step == MapTour::Step::Place && tour.number() == 2 && tour.point().z == 6);
    CHECK(angle > 6.2f && angle < 6.4f);  // one full turn

    frames = 0;
    do step = tour.update(dt, true); while (step == MapTour::Step::None && ++frames < 1000);
    CHECK(step == MapTour::Step::Measure && tour.settleSeconds() >= 15);  // streaming never settles: bounded wait
    do step = tour.update(dt, false); while (step == MapTour::Step::None);
    CHECK(step == MapTour::Step::Finished && !tour.active() && tour.number() == 0);
    CHECK(tour.update(dt, false) == MapTour::Step::Finished);
    std::remove("map_tour_test.txt");
    std::printf("map_tour_tests: %d failures\n", failures);
    return failures != 0;
}
