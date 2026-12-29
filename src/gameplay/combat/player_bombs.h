#pragma once
#include "projectiles.h"
#include "equipment_combat.h"
#include "../character/bomb_source_tables.h"
#include "../progression/ailment_source_tables.h"
namespace ds::gameplay {
inline ProjectileSpec playerBombSpec(const bomb_source::Item& b) {
    ProjectileSpec s;
    s.speed=b.speed;s.minimum_speed=b.minimum;s.max_speed=b.maximum;s.range=b.range;
    s.far_acceleration=b.acceleration;s.far_gravity=b.gravity;s.lifetime=b.lifetime;s.radius=b.radius;
    s.source_bullet=b.bullet;s.hit_bullet=b.child;s.source_attack=b.attack;
    s.blast_radius=b.blast;s.blast_max_radius=b.blast_max;s.blast_spread=b.spread;s.blast_lifetime=b.life;
    s.acceleration=b.near_acceleration;s.gravity=b.near_gravity;
    s.source_physical=s.damage=b.physical;s.attribute=b.attribute;
    s.homing=b.homing;s.homing_begin=b.homing_begin;s.homing_stop=b.homing_stop;
    s.source_fire=b.fire;s.source_poise=b.poise;s.stamina_damage=b.stamina;s.damage_level=b.level;s.unblockable=b.unblockable;
    s.lure=b.lure;
    if(!b.attack && !b.lure && b.child && b.blast>0)if(const auto* row=ailment_source::ofBullet(b.child))s.status=row->id; // Bullet child's SpEffect
    if(b.goods==bomb_source::kTalisman){s.status=bomb_source::kTalismanDry;s.colour=0xd8d4c0;}  // the pale colour is the port's
    return s;
}
inline float playerBombDamage(float fire,uint32_t entity) {
    const auto* n=sourceNpcVariant(entity);
    return n?damageAfterDefense(fire,n->defense[5])*elementTaken(entity,1):0; // no invented defense for unbound targets
}
// A bomb: its only damage is fire, against the target's fire defense (defense[5]).
inline bool playerElementalShot(const ProjectileSpec& s) { return s.source_fire>0; }
inline float playerShotDamage(const ProjectileSpec& s,uint32_t entity) { return playerBombDamage(s.source_fire,entity); }
inline Vec3 playerBombAim(Vec3 delta,float pitch) {
    // Same bounded ballistic aiming policy as existing NPC bombs; original Bullet pitch.
    const float h=std::sqrt(delta.x*delta.x+delta.z*delta.z);
    if(h<.001f)return delta;
    const float a=std::clamp(std::atan2(delta.y,h)+pitch*(3.14159265359f/180.f),-1.48f,1.48f);
    return {delta.x/h*std::cos(a),std::sin(a),delta.z/h*std::cos(a)};
}
}
