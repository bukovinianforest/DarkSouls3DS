#include "integration_demo.h"

#include <cmath>

namespace ds {
namespace examples {

bool IntegrationDemo::start(const EngineApis& api, const char* model_name, const Vec3& home, uint32_t seed) {
    stop();
    api_ = api;
    rng_ = seed ? seed : 1;
    failed_ = 0;
    steps_ = 0;
    if (!api.world || !api.anim || !api.collision || !api.nav || !api.query || !api.cameras || !api.nav->valid() ||
        !api.collision->valid()) {
        failed_ = 1;
        return false;
    }
    mark(1);  // the scene (collision, navmesh, character model) is loaded and exposed through the APIs
    // 4 first: where to stand - the navmesh near `home`, then the collision ground under it
    NavPoint np;
    if (!api.nav->nearestPoly(home, 4.0f, NavFilter(), &np)) {
        failed_ = 4;
        return false;
    }
    pos_ = np.pos;
    GroundHit g;
    if (api.collision->groundQuery(pos_ + Vec3(0, 0.5f, 0), 0.5f, 2.0f, 0.15f, &g)) {
        pos_.y = g.height;
        mark(4);
    }
    home_ = pos_;
    // 2. character
    int model = api.world->findModel(model_name);
    CharTransform t;
    t.position = pos_;
    ch_ = model >= 0 ? api.world->create(model, t) : CharHandle();
    if (!ch_) {
        failed_ = 2;
        return false;
    }
    api.world->setName(ch_, "api demo");
    api.world->setDisplayMask(ch_, 0x80000000u);
    mark(2);
    // 3. animation clip (any looping clip of the model)
    AnimHandle a = api.world->animation(ch_);
    AnimPlayParams pp;
    pp.loop = AnimLoop::Loop;
    if (api.anim->play(a, api.anim->clipCount(api.anim->modelOf(a)) > 1 ? 1 : 0, pp)) mark(3);
    api.anim->setForcedLod(a, 0);
    // 8. camera: up and back from the start, stopped short of walls and ceilings by a collision ray
    cam_ = api.cameras->create();
    Vec3 head = home_ + Vec3(0, 1.5f, 0), want = home_ + Vec3(0, 3.0f, 4.0f);
    Vec3 dir = want - head;
    float dist = length(dir);
    CollisionHit hit;
    cam_pos_ = want;
    if (api.collision->raycast(head, dir, dist, CollisionFilter(), &hit))
        cam_pos_ = head + dir * ((hit.distance > 0.4f ? hit.distance - 0.3f : hit.distance * 0.5f) / dist);
    if (!cam_ || !api.cameras->setPosition(cam_, cam_pos_) ||
        !api.cameras->setPerspective(cam_, 55.0f * 3.14159265f / 180.0f, 400.0f / 240.0f, 0.15f, 80.0f) ||
        !api.cameras->lookAt(cam_, pos_ + Vec3(0, 1.0f, 0)) || !api.cameras->setActive(cam_)) {
        failed_ = 8;
        return false;
    }
    // 5. first path
    if (!planPath()) {
        failed_ = 5;
        return false;
    }
    return true;
}

void IntegrationDemo::stop() {
    if (api_.world) api_.world->destroy(ch_);
    if (api_.cameras) api_.cameras->destroy(cam_);
    ch_ = CharHandle();
    cam_ = CameraHandle();
    path_.point_count = 0;
    next_ = 0;
}

bool IntegrationDemo::planPath() {
    NavFilter f;
    NavPoint from;
    if (!api_.nav->nearestPoly(pos_, 2.0f, f, &from)) return false;
    for (int attempt = 0; attempt < 24; attempt++) {
        rng_ = rng_ * 1664525u + 1013904223u;
        float ang = float(rng_ >> 8) / 16777216.0f * 6.2831853f;
        float dist = 4.0f + float(attempt % 3) * 3.0f;
        Vec3 want = home_ + Vec3(std::cos(ang) * dist, 0, std::sin(ang) * dist);
        NavPoint to;
        if (!api_.nav->projectPoint(want, 3.0f, 6.0f, f, &to)) continue;
        if (api_.query->findPath(from, to, f, &path_, 2048) == NavStatus::Success && path_.point_count >= 2) {
            next_ = 1;
            paths_++;
            mark(5);
            return true;
        }
    }
    return false;
}

void IntegrationDemo::update(float dt) {
    if (!ch_ || !api_.world->valid(ch_) || !(dt > 0)) return;
    if (next_ == 0 || next_ >= path_.point_count) {
        if (!planPath()) return;
    }
    // 6. towards the next waypoint at 1.4 m/s
    Vec3 target = path_.points[next_];
    Vec3 d = target - pos_;
    float dxz = std::sqrt(d.x * d.x + d.z * d.z), step = 1.4f * dt;
    if (dxz <= step || dxz < 1e-4f) {
        pos_ = target;
        next_++;
    } else {
        Vec3 move(d.x / dxz * step, 0, d.z / dxz * step);
        // 7. the step must not run into a wall head-on (a thin capsule above the feet); ladders and
        // drops (from the path's transition metadata) start at walls by nature, so they are exempt
        CollisionHit hit;
        bool walk = path_.segments[next_ - 1].type == NavTransition::Walk;
        bool blocked = walk && dxz > 0.6f &&
                       api_.collision->sweepCapsule(pos_ + Vec3(0, 0.6f, 0), pos_ + Vec3(0, 1.5f, 0), 0.1f, move,
                                                    CollisionFilter(), &hit) &&
                       !hit.start_penetrating && hit.normal.y < 0.3f && dot(hit.normal, move * (1.0f / step)) < -0.9f;
        mark(7);
        if (blocked) {
            next_ = 0;
            return;
        }
        pos_ += move;
        walked_ += step;
        const Vec3& prev = path_.points[next_ - 1];
        float sx = target.x - prev.x, sz = target.z - prev.z, seg = std::sqrt(sx * sx + sz * sz);
        float px = pos_.x - prev.x, pz = pos_.z - prev.z;
        float u = seg > 1e-4f ? std::fmin(1.0f, std::sqrt(px * px + pz * pz) / seg) : 1.0f;
        float path_y = prev.y + (target.y - prev.y) * u;
        GroundHit g;  // 4. feet on the collision ground on walkable stretches
        if (walk && api_.collision->groundQuery(Vec3(pos_.x, path_y, pos_.z), 0.6f, 2.5f, 0.15f, &g)) pos_.y = g.height;
        else pos_.y = path_y;
        api_.world->setYaw(ch_, std::atan2(move.x, move.z));
    }
    api_.world->setPosition(ch_, pos_);
    mark(6);
    // 8. the observation camera turns towards the character; "in view" = inside the frustum and a
    // clear line of sight (collision ray from the camera to the character's chest)
    Vec3 chest = pos_ + Vec3(0, 1.0f, 0);
    api_.cameras->lookAt(cam_, chest);
    CollisionHit hit;
    if (api_.cameras->sphereVisible(cam_, pos_ + Vec3(0, 0.9f, 0), 0.9f) &&
        !api_.collision->raycast(cam_pos_, chest - cam_pos_, length(chest - cam_pos_) - 0.3f, CollisionFilter(), &hit)) {
        visible_frames_++;
        mark(8);
    }
}

}  // namespace examples
}  // namespace ds
