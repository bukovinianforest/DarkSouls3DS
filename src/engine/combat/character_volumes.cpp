#include "character_volumes.h"
#include "../anim/pose.h"
#include "../anim/pose_kernels.h"
#include "../core/finite.h"
#include <algorithm>

#include <cmath>
#include <cstring>

namespace ds {

namespace {

Vec3 apply(const Mat34& m, const float p[3]) {
    return Vec3(m.m[0][0] * p[0] + m.m[0][1] * p[1] + m.m[0][2] * p[2] + m.m[0][3],
                m.m[1][0] * p[0] + m.m[1][1] * p[1] + m.m[1][2] * p[2] + m.m[1][3],
                m.m[2][0] * p[0] + m.m[2][1] * p[1] + m.m[2][2] * p[2] + m.m[2][3]);
}

// Sample only a dummy's ancestor chain with the existing animation kernels. No heap,
// full second skeleton, renderer mutation or animation-clock advancement during contact tests.
bool sampledDummy(const CharacterData& c,const ClipSample& sample,int index,const Mat34& world,Vec3* out) {
    if(index<0 || uint32_t(index)>=c.dummy_count)return false;
    const auto& dummy=c.dummies[index];
    int b=dummy.bone;
    if(b<0 || uint32_t(b)>=c.bone_count)return false;
    Mat34 model{};model.m[0][0]=model.m[1][1]=model.m[2][2]=1;
    unsigned visited=0;
    while(b>=0) {
        if(uint32_t(b)>=c.bone_count || ++visited>c.bone_count)return false;
        const auto& bone=c.bones[b];Mat34 local;
        if(bone.track>=0) {
            if(uint32_t(bone.track)>=c.info->track_count)return false;
            float q[4],t[3];
            kernels::lerpKey(sample.key0(bone.track),sample.key1(bone.track),sample.frac,sample.trans_scale,q,t);
            kernels::tqToMat(q[0],q[1],q[2],q[3],t[0],t[1],t[2],local);
        } else local=mat34FromTq(bone.local_t,bone.local_q);
        model=mul34(local,model);b=bone.parent;
    }
    Mat34 inverse;memcpy(inverse.m,c.bones[dummy.bone].inv_bind,sizeof(inverse.m));
    const Vec3 p=apply(mul34(model,inverse),dummy.pos);
    const float xyz[3]={p.x,p.y,p.z};*out=apply(world,xyz);return true;
}
uint32_t sampledAttack(const CharacterData& c,const dsf::CharAttack& attack,int clip,float time,
                       const Mat34& world,BodyPart out[4]) {
    ClipSample sample;
    if(!c.info || !c.keys || !sampleClip(c,clip,time,false,&sample))return 0;
    unsigned n=0;
    for(unsigned i=0;i<attack.hit_count && i<4;++i) {
        const auto& hit=attack.hits[i];
        if(!sampledDummy(c,sample,hit.dummy_a,world,&out[n].a))return 0;
        if(hit.dummy_b<0)out[n].b=out[n].a;
        else if(!sampledDummy(c,sample,hit.dummy_b,world,&out[n].b))return 0;
        out[n++].radius=hit.radius;
    }
    return n;
}

uint32_t judgeOf(const dsf::TaeEvent& e) {
    int32_t v;
    memcpy(&v, e.params + 8, 4);  // TAE type 1: the third int32 is the behaviorJudgeId
    return uint32_t(v);
}

}  // namespace

// p is in model space of the bind pose: world * bone model * inverse bind * p (like a vertex)
bool bindPointWorld(const CharacterData& c, const PoseSource& pose, const Mat34& world, uint32_t bone, const float p[3],
                    Vec3* out) {
    Mat34 model, ib;
    if (bone >= c.bone_count || !pose.bone(int(bone), &model)) return false;
    memcpy(ib.m, c.bones[bone].inv_bind, sizeof(ib.m));
    const Vec3 m = apply(mul34(model, ib), p);
    const float v[3] = {m.x, m.y, m.z};
    *out = apply(world, v);
    return true;
}

bool PoseSource::bone(int b, Mat34* out) const {
    if (model) {
        *out = model[b];
        return true;
    }
    return anim && anim->boneModelTransform(handle, b, out);
}

bool trackVolumeBones(AnimationSystem& anim, int anim_model, const CharacterData& c) {
    if (!anim.modelValid(anim_model)) return false;
    bool ok = true;
    for (uint32_t i = 0; i < c.dummy_count; i++) ok = anim.trackBone(anim_model, c.dummies[i].bone) && ok;
    for (uint32_t i = 0; i < c.body_volume_count; i++) ok = anim.trackBone(anim_model, c.body_volumes[i].bone) && ok;
    return ok;
}

bool dummyWorldPosition(const CharacterData& c, uint32_t index, const PoseSource& pose, const Mat34& world, Vec3* out) {
    if (index >= c.dummy_count) return false;
    const dsf::CharDummy& d = c.dummies[index];
    return bindPointWorld(c, pose, world, d.bone, d.pos, out);
}

uint32_t attackVolumes(const CharacterData& c, const dsf::CharAttack& attack, const PoseSource& pose,
                       const Mat34& world, BodyPart out[4]) {
    if (attack.ref_type != dsf::kAttackRefAtkParam) return 0;
    uint32_t n = 0;
    for (uint32_t k = 0; k < attack.hit_count && k < 4; k++) {
        const dsf::CharAttackHit& h = attack.hits[k];
        if (!dummyWorldPosition(c, uint32_t(h.dummy_a), pose, world, &out[n].a)) continue;
        if (h.dummy_b < 0 || !dummyWorldPosition(c, uint32_t(h.dummy_b), pose, world, &out[n].b)) out[n].b = out[n].a;
        out[n].radius = h.radius;
        n++;
    }
    return n;
}

uint32_t bodyVolumes(const CharacterData& c, const PoseSource& pose, const Mat34& world, BodyPart* out, uint32_t max) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < c.body_volume_count && n < max; i++) {
        const dsf::CharHitVolume& v = c.body_volumes[i];
        if (!bindPointWorld(c, pose, world, v.bone, v.a, &out[n].a) || !bindPointWorld(c, pose, world, v.bone, v.b, &out[n].b))
            return 0;  // all or none: HitEvent::part must stay the BDV1 index
        out[n].radius = v.radius;
        n++;
    }
    return n;
}

