#pragma once
#include "projectiles.h"
#include "engine/anim/character.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include <cstring>
#include <algorithm>

namespace ds::gameplay {
struct NpcProjectileEvent {
    float time=0;
    int dummy=-1;
    uint32_t judge=0,bullet=0,attack=0;
};
// DSA ATK1/DMY1 and TAE2 remain authoritative; unknown projectile bindings fail closed.
inline bool npcProjectileWindow(const CharacterData& c,int clip,NpcProjectileEvent* out) {
    if(!out || clip<0 || uint32_t(clip)>=c.anim_count)return false;
    const auto& a=c.anims[clip];
    const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(clip));
    for(uint32_t i=0;events && i<a.event_count;++i) {
        const auto& e=events[i];
        if(e.type!=2 || e.param_size<12)continue;
        int32_t dummy=0,judge=0;
        std::memcpy(&dummy,e.params,4);std::memcpy(&judge,e.params+8,4);
        const auto* behavior=findAttack(c,uint32_t(judge));
        if(!behavior || behavior->ref_type!=dsf::kAttackRefBullet)continue;
        uint32_t attack=0;
        if(behavior->ref_id==25000 && judge==300)attack=25000;
        else if(behavior->ref_id==burg_encounter::kCrossbow.bullet && judge==int32_t(burg_encounter::kCrossbow.judge))
            attack=burg_encounter::kCrossbow.attack;
        else if(behavior->ref_id==burg_encounter::kFirebomb.bullet && judge==int32_t(burg_encounter::kFirebomb.judge))
            attack=burg_encounter::kFirebomb.attack;
        if(!attack)continue;
        for(uint32_t d=0;d<c.dummy_count;++d)if(c.dummies[d].ref_id==dummy) {
            *out={e.start,int(d),uint32_t(judge),behavior->ref_id,attack};return true;
        }
    }
    return false;
}
inline ProjectileSpec npcProjectileSpec(uint32_t bullet) {
    using namespace player_source;
    if(bullet==25000) {
        ProjectileSpec s{kArrowSpeed,kArrowAcceleration,kArrowMaxSpeed,kArrowGravity,kArrowRange,
            kArrowFarAcceleration,kArrowFarGravity,kArrowLifetime,kArrowRadius,
            float(kArrowAttackPhysical)*(20.0f/190.0f),25000};
        s.source_attack=25000;return s;
    }
    if(bullet==burg_encounter::kFirebomb.bullet) {
        const auto& b=burg_encounter::kFirebomb;
        ProjectileSpec s{b.speed,b.acceleration,b.max_speed,b.gravity,b.range,b.far_acceleration,b.far_gravity,b.lifetime,b.radius,0,b.bullet};
        s.source_attack=b.attack;s.hit_bullet=b.child;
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
inline Vec3 npcProjectileAim(Vec3 target_delta,uint32_t bullet) {
    if(bullet!=burg_encounter::kFirebomb.bullet)return target_delta;
    // Port launch policy: target at release, source pitch offset; native homing is not reproduced.
    const float horizontal=std::sqrt(target_delta.x*target_delta.x+target_delta.z*target_delta.z);
    if(horizontal<.001f)return target_delta;
    const float pitch=std::clamp(std::atan2(target_delta.y,horizontal)+burg_encounter::kFirebomb.launch_angle*(3.14159265359f/180.f),-1.48f,1.48f);
    return {target_delta.x/horizontal*std::cos(pitch),std::sin(pitch),target_delta.z/horizontal*std::cos(pitch)};
}
} // namespace ds::gameplay
