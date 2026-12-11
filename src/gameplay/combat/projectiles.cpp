#include "projectiles.h"
#include "../../engine/core/finite.h"
#include <algorithm>
#include <cmath>
namespace ds::gameplay {
namespace {
bool finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool valid(const ProjectileSpec& s) {
    const float values[]={s.speed,s.acceleration,s.max_speed,s.gravity,s.range,s.far_acceleration,
                          s.far_gravity,s.lifetime,s.radius,s.damage,s.source_physical,s.legacy_damage,s.stamina_damage,
                          s.minimum_speed,s.source_fire,s.source_poise,s.blast_radius,s.blast_max_radius,s.blast_spread,s.blast_lifetime,s.lure};
    for(float x:values)if(!std::isfinite(x))return false;
    return s.speed>0 && s.max_speed>=s.speed && s.max_speed<=100 && s.range>=0 && s.minimum_speed>=0 && s.minimum_speed<=s.speed && s.source_fire>=0 && s.lifetime>0 &&
           s.lifetime<=60 && s.radius>0 && s.radius<=1 && s.damage>=0 && s.source_physical>=0 &&
           s.legacy_damage>=0 && s.stamina_damage>=0 && s.attribute<=4 &&
           s.lure>=0 && s.lure<=60 && (s.lure==0 || (!s.source_attack && s.source_fire==0 && s.blast_radius==0 && !s.chain_count)) &&
           (!s.hit_bullet || s.lure>0 || (s.source_attack && s.blast_radius>0 && s.blast_max_radius>=s.blast_radius &&
             s.blast_max_radius<=5 && s.blast_spread>=0 && s.blast_lifetime>0 && s.blast_lifetime<=5));
}
bool validChain(const ProjectileSpec& s) {
    if(!s.chain_count)return !s.chain;
    if(!s.chain || s.hit_bullet)return false;
    for(unsigned i=0;i<s.chain_count;++i) {
        const auto& l=s.chain[i];
        if(!ds::isFinite(l.speed) || !ds::isFinite(l.range) || !ds::isFinite(l.gravity) || !ds::isFinite(l.far_gravity) ||
           !ds::isFinite(l.life) || !ds::isFinite(l.radius) || !ds::isFinite(l.elevation) ||
           !(l.speed>0 && l.speed<=100 && l.range>=0 && l.life>0 && l.life<=60 && l.radius>0 && l.radius<=1 &&
             l.elevation>=-90 && l.elevation<=90))return false;
    }
    return true;
}
}
bool ProjectilePool::spawn(CombatWorld& cw,int attacker,Vec3 origin,Vec3 direction,const ProjectileSpec& spec) {
    if(!cw.valid(attacker)||!cw.enabled(attacker)||!finite(origin)||!finite(direction)||
       length(direction)<0.001f||!valid(spec)||!validChain(spec)){++rejected_;return false;}
    Shot* slot=nullptr;bool occupied[CombatWorld::kSwingChannels]{};
    for(auto& s:shots_) {
        if(!s.active&&!slot)slot=&s;
        if(s.active&&!s.luring&&s.attacker==attacker)occupied[s.channel]=true;
    }
    int channel=1;while(channel<CombatWorld::kSwingChannels&&occupied[channel])++channel;
    if(!slot||channel==CombatWorld::kSwingChannels){++rejected_;return false;}
    const int swing=cw.beginSwing(attacker,channel);
    if(swing<0){++rejected_;return false;}
    *slot=Shot{};slot->active=true;slot->attacker=attacker;slot->swing=swing;slot->channel=channel;
    slot->position=slot->previous=slot->origin=origin;slot->direction=direction*(1.0f/length(direction));
    slot->spec=spec;slot->speed=spec.speed;
    if(spec.chain_count) {
        const Vec3 flat(slot->direction.x,0,slot->direction.z);const float n=length(flat);
        slot->chained=true;slot->heading=n>0.001f?flat*(1.0f/n):Vec3(0,0,1);
    }
    ++spawned_;return true;
}
void ProjectilePool::update(CombatWorld& cw,const CollisionQuery& collision,float dt) {
    if(!std::isfinite(dt)||dt<=0)return;
    collision_=&collision;
    // At most six steps per gameplay frame; no tunnelling through thin world geometry.
    dt=std::min(dt,0.1f);const int steps=std::max(1,int(std::ceil(dt*60.0f)));const float h=dt/steps;
    for(auto& s:shots_)if(s.active) {
        s.previous=s.position;
        if(s.luring) {
            // The lure child outlives its thrower's swing and channel; only its life ends it.
            s.time+=dt;if(s.time>=s.spec.lure)s.active=false;
            continue;
        }
        for(int i=0;i<steps&&s.active;++i) {
            if(!collision.valid()||!cw.enabled(s.attacker)||!cw.swingActive(s.swing)){s.active=false;cw.endSwing(s.swing);break;}
            if(s.detonated) {
                s.time+=h;
                // Child lifetime is half-open. No late damage on/after expiry.
                if(s.time>=s.spec.blast_lifetime){s.active=false;cw.endSwing(s.swing);break;}
                const auto dropped=cw.dropped();
                cw.sweep(s.swing,s.position,s.position,s.position,s.position,s.radius(),1);
                s.contacts_complete=s.contacts_complete && dropped==cw.dropped();
                continue;
            }
            if(s.chained){advanceChain(s,cw,collision,h);continue;}
            const bool far=s.distance>=s.spec.range;
            const float a=far?s.spec.far_acceleration:s.spec.acceleration;
            const float g=far?s.spec.far_gravity:s.spec.gravity;
            const float speed=std::clamp(s.speed+a*h,s.spec.minimum_speed,s.spec.max_speed);
            const Vec3 delta=s.direction*((s.speed+speed)*0.5f*h)+Vec3(0,-s.fall_speed*h-0.5f*g*h*h,0);
            s.speed=speed;s.fall_speed+=g*h;s.time+=h;
            CollisionHit wall;const bool blocked=collision.sweepSphere(s.position,s.spec.radius,delta,{},&wall);
            const float fraction=blocked?std::clamp(wall.fraction,0.0f,1.0f):1.0f;
            const Vec3 next=s.position+delta*fraction;
            // A segment capsule spanning this step gives continuous body collision. World impact
            // truncates it first, so a target behind a wall cannot be damaged. An unarmed lure
            // carrier passes through bodies (isPenetrate) without contacts.
            const uint32_t before_dropped=cw.dropped();
            const uint32_t hits=s.spec.lure>0?0u:cw.sweep(s.swing,s.position,next,s.position,next,s.spec.radius,1);
            const bool body_contact=hits || cw.dropped()!=before_dropped;
            if(body_contact){
                s.contact_from=s.position;s.contact_to=next;
                s.contacts_complete=cw.dropped()==before_dropped;
            }
            s.distance+=length(next-s.position);s.position=next;
            if(body_contact||blocked||s.time>=s.spec.lifetime) {
                body_hits_+=hits;if(blocked&&!body_contact)++world_hits_;
                if(s.spec.lure<=0)noteImpact(s,blocked&&!body_contact?&wall:nullptr,s.spec.hit_bullet && (body_contact||blocked));
                if(s.spec.lure>0) {
                    // launchConditionType 255: the child starts where the carrier ended.
                    cw.endSwing(s.swing);s.swing=-1;s.luring=true;s.time=0;++lures_;break;
                }
                if(s.spec.hit_bullet && (body_contact||blocked))detonate(s,cw);
                else {s.active=false;cw.endSwing(s.swing);}
            }
        }
    }
}
void ProjectilePool::detonate(Shot& s,CombatWorld& cw) {
    s.carrier_swing=s.swing;cw.endSwing(s.swing);
    s.swing=cw.beginSwing(s.attacker,s.channel);
    if(s.swing<0){s.active=false;++rejected_;return;}
    s.detonated=true;s.time=0;s.previous=s.position;
    s.hit_delivered=false;s.contacts_complete=true;++detonations_;
    const auto dropped=cw.dropped();
    cw.sweep(s.swing,s.position,s.position,s.position,s.position,s.radius(),1);
    s.contacts_complete=dropped==cw.dropped();
}
// One substep of a chained shot. A link that ends inside the substep hands the rest of it to
// the next link, so the wave's game time does not depend on the substep length (update splits
// combat_dt into steps of at most 1/60 s; float rounding can make them 1/80 s at 20 fps).
// Every iteration consumes the remaining time or a link, so the loop is bounded by the chain.
void ProjectilePool::advanceChain(Shot& s,CombatWorld& cw,const CollisionQuery& collision,float h) {
    float left=h;
    while(s.active && left>0) {
        const bool far=s.distance>=s.spec.range;
        const float g=far?s.spec.far_gravity:s.spec.gravity;
        // Links keep a constant speed (the converter rejects bullet acceleration).
        const bool expiring=s.time+left>=s.spec.lifetime;
        const float step=expiring?std::max(0.0f,s.spec.lifetime-s.time):left;
        const Vec3 delta=s.direction*(s.speed*step)+Vec3(0,-s.fall_speed*step-0.5f*g*step*step,0);
        // A link meets the map with its centre ray: each later link starts one hit radius
        // above the surface the previous one ended on (port approximation).
        const float travel=length(delta);
        CollisionHit wall;const bool blocked=travel>1e-6f && collision.raycast(s.position,delta*(1.0f/travel),travel,{},&wall);
        const float fraction=blocked?std::clamp(wall.distance/travel,0.0f,1.0f):1.0f;
        const Vec3 next=s.position+delta*fraction;
        const uint32_t before_dropped=cw.dropped();
        const uint32_t hits=cw.sweep(s.swing,s.position,next,s.position,next,s.spec.radius,1);
        const bool body_contact=hits || cw.dropped()!=before_dropped;
        if(body_contact){
            s.contact_from=s.position;s.contact_to=next;
            s.contacts_complete=cw.dropped()==before_dropped;
        }
        const float used=blocked?step*fraction:(expiring?step:left);
        s.fall_speed+=g*used;s.time+=used;left=expiring && !blocked?std::max(0.0f,left-step):left-used;
        s.distance+=length(next-s.position);s.position=next;
        body_hits_+=hits;
        if((body_contact && !s.spec.penetrate) || blocked || expiring) {
            if(blocked)++world_hits_;
            noteImpact(s,blocked?&wall:nullptr,false);
            // A link that strikes a wall or steep slope (not walkable) ends the chain there;
            // the next link would only strike the same face (port policy).
            if(s.spec.chain_count && (!blocked || (wall.surface.flags&1)))nextLink(s,blocked?&wall:nullptr);
            else {s.active=false;cw.endSwing(s.swing);}
        } else left=0;
    }
}
void ProjectilePool::nextLink(Shot& s,const CollisionHit* wall) {
    const auto& l=*s.spec.chain;
    if(!s.link)s.trail=s.position;
    // The child starts where its parent ended (EmittePosType 2), on the chain heading,
    // pitched by its own shootAngleXZ; a map impact lifts it by the child's hit radius.
    if(wall && ds::isFinite(wall->normal))s.position+=wall->normal*l.radius;
    const float pitch=l.elevation*0.0174532925f;
    s.direction=s.heading*std::cos(pitch)+Vec3(0,std::sin(pitch),0);
    s.speed=l.speed;s.fall_speed=0;s.time=0;s.distance=0;
    auto& p=s.spec;
    p.speed=p.max_speed=p.minimum_speed=l.speed;p.acceleration=p.far_acceleration=0;
    p.range=l.range;p.gravity=l.gravity;p.far_gravity=l.far_gravity;p.lifetime=l.life;p.radius=l.radius;
    p.penetrate=l.penetrate;p.source_bullet=l.id;
    p.chain=--p.chain_count?p.chain+1:nullptr;
    ++s.link;++chain_links_;
}
// A shot that stopped on the map (a part that is not a prop is harmless downstream), or a bomb that
// detonated (on the map or on a body). A shot that ended on a body or in the air touches no prop.
void ProjectilePool::noteImpact(const Shot& s,const CollisionHit* wall,bool blast) {
    if(!wall && !blast)return;
    if(impact_count_==kImpactCapacity){impact_first_=(impact_first_+1)%kImpactCapacity;--impact_count_;++dropped_impacts_;}
    WorldImpact& i=impacts_[(impact_first_+impact_count_++)%kImpactCapacity];
    i=WorldImpact{};
    i.part=wall?wall->surface.part:WorldImpact::kNoPart;
    i.attacker=s.attacker;
    i.atk_param=s.spec.impact_attack?s.spec.impact_attack:s.spec.source_attack;
    i.blast_radius=blast?s.spec.blast_radius:0;
    i.point=wall?wall->point:s.position;
    i.direction=s.direction;
}
uint32_t ProjectilePool::takeWorldImpacts(WorldImpact* out,uint32_t capacity) {
    if(!out)return 0;
    uint32_t n=0;
    while(n<capacity && impact_count_) {
        out[n++]=impacts_[impact_first_];
        impact_first_=(impact_first_+1)%kImpactCapacity;--impact_count_;
    }
    return n;
}
uint32_t ProjectilePool::filterHits(HitEvent* hits,uint32_t count) {
    if(!count)return 0;
    if(!hits || count>kHitBatchCapacity){++invalid_hit_batches_;return 0;}
    int winners[kCapacity];
    for(unsigned slot=0;slot<kCapacity;++slot) {
        auto& shot=shots_[slot];winners[slot]=-1;
        if(shot.swing<0 || shot.chained || shot.detonated || shot.hit_delivered || !shot.contacts_complete)continue;
        const Vec3 delta=shot.contact_to-shot.contact_from;
        float best=0;
        for(uint32_t i=0;i<count;++i) {
            const auto& hit=hits[i];
            if(hit.swing!=shot.swing || hit.attacker!=shot.attacker)continue;
            const Vec3 offset=hit.point-shot.contact_from;
            const float score=dot(delta,delta)>1e-12f ? dot(offset,delta) : dot(offset,offset);
            if(!finite(hit.point) || !std::isfinite(score))continue;
            const int winner=winners[slot];
            // Stable entity-slot tie break only when the reported contact positions
            // are identical along travel. Native simultaneous-contact priority is unknown.
            if(winner<0 || score<best || (score==best && hit.target<hits[winner].target)) {
                best=score;winners[slot]=int(i);
            }
        }
    }
    uint32_t written=0;
    for(uint32_t i=0;i<count;++i) {
        bool keep=true;
        for(unsigned slot=0;slot<kCapacity;++slot) {
            auto& shot=shots_[slot];
            if(shot.carrier_swing>=0 && hits[i].swing==shot.carrier_swing && hits[i].attacker==shot.attacker) {
                keep=false;++suppressed_contacts_;break;
            }
            if(shot.swing<0 || hits[i].swing!=shot.swing || hits[i].attacker!=shot.attacker)continue;
            if(shot.chained)break; // CombatWorld admits each target once per shared swing
            if(shot.detonated) {
                // Conservative port policy: an expanding blast cannot hurt through a wall.
                // CombatWorld's per-swing target bitmap prevents repeat damage.
                const Vec3 ray=hits[i].point-shot.position;const float distance=length(ray);
                CollisionHit wall;
                const int target=hits[i].target;
                const bool fresh=target>=0 && uint32_t(target)<CombatWorld::kMaxCombatants && !(shot.blast_delivered[target>>6]&(uint64_t(1)<<(target&63)));
                keep=fresh && shot.contacts_complete && finite(hits[i].point) && collision_ && collision_->valid() &&
                    (distance<.001f || !collision_->raycast(shot.position,ray*(1/distance),distance,{},&wall) ||
                     wall.distance>=distance-.01f);
                if(keep)shot.blast_delivered[target>>6]|=uint64_t(1)<<(target&63);
                else {if(fresh && shot.contacts_complete)++occluded_blast_;++suppressed_contacts_;}
                break;
            }
            keep=winners[slot]==int(i);
            if(keep)shot.hit_delivered=true;else ++suppressed_contacts_;
            break;
        }
        if(keep)hits[written++]=hits[i];
    }
    return written;
}
bool ProjectilePool::liveOwner(const CombatWorld& cw,const HitEvent& hit)const {
    const auto* shot=shotForSwing(hit.swing);
    return !shot || (hit.attacker==shot->attacker && cw.enabled(shot->attacker));
}
void ProjectilePool::reset(CombatWorld& cw) {for(auto& s:shots_){cw.endSwing(s.swing);s=Shot{};}collision_=nullptr;impact_first_=impact_count_=0;}
const ProjectilePool::Shot* ProjectilePool::shotForSwing(int swing)const {
    if(swing<0)return nullptr;
    for(const auto& s:shots_)if(s.swing==swing)return &s;
    return nullptr;
}
const ProjectilePool::Shot* ProjectilePool::newestLure()const {
    const Shot* best=nullptr;
    for(const auto& s:shots_)if(s.active && s.luring && (!best || s.time<best->time))best=&s;
    return best;
}
unsigned ProjectilePool::activeCount()const{unsigned n=0;for(const auto& s:shots_)n+=s.active;return n;}
} // namespace ds::gameplay
