// Carrying the rider and the camera with a moving vertical door part (a lift platform): the platform
// offset is applied, the rider and camera get the same delta, then the controller's fixed steps run.
#include <cmath>
#include <cstdio>

#include "../engine/collision_test_util.h"
#include "engine/collision/collision_world.h"
#include "gameplay/camera/third_person_camera.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/world_collision.h"

using namespace ds;
using namespace ds::gameplay;

static unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

namespace {

constexpr float kHalfX = 1.4f, kHalfZ = 1.09f;  // 2.8 x 2.18 m
constexpr float kRise = 72.95f, kPeak = 6.31f;

struct Fixture {
    coltest::TestWorld w;
    CollisionWorld world;
    CollisionQuery query;
    EngineWorldCollision adapter;
    bool ok = false;
    Fixture() {
        w.box(Vec3(-kHalfX, -1.0f, -kHalfZ), Vec3(kHalfX, 0.0f, kHalfZ), 0);
        w.part_flags = {dsf::kCollPartDoor};
        w.finish(4.0f);
        ok = world.init(&w.data) && world.bindVerticalPart(0) && query.init(&world) && adapter.bind(&query);
    }
    ~Fixture() { query.shutdown(); world.shutdown(); }
};

// Half-cosine ease: speed peaks at kPeak m/s, total rise kRise.
float profile(float t, float duration) {
    const float u = std::fmin(std::fmax(t / duration, 0.0f), 1.0f);
    return kRise * 0.5f * (1.0f - std::cos(3.14159265f * u));
}

void test_carry_follows_platform() {
    const float duration = kRise * 3.14159265f / (2.0f * kPeak);
    const float dt = 1.0f / 30.0f;
    Fixture f;
    CHECK(f.ok);
    CharacterController c;
    c.setStart(Vec3(0.3f, 0.0f, -0.2f), 0.0f, &f.adapter);
    const float x0 = c.position().x, z0 = c.position().z;
    FixedStep clock;
    float prev = 0, worst = 0, landed = 0;  // landed: largest single receipt
    bool grounded_always = true;
    PlayerInput in;
    const int total = int(2.0f * duration / dt);
    for (int i = 1; i <= total; ++i) {
        const float t = float(i) * dt;
        const float off = t <= duration ? profile(t, duration) : profile(2.0f * duration - t, duration);
        CHECK(f.world.setVerticalOffset(0, off));
        c.carry(Vec3(0, off - prev, 0));
        prev = off;
        const int steps = clock.advance(double(dt));
        for (int s = 0; s < steps; ++s) {
            c.update(in, 0.0f, FixedStep::kStep, &f.adapter);
            landed = std::fmax(landed, c.takeLandedHeight());
            grounded_always = grounded_always && c.grounded();
            worst = std::fmax(worst, std::fabs(c.position().y - off));
        }
    }
    CHECK(grounded_always);
    CHECK(worst < 0.01f);
    // Not exactly 0: the floor snap rounds in float at y up to 73 m (ulp 7.6e-6), so a receipt holds a few
    // ulps. The fall damage threshold is 5 m (fall_source::kSafeHeight).
    CHECK(landed < 1e-3f);
    CHECK(c.position().x == x0 && c.position().z == z0);
}

void test_edge() {
    for (int outside = 0; outside < 2; ++outside) {
        Fixture f;
        CHECK(f.ok);
        CharacterController c;
        const float x = outside ? kHalfX + 0.1f : kHalfX - 0.1f;
        c.setStart(Vec3(x, 0.0f, 0.0f), 0.0f, &f.adapter);
        PlayerInput in;
        float prev = 0;
        for (int i = 1; i <= 60; ++i) {
            const float off = 0.05f * float(i);
            f.world.setVerticalOffset(0, off);
            const bool on_top = std::fabs(c.position().x) < kHalfX;  // the lift's footprint test
            if (on_top) c.carry(Vec3(0, off - prev, 0));
            prev = off;
            c.update(in, 0.0f, FixedStep::kStep, &f.adapter);
        }
        if (!outside) {
            CHECK(c.grounded());
            CHECK(std::fabs(c.position().y - 3.0f) < 0.01f);
        } else {
            CHECK(!c.grounded());
            CHECK(c.position().y < 0.0f);  // fell under gravity, the platform rose away
        }
    }
}

void test_carry_rejects_non_finite() {
    Fixture f;
    CharacterController c;
    c.setStart(Vec3(0, 0, 0), 0.0f, &f.adapter);
    const Vec3 before = c.position();
    const float nan = std::nanf("");
    c.carry(Vec3(nan, 1, 0));
    c.carry(Vec3(0, INFINITY, 0));
    CHECK(c.position().x == before.x && c.position().y == before.y && c.position().z == before.z);
}

void test_camera_translate() {
    Fixture f;
    ThirdPersonCamera cam;
    cam.reset(Vec3(0, 0, 0), 0.0f, &f.adapter);
    OrbitInput orbit;
    CameraSubject s;
    for (int i = 0; i < 30; ++i) cam.update(s, orbit, 1.0f / 30.0f, &f.adapter);
    ThirdPersonCamera ref = cam;
    const Vec3 d(0.0f, 0.37f, 0.0f);
    const Vec3 p0 = cam.position(), f0 = cam.focus();
    cam.translate(d);
    CHECK(std::fabs(cam.position().y - (p0.y + d.y)) < 1e-6f && std::fabs(cam.focus().y - (f0.y + d.y)) < 1e-6f);
    CHECK(cam.position().x == p0.x && cam.focus().x == f0.x && cam.focus().z == f0.z);
    CameraSubject moved = s;
    moved.feet = s.feet + d;
    cam.update(moved, orbit, 1.0f / 30.0f, &f.adapter);
    ref.update(s, orbit, 1.0f / 30.0f, &f.adapter);
    // focus - head: the camera that was translated with its feet sits where the untouched one does, shifted by d
    CHECK(std::fabs((cam.focus().y - moved.feet.y) - (ref.focus().y - s.feet.y)) < 1e-4f);
    CHECK(std::fabs((cam.position().y - moved.feet.y) - (ref.position().y - s.feet.y)) < 1e-4f);
    const Vec3 nan_d(std::nanf(""), 0, 0);
    const Vec3 before = cam.position();
    cam.translate(nan_d);
    CHECK(cam.position().x == before.x);
}

}  // namespace

int main() {
    test_carry_follows_platform();
    test_edge();
    test_carry_rejects_non_finite();
    test_camera_translate();
    std::printf("platform_carry_tests: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
