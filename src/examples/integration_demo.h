// Integration example covering every public engine API a gameplay module needs, and nothing else:
//   1. the scene is loaded by the engine (app or test harness, public loaders) and handed over as
//      EngineApis;
//   2. a character is created through CharacterWorld;  3. an animation clip is started;
//   4. a ground query places it on the floor;  5. a path is found through the Navigation API;
//   6. the character follows the waypoints;  7. each step is checked with a capsule sweep;
//   8. a camera from the Camera API is made active, placed above the start and turned towards the
//      character with lookAt (a fixed observation camera, not a follow camera).
// No GPU, streaming or engine internals are touched. App: demo_api=1. PC: test_navigation.
#pragma once

#include <cstdint>

#include "engine/anim/animation.h"
#include "engine/camera/camera.h"
#include "engine/collision/collision_query.h"
#include "engine/nav/nav_query.h"
#include "engine/scene/character_world.h"

namespace ds {
namespace examples {

struct EngineApis {
    CharacterWorld* world = nullptr;
    AnimationSystem* anim = nullptr;
    const CollisionQuery* collision = nullptr;
    const NavMesh* nav = nullptr;
    NavQuery* query = nullptr;
    CameraSystem* cameras = nullptr;
};

class IntegrationDemo {
public:
    // Steps 2-5 and the camera; false (with `failedStep()`) if any public call fails.
    bool start(const EngineApis& api, const char* model_name, const Vec3& home, uint32_t seed = 3);
    void update(float dt);  // steps 6-8 every frame; replans at the end of a path
    void stop();

    // Bit n set once step n (1..8) succeeded at least once.
    uint32_t stepsDone() const { return steps_; }
    int failedStep() const { return failed_; }
    CharHandle character() const { return ch_; }
    CameraHandle camera() const { return cam_; }
    uint32_t visibleFrames() const { return visible_frames_; }
    uint32_t paths() const { return paths_; }
    float walked() const { return walked_; }

private:
    bool planPath();
    void mark(int step) { steps_ |= 1u << step; }

    EngineApis api_;
    CharHandle ch_;
    CameraHandle cam_;
    Vec3 home_, pos_, cam_pos_;
    NavPath path_;
    uint32_t next_ = 0;
    uint32_t rng_ = 3;
    uint32_t steps_ = 0, visible_frames_ = 0, paths_ = 0;
    int failed_ = 0;
    float walked_ = 0;
};

}  // namespace examples
}  // namespace ds