void TaeAttackDriver::close(CombatWorld& cw, uint32_t i) {
    Window& w = windows_[i];
    if (w.swing >= 0) {
        cw.endSwing(w.swing);
        recent_swing_[recent_next_] = w.swing;
        recent_attack_[recent_next_] = w.attack;
        recent_next_ = (recent_next_ + 1) % kRecent;
    }
    stats_.windows_closed++;
    windows_[i] = windows_[--window_count_];
}

void TaeAttackDriver::closeAll(CombatWorld& cw) {
    while (window_count_) close(cw, window_count_ - 1);
}

const dsf::CharAttack* TaeAttackDriver::attackOfSwing(int swing) const {
    if (swing < 0) return nullptr;
    for (uint32_t i = 0; i < window_count_; i++)
        if (windows_[i].swing == swing) return windows_[i].attack;
    for (uint32_t i = 0; i < kRecent; i++)
        if (recent_swing_[i] == swing) return recent_attack_[i];
    return nullptr;
}

uint32_t TaeAttackDriver::update(CombatWorld& cw, int attacker, const CharacterData& c, int clip, float t0, float t1,
                                 const PoseSource& pose, const Mat34& world) {
    if(!isFinite(t0) || !isFinite(t1) || t0<0 || t1<0) {
        endAll(cw);return 0;
    }
    const bool clip_ok = clip >= 0 && uint32_t(clip) < c.anim_count;
    const bool same = clip_ok && prev_valid_ && clip == prev_clip_ && t0 <= t1;
    // windows of another clip (or of this clip before it restarted) end now
    for (uint32_t i = window_count_; i-- > 0;)
        if (!same || windows_[i].clip != clip) close(cw, i);
    if (!clip_ok) {
        prev_valid_ = false;
        prev_clip_ = -1;
        return 0;
    }
    if (!same && t0 > t1) t0 = 0.0f;  // restarted: the frame covers the clip from its start
    const dsf::CharAnim& a = c.anims[clip];
    BodyPart cur[kMaxClipEvents][4];
    uint32_t cur_n[kMaxClipEvents] = {};
    uint32_t tracked = 0, added = 0;
    const dsf::TaeEvent* evs = characterClipEvents(c, uint32_t(clip));
    for (uint32_t k = 0; evs && k < a.event_count; k++) {
        const dsf::TaeEvent& e = evs[k];
        if (e.type != 1) continue;
        if (tracked == kMaxClipEvents) {
            if (!same) stats_.untracked_events++;  // once per clip start
            continue;
        }
        const uint32_t slot = tracked++;
        const uint32_t judge = judgeOf(e);
        const bool muted = judge < 1000 && (muted_ >> (judge / 100) & 1);
        const dsf::CharAttack* attack = muted ? nullptr : findAttack(c, judge);
        cur_n[slot] = attack ? attackVolumes(c, *attack, pose, world, cur[slot]) : 0;
        Window* w = nullptr;
        for (uint32_t i = 0; i < window_count_; i++)
            if (windows_[i].clip == clip && windows_[i].event == int(k)) w = &windows_[i];
        if (muted || !(e.start <= t1 && e.end > t0 && e.end > e.start)) {  // the window misses this frame
            if (w) close(cw, uint32_t(w - windows_));               // (it ended while no frame ran)
            continue;
        }
        if (!w) {
            if (window_count_ == kMaxWindows) {  // every window slot is taken
                stats_.no_channel++;
                continue;
            }
            w = &windows_[window_count_++];
            *w = Window();
            w->behavior_judge_id = judge;
            w->attack = attack;
            w->clip = clip;
            w->event = int(k);
            stats_.windows_opened++;
            if (!attack) {
                stats_.unknown_judges++;
            } else {
                bool used[CombatWorld::kSwingChannels] = {};
                for (uint32_t i = 0; i < window_count_; i++)
                    if (windows_[i].channel >= 0) used[windows_[i].channel] = true;
                for (int ch = 0; ch < CombatWorld::kSwingChannels && w->channel < 0; ch++)
                    if (!used[ch]) w->channel = ch;
                if (w->channel < 0) stats_.no_channel++;
                else w->swing = cw.beginSwing(attacker, w->channel);
            }
        }
        for (uint32_t v = 0; v < cur_n[slot]; v++) {
            w->from[v] = v < w->volume_count ? w->volumes[v] : cur[slot][v];
            w->volumes[v] = cur[slot][v];
        }
        w->volume_count = cur_n[slot];
        if (w->swing >= 0) {
            const bool from_prev=same && prev_count_[slot]==cur_n[slot];
            const float begin=std::fmax(t0,e.start);
            const float end=std::fmin(t1,std::nextafter(e.end,e.start));
            // End-exclusive: never bridge the inactive gap between two windows. Source
            // bone poses inside a short crossed window exist even when no render frame does.
            if(begin<=end) {
                const int slices=std::min(6,std::max(1,int(std::ceil((end-begin)*60))));
                BodyPart previous[4];unsigned previous_n=0;
                for(int slice=0;slice<=slices;++slice) {
                    const float time=begin+(end-begin)*float(slice)/float(slices);
                    const float u=t1>t0?std::fmax(0.f,std::fmin(1.f,(time-t0)/(t1-t0))):1.f;
                    Mat34 placement=world;
                    if(same)for(unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col)
                        placement.m[row][col]=prev_world_.m[row][col]+(world.m[row][col]-prev_world_.m[row][col])*u;
                    BodyPart sampled[4];
                    unsigned count=attack?sampledAttack(c,*attack,clip,time,placement,sampled):0;
                    // External/synthetic poses without source keys retain the public API;
                    // interpolate their endpoints ONLY over this window's overlap.
                    if(!c.info || !c.keys) {
                        count=cur_n[slot];
                        for(unsigned v=0;v<count;++v) {
                            const auto& to=cur[slot][v];const auto& from=from_prev?prev_[slot][v]:to;
                            sampled[v]={from.a+(to.a-from.a)*u,from.b+(to.b-from.b)*u,to.radius};
                        }
                    }
                    for(unsigned v=0;v<count;++v) {
                        const BodyPart& to=sampled[v];const BodyPart& from=previous_n==count?previous[v]:to;
                        const float move=std::fmax(length(to.a-from.a),length(to.b-from.b));
                        const float radius=std::fmax(to.radius,.001f);
                        const int steps=std::min(CombatWorld::kMaxSubsteps,std::max(CombatWorld::kSubsteps,int(std::ceil(move/radius))));
                        stats_.max_substeps=std::max(stats_.max_substeps,steps);
                        const uint32_t h=cw.sweep(w->swing,from.a,from.b,to.a,to.b,to.radius,steps);
                        w->hits+=h;added+=h;stats_.sweeps++;
                        previous[v]=to;w->volumes[v]=to;
                    }
                    previous_n=count;
                }
            }
        }
        if (e.end <= t1) close(cw, uint32_t(w - windows_));  // the window ended within this frame
    }
    for (uint32_t s = 0; s < tracked; s++) {
        prev_count_[s] = cur_n[s];
        for (uint32_t v = 0; v < cur_n[s]; v++) prev_[s][v] = cur[s][v];
    }
    prev_clip_ = clip;
    prev_world_=world;
    prev_valid_ = true;
    stats_.hits += added;
    return added;
}

