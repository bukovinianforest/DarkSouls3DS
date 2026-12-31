#include "boss_actor.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "../core/finite.h"

namespace ds {

namespace {

// v (model space) rotated (and scaled) into the world by the instance's yaw and scale
Vec3 toWorld(float yaw, float scale, const Vec3& v) {
    CharTransform t;
    quatFromYaw(yaw, t.rotation);
    t.scale = scale;
    const Mat34 m = transformMatrix(t);
    return Vec3(m.m[0][0] * v.x + m.m[0][1] * v.y + m.m[0][2] * v.z, m.m[1][0] * v.x + m.m[1][1] * v.y + m.m[1][2] * v.z,
                m.m[2][0] * v.x + m.m[2][1] * v.y + m.m[2][2] * v.z);
}

}  // namespace

bool BossActor::spawn(CharacterWorld* world, AnimationSystem* anim, CombatWorld* combat, int model, const Vec3& feet,
                      float yaw, uint8_t team) {
    release();
    if (!world || !anim || !combat || !world->modelValid(model)) return false;
    const CharacterData* c = world->modelData(model);
    const int am = world->animationModel(model);
    if (!c || !c->combat || am < 0) return false;
    const uint32_t volumes = std::min(c->body_volume_count, kMaxBodyParts);
    BodyPart* parts = volumes ? new (std::nothrow) BodyPart[volumes] : nullptr;
    if (volumes && !parts) return false;
    CharTransform t;
    t.position = feet;
    quatFromYaw(yaw, t.rotation);
    const CharHandle h = world->create(model, t);
    if (!h) {
        delete[] parts;
        return false;
    }
    const int id = combat->add(CombatantDesc{c->combat->body_radius, c->combat->body_height, team}, feet);
    if (id < 0) {
        world->destroy(h);
        delete[] parts;
        return false;
    }
    trackVolumeBones(*anim, am, *c);
    anim->setForcedLod(world->animation(h), 0);  // volumes and windows need the pose of every frame
    world_ = world;
    anim_ = anim;
    combat_ = combat;
    data_ = c;
    anim_model_ = am;
    handle_ = h;
    combatant_ = id;
    feet_ = feet;
    yaw_ = yaw;
    fall_velocity_ = 0;falling_ = false;
    desc_ = LargeBodyDesc();
    desc_.radius = c->combat->body_radius;
    desc_.height = c->combat->body_height;
    driver_ = TaeAttackDriver();
    attacks_ = true;
    prev_clip_ = -1;
    prev_time_ = 0.0f;
    restarted_ = false;
    part_count_ = 0;
    parts_ = parts;part_capacity_ = volumes;
    setBodyPartMask(UINT64_MAX);
    return true;
}

void BossActor::release() {
    fall_velocity_ = 0;falling_ = false;
    if (!world_) return;
    driver_.endAll(*combat_);
    combat_->remove(combatant_);
    world_->destroy(handle_);
    world_ = nullptr;
    anim_ = nullptr;
    combat_ = nullptr;
    data_ = nullptr;
    anim_model_ = -1;
    handle_ = CharHandle();
    combatant_ = -1;
    delete[] parts_;
    parts_ = nullptr;
    part_count_ = part_capacity_ = 0;
}

AnimHandle BossActor::animation() const { return world_ ? world_->animation(handle_) : AnimHandle(); }

Mat34 BossActor::worldMatrix() const {
    CharTransform t;
    if (world_) world_->getTransform(handle_, &t);
    return transformMatrix(t);
}

bool BossActor::setPlacement(const Vec3& feet, float yaw) {
    if (!world_ || !world_->setPosition(handle_, feet) || !world_->setYaw(handle_, yaw)) return false;
    feet_ = feet;
    yaw_ = yaw;
    fall_velocity_ = 0;falling_ = false;
    combat_->setPosition(combatant_, feet);
    const AnimHandle ah = animation();
    prev_clip_ = anim_->clip(ah);  // no root motion for the time before the teleport
    prev_time_ = anim_->time(ah);
    return true;
}

bool BossActor::hasClip(uint32_t anim_id) const { return world_ && anim_->findClip(anim_model_, anim_id) >= 0; }

bool BossActor::playClip(uint32_t anim_id, bool loop, float fade_seconds) {
    if (!world_) return false;
    const int clip = anim_->findClip(anim_model_, anim_id);
    if (clip < 0) return false;
    AnimPlayParams p;
    p.loop = loop ? AnimLoop::Loop : AnimLoop::Once;
    p.fade = fade_seconds;
    if (!anim_->play(animation(), clip, p)) return false;
    prev_clip_ = clip;  // this frame's interval starts at the clip's start
    prev_time_ = 0.0f;
    restarted_ = true;  // even if it is the clip that was playing: its windows start afresh
    return true;
}

BossClipState BossActor::clipState() const {
    BossClipState s;
    if (!world_) return s;
    const AnimHandle ah = animation();
    s.clip = anim_->clip(ah);
    if (s.clip < 0) return s;
    AnimClipInfo info;
    anim_->clipInfo(anim_model_, s.clip, &info);
    s.anim_id = info.id;
    s.time = anim_->time(ah);
    s.duration = info.duration;
    s.looping = anim_->looping(ah);
    s.finished = anim_->finished(ah);
    return s;
}

void BossActor::rootMotionWorld(int clip, float t0, float t1, bool clip_space, Vec3* d, float* dyaw) const {
    CharTransform t;
    world_->getTransform(handle_, &t);
    Vec3 m(0, 0, 0);
    float y = 0.0f;
    *d = Vec3(0, 0, 0);
    *dyaw = 0.0f;
    // RMO1 translations are positions in the clip's starting frame. yaw_ already
    // includes the root yaw sampled before t0. Applying it again bends the
    // authored trajectory (3009 turns ~180 degrees while travelling forwards).
    float prior_root_yaw=0;
    if(clip_space)anim_->rootMotion(anim_model_,clip,0,t0,nullptr,&prior_root_yaw);
    const float translation_yaw=yaw_-prior_root_yaw;
    if (t1 >= t0) {
        if (anim_->rootMotion(anim_model_, clip, t0, t1, &m, &y)) {
            *d = toWorld(translation_yaw, t.scale, m);
            *dyaw = y;
        }
        return;
    }
    // a loop wrapped: to the end, then from the start (one wrap per frame; longer frames lose the rest)
    AnimClipInfo info;
    if (!anim_->clipInfo(anim_model_, clip, &info)) return;
    if (anim_->rootMotion(anim_model_, clip, t0, info.duration, &m, &y)) {
        *d = toWorld(translation_yaw, t.scale, m);
        *dyaw = y;
    }
    if (anim_->rootMotion(anim_model_, clip, 0.0f, t1, &m, &y)) {
        *d = *d + toWorld(yaw_ + *dyaw, t.scale, m);
        *dyaw += y;
    }
}

void BossActor::keepToFloor(const CollisionQuery& query, const CollisionFilter& filter, const LargeBodyDesc& desc,
                            const BossMoveInput& in, const Vec3& delta, LargeBodyMove* move) const {
    // A foot's width of floor; a body an attack left on the rim of its own footprint may go on along that.
    const auto floor = [&](const Vec3& at, float radius) {
        Vec3 from = at;
        if (desc.ground_reference_known) from.y = desc.ground_reference_y;
        GroundHit g;
        return query.groundQuery(from, desc.step_height + 0.05f, in.keep_drop, radius, &g);
    };
    const float narrow = std::fmin(desc.ground_radius, 0.5f);
    if (floor(move->feet, narrow)) return;
    const float radius = floor(feet_, narrow) ? narrow : desc.ground_radius;
    if (radius > narrow && floor(move->feet, radius)) return;
    const float span = std::sqrt(delta.x * delta.x + delta.z * delta.z);
    const Vec3 way(delta.x / span, 0, delta.z / span);
    constexpr float kCos[] = {0.7071f, 0.2588f}, kSin[] = {0.7071f, 0.9659f};
    for (unsigned k = 0; k < 2; ++k) {
        for (const float side : {1.f, -1.f}) {
            const Vec3 along(way.x * kCos[k] + side * way.z * kSin[k], 0, way.z * kCos[k] - side * way.x * kSin[k]);
            LargeBodyMove aside = moveLargeBody(query, filter, desc, feet_, along * (span * kCos[k]), in.bodies, in.body_count, true);
            if (!floor(aside.feet, radius)) continue;
            *move = aside;
            move->blocked = true;
            const Vec3 back = along * dot(way, along) - way;  // away from the edge
            move->wall_normal = back * (1.f / length(back));
            return;
        }
    }
    move->feet = feet_;
    move->on_ground = move->blocked = true;
    move->ground_height = feet_.y;
    move->wall_normal = Vec3();
}

BossFrameResult BossActor::update(const CollisionQuery* query, const CollisionFilter& filter, const BossMoveInput& in) {
    BossFrameResult r;
    if (!world_) return r;
    const AnimHandle ah = animation();
    const int clip = anim_->clip(ah);
    const float t1 = anim_->time(ah);
    const bool same = clip >= 0 && clip == prev_clip_;
    const float t0 = same ? prev_time_ : 0.0f;  // a clip started outside playClip(): from its start
    if (in.root_motion && clip >= 0) rootMotionWorld(clip, t0, t1, in.clip_space_root, &r.root_delta, &r.root_yaw);
    const Vec3 delta = r.root_delta + in.move;
    if (query) {
        auto description=desc_;description.ground_radius=in.ground_radius;description.walls=in.walls;
        description.ground_reference_known=in.ground_reference_known && !falling_;description.ground_reference_y=in.ground_reference_y;
        const bool gravity=in.fall_on_unsupported && in.follow_ground;
        r.move = moveLargeBody(*query, filter, description, feet_, delta, in.bodies, in.body_count,
                              in.follow_ground && !(gravity && falling_),in.diagnostics);
        if(gravity && !falling_ && in.keep_to_floor && (delta.x!=0 || delta.z!=0))keepToFloor(*query,filter,description,in,delta,&r.move);
        if(!gravity || r.move.on_ground) {fall_velocity_=0;falling_=false;}
        else if(isFinite(in.fall_dt) && in.fall_dt>0 && in.fall_dt<=.1f &&
                isFinite(in.gravity) && in.gravity>0 && isFinite(in.terminal_speed) && in.terminal_speed>0) {
            // Integrate the already accepted simulation time at the existing60Hz
            // cadence. No allocation, height snap, NVM projection or position warp.
            const Vec3 before=r.move.feet;
            if(!falling_){fall_from_=feet_.y;fall_seconds_=0;}
            float remaining=in.fall_dt;falling_=true;fall_seconds_+=in.fall_dt;
            while(remaining>1e-7f && falling_) {
                const float dt=std::fmin(remaining,1.f/60.f);remaining-=dt;
                fall_velocity_=std::fmax(-in.terminal_speed,fall_velocity_-in.gravity*dt);
                Vec3 rem(0,fall_velocity_*dt,0);
                for(unsigned iteration=0;iteration<3 && dot(rem,rem)>1e-10f;++iteration) {
                    const float radius=desc_.radius;
                    const Vec3 a=r.move.feet+Vec3(0,radius,0);
                    const Vec3 b=r.move.feet+Vec3(0,std::fmax(radius,desc_.height-radius),0);
                    CollisionHit hit;
                    if(!query->sweepCapsule(a,b,radius,rem,filter,&hit)) {r.move.feet+=rem;break;}
                    r.gravity_hit=true;r.gravity_contact=hit;
                    const float distance=length(rem);
                    const Vec3 direction=rem*(1.f/distance);
                    const float travel=std::fmax(0.f,hit.distance-desc_.skin);
                    r.move.feet+=direction*travel;rem=direction*std::fmax(0.f,distance-travel);
                    if(hit.normal.y>=.65f) {
                        r.move.on_ground=true;r.move.ground_height=r.move.feet.y;
                        fall_velocity_=0;falling_=false;r.landed=std::fmax(0.f,fall_from_-r.move.feet.y);break;
                    }
                    // A side/steep contact can slide; it cannot suspend a body
                    // over an empty drop. The original collision query admits it.
                    const float into=dot(rem,hit.normal);
                    if(into<0)rem-=hit.normal*into;
                }
            }
            r.gravity_delta=r.move.feet-before;
            if(in.diagnostics)in.diagnostics->applied=r.move.feet-feet_;
        }
    } else {
        r.move.feet = feet_ + delta;
        if (!(in.fall_on_unsupported && in.follow_ground)) {fall_velocity_=0;falling_=false;}  // as above
    }
    r.falling=falling_;
    feet_ = r.move.feet;
    yaw_ += r.root_yaw + in.turn;
    world_->setPosition(handle_, feet_);
    world_->setYaw(handle_, yaw_);
    combat_->setPosition(combatant_, feet_);

    // the pose evaluate() sampled for t1, at the new placement
    PoseSource pose;
    pose.anim = anim_;
    pose.handle = ah;
    const Mat34 w = worldMatrix();
    if(in.body_volumes || !part_count_) {
        part_count_ = bodyVolumes(*data_, pose, w, parts_, part_capacity_);
        uint32_t retained=0;
        for(uint32_t i=0;i<part_count_;++i)if(body_mask_[i>>6]>>(i&63)&1) {
            parts_[retained]=parts_[i];part_sources_[retained++]=uint8_t(i);
        }
        part_count_=retained;
    }
    combat_->setBodyParts(combatant_, parts_, part_count_);
    r.body_parts = part_count_;
    // t0 > t1 tells the driver the clip restarted (its windows end, the new ones start at 0)
    if (attacks_ && !r.falling) r.attack_hits = driver_.update(*combat_, combatant_, *data_, clip, restarted_ ? t1 + 1.0f : t0, t1, pose, w);
    else if(r.falling)driver_.endAll(*combat_);
    restarted_ = false;
    prev_clip_ = clip;
    prev_time_ = t1;
    return r;
}

void BossActor::setAttacksEnabled(bool on) {
    if (!on && world_) driver_.endAll(*combat_);
    attacks_ = on;
}

void BossActor::stopAttacks() {
    if (world_) driver_.endAll(*combat_);
}
void BossActor::cancelAttacks() {
    const uint16_t muted=driver_.muted();
    stopAttacks();driver_=TaeAttackDriver{};driver_.mute(muted);
}

void BossActor::setHittable(bool on) {
    if (world_) combat_->setEnabled(combatant_, on);
}

int BossActor::bodyPartBone(int part) const {
    part=bodyPartSource(part);
    if (!data_ || part < 0 || uint32_t(part) >= data_->body_volume_count) return -1;
    return int(data_->body_volumes[part].bone);
}

const char* BossActor::bodyPartName(int part) const {
    part=bodyPartSource(part);
    if (!data_ || part < 0 || uint32_t(part) >= data_->body_volume_count) return "";
    return data_->body_volumes[part].name;
}
int BossActor::bodyPartSource(int part)const {
    return part>=0 && uint32_t(part)<part_count_?int(part_sources_[part]):-1;
}

}  // namespace ds
