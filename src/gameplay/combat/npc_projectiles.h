#pragma once
#include "projectiles.h"
#include "enemy_bullet_tables.h"
#include "engine/anim/character.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "gameplay/progression/map_encounters.h"
#include <cstring>
#include <algorithm>

namespace ds::gameplay {
struct NpcProjectileEvent {
    float time=0,end=0;
    int dummy=-1,ahead=-1; // DMY1: the muzzle, and the point a metre along its forward where the model has one (dsf::kDummyAhead)
    uint32_t judge=0,bullet=0,attack=0;
};
// DSA ATK1/DMY1 and TAE2 remain authoritative; unknown projectile bindings fail closed.
inline bool npcProjectileEvent(const CharacterData& c,const dsf::TaeEvent& e,NpcProjectileEvent* out) {
    if(e.type!=2 || e.param_size<12)return false;
    int32_t dummy=0,judge=0;
    std::memcpy(&dummy,e.params,4);std::memcpy(&judge,e.params+8,4);
    const auto* behavior=findAttack(c,uint32_t(judge));
    if(!behavior || behavior->ref_type!=dsf::kAttackRefBullet)return false;
    uint32_t attack=0;
    if(const auto* shot=map_encounter::shot(behavior->ref_id))attack=shot->attack;
    else if(map_encounter::active())return false;
    else if(behavior->ref_id==25000 && judge==300)attack=25000;
    else if(behavior->ref_id==burg_encounter::kCrossbow.bullet && judge==int32_t(burg_encounter::kCrossbow.judge))
        attack=burg_encounter::kCrossbow.attack;
    else if(behavior->ref_id==burg_encounter::kFirebomb.bullet && judge==int32_t(burg_encounter::kFirebomb.judge))
        attack=burg_encounter::kFirebomb.attack;
    if(!attack)return false;
    int muzzle=-1,ahead=-1;
    for(uint32_t d=0;d<c.dummy_count;++d) {
        if(muzzle<0 && c.dummies[d].ref_id==dummy)muzzle=int(d);
        else if(ahead<0 && c.dummies[d].ref_id==(dummy|dsf::kDummyAhead))ahead=int(d);
    }
    if(muzzle<0)return false;
    *out={e.start,e.end,muzzle,ahead,uint32_t(judge),behavior->ref_id,attack};
    return true;
}
// The first one of a clip.
inline bool npcProjectileWindow(const CharacterData& c,int clip,NpcProjectileEvent* out) {
    if(!out || clip<0 || uint32_t(clip)>=c.anim_count)return false;
    const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(clip));
    for(uint32_t i=0;events && i<c.anims[clip].event_count;++i)if(npcProjectileEvent(c,events[i],out))return true;
    return false;
}
// The next event of a clip, from `cursor` on, whose bullet leaves between the clip times `from` (exclusive) and `now`:
// every one of a moment. A stream that began before `from` and still flows comes with `flows` set.
inline bool nextNpcProjectile(const CharacterData& c,int clip,float from,float now,uint32_t* cursor,NpcProjectileEvent* out,bool* flows) {
    if(clip<0 || uint32_t(clip)>=c.anim_count)return false;
    const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(clip));
    while(events && *cursor<c.anims[clip].event_count) {
        const dsf::TaeEvent& e=events[(*cursor)++];
        *flows=e.start<=from;
        if(e.start>now || (*flows && e.end<=now) || !npcProjectileEvent(c,e,out))continue;
        const auto* row=enemy_bullet::find(out->bullet);
        if(!*flows || (row && row->interval>0))return true;
    }
    return false;
}
inline ProjectileSpec npcProjectileSpec(uint32_t bullet) {
    using namespace player_source;
    if(const auto* b=map_encounter::shot(bullet)) {
        ProjectileSpec s{b->speed,b->acceleration,b->max_speed,b->gravity,b->range,b->far_acceleration,b->far_gravity,
                         b->lifetime,b->radius,0,b->bullet};
        s.source_attack=b->attack;s.hit_bullet=b->child;
        s.blast_radius=b->blast_radius;s.blast_max_radius=b->blast_max_radius;
        s.blast_spread=b->blast_spread;s.blast_lifetime=b->blast_lifetime;
        s.native_motion=true;s.pitch=b->launch_pitch;s.homing=b->homing;
        if(const auto* row=enemy_bullet::find(bullet)) {
            s.minimum_speed=row->min_speed;s.accel_delay=row->accel_delay;
            s.count=row->count;s.shared=row->shared;
            s.yaw=row->yaw;s.yaw_step=row->yaw_step;s.pitch_step=row->pitch_step;
            s.homing_begin=row->homing_begin;s.homing_stop=row->homing_stop;s.homing_offset=row->homing_offset;
            s.radius=row->radius;s.radius_max=row->radius_max;s.radius_spread=row->spread;
            s.penetrate=row->penetrate;s.through_map=row->through_map;s.interval=row->interval;
            s.hit_record=row->record;s.look=row->element;s.colour=row->colour;
            s.slides=row->slides;s.slide_memory=row->slide_memory;s.push=row->push;
            if(s.hit_bullet) {
                // The encounter record of a bullet that harms nobody by itself names its child's attack.
                s.own_attacks=row->attack || row->child_attack;
                if(s.own_attacks){s.source_attack=row->attack;s.blast_attack=row->child_attack;}
                s.blast_shares=row->child_shares;s.blast_record=row->child_record;s.blast_on_expiry=row->child_on_expiry;
                if(row->reach>0) { // a fan all round: the blow runs along the ground as wide as its bullets come
                    s.blast_max_radius=row->reach;s.blast_spread=row->reach_time;s.blast_lifetime=row->reach_time+1.f/60;
                }
                s.linger_attack=row->linger_attack;s.linger_bullet=row->linger;
                s.linger_radius=row->linger_radius;s.linger_life=row->linger_life;s.linger_record=row->linger_record;
            }
        }
        s.max_speed=std::max(s.max_speed,s.minimum_speed);
        return s;
    }
    if(bullet==25000) {
        ProjectileSpec s{kArrowSpeed,kArrowAcceleration,kArrowMaxSpeed,kArrowGravity,kArrowRange,
            kArrowFarAcceleration,kArrowFarGravity,kArrowLifetime,kArrowRadius,
            float(kArrowAttackPhysical)*(20.0f/190.0f),25000};
        s.source_attack=25000;return s;
    }
    if(bullet==burg_encounter::kFirebomb.bullet) {
        const auto& b=burg_encounter::kFirebomb;
        ProjectileSpec s{b.speed,b.acceleration,b.max_speed,b.gravity,b.range,b.far_acceleration,b.far_gravity,b.lifetime,b.radius,0,b.bullet};
        s.source_attack=b.attack;s.hit_bullet=b.child;s.look=2;   // AtkParam_Npc 25400 is all fire
        s.blast_radius=b.blast_radius;s.blast_max_radius=b.blast_max_radius;
        s.blast_spread=b.blast_spread;s.blast_lifetime=b.blast_lifetime;
        return s;
    }
    if(bullet==burg_encounter::kCrossbow.bullet) {
        const auto& b=burg_encounter::kCrossbow;
        ProjectileSpec s{b.speed,b.acceleration,b.max_speed,b.gravity,b.range,b.far_acceleration,b.far_gravity,
                         b.lifetime,b.radius,0,b.bullet};
        s.source_attack=b.attack;return s;
    }
    return {}; // invalid speed rejects unsupported bullets
}
// Which way a bullet leaves: `along` is the direction of its muzzle, or of the character when the model does not know it.
// How far the original turns a muzzle to a target beside its limit (Bullet.lockShootLimitAng) is in a protected function;
// here it turns all the way, but one without a limit does not turn at all.
inline Vec3 npcProjectileAim(Vec3 target_delta,uint32_t bullet,Vec3 along) {
    if(map_encounter::shot(bullet)) {
        const auto* row=enemy_bullet::find(bullet);
        return row && !row->aimed?along:target_delta;
    }
    if(bullet!=burg_encounter::kFirebomb.bullet)return target_delta;
    // Port launch policy: target at release, source pitch offset.
    const float horizontal=std::sqrt(target_delta.x*target_delta.x+target_delta.z*target_delta.z);
    if(horizontal<.001f)return target_delta;
    const float pitch=std::clamp(std::atan2(target_delta.y,horizontal)+burg_encounter::kFirebomb.launch_angle*(3.14159265359f/180.f),-1.48f,1.48f);
    return {target_delta.x/horizontal*std::cos(pitch),std::sin(pitch),target_delta.z/horizontal*std::cos(pitch)};
}
} // namespace ds::gameplay
