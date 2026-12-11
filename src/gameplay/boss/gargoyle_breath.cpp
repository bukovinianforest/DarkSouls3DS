#include "gameplay/boss/gargoyle_breath.h"
#include "engine/core/finite.h"
#include <algorithm>
#include <cmath>

namespace ds::gameplay {

void GargoyleBreath::reset() {
    for (Bullet& b : b_) b = Bullet();
    head_ = 0; live_ = 0; spawned_ = 0; last_k_ = 0; have_cursor_ = false; last_time_ = 0; last_hit_ = -1e30f;
}

float GargoyleBreath::radiusAt(float age) const {
    const float t = spread_ > 0 ? std::min(age / spread_, 1.0f) : 1.0f;
    return r0_ + (r1_ - r0_) * t;
}

void GargoyleBreath::update(const Window* w, float clip_time, const Vec3& origin, float yaw, float dt) {
    // Advance live bullets first; they keep flying after the window ends.
    for (Bullet& b : b_) {
        if (!b.alive) continue;
        b.prev = b.pos;
        b.pos = b.pos + b.dir * (speed_ * dt);
        b.age += dt;
        if (b.age >= life_) { b.alive = false; --live_; continue; }
        b.radius = radiusAt(b.age);
    }
    if (!w || !(w->interval > 0) || !ds::isFinite(clip_time) || !ds::isFinite(origin) || !ds::isFinite(yaw)) {
        have_cursor_ = false;  // no window: next window starts a fresh cursor
        return;
    }
    life_ = w->life; speed_ = w->speed; r0_ = w->radius0; r1_ = w->radius1; spread_ = w->spread;
    hit_record_ = w->hit_record;
    const long k_now = static_cast<long>(std::floor(clip_time / w->interval));
    // Clip restart (time going backwards) or first call: reset the spawn cursor to this frame.
    if (!have_cursor_ || clip_time < last_time_) last_k_ = k_now - 1;
    have_cursor_ = true;
    last_time_ = clip_time;
    // Direction: yaw rotates +Z about +Y, forward = (sin yaw, 0, cos yaw) as BossActor's
    // quatFromYaw (src/engine/scene/character_world.cpp) and hellkite_encounter.h:90. angle is positive up.
    const float ca = std::cos(w->angle);
    const Vec3 dir(std::sin(yaw) * ca, std::sin(w->angle), std::cos(yaw) * ca);
    for (long k = last_k_ + 1; k <= k_now; ++k) {
        const float t = static_cast<float>(k) * w->interval;
        if (t < w->start || t >= w->end) continue;
        Bullet& b = b_[head_];  // overwrites the oldest when the ring is full
        if (!b.alive) ++live_;
        const float age = std::max(0.0f, clip_time - t);
        b.alive = true; b.age = age; b.dir = dir; b.prev = origin;
        b.pos = origin + dir * (speed_ * age);
        b.radius = radiusAt(age);
        head_ = (head_ + 1) % kBullets;
        ++spawned_;
    }
    last_k_ = k_now;
}

bool GargoyleBreath::segment(int i, Vec3* a, Vec3* b, float* radius) const {
    if (i < 0 || i >= kBullets || !b_[i].alive) return false;
    if (a) *a = b_[i].prev;
    if (b) *b = b_[i].pos;
    if (radius) *radius = b_[i].radius;
    return true;
}

float GargoyleBreath::age(int i) const {
    return (i < 0 || i >= kBullets || !b_[i].alive) ? -1.0f : b_[i].age;
}

bool GargoyleBreath::hitAllowed(float now) const { return now - last_hit_ >= hit_record_; }
void GargoyleBreath::noteHit(float now) { last_hit_ = now; }

int GargoyleBreath::flamePoints(Vec3* out, float* diameter, int max) const {
    if (!out || max <= 0) return 0;
    Vec3 pts[kBullets]; float dia[kBullets]; int n = 0;
    Vec3 last(0, 0, 0); float last_r = 0;
    for (int s = 0; s < kBullets; ++s) {  // oldest first: head_ is the next slot to overwrite
        const Bullet& b = b_[(head_ + s) % kBullets];
        if (!b.alive) continue;
        if (n > 0 && length(b.pos - last) < std::max(b.radius, last_r)) continue;
        pts[n] = b.pos; dia[n] = b.radius * 2.0f; ++n;
        last = b.pos; last_r = b.radius;
    }
    const int m = std::min(n, max);
    for (int j = 0; j < m; ++j) {  // spread the picks over the whole breath
        const int idx = m == 1 ? n - 1 : static_cast<int>((static_cast<long>(j) * (n - 1)) / (m - 1));
        out[j] = pts[idx];
        if (diameter) diameter[j] = dia[idx];
    }
    return m;
}

}  // namespace ds::gameplay
