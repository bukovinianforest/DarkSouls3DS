#include "projectiles.h"
#include "../../engine/core/finite.h"
#include <algorithm>
#include <cmath>
namespace ds::gameplay {
namespace {
bool finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
// The widest sphere of the game's own bullets is 20 m (Bullet 23702, the acid 52601), the longest one lies for half a
// minute (the lava 52803). A bullet without speed stays where it left the muzzle.
constexpr float kWidest=25;
constexpr float kDegree=.0174532925f;
constexpr float kFrame=1.f/60; // the original moves its bullets once a frame
constexpr float kOverSurface=.002f; // so that a bullet along a surface does not start inside it
constexpr float kOverGround=.5f; // what lies on the ground reaches over bumps lower than this
bool valid(const ProjectileSpec& s) {
    const float values[]={s.speed,s.acceleration,s.max_speed,s.gravity,s.range,s.far_acceleration,
                          s.far_gravity,s.lifetime,s.radius,s.damage,s.source_physical,s.legacy_damage,s.stamina_damage,
                          s.minimum_speed,s.source_fire,s.source_poise,s.blast_radius,s.blast_max_radius,s.blast_spread,s.blast_lifetime,s.lure,s.accel_delay,
                          s.element[0],s.element[1],s.element[2],s.homing,s.homing_begin,s.homing_stop,
                          s.radius_max,s.radius_spread,s.interval,s.hit_record,s.blast_record,s.linger_radius,s.linger_life,s.linger_record,
                          s.homing_offset,s.yaw,s.yaw_step,s.pitch,s.pitch_step,s.slide_memory,s.push,
                          s.later.physical,s.later.element[0],s.later.element[1],s.later.element[2],s.later.stamina,s.later.poise};
    for(float x:values)if(!std::isfinite(x))return false;
    // The original's bullet may leave its muzzle slower or faster than it flies: its first frame puts that right.
    const bool paced=s.native_motion?s.speed<=100 && s.minimum_speed<=s.max_speed:s.minimum_speed<=s.speed && s.speed<=s.max_speed;
    return s.speed>=0 && paced && s.max_speed<=100 && s.range>=0 && s.minimum_speed>=0 && s.source_fire>=0 && s.accel_delay>=0 && s.lifetime>0 &&
           s.lifetime<=60 && s.radius>0 && s.radius<=kWidest && s.damage>=0 && s.source_physical>=0 &&
           s.legacy_damage>=0 && s.stamina_damage>=0 && s.attribute<=4 &&
           s.element[0]>=0 && s.element[1]>=0 && s.element[2]>=0 && (!s.blast_at_origin || (s.hit_bullet && !s.chain_count)) &&
           (!s.blast_on_expiry || (s.hit_bullet && s.lure==0)) && s.homing>=0 && s.homing_begin>=0 && s.homing_stop>=0 &&
           s.homing_offset>=0 && s.count>0 && s.count<=ProjectilePool::kCapacity &&
           s.radius_max>=0 && s.radius_max<=kWidest && s.radius_spread>=0 && s.interval>=0 && s.hit_record>=0 && s.blast_record>=0 &&
           (s.interval==0 || (!s.chain_count && s.lure==0)) &&
           (!s.linger_bullet || (s.hit_bullet && s.linger_radius>0 && s.linger_radius<=10 && s.linger_life>0 && s.linger_life<=10 && s.linger_record>=0)) &&
           (!s.placed || (s.blast_at_origin && s.interval>0)) && (!s.linger_shares || (s.linger_bullet && s.shared && s.blast_shares)) &&
           (!s.after || (s.later.attack && s.hit_bullet && s.after<=2)) &&
           s.lure>=0 && s.lure<=60 && (s.lure==0 || (!s.source_attack && s.source_fire==0 && s.blast_radius==0 && !s.chain_count)) &&
           (!s.hit_bullet || s.lure>0 || ((s.source_attack || s.effect || s.status || (s.own_attacks && s.blast_attack)) && s.blast_radius>0 && s.blast_max_radius>=s.blast_radius &&
             s.blast_max_radius<=kWidest && s.blast_spread>=0 && s.blast_lifetime>0 && s.blast_lifetime<=60));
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
Vec3 ProjectilePool::volleyDirection(Vec3 forward,const ProjectileSpec& s,unsigned i) {
    const float yaw=(s.yaw+float(i)*s.yaw_step)*kDegree,pitch=(s.pitch+float(i)*s.pitch_step)*kDegree;
    if(yaw==0 && pitch==0)return forward;
    const Vec3 across=cross(forward,Vec3(0,1,0));const float n=length(across);
    const Vec3 right=n>1e-4f?across*(1/n):Vec3(1,0,0),up=cross(right,forward);
    return (forward*std::cos(yaw)+right*std::sin(yaw))*std::cos(pitch)+up*std::sin(pitch);
}
unsigned ProjectilePool::spawn(CombatWorld& cw,int attacker,Vec3 origin,Vec3 direction,const ProjectileSpec& spec) {
    if(!cw.valid(attacker)||!cw.enabled(attacker)||!finite(origin)||!finite(direction)||
       length(direction)<0.001f||!valid(spec)||!validChain(spec)){++rejected_;return 0;}
    direction=direction*(1.0f/length(direction));
    if(spec.interval<=0)return launch(cw,attacker,origin,direction,spec);
    Stream* stream=nullptr;
    for(auto& s:streams_)if(!s.active){stream=&s;break;}
    const int swing=stream && spec.shared?cw.beginFreeSwing(attacker):-1;
    if(!stream || (spec.shared && swing<0)){++rejected_;return 0;}
    *stream=Stream{};stream->active=stream->fed=true;stream->attacker=attacker;stream->swing=swing;
    stream->origin=origin;stream->direction=direction;stream->spec=spec;
    // Its timer runs out in one frame and the next one shoots (native 0x4204E0).
    stream->interval=std::max(spec.interval+kFrame,spec.lifetime*spec.count/float(kStreamShots));
    return 1;
}
unsigned ProjectilePool::launch(CombatWorld& cw,int attacker,Vec3 origin,Vec3 direction,const ProjectileSpec& spec,int swing,float since) {
    unsigned n=0;
    for(;n<spec.count;++n) {
        Shot* const slot=room(cw);
        const int own=!slot || swing>=0?swing:cw.beginFreeSwing(attacker);
        if(!slot || own<0)break;
        if(spec.shared)swing=own;
        *slot=Shot{};slot->active=true;slot->attacker=attacker;slot->swing=own;slot->since_hit=since;
        slot->position=slot->previous=slot->origin=spec.placed?somewhere(origin):origin;slot->direction=volleyDirection(direction,spec,n);
        slot->spec=spec;slot->speed=spec.speed;
        if(spec.push>0)slot->heading=Vec3(slot->direction.x,0,slot->direction.z);
        if(spec.homing_offset>0){const float x=scatter(),z=scatter();slot->aside=Vec3(x,0,z)*spec.homing_offset;}
        if(spec.chain_count) {
            const Vec3 flat(slot->direction.x,0,slot->direction.z);const float along=length(flat);
            slot->chained=true;slot->heading=along>0.001f?flat*(1.0f/along):Vec3(0,0,1);
        }
    }
    spawned_+=n;rejected_+=spec.count-n;
    return n;
}
// A free slot, or that of the pool that has lain longest.
ProjectilePool::Shot* ProjectilePool::room(CombatWorld& cw) {
    Shot* oldest=nullptr;
    for(auto& s:shots_) {
        if(!s.active)return &s;
        if(s.pool() && (!oldest || s.time>oldest->time))oldest=&s;
    }
    if(oldest)end(*oldest,cw);
    return oldest;
}
// A place on the ground around `feet` as the original finds one (native 0x420F80): a ray from the chest to a point 3 m below
// the feet and up to 15 m aside (within 5 m on a flat floor), ten tries, then the feet themselves.
Vec3 ProjectilePool::somewhere(Vec3 feet) {
    constexpr float kChest=1.5f,kBelow=3,kAside=30;
    const Vec3 from=feet+Vec3(0,kChest,0);
    for(int i=0;i<10 && collision_ && collision_->valid();++i) {
        const float x=scatter(),z=scatter();
        const Vec3 way=Vec3(x*kAside,-(kChest+kBelow),z*kAside);const float len=length(way);
        CollisionHit ground;
        if(collision_->raycast(from,way*(1/len),len,map_filter_,&ground) && ground.normal.y>.5f)return ground.point;
    }
    return feet;
}
// Even over [-.5, .5).
float ProjectilePool::scatter() {
    scatter_=scatter_*1664525u+1013904223u;
    return float(scatter_>>16)*(1.f/65536)-.5f;
}
bool ProjectilePool::feed(int attacker,uint32_t bullet,Vec3 origin,Vec3 direction,unsigned* volleys) {
    if(!finite(origin) || !finite(direction) || length(direction)<0.001f)return false;
    for(auto& s:streams_)if(s.active && s.attacker==attacker && s.spec.source_bullet==bullet) {
        s.origin=origin;s.direction=direction*(1.0f/length(direction));s.fed=true;
        if(volleys)*volleys=s.volleys;
        s.volleys=0;
        return true;
    }
    return false;
}
void ProjectilePool::pour(Stream& s,CombatWorld& cw,float dt) {
    if(!s.fed || !cw.enabled(s.attacker) || (s.swing>=0 && !cw.swingActive(s.swing))){s.active=false;leave(s.swing,cw);return;}
    s.fed=false;
    if((s.next-=dt)>0)return;
    s.next=std::max(s.next+s.interval,0.f);++s.volleys;
    launch(cw,s.attacker,s.origin,s.direction,s.spec,s.swing,s.since_hit);
}
void ProjectilePool::leave(int swing,CombatWorld& cw) {
    for(const auto& s:shots_)if(s.active && s.swing==swing)return;
    for(const auto& s:streams_)if(s.active && s.swing==swing)return;
    cw.endSwing(swing);
}
void ProjectilePool::end(Shot& s,CombatWorld& cw){s.active=false;leave(s.swing,cw);}
bool ProjectilePool::ownSwing(Shot& s,CombatWorld& cw) {
    const int old=s.swing;s.swing=-1;leave(old,cw);
    s.swing=cw.beginFreeSwing(s.attacker);s.since_hit=-1;
    for(auto& word:s.blast_delivered)word=0;
    if(s.swing<0){s.active=false;++rejected_;}
    return s.active;
}
void ProjectilePool::renewSwing(int old,int attacker,CombatWorld& cw) {
    cw.endSwing(old);
    const int swing=cw.beginFreeSwing(attacker);
    for(auto& s:streams_)if(s.active && s.swing==old){s.swing=swing;s.since_hit=-1;s.active=swing>=0;}
    for(auto& s:shots_)if(s.active && s.swing==old) {
        s.swing=swing;s.since_hit=-1;
        for(auto& word:s.blast_delivered)word=0;
        if(swing<0){s.active=false;++rejected_;}
    }
}
// Contacts of the shot's sphere on the way from where it is to `to`.
uint32_t ProjectilePool::sweep(Shot& s,CombatWorld& cw,Vec3 to,float radius) {
    const uint32_t hits=cw.sweep(s.swing,s.position,to,s.position,to,radius,1,int(&s-shots_)|int(s.phase())<<kPhaseShift);
    if(hits && s.since_hit<0) {
        for(auto& o:streams_)if(o.active && o.swing==s.swing)o.since_hit=0;
        for(auto& o:shots_)if(o.active && o.swing==s.swing)o.since_hit=0;
    }
    return hits;
}
void ProjectilePool::update(CombatWorld& cw,const CollisionQuery& collision,float dt) {
    if(!std::isfinite(dt)||dt<=0)return;
    collision_=&collision;
    // At most six steps per gameplay frame; no tunnelling through thin world geometry.
    dt=std::min(dt,0.1f);
    // The hits of the last update are delivered: a target whose record ran out can be hit again.
    const auto lapsed=[dt](float& since,float record){return since>=0 && record>0 && (since+=dt)>=record;};
    for(auto& s:streams_)if(s.active && lapsed(s.since_hit,s.spec.hit_record) && cw.swingActive(s.swing))renewSwing(s.swing,s.attacker,cw);
    for(auto& s:shots_)if(s.active && lapsed(s.since_hit,s.lingering?s.spec.linger_record:s.detonated?s.spec.blast_record:s.spec.hit_record) &&
                          cw.swingActive(s.swing))renewSwing(s.swing,s.attacker,cw);
    for(auto& s:streams_)if(s.active)pour(s,cw,dt);
    for(auto& s:shots_)if(s.active) {
        s.previous=s.position;
        if(s.luring) {
            // The lure child outlives its thrower's swing; only its life ends it.
            s.time+=dt;if(s.time>=s.spec.lure)s.active=false;
            continue;
        }
        // A sweep covers the whole way of a step, so a bullet of the original's motion needs one every 1/30 s; a blast that
        // spreads is looked at as often as the port's own shots.
        const bool coarse=(s.spec.native_motion || s.pool()) && (!s.detonated || s.pool() || !(s.spec.blast_max_radius>s.spec.blast_radius));
        const int steps=std::max(1,int(std::ceil(coarse?dt*30-.25f:dt*60.0f)));const float h=dt/steps;
        for(int i=0;i<steps&&s.active;++i) {
            if(!collision.valid()||!cw.enabled(s.attacker)||!cw.swingActive(s.swing)){end(s,cw);break;}
            if(s.detonated) {
                s.time+=h;
                // Child lifetime is half-open. No late damage on/after expiry.
                if(s.time>=(s.lingering?s.spec.linger_life:s.spec.blast_lifetime)) {
                    if(s.lingering || !s.spec.linger_bullet){end(s,cw);break;}
                    s.lingering=true;s.time=0;
                    if(!s.spec.linger_shares && !ownSwing(s,cw))break;
                    settle(s,cw);
                    if(!s.active)break;
                }
                if(s.hidden && !cw.reserved(s.attacker)) { // blast_delivered still knows whom it has burnt
                    s.hidden=false;cw.endSwing(s.swing);s.swing=cw.beginFreeSwing(s.attacker);
                }
                const auto dropped=cw.dropped();
                sweep(s,cw,s.position,s.radius());
                s.contacts_complete=s.contacts_complete && dropped==cw.dropped();
                continue;
            }
            if(s.spec.blast_at_origin){noteImpact(s,nullptr,true);detonate(s,cw);continue;}
            if(s.chained){advanceChain(s,cw,collision,h);continue;}
            Vec3 delta;
            if(s.spec.native_motion)delta=fly(s,h);
            else {
                if(s.homing && s.distance>s.spec.homing_begin)steer(s,s.position,h);
                const bool far=s.distance>=s.spec.range;
                const float a=s.time<s.spec.accel_delay?0.f:far?s.spec.far_acceleration:s.spec.acceleration;
                const float g=far?s.spec.far_gravity:s.spec.gravity;
                const float speed=std::clamp(s.speed+a*h,s.spec.minimum_speed,s.spec.max_speed);
                delta=s.direction*((s.speed+speed)*0.5f*h)+Vec3(0,-s.fall_speed*h-0.5f*g*h*h,0);
                s.speed=speed;s.fall_speed+=g*h;s.time+=h;
            }
            const float radius=s.flightRadius(s.time);
            CollisionHit wall;bool blocked=!s.spec.through_map && dot(delta,delta)>0 && collision.sweepSphere(s.position,s.spec.radius,delta,map_filter_,&wall);
            const float fraction=blocked?std::clamp(wall.fraction,0.0f,1.0f):1.0f;
            Vec3 next=s.position+delta*fraction;
            if(blocked && s.spec.slides) {
                const float left=1-fraction;
                slide(s,wall.normal,std::max(1,int(std::ceil(left*h/kFrame-.01f))));
                // The rest of the way lies along the surface, a hair above it; a second one there turns it once more.
                next+=wall.normal*kOverSurface;
                const Vec3 rest=(delta-wall.normal*dot(delta,wall.normal))*left;
                CollisionHit second;
                const bool cornered=dot(rest,rest)>0 && collision.sweepSphere(next,s.spec.radius,rest,map_filter_,&second);
                next+=rest*(cornered?std::clamp(second.fraction,0.f,1.f):1.f);
                if(cornered)slide(s,second.normal,1);
                blocked=false;
            }
            // A segment capsule spanning this step gives continuous body collision. World impact
            // truncates it first, so a target behind a wall cannot be damaged. An unarmed lure
            // carrier passes through bodies (isPenetrate) without contacts, and so does one whose
            // child does the harm.
            const bool unarmed=s.spec.lure>0 || s.spec.effect || (s.spec.own_attacks && !s.spec.source_attack && s.spec.penetrate);
            const uint32_t before_dropped=cw.dropped();
            const uint32_t hits=unarmed?0u:sweep(s,cw,next,radius);
            const bool body_contact=hits || cw.dropped()!=before_dropped;
            if(body_contact){
                s.contact_from=s.position;s.contact_to=next;
                s.contacts_complete=cw.dropped()==before_dropped;
            }
            s.distance+=length(next-s.position);s.position=next;
            const bool through=body_contact && s.spec.penetrate;
            if((body_contact && !through)||blocked||s.time>=s.spec.lifetime) {
                const bool opens=s.spec.hit_bullet && (body_contact||blocked||s.spec.blast_on_expiry);
                body_hits_+=hits;if(blocked&&!body_contact)++world_hits_;
                if(s.spec.lure<=0 && s.spec.interval<=0)noteImpact(s,blocked&&(!body_contact||through)?&wall:nullptr,opens);
                if(s.spec.lure>0) {
                    // launchConditionType 255: the child starts where the carrier ended.
                    const int swing=s.swing;s.swing=-1;leave(swing,cw);s.luring=true;s.time=0;++lures_;break;
                }
                if(opens)detonate(s,cw);
                else end(s,cw);
            } else if(through)body_hits_+=hits;
        }
    }
}
// The way of the next h seconds as the original moves a bullet, in its frames: the heading turns towards the target
// (native 0x425180), then acceleration and gravity change the velocity, whose length keeps to its limits (0x425980).
Vec3 ProjectilePool::fly(Shot& s,float h) {
    const auto& p=s.spec;
    const int frames=std::max(1,int(std::ceil(h/kFrame-.01f)));const float t=h/frames;
    Vec3 way;float flown=s.distance;
    for(int i=0;i<frames;++i) {
        if(s.homing && flown>p.homing_begin)steer(s,s.position+way,t);
        const bool far=flown>p.range;
        const float a=s.time<p.accel_delay?0.f:far?p.far_acceleration:p.acceleration;
        float g=far?p.far_gravity:p.gravity;
        if(p.slides) {
            s.settled=s.settled<=.1f?0.f:s.settled*.4f;
            g*=1-s.settled;
        }
        const Vec3 v=s.direction*(s.speed+a*t)+s.heading*p.push-Vec3(0,g*t,0);
        const float n=length(v);
        if(n>1e-6f)s.direction=v*(1/n);
        s.speed=std::clamp(n,p.minimum_speed,p.max_speed);s.time+=t;
        way+=s.direction*(s.speed*t);flown+=s.speed*t;
    }
    return way;
}
// What the original does in every frame a sliding bullet touches the map (native 0x424620): its heading becomes that along
// the surface plus slide_memory of the old one, and it slows down the more the sharper it turns.
void ProjectilePool::slide(Shot& s,Vec3 normal,int frames) {
    for(int i=0;i<frames;++i) {
        const Vec3 along=s.direction-normal*dot(s.direction,normal);const float n=length(along);
        if(n<1e-4f)return;
        const Vec3 now=along*(1/n)+s.direction*s.spec.slide_memory,old=s.direction;
        s.direction=now*(1/length(now));
        s.speed*=(dot(s.direction,old)*.5f+.5f)*.97f;
        if(s.direction.y*s.speed<=.5f)s.settled=1;
    }
}
// Turns the heading toward the target by at most homing degrees per second (Bullet.homingAngle). Once nearer to it than
// homing_stop the bullet flies straight on for good (native 0x425180, 0x4254F0).
void ProjectilePool::steer(Shot& s,Vec3 at,float h) {
    const Vec3 to=s.home-at;const float distance=length(to);
    if(distance<s.spec.homing_stop){s.spec.homing=0;s.homing=false;return;}
    if(!(distance>.001f))return;
    const Vec3 want=to*(1.f/distance);
    const float cosine=std::clamp(dot(s.direction,want),-1.f,1.f),angle=std::acos(cosine);
    const float limit=s.spec.homing*kDegree*h;
    if(angle<=limit){s.direction=want;return;}
    // Rotate in the plane of both headings; a target straight behind has no plane and is not chased.
    const Vec3 side=want-s.direction*cosine;const float n=length(side);
    if(!(n>1e-4f))return;
    s.direction=s.direction*std::cos(limit)+side*(std::sin(limit)/n);
}
void ProjectilePool::detonate(Shot& s,CombatWorld& cw) {
    s.carrier_swing=s.swing;
    if(!(s.spec.shared && s.spec.blast_shares) && !ownSwing(s,cw))return;
    s.detonated=true;s.time=0;s.previous=s.position;
    s.hit_delivered=false;s.contacts_complete=true;++detonations_;
    const auto dropped=cw.dropped();
    sweep(s,cw,s.position,s.radius());
    s.contacts_complete=dropped==cw.dropped();
    settle(s,cw);
}
// What stays on the ground finds its floor, and the oldest makes room for it.
void ProjectilePool::settle(Shot& s,CombatWorld& cw) {
    if(!s.pool())return;
    // It is drawn along the floor below it: the lair of the witch who spits them is a slope.
    CollisionHit floor;
    const bool found=collision_ && collision_->raycast(s.position,Vec3(0,-1,0),3,map_filter_,&floor) && floor.normal.y>.5f;
    s.ground=found?floor.point:s.position;s.slope=found?floor.normal:Vec3(0,1,0);
    unsigned lying=0;Shot* oldest=nullptr;
    for(auto& o:shots_)if(o.pool()) {
        ++lying;
        if(&o!=&s && (!oldest || o.time>oldest->time))oldest=&o;
    }
    if(lying>kLying)end(*oldest,cw);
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
        CollisionHit wall;const bool blocked=travel>1e-6f && collision.raycast(s.position,delta*(1.0f/travel),travel,map_filter_,&wall);
        const float fraction=blocked?std::clamp(wall.distance/travel,0.0f,1.0f):1.0f;
        const Vec3 next=s.position+delta*fraction;
        const uint32_t before_dropped=cw.dropped();
        const uint32_t hits=sweep(s,cw,next,s.spec.radius);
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
            else end(s,cw);
        } else left=0;
    }
}
void ProjectilePool::nextLink(Shot& s,const CollisionHit* wall) {
    const auto& l=*s.spec.chain;
    if(!s.link)s.trail=s.position;
    // The child starts where its parent ended (EmittePosType 2), on the chain heading,
    // pitched by its own shootAngleXZ; a map impact lifts it by the child's hit radius.
    if(wall && ds::isFinite(wall->normal))s.position+=wall->normal*l.radius;
    const float pitch=l.elevation*kDegree;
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
    i.atk_param=s.spec.impact_attack?s.spec.impact_attack:s.spec.source_attack?s.spec.source_attack:s.spec.blast_attack;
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
int ProjectilePool::slotOf(const HitEvent& hit)const {
    const unsigned slot=unsigned(hit.tag)&((1u<<kPhaseShift)-1);
    if(hit.tag<0 || slot>=kCapacity)return -1;
    const Shot& s=shots_[slot];
    return hit.swing>=0 && hit.attacker==s.attacker && (hit.swing==s.swing || hit.swing==s.carrier_swing)?int(slot):-1;
}
uint32_t ProjectilePool::filterHits(HitEvent* hits,uint32_t count) {
    if(!count)return 0;
    if(!hits || count>kHitBatchCapacity){++invalid_hit_batches_;return 0;}
    int winners[kCapacity];float best[kCapacity];
    std::fill(winners,winners+kCapacity,-1);
    for(uint32_t i=0;i<count;++i) {
        const auto& hit=hits[i];const int slot=slotOf(hit);
        if(slot<0)continue;
        const auto& shot=shots_[slot];
        if(shot.chained || shot.spec.penetrate || shot.detonated || shot.hit_delivered || !shot.contacts_complete)continue;
        const Vec3 delta=shot.contact_to-shot.contact_from,offset=hit.point-shot.contact_from;
        const float score=dot(delta,delta)>1e-12f ? dot(offset,delta) : dot(offset,offset);
        if(!finite(hit.point) || !std::isfinite(score))continue;
        int& winner=winners[slot];
        // Stable entity-slot tie break only when the reported contact positions
        // are identical along travel. Native simultaneous-contact priority is unknown.
        if(winner<0 || score<best[slot] || (score==best[slot] && hit.target<hits[winner].target)){best[slot]=score;winner=int(i);}
    }
    uint32_t written=0;
    for(uint32_t i=0;i<count;++i) {
        const int slot=slotOf(hits[i]),target=hits[i].target;
        bool keep=hits[i].tag<0; // a blade's; the contact of a bullet that is gone is void
        if(slot>=0) {
            auto& shot=shots_[slot];
            const bool known=target>=0 && uint32_t(target)<CombatWorld::kMaxCombatants;
            if(phaseOf(hits[i])!=kFlight) {
                // Conservative port policy: an expanding blast cannot hurt through a wall.
                // CombatWorld's per-swing target bitmap prevents repeat damage.
                const Vec3 ray=hits[i].point-shot.position,from=shot.position+Vec3(0,shot.pool() || shot.spec.placed?kOverGround:0,0);const float distance=length(ray);
                CollisionHit wall;
                const bool fresh=known && !(shot.blast_delivered[target>>6]&(uint64_t(1)<<(target&63)));
                keep=fresh && shot.contacts_complete && finite(hits[i].point) && collision_ && collision_->valid() &&
                    (distance<.001f || !collision_->raycast(from,ray*(1/distance),distance,map_filter_,&wall) ||
                     wall.distance>=distance-.01f);
                if(keep)shot.blast_delivered[target>>6]|=uint64_t(1)<<(target&63);
                else if(fresh && shot.contacts_complete){++occluded_blast_;shot.hidden=shot.pool() && !(shot.spec.shared && shot.spec.blast_shares);}
            } else if(shot.detonated) {
                // The flight's own blow lands beside the blast; one target of a bullet that does not pass bodies.
                keep=shot.spec.own_attacks && shot.spec.source_attack && known && (shot.spec.penetrate || !shot.hit_delivered);
                shot.hit_delivered|=keep;
            } else if(shot.chained || shot.spec.penetrate)keep=true; // CombatWorld admits each target once per hit list
            else {
                keep=winners[slot]==int(i);
                shot.hit_delivered|=keep;
            }
        }
        if(keep)hits[written++]=hits[i];else ++suppressed_contacts_;
    }
    return written;
}
bool ProjectilePool::liveOwner(const CombatWorld& cw,const HitEvent& hit)const {
    const auto* shot=shotOf(hit);
    return !shot || cw.enabled(shot->attacker);
}
void ProjectilePool::reset(CombatWorld& cw) {
    for(auto& s:shots_){cw.endSwing(s.swing);s=Shot{};}
    for(auto& s:streams_){cw.endSwing(s.swing);s=Stream{};}
    collision_=nullptr;impact_first_=impact_count_=0;
}
const ProjectilePool::Shot* ProjectilePool::shotForSwing(int swing)const {
    if(swing<0)return nullptr;
    for(const auto& s:shots_)if(s.swing==swing || (s.spec.own_attacks && s.carrier_swing==swing))return &s;
    return nullptr;
}
const ProjectilePool::Shot* ProjectilePool::newestLure(bool decoy)const {
    const Shot* best=nullptr;
    for(const auto& s:shots_)if(s.active && s.luring && s.spec.decoy==decoy && (!best || s.time<best->time))best=&s;
    return best;
}
unsigned ProjectilePool::activeCount()const{unsigned n=0;for(const auto& s:shots_)n+=s.active;return n;}
} // namespace ds::gameplay
