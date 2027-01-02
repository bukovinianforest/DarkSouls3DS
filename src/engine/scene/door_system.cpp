#include "door_system.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

namespace ds {

bool DoorSystem::init(CharacterWorld* world, AnimationSystem* anim, CollisionWorld* collision, uint32_t capacity,
                      const DoorConfig& cfg) {
    shutdown();
    if (!world || !world->initialized() || !anim || !anim->initialized() || capacity == 0) return false;
    doors_ = static_cast<Door*>(malloc(sizeof(Door) * capacity));
    if (!doors_) return false;
    for (uint32_t i = 0; i < capacity; i++) new (&doors_[i]) Door();
    world_ = world;
    anim_ = anim;
    collision_ = collision && collision->valid() ? collision : nullptr;
    cfg_ = cfg;
    capacity_ = capacity;
    count_ = 0;
    return true;
}

void DoorSystem::shutdown() {
    free(doors_);
    doors_ = nullptr;
    world_ = nullptr;
    anim_ = nullptr;
    collision_ = nullptr;
    count_ = capacity_ = 0;
}

int DoorSystem::add(CharHandle h, bool retain_collision) {
    if (!doors_ || count_ >= capacity_ || !world_->valid(h)) return -1;
    AnimHandle ah = world_->animation(h);
    AnimClipInfo ci;
    if (!anim_->clipInfo(anim_->modelOf(ah), 0, &ci)) return -1;
    AnimPlayParams p;
    p.loop = AnimLoop::Once;
    p.speed = 0.0f;  // closed: the clip's first frame (the rest pose the collision was built from)
    if (!anim_->play(ah, 0, p)) return -1;

    Door& d = doors_[count_];
    d = Door();
    d.h = h;
    d.retain_collision = retain_collision;
    d.duration = ci.duration;
    d.pass_fraction = cfg_.pass_fraction;
    const char* name = world_->name(h);
    const CollisionData* cd = collision_ ? collision_->data() : nullptr;
    for (uint32_t i = 0; cd && name[0] && i < cd->part_count; i++) {
        if (strncmp(cd->parts[i].name, name, sizeof(cd->parts[i].name)) != 0) continue;
        d.part = int(i);
        memcpy(d.mn, cd->parts[i].aabb_min, sizeof(d.mn));
        memcpy(d.mx, cd->parts[i].aabb_max, sizeof(d.mx));
        break;
    }
    CharTransform t;
    world_->getTransform(h, &t);
    if (d.part < 0) {
        const float c[3] = {t.position.x, t.position.y, t.position.z};
        for (int k = 0; k < 3; k++) {
            d.mn[k] = c[k] - (k == 1 ? 0.0f : 0.5f);
            d.mx[k] = c[k] + (k == 1 ? 2.0f : 0.5f);
        }
    }
    const CharacterData* data = world_->modelData(world_->model(h));
    if (data && data->obj_action) {
        const dsf::CharObjAction& a = *data->obj_action;
        // Some models (o1308) hold the shut door as their first clip and open with the action's own one.
        const int opening = anim_->findClip(anim_->modelOf(ah), a.object_anim);
        d.open_clip = int16_t(opening > 0 ? opening : 0);
        const Mat34 m = transformMatrix(t);
        const float* p = a.dummy_pos;
        const float* f = a.dummy_forward;
        Vec3 dummy(m.m[0][0] * p[0] + m.m[0][1] * p[1] + m.m[0][2] * p[2] + m.m[0][3],
                   m.m[1][0] * p[0] + m.m[1][1] * p[1] + m.m[1][2] * p[2] + m.m[1][3],
                   m.m[2][0] * p[0] + m.m[2][1] * p[1] + m.m[2][2] * p[2] + m.m[2][3]);
        Vec3 fwd(m.m[0][0] * f[0] + m.m[0][2] * f[2], 0.0f, m.m[2][0] * f[0] + m.m[2][2] * f[2]);
        const float len = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
        if (len > 1e-4f) {
            // A chest (ObjActParam chrSorbType 1) is used from the side its dummy looks to, facing against the dummy; a door is
            // pushed along it.
            fwd = fwd * ((retain_collision ? -1.0f : 1.0f) / len);
            // The door swings along `fwd`; the character pushes from the other side. Stand on the dummy
            // if the panel's near face (the box projected on fwd) is at least stand_clearance ahead of it
            // (the double doors: 0.8 m), else that far behind the near face (the cell door's dummy lies on
            // the far face of the bars).
            float near = 1e9f;
            for (int k = 0; k < 4; k++) {
                const float cx = (k & 1) ? d.mx[0] : d.mn[0], cz = (k & 2) ? d.mx[2] : d.mn[2];
                const float s = (cx - dummy.x) * fwd.x + (cz - dummy.z) * fwd.z;
                near = s < near ? s : near;
            }
            const float shift = near - cfg_.stand_clearance;
            d.stand = !retain_collision && shift < 0.0f ? dummy + fwd * shift : dummy;
            d.facing = fwd;
            d.player_anim = a.player_anim;
            d.valid_distance = a.valid_distance;
            d.cos_player = std::cos(a.player_angle_deg * 0.017453293f);
            d.has_action = true;
        }
    }
    return int(count_++);
}

DoorState DoorSystem::state(int door) const {
    return door >= 0 && uint32_t(door) < count_ ? doors_[door].st : DoorState::Closed;
}

CharHandle DoorSystem::handle(int door) const {
    return door >= 0 && uint32_t(door) < count_ ? doors_[door].h : CharHandle();
}

int DoorSystem::collisionPart(int door) const {
    return door >= 0 && uint32_t(door) < count_ ? doors_[door].part : -1;
}

bool DoorSystem::claimForEvent(int door) {
    if (door < 0 || uint32_t(door) >= count_) return false;
    doors_[door].event_owned = true;
    return true;
}

int DoorSystem::findInteractable(const Vec3& feet, const Vec3& facing) const {
    const float cos_max = std::cos(cfg_.max_angle_deg * 0.017453293f);
    int best = -1;
    float best_d2 = cfg_.reach * cfg_.reach;
    for (uint32_t i = 0; i < count_; i++) {
        const Door& d = doors_[i];
        if (d.event_owned || d.st != DoorState::Closed || !world_->valid(d.h)) continue;
        if (feet.y < d.mn[1] - 1.0f || feet.y > d.mx[1]) continue;  // another floor
        if (d.has_action) {
            const bool push = pushSide(int(i), feet);
            if (!push && !d.two_sided) continue;  // the swing side of a one-sided action
            const Vec3& stand = push ? d.stand : d.pull_stand;
            const float sx = feet.x - stand.x, sz = feet.z - stand.z;
            const float reach = d.valid_distance + cfg_.action_slack;
            const float d2 = sx * sx + sz * sz;
            if (d2 > reach * reach) continue;
            const float ahead = facing.x * d.facing.x + facing.z * d.facing.z;
            if ((push ? ahead : -ahead) < d.cos_player) continue;
            if (best >= 0 && d2 >= best_d2) continue;  // a nearer door won
            best_d2 = d2;
            best = int(i);
            continue;
        }
        float cx = feet.x < d.mn[0] ? d.mn[0] : (feet.x > d.mx[0] ? d.mx[0] : feet.x);
        float cz = feet.z < d.mn[2] ? d.mn[2] : (feet.z > d.mx[2] ? d.mx[2] : feet.z);
        float dx = cx - feet.x, dz = cz - feet.z;
        float d2 = dx * dx + dz * dz;
        if (d2 > best_d2) continue;
        if (d2 > 1e-4f) {
            float inv = 1.0f / std::sqrt(d2);
            if ((dx * facing.x + dz * facing.z) * inv < cos_max) continue;
        }
        best_d2 = d2;
        best = int(i);
    }
    return best;
}

bool DoorSystem::action(int door, DoorAction* out) const {
    if (door < 0 || uint32_t(door) >= count_ || !doors_[door].has_action) return false;
    const Door& d = doors_[door];
    out->player_anim = d.player_anim;
    out->stand = d.stand;
    out->facing = d.facing;
    return true;
}

float DoorSystem::pullDistance(const Vec3& feet) const {
    float best = 1e9f;
    for (uint32_t i = 0; i < count_; ++i) {
        const Door& d = doors_[i];
        if (!d.two_sided || state(int(i)) != DoorState::Closed || pushSide(int(i), feet)) continue;
        best = std::fmin(best, length(feet - d.pull_stand));
    }
    return best;
}

bool DoorSystem::pushSide(int door, const Vec3& feet) const {
    if (door < 0 || uint32_t(door) >= count_) return true;
    const Door& d = doors_[door];
    return (feet.x - 0.5f * (d.mn[0] + d.mx[0])) * d.facing.x + (feet.z - 0.5f * (d.mn[2] + d.mx[2])) * d.facing.z < 0.0f;
}

bool DoorSystem::action(int door, const Vec3& feet, DoorAction* out) const {
    if (!action(door, out)) return false;
    const Door& d = doors_[door];
    if (d.two_sided && !pushSide(door, feet)) {
        out->player_anim = d.pull_anim;
        out->stand = d.pull_stand;
        out->facing = d.facing * -1.0f;
    }
    return true;
}

bool DoorSystem::setPullSide(int door, const Vec3& stand, uint32_t player_anim) {
    CharTransform t;
    if (door < 0 || uint32_t(door) >= count_ || !doors_[door].has_action || !world_->getTransform(doors_[door].h, &t)) return false;
    Door& d = doors_[door];
    const Mat34 m = transformMatrix(t);
    d.pull_stand = Vec3(m.m[0][0] * stand.x + m.m[0][1] * stand.y + m.m[0][2] * stand.z + m.m[0][3],
                        m.m[1][0] * stand.x + m.m[1][1] * stand.y + m.m[1][2] * stand.z + m.m[1][3],
                        m.m[2][0] * stand.x + m.m[2][1] * stand.y + m.m[2][2] * stand.z + m.m[2][3]);
    d.pull_anim = player_anim;
    d.two_sided = true;
    return true;
}

bool DoorSystem::open(int door, bool instant) {
    if (door < 0 || uint32_t(door) >= count_) return false;
    Door& d = doors_[door];
    if (d.event_owned || d.st != DoorState::Closed) return false;
    AnimClipInfo opening;
    if (!anim_->clipInfo(anim_->modelOf(world_->animation(d.h)),d.open_clip,&opening)) return false;
    d.duration=opening.duration; // openSource may have used a different-duration source clip
    AnimPlayParams p;
    p.loop = AnimLoop::Once;
    p.start_time = instant ? d.duration : 0.0f;
    if (!anim_->play(world_->animation(d.h), d.open_clip, p)) return false;
    d.pass_fraction = cfg_.pass_fraction;
    d.st = DoorState::Opening;
    if (instant) {
        if (d.part >= 0 && !d.retain_collision) collision_->setPartEnabled(uint32_t(d.part), false);
        d.st = DoorState::Open;
    }
    return true;
}

bool DoorSystem::close(int door) {
    if (door < 0 || uint32_t(door) >= count_) return false;
    Door& d = doors_[door];
    if (d.event_owned || d.st == DoorState::Closed) return false;
    AnimPlayParams p;
    p.loop = AnimLoop::Once;
    p.speed = 0.0f;
    if (!anim_->play(world_->animation(d.h), 0, p)) return false;
    if (d.part >= 0) collision_->setPartEnabled(uint32_t(d.part), true);
    d.st = DoorState::Closed;
    return true;
}

bool DoorSystem::openSource(int door, uint32_t animation_id, bool instant) {
    if (door < 0 || uint32_t(door) >= count_) return false;
    Door& d = doors_[door];
    if (d.event_owned || d.st != DoorState::Closed || !world_->valid(d.h)) return false;
    const auto ah = world_->animation(d.h);
    const int clip = anim_->findClip(anim_->modelOf(ah), animation_id);
    AnimClipInfo info{};
    if (clip < 0 || !anim_->clipInfo(anim_->modelOf(ah), clip, &info)) return false;
    AnimPlayParams p; p.loop = AnimLoop::Once;
    p.start_time = instant ? info.duration : 0.f;
    if (!anim_->play(ah, clip, p)) return false;
    d.duration = info.duration; d.pass_fraction = 1.f;
    d.st = instant ? DoorState::Open : DoorState::Opening;
    if (instant && d.part >= 0 && !d.retain_collision) collision_->setPartEnabled(uint32_t(d.part), false);
    return true;
}

uint32_t DoorSystem::openAll() {
    uint32_t n = 0;
    for (uint32_t i = 0; i < count_; i++) n += open(int(i), true) ? 1 : 0;
    return n;
}

void DoorSystem::update() {
    for (uint32_t i = 0; i < count_; i++) {
        Door& d = doors_[i];
        if (d.event_owned || d.st != DoorState::Opening) continue;
        AnimHandle ah = world_->animation(d.h);
        if (!anim_->valid(ah)) continue;
        float t = anim_->time(ah);
        if (d.part >= 0 && !d.retain_collision && t >= d.pass_fraction * d.duration && collision_->partEnabled(uint32_t(d.part)))
            collision_->setPartEnabled(uint32_t(d.part), false);
        if (anim_->finished(ah)) {
            if (d.part >= 0 && !d.retain_collision) collision_->setPartEnabled(uint32_t(d.part), false);
            d.st = DoorState::Open;
        }
    }
}

}  // namespace ds
