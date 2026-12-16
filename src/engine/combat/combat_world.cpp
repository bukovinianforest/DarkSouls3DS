#include "combat_world.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../collision/collision_geometry.h"
#include "../core/finite.h"

namespace ds {
namespace {
// Swing id: attacker in the low 7 bits, the channel in the next 2, a counter above.
constexpr int kAttackerMask = 127, kChannelShift = 7;
static_assert(CombatWorld::kMaxCombatants == kAttackerMask + 1, "swing ids encode every combatant");
inline int swingAttacker(int swing) { return swing & kAttackerMask; }
inline int swingChannel(int swing) { return (swing >> kChannelShift) & 3; }
inline bool hasTarget(const uint64_t* set, uint32_t t) { return (set[t >> 6] >> (t & 63)) & 1; }
inline void addTarget(uint64_t* set, uint32_t t) { set[t >> 6] |= uint64_t(1) << (t & 63); }
}  // namespace

bool CombatWorld::init(uint32_t max_combatants, uint32_t event_capacity) {
    shutdown();
    if (max_combatants == 0 || max_combatants > kMaxCombatants || event_capacity == 0) return false;
    slots_ = static_cast<Slot*>(malloc(sizeof(Slot) * max_combatants));
    events_ = static_cast<HitEvent*>(malloc(sizeof(HitEvent) * event_capacity));
    if (!slots_ || !events_) {
        shutdown();
        return false;
    }
    for (uint32_t i = 0; i < max_combatants; i++) new (&slots_[i]) Slot();
    capacity_ = max_combatants;
    event_capacity_ = event_capacity;
    event_count_ = dropped_ = 0;
    next_swing_ = 0;
    return true;
}

void CombatWorld::shutdown() {
    free(slots_);
    free(events_);
    slots_ = nullptr;
    events_ = nullptr;
    capacity_ = event_capacity_ = event_count_ = 0;
    observer_=nullptr;observer_user_=nullptr;
}

int CombatWorld::add(const CombatantDesc& desc, const Vec3& feet) {
    if (!slots_ || !(desc.radius > 0.0f) || !(desc.height >= 2.0f * desc.radius)) return -1;
    for (uint32_t i = 0; i < capacity_; i++) {
        if (slots_[i].live) continue;
        slots_[i] = Slot();
        slots_[i].live = true;
        slots_[i].desc = desc;
        slots_[i].feet = feet;
        return int(i);
    }
    return -1;
}

bool CombatWorld::valid(int id) const { return slots_ && id >= 0 && uint32_t(id) < capacity_ && slots_[id].live; }

void CombatWorld::remove(int id) {
    if (!valid(id)) return;
    const int pair=slots_[id].pair;
    if(pair>=0) {
        for(uint32_t i=0;i<capacity_;++i)if(slots_[i].pair==pair)slots_[i].pair=-1;
        endSwing(pair);
    }
    slots_[id].live = false;
    slots_[id].parts = nullptr;
    slots_[id].part_count = 0;
    for (uint32_t i = 0; i < capacity_; i++)
        for (int c = 0; c < kSwingChannels; c++) slots_[i].hit[c][id >> 6] &= ~(uint64_t(1) << (id & 63));
}

void CombatWorld::setPosition(int id, const Vec3& feet) {
    if (valid(id)) slots_[id].feet = feet;
}

void CombatWorld::setEnabled(int id, bool on) {
    if (valid(id)) slots_[id].enabled = on;
}

bool CombatWorld::enabled(int id) const { return valid(id) && slots_[id].enabled; }

bool CombatWorld::reserved(int id) const { return valid(id) && slots_[id].pair>=0; }

bool CombatWorld::reservePair(int swing,int target) {
    if(!swingActive(swing) || !enabled(target))return false;
    const int attacker=swingAttacker(swing);
    if(attacker==target || !enabled(attacker) || reserved(attacker) || reserved(target) ||
       slots_[attacker].desc.team==slots_[target].desc.team)return false;
    slots_[attacker].pair=slots_[target].pair=swing;
    return true;
}

void CombatWorld::releasePair(int swing,int target,bool attacker,bool victim) {
    const int owner=swingAttacker(swing);
    if(swing<0)return;
    if(attacker && valid(owner) && slots_[owner].pair==swing)slots_[owner].pair=-1;
    if(victim && valid(target) && slots_[target].pair==swing)slots_[target].pair=-1;
}

bool CombatWorld::pairContact(int swing,int target,const Vec3& point) {
    if(!swingActive(swing) || !enabled(target) || !enabled(swingAttacker(swing)) || !isFinite(point))return false;
    auto& attacker=slots_[swingAttacker(swing)];auto& victim=slots_[target];
    if(attacker.pair!=swing || victim.pair!=swing || attacker.desc.team==victim.desc.team)return false;
    uint64_t* hit=attacker.hit[swingChannel(swing)];
    if(hasTarget(hit,uint32_t(target)))return false;
    addTarget(hit,uint32_t(target));
    if(event_count_>=event_capacity_){++dropped_;return false;}
    events_[event_count_++]={swingAttacker(swing),target,swing,point,-1};
    return true;
}

bool CombatWorld::rearmPairContact(int swing,int target) {
    if(!swingActive(swing) || !valid(target))return false;
    auto& attacker=slots_[swingAttacker(swing)];
    if(attacker.pair!=swing || slots_[target].pair!=swing)return false;
    uint64_t* hit=attacker.hit[swingChannel(swing)];
    hit[uint32_t(target)>>6]&=~(uint64_t(1)<<(uint32_t(target)&63));
    return true;
}

bool CombatWorld::setBodyParts(int id, const BodyPart* parts, uint32_t count) {
    if (!valid(id)) return false;
    Slot& s = slots_[id];
    if (!parts || count == 0) {
        s.parts = nullptr;
        s.part_count = 0;
        return true;
    }
    // a bit test for NaN/inf: under the 3DS build's -ffast-math a range comparison alone lets NaN through
    auto in_range = [](float x, float lim) { return isFinite(x) && x > -lim && x < lim; };
    auto finite = [&](const Vec3& v) { return in_range(v.x, 1e6f) && in_range(v.y, 1e6f) && in_range(v.z, 1e6f); };
    Vec3 mn = parts[0].a, mx = parts[0].a;
    for (uint32_t i = 0; i < count; i++) {
        const BodyPart& p = parts[i];
        if (!finite(p.a) || !finite(p.b) || !(in_range(p.radius, 1e3f) && p.radius >= 0.0f)) return false;
        for (int k = 0; k < 2; k++) {
            const Vec3& v = k ? p.b : p.a;
            mn = Vec3(std::fmin(mn.x, v.x), std::fmin(mn.y, v.y), std::fmin(mn.z, v.z));
            mx = Vec3(std::fmax(mx.x, v.x), std::fmax(mx.y, v.y), std::fmax(mx.z, v.z));
        }
    }
    const Vec3 c = (mn + mx) * 0.5f;
    float r = 0.0f;
    for (uint32_t i = 0; i < count; i++) {
        const float ra = length(parts[i].a - c) + parts[i].radius, rb = length(parts[i].b - c) + parts[i].radius;
        r = std::fmax(r, std::fmax(ra, rb));
    }
    s.parts = parts;
    s.part_count = count;
    s.parts_center = c;
    s.parts_radius = r;
    return true;
}

uint32_t CombatWorld::bodyPartCount(int id) const { return valid(id) ? slots_[id].part_count : 0; }

bool CombatWorld::raycast(int attacker,const Vec3& from,const Vec3& to,CombatRayHit* hit) const {
    if(!hit)return false;
    *hit=CombatRayHit{};
    const Vec3 delta=to-from;const float distance2=dot(delta,delta);
    if(!enabled(attacker) || reserved(attacker) || !isFinite(from) || !isFinite(to) ||
       !isFinite(distance2) || !(distance2>0))return false;
    float best=2;
    for(uint32_t t=0;t<capacity_;++t) {
        const auto& s=slots_[t];
        if(!s.live || !s.enabled || s.pair>=0 || int(t)==attacker ||
           s.desc.team==slots_[attacker].desc.team)continue;
        const BodyPart upright{{s.feet.x,s.feet.y+s.desc.radius,s.feet.z},
                               {s.feet.x,s.feet.y+s.desc.height-s.desc.radius,s.feet.z},s.desc.radius};
        const auto* parts=s.parts?s.parts:&upright;
        const uint32_t count=s.parts?s.part_count:1;
        for(uint32_t p=0;p<count;++p) {
            const auto& body=parts[p];Vec3 a,b;float fraction=0;
            if(!isFinite(body.a) || !isFinite(body.b) || !isFinite(body.radius))continue;
            if(geom::closestSegSeg(from,from,body.a,body.b,&a,&b)>body.radius*body.radius &&
               !geom::rayCapsule(from,delta,body.a,body.b,body.radius,&fraction))continue;
            if(fraction>=best)continue;
            best=fraction;hit->target=int(t);hit->part=s.parts?int(p):-1;
            hit->fraction=fraction;hit->point=from+delta*fraction;
        }
    }
    return hit->target>=0;
}

int CombatWorld::beginSwing(int attacker, int channel) {
    if (!valid(attacker) || reserved(attacker) || channel < 0 || channel >= kSwingChannels) return -1;
    // swing id: attacker in the low bits, the channel, a counter above (a stale id never matches a newer swing)
    next_swing_ = (next_swing_ + 1) & 0xFFFFF;
    const int swing = (next_swing_ << (kChannelShift + 2)) | (channel << kChannelShift) | attacker;
    slots_[attacker].swing[channel] = swing;
    std::memset(slots_[attacker].hit[channel], 0, sizeof(slots_[attacker].hit[channel]));
    return swing;
}

bool CombatWorld::swingActive(int swing) const {
    const int attacker = swingAttacker(swing);
    return swing >= 0 && valid(attacker) && slots_[attacker].swing[swingChannel(swing)] == swing;
}

void CombatWorld::endSwing(int swing) {
    if (swingActive(swing)) slots_[swingAttacker(swing)].swing[swingChannel(swing)] = -1;
}

uint32_t CombatWorld::sweep(int swing, const Vec3& a0, const Vec3& b0, const Vec3& a1, const Vec3& b1, float radius,
                            int substeps) {
    return sweepImpl(swing,-1,a0,b0,a1,b1,radius,substeps);
}
uint32_t CombatWorld::sweepTarget(int swing,int target,const Vec3& a0,const Vec3& b0,const Vec3& a1,const Vec3& b1,
                                 float radius,int substeps) {
    return valid(target)?sweepImpl(swing,target,a0,b0,a1,b1,radius,substeps):0;
}
uint32_t CombatWorld::sweepImpl(int swing,int target,const Vec3& a0,const Vec3& b0,const Vec3& a1,const Vec3& b1,
                              float radius,int substeps) {
    if (!swingActive(swing) || !(radius >= 0.0f)) return 0;
    if (substeps < 1) substeps = 1;
    if (substeps > kMaxSubsteps) substeps = kMaxSubsteps;
    const int attacker = swingAttacker(swing);
    if(reserved(attacker))return 0;
    Slot& atk = slots_[attacker];
    uint64_t* hit = atk.hit[swingChannel(swing)];
    // bounding sphere of the whole sweep (both poses), for the body-part broad phase
    const Vec3 sc = (a0 + b0 + a1 + b1) * 0.25f;
    const float sr = std::fmax(std::fmax(length(a0 - sc), length(b0 - sc)), std::fmax(length(a1 - sc), length(b1 - sc))) +
                     radius;
    uint32_t added = 0;
    for (uint32_t t = 0; t < capacity_; t++) {
        if(target>=0 && int(t)!=target)continue;
        const Slot& s = slots_[t];
        if (!s.live || !s.enabled || s.pair>=0 || int(t) == attacker || s.desc.team == atk.desc.team || hasTarget(hit, t)) continue;
        if (s.parts && length(s.parts_center - sc) > s.parts_radius + sr) continue;
        const Vec3 p(s.feet.x, s.feet.y + s.desc.radius, s.feet.z);
        const Vec3 q(s.feet.x, s.feet.y + s.desc.height - s.desc.radius, s.feet.z);
        for (int k = 1; k <= substeps; k++) {  // k = substeps is the current pose
            const float u = float(k) / float(substeps);
            const Vec3 a = a0 + (a1 - a0) * u, b = b0 + (b1 - b0) * u;
            Vec3 cb, ct;
            int part = -1;
            if (s.parts) {
                float best = 0.0f;  // deepest contact among the parts at this pose
                for (uint32_t i = 0; i < s.part_count; i++) {
                    Vec3 pb, pt;
                    const float reach = radius + s.parts[i].radius;
                    const float d = std::sqrt(geom::closestSegSeg(a, b, s.parts[i].a, s.parts[i].b, &pb, &pt)) - reach;
                    if (d <= 0.0f && (part < 0 || d < best)) {
                        part = int(i);
                        best = d;
                        cb = pb;
                        ct = pt;
                    }
                }
                if (part < 0) continue;
            } else {
                const float reach = radius + s.desc.radius;
                if (geom::closestSegSeg(a, b, p, q, &cb, &ct) > reach * reach) continue;
            }
            addTarget(hit, t);
            if (event_count_ < event_capacity_) {
                HitEvent& e = events_[event_count_++];
                e.attacker = attacker;
                e.target = int(t);
                e.swing = swing;
                e.point = (cb + ct) * 0.5f;
                e.part = part;
                if(observer_) {
                    const auto* body=part>=0?&s.parts[part]:nullptr;
                    const Vec3 delta=cb-ct;
                    const SweepContactWitness witness{attacker,int(t),swing,part,a,b,
                        body?body->a:p,body?body->b:q,radius,body?body->radius:s.desc.radius,
                        dot(delta,delta),uint8_t(k),uint8_t(substeps)};
                    observer_(witness,observer_user_);
                }
                added++;
            } else {
                dropped_++;
            }
            break;
        }
    }
    return added;
}

uint32_t CombatWorld::takeHits(HitEvent* out, uint32_t max) {
    const uint32_t n = event_count_ < max ? event_count_ : max;
    for (uint32_t i = 0; i < n; i++) out[i] = events_[i];
    for (uint32_t i = n; i < event_count_; i++) events_[i - n] = events_[i];
    event_count_ -= n;
    return n;
}

}  // namespace ds
