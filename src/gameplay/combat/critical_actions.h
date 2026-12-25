#pragma once
#include "critical_source_tables.h"
#include "../progression/equipment_upgrade.h"
#include "../../engine/anim/character.h"
#include "../../engine/combat/combat_world.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ds::gameplay {
inline bool criticalFinite(float value) {
    uint32_t bits;std::memcpy(&bits,&value,sizeof(bits));return (bits&0x7f800000u)!=0x7f800000u;
}
inline bool criticalFinite(const Vec3& v) {return criticalFinite(v.x)&&criticalFinite(v.y)&&criticalFinite(v.z);}
inline const critical_source::Throw* backstabSource(uint32_t model) {
    for(const auto& row:critical_source::kBackstabs)if(row.model==model)return &row;
    return nullptr;
}
inline const critical_source::Motion* backstabMotion(uint32_t weapon) {
    for(const auto& row:critical_source::kMotions)if(row.weapon==weaponBase(weapon))return &row;
    return nullptr;
}
inline const critical_source::Throw* riposteSource(uint32_t model) {
    for(const auto& row:critical_source::kRipostes)if(row.model==model)return &row;
    return nullptr;
}
inline const critical_source::Motion* riposteMotion(uint32_t weapon) {
    for(const auto& row:critical_source::kRiposteMotions)if(row.weapon==weaponBase(weapon))return &row;
    return nullptr;
}
// Hit 1 of a two-hit backstab/riposte (TAE304 judge 501/511; its row follows hit 0 in the same
// array, task 10b), or nullptr for a single-hit critical.
inline const critical_source::Motion* criticalSecondHit(const critical_source::Motion* first) {
    if(!first)return nullptr;
    for(const auto& row:critical_source::kMotions)
        if(row.weapon==first->weapon && row.clip==first->clip && row.hit==1)return &row;
    for(const auto& row:critical_source::kRiposteMotions)
        if(row.weapon==first->weapon && row.clip==first->clip && row.hit==1)return &row;
    return nullptr;
}
enum class CriticalAdmission : uint8_t {Accepted,Unsupported,Unavailable,Distance,Height,Facing,Direction,Collision,Resource};
// Yaws are CharacterWorld/render yaws (+Z forward), including the player's
// existing +pi render adjustment. No controller or source coordinate is rewritten.
inline CriticalAdmission backstabAdmission(const critical_source::Throw* source,const Vec3& attacker,
        float attacker_yaw,const Vec3& victim,float victim_yaw,bool available) {
    if(!source)return CriticalAdmission::Unsupported;
    if(!available || !criticalFinite(attacker) || !criticalFinite(victim) ||
       !criticalFinite(attacker_yaw) || !criticalFinite(victim_yaw))return CriticalAdmission::Unavailable;
    const Vec3 d=victim-attacker;
    if(d.y>source->above || d.y< -source->below)return CriticalAdmission::Height;
    if(dot(d,d)>source->distance*source->distance || d.x*d.x+d.z*d.z<=0)return CriticalAdmission::Distance;
    constexpr float degrees=180.0f/3.14159265358979323846f;
    const float facing=std::fabs(std::remainder(attacker_yaw-victim_yaw,6.2831853071795864769f))*degrees;
    if(facing<source->min_angle || facing>source->max_angle)return CriticalAdmission::Facing;
    const float direction=std::fabs(std::remainder(std::atan2(d.x,d.z)-attacker_yaw,6.2831853071795864769f))*degrees;
    return direction>source->target_angle?CriticalAdmission::Direction:CriticalAdmission::Accepted;
}
inline bool criticalFlagCrossed(const CharacterData& data,int anim,uint32_t flag,float from,float to) {
    if(anim<0 || uint32_t(anim)>=data.anim_count || !characterHasEvents(data) || to<from)return false;
    const auto& clip=data.anims[anim];
    const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(anim));
    if(clip.event_count && !events)return false;
    for(uint32_t k=0;k<clip.event_count;++k) {
        const auto& e=events[k];uint32_t actual=0;
        if(e.type!=0 || e.param_size<4)continue;
        std::memcpy(&actual,e.params,4);
        if(actual==flag && to>=e.start && from<e.end)return true;
    }
    return false;
}
// What the clip lets happen to its character at `time`, by the SpEffects it holds then (TAE 66, 67; native 0x3AD3F0).
enum class ThrowState : uint8_t { Backstab, Riposte, None };
inline ThrowState throwState(const CharacterData& data,int anim,float time) {
    ThrowState out=ThrowState::Backstab;
    if(anim<0 || uint32_t(anim)>=data.anim_count)return out;
    const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(anim));
    for(uint32_t k=0;events && k<data.anims[anim].event_count;++k) {
        const auto& e=events[k];uint32_t id=0;
        if((e.type!=66 && e.type!=67 && e.type!=401) || e.param_size<4 || time<e.start || time>=e.end)continue;
        std::memcpy(&id,e.params,4);
        for(const uint32_t effect:critical_source::kNoThrowEffects)if(id==effect)return ThrowState::None;
        if(id==critical_source::kWeakEffect)out=ThrowState::Riposte;
    }
    return out;
}
// One transaction clock, advanced only by accepted simulation time. Actor handles,
// transforms and resources remain with the existing runtime owners.
struct CriticalTimeline {
    float time=0,previous=0,attacker_end=0,victim_end=0;
    bool hit=false;
    bool second_hit=false;   // hit 1 of a two-hit critical submitted (only after hit 0)
    bool valid() const {return criticalFinite(attacker_end)&&criticalFinite(victim_end)&&attacker_end>0&&victim_end>0;}
    bool advance(float dt) {
        if(!valid() || !criticalFinite(dt) || dt<0 || dt>.1f)return false;
        previous=time;time=std::min(time+dt,std::max(attacker_end,victim_end));return true;
    }
    bool contactDue(const critical_source::Motion& source) const {
        return !hit && time>=source.hit_start && previous<source.hit_end;
    }
    bool secondContactDue(const critical_source::Motion& second) const {
        return hit && !second_hit && time>=second.hit_start && previous<second.hit_end;
    }
    bool complete()const{return time>=std::max(attacker_end,victim_end);}
};
} // namespace ds::gameplay
