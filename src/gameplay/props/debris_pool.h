// DebrisPool: rigid-piece debris of broken props. A broken prop's debris model (a character DSA whose
// bones are rigid pieces) is spawned as a pile; each piece flies out, falls under gravity, bounces on
// the world collision (rays only, pieces never test each other) and the pile goes to sleep. At most
// kPiles piles of kMaxPieces pieces; the pool yields one skin matrix per bone. Pure gameplay logic
// (no rendering, no IO). init allocates one block; nothing after it allocates.
#pragma once

#include <cstdint>

#include "engine/anim/character.h"   // Mat34
#include "engine/assets/breakable_format.h"
#include "engine/collision/collision_query.h"
#include "engine/math3d.h"

namespace ds {

class DebrisPool {
public:
    static constexpr uint32_t kPiles = 4, kMaxPieces = 96;
    static constexpr float kStep = 1.0f / 30.0f;          // fixed simulation step
    static constexpr uint32_t kMaxStepsPerUpdate = 3;     // a long frame cannot spiral
    static constexpr uint32_t kRayBudget = 128;           // ground + wall rays per update, all piles (Task 12 tunes)
    static constexpr float kMaxAwakeSeconds = 8.0f;       // a pile force-sleeps after this long awake
    static constexpr float kKillDepth = 10.0f;            // a piece this far below its spawn height freezes

    DebrisPool() = default;
    ~DebrisPool() { shutdown(); }
    DebrisPool(const DebrisPool&) = delete;
    DebrisPool& operator=(const DebrisPool&) = delete;

    bool init();      // one allocation: kPiles * kMaxPieces pieces
    void shutdown();

    // Returns the pile slot (a free one, else the oldest pile is evicted and its slot reused at once).
    // -1 if piece_count > kMaxPieces, the pool is not initialised or any argument is non-finite.
    // `pieces` are copied. `rotation` is a quaternion x,y,z,w (normalised here); `hit_direction` need not
    // be normalised.
    int spawn(uint32_t breakable, uint16_t debris_model, const dsf::DebrisPiece* pieces, uint32_t piece_count,
              const Vec3& position, const float rotation[4], const Vec3& hit_direction);
    void update(const CollisionQuery& collision, float dt);   // fixed 1/30 s steps inside
    // Retires an active pile: the slot becomes inactive and free for the next spawn, and the pile no
    // longer counts as using its model. False (nothing changes) if `pile` is not an active pile.
    bool release(int pile);

    bool active(int pile) const;
    bool sleeping(int pile) const;
    uint16_t model(int pile) const;
    uint32_t pieces(int pile) const;
    // Writes the spawn transform for every bone < bone_count, then each piece's skin matrix
    // T(c) * R * T(-centre) for its bone (a piece whose bone >= bone_count is skipped). Bones without a
    // piece keep the spawn pose (static remnants such as a pillar stump).
    void skin(int pile, Mat34* out, uint32_t bone_count) const;
    int evictedThisUpdate() const { return evicted_; }   // slot the last spawn evicted, -1 none; reset by update
    uint32_t raysLastUpdate() const { return rays_; }    // raycasts issued by the last update (cost bound)
    // Diagnostics: rays cast so far for one piece (wrap at 65536). Used by tests of cadence and fairness.
    uint32_t groundRaysCast(int pile, uint32_t piece) const;
    uint32_t horizontalRaysCast(int pile, uint32_t piece) const;

private:
    struct Piece {
        uint16_t bone;
        uint8_t fixed;
        uint8_t frozen, grounded, has_ground, has_wall;
        uint16_t ground_rays, wall_rays;
        float centre[3], radius;
        float pos[3], quat[4], vel[3], ang[3];
        // Planes found by the last ground / wall ray; steps in between (and pieces the ray budget skipped)
        // collide with these instead of casting.
        float ground_point[3], ground_normal[3], wall_point[3], wall_normal[3];
        float last_ray_y;
    };
    struct Pile {
        bool active = false, sleeping = false;
        uint16_t model = 0;
        uint32_t count = 0, serial = 0;
        float rest = 0, awake = 0;
        float position[3] = {}, rotation[4] = {0, 0, 0, 1};
    };
    bool valid(int pile) const { return pile >= 0 && uint32_t(pile) < kPiles && pile_[pile].active; }
    void refreshRays(const CollisionQuery& q, uint32_t steps);
    void stepPile(Pile& pile, Piece* pc);

    Piece* pieces_ = nullptr;
    Pile pile_[kPiles];
    uint32_t serial_ = 0, frame_ = 0, cursor_ = 0;
    float accum_ = 0;
    int evicted_ = -1;
    uint32_t rays_ = 0;
};

}  // namespace ds
