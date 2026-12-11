// Bell Gargoyle fire breath: a ring of growing bullets (AtkParam/BulletParam 53500/53501, see
// bell_gargoyle_source_tables.h BreathWindow). Pure gameplay, fixed storage, no allocation.
#pragma once
#include "engine/math3d.h"
#include "gameplay/boss/bell_gargoyle_source_tables.h"

namespace ds::gameplay {

class GargoyleBreath {
public:
    using Window = bell_gargoyle_source::BreathWindow;
    static constexpr int kBullets = 32;

    void reset();
    // window == null: no spawning (live bullets keep flying). origin/yaw: mouth and facing this frame.
    void update(const Window* window, float clip_time, const Vec3& origin, float yaw, float dt);
    int count() const { return live_; }
    int spawnedTotal() const { return spawned_; }  // bullets spawned since reset
    // Slot i in [0,kBullets): false when the slot is empty. a = position last frame, b = this frame.
    bool segment(int i, Vec3* a, Vec3* b, float* radius) const;
    float age(int i) const;  // -1 for an empty slot
    bool hitAllowed(float now) const;
    void noteHit(float now);
    // Up to max points along the live bullets (spaced by at least one radius); diameter per point.
    int flamePoints(Vec3* out, float* diameter, int max) const;

private:
    struct Bullet {
        Vec3 prev, pos, dir;
        float age = 0, radius = 0;
        bool alive = false;
    };
    float radiusAt(float age) const;
    Bullet b_[kBullets];
    int head_ = 0, live_ = 0, spawned_ = 0;
    long last_k_ = 0;
    bool have_cursor_ = false;
    float last_time_ = 0, last_hit_ = -1e30f;
    // Parameters of the window that spawned the bullets (kept so bullets outlive the window).
    float life_ = 1.2f, speed_ = 0, r0_ = 0.3f, r1_ = 1.2f, spread_ = 0.7f, hit_record_ = 1.5f;
};

}  // namespace ds::gameplay