LargeBodyMove moveLargeBody(const CollisionQuery& query, const CollisionFilter& filter, const LargeBodyDesc& d,
                            const Vec3& feet, const Vec3& delta, const UprightBody* bodies, uint32_t body_count,
                            bool follow_ground, LargeBodyDiagnostics* diagnostics) {
    LargeBodyMove out;
    if(diagnostics){*diagnostics={};diagnostics->requested=delta;}
    Vec3 rem(delta.x, 0.0f, delta.z);
    // other bodies: drop the part of the move that would close in on one we touch (or would touch)
    for (uint32_t i = 0; bodies && i < body_count; i++) {
        const UprightBody& b = bodies[i];
        if (!(b.feet.y < feet.y + d.height && b.feet.y + b.height > feet.y)) continue;  // no vertical overlap
        Vec3 off(feet.x - b.feet.x, 0.0f, feet.z - b.feet.z);
        const float dist = length(off);
        const float sep = d.radius + b.radius;
        const Vec3 after = off + rem;
        if (length(after) >= sep && dist >= sep) continue;
        const Vec3 n = dist > 1e-5f ? off * (1.0f / dist) : Vec3(0.0f, 0.0f, 1.0f);
        const float along = dot(rem, n);
        if (along < 0.0f) {
            rem = rem - n * along;
            out.body_contacts++;
        }
    }
    if(diagnostics)diagnostics->after_bodies=rem;
    // walls: slide the raised capsule along them
    Vec3 pos = feet;
    const float r = d.radius;
    const float lo = d.step_height + r, hi = d.height - r > lo ? d.height - r : lo;
    for (int it = 0; it < 3; it++) {
        const float len = length(rem);
        if (len < 1e-5f) break;
        out.iterations++;
        CollisionHit hit;
        const Vec3 a = pos + Vec3(0.0f, lo, 0.0f), b = pos + Vec3(0.0f, hi, 0.0f);
        const bool contact=d.walls && query.sweepCapsule(a, b, r, rem, filter, &hit);
        if(diagnostics){auto& trace=diagnostics->sweeps[diagnostics->sweep_count++];
            trace.a=a;trace.b=b;trace.delta=rem;trace.contact=contact;if(contact)trace.hit=hit;}
        if (!contact) {
            pos = pos + rem;
            break;
        }
        const Vec3 dir = rem * (1.0f / len);
        const float travel = hit.distance - d.skin > 0.0f ? hit.distance - d.skin : 0.0f;
        pos = pos + dir * travel;
        rem = dir * (len - travel);
        Vec3 nrm(hit.normal.x, 0.0f, hit.normal.z);
        const float nl = length(nrm);
        out.blocked = true;
        if (nl < 1e-4f) break;  // a floor or ceiling contact: no horizontal way around
        nrm = nrm * (1.0f / nl);
        out.wall_normal = nrm;
        const float into = dot(rem, nrm);
        if (into < 0.0f) rem = rem - nrm * into;
    }
    if (follow_ground) {
        GroundHit g;
        Vec3 support=pos;if(d.ground_reference_known)support.y=d.ground_reference_y;
        if (query.groundQuery(support, d.step_height + 0.05f, d.ground_probe, d.ground_radius, &g)) {
            pos.y = g.height;
            out.on_ground = true;
            out.ground_height = g.height;
            if(diagnostics){diagnostics->supported=true;diagnostics->support=g;}
        }
    } else {
        pos.y += delta.y;
    }
    out.feet = pos;
    if(diagnostics)diagnostics->applied=pos-feet;
    return out;
}

}  // namespace ds
