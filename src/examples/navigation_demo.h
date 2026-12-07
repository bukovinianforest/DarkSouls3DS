// Integration example: an external module that drives a character with the public spatial APIs only
// (NavMesh/NavQuery for paths, CollisionQuery for ground and blocking checks, CharacterWorld and
// AnimationSystem for the character). It plans a path to a random reachable point near home, walks
// the waypoints, keeps the feet on the ground, checks each step with a capsule sweep and replans
// when blocked or done. No AI: the destination is random, the point is to exercise the APIs.
// In the app: demo_nav=1; on the PC: tests/engine (test_navigation_demo) and anim/spatial examples.
#pragma once

#include <cstdint>

#include "engine/anim/animation.h"
#include "engine/collision/collision_query.h"
#include "engine/nav/nav_query.h"
#include "engine/scene/character_world.h"

namespace ds {
namespace examples {

class NavigationDemo {
public:
    bool start(CharacterWorld* world, AnimationSystem* anim, const char* model_name, const NavMesh* nav,
               NavQuery* query, const CollisionQuery* collision, const Vec3& home, float radius = 12.0f,
               uint32_t seed = 1);
    void update(float dt);
    void stop();

    bool active() const { return world_ && world_->valid(handle_); }
    CharHandle handle() const { return handle_; }
    const NavPath& path() const { return path_; }

    struct Stats {
        uint32_t planned = 0, failed = 0, arrived = 0, blocked = 0;
        float walked = 0;
        NavStatus last = NavStatus::InvalidMesh;
    };
    const Stats& stats() const { return stats_; }

    float speed = 1.6f;          // m/s
    float capsule_radius = 0.35f;
    float capsule_height = 1.6f;

private:
    bool plan();

    CharacterWorld* world_ = nullptr;
    AnimationSystem* anim_ = nullptr;
    const NavMesh* nav_ = nullptr;
    NavQuery* query_ = nullptr;
    const CollisionQuery* col_ = nullptr;
    CharHandle handle_;
    Vec3 home_, pos_;
    float radius_ = 12.0f;
    uint32_t rng_ = 1;
    NavPath path_;
    uint32_t next_ = 0;   // index of the waypoint being walked to
    Stats stats_;
};

}  // namespace examples
}  // namespace ds
