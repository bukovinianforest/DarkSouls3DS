#include "navigation_demo.h"

#include <cmath>

namespace ds {
namespace examples {

bool NavigationDemo::start(CharacterWorld* world, AnimationSystem* anim, const char* model_name, const NavMesh* nav,
                           NavQuery* query, const CollisionQuery* collision, const Vec3& home, float radius,
                           uint32_t seed) {
    stop();
    int model = world ? world->findModel(model_name) : -1;
    if (model < 0 || !anim || !nav || !nav->valid() || !query || !collision || !collision->valid()) return false;
    NavPoint p;
    if (!nav->nearestPoly(home, 4.0f, NavFilter(), &p)) return false;
    world_ = world;
    anim_ = anim;
    nav_ = nav;
    query_ = query;
    col_ = collision;
    home_ = p.pos;
    pos_ = p.pos;
    radius_ = radius;
    rng_ = seed ? seed : 1;
    CharTransform t;
    t.position = pos_;
    handle_ = world->create(model, t);
    if (!handle_) return false;
    world->setName(handle_, "nav demo");
    world->setDisplayMask(handle_, 0x80000000u);
    AnimHandle a = world->animation(handle_);
    anim->setForcedLod(a, 0);
    int clip = anim->findClip(anim->modelOf(a), 200);  // any looping clip will do; 200 if the model has it
    AnimPlayParams pp;
    pp.loop = AnimLoop::Loop;
    anim->play(a, clip >= 0 ? clip : 0, pp);
    path_.point_count = 0;
    next_ = 0;
    return true;
}

void NavigationDemo::stop() {
    if (world_) world_->destroy(handle_);
    handle_ = CharHandle();
    world_ = nullptr;
}

bool NavigationDemo::plan() {
    NavFilter f;
    NavPoint from;
    if (!nav_->nearestPoly(pos_, 2.0f, f, &from)) return false;
    for (int attempt = 0; attempt < 8; attempt++) {
        rng_ = rng_ * 1664525u + 1013904223u;
        float ang = float(rng_ >> 8) / 16777216.0f * 6.2831853f;
        rng_ = rng_ * 1664525u + 1013904223u;
        float dist = 3.0f + float(rng_ >> 8) / 16777216.0f * (radius_ - 3.0f);
        Vec3 want = home_ + Vec3(std::cos(ang) * dist, 0, std::sin(ang) * dist);
        NavPoint to;
        if (!nav_->projectPoint(want, 3.0f, 6.0f, f, &to)) continue;
        stats_.last = query_->findPath(from, to, f, &path_, 2048);
        stats_.planned++;
        if (stats_.last == NavStatus::Success && path_.point_count >= 2) {
            next_ = 1;
            return true;
        }
        stats_.failed++;
    }
    path_.point_count = 0;
    return false;
}

void NavigationDemo::update(float dt) {
    if (!active() || !(dt > 0)) return;
    if (next_ == 0 || next_ >= path_.point_count) {
        if (next_ && next_ >= path_.point_count) stats_.arrived++;
        if (!plan()) return;
    }
    Vec3 target = path_.points[next_];
    Vec3 d = target - pos_;
    float dxz = std::sqrt(d.x * d.x + d.z * d.z);
    float step = speed * dt;
    if (dxz <= step || dxz < 1e-4f) {  // reached the waypoint (vertical ones: ladders, snap)
        pos_ = target;
        next_++;
    } else {
        Vec3 move(d.x / dxz * step, 0, d.z / dxz * step);
        // Blocking check: a thin capsule standing on the path (feet lifted 0.5 m over stairs) swept
        // over this step. The navmesh runs close to walls, so only a head-on contact counts (a
        // closed door, a prop): grazing a wall at a corner does not.
        CollisionFilter f;
        Vec3 a = pos_ + Vec3(0, capsule_radius + 0.5f, 0), b = pos_ + Vec3(0, capsule_height - capsule_radius, 0);
        CollisionHit hit;
        Vec3 dir(move.x / step, 0, move.z / step);
        bool walk = path_.segments[next_ - 1].type == NavTransition::Walk;  // ladders/drops start at walls
        if (walk && dxz > 0.6f && col_->sweepCapsule(a, b, 0.1f, move, f, &hit) && !hit.start_penetrating && hit.normal.y < 0.3f &&
            dot(hit.normal, dir) < -0.9f) {  // (not right before a waypoint: ladders and drops start at walls)
            stats_.blocked++;
            next_ = 0;  // replan next frame
            return;
        }
        pos_ += move;
        stats_.walked += step;
        // Height: the path height between the two waypoints; on walkable stretches the collision
        // ground under the feet instead. Steep stretches (drops, ladders) follow the path.
        const Vec3& prev = path_.points[next_ - 1];
        float sx = target.x - prev.x, sz = target.z - prev.z, seg_xz = std::sqrt(sx * sx + sz * sz);
        float px = pos_.x - prev.x, pz = pos_.z - prev.z;
        float u = seg_xz > 1e-4f ? std::sqrt(px * px + pz * pz) / seg_xz : 1.0f;
        u = u > 1 ? 1 : u;
        float path_y = prev.y + (target.y - prev.y) * u;
        bool steep = !walk;  // the path's transition metadata: follow ladders and drops, not the ground
        GroundHit g;
        if (!steep && col_->groundQuery(Vec3(pos_.x, path_y, pos_.z), 0.6f, 2.5f, 0.15f, &g)) pos_.y = g.height;
        else pos_.y = path_y;
        world_->setYaw(handle_, std::atan2(move.x, move.z));  // model forward is +Z
    }
    world_->setPosition(handle_, pos_);
}

}  // namespace examples
}  // namespace ds
