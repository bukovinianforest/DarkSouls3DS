#pragma once
#include "../../engine/anim/character.h"
#include "../../engine/combat/combat_world.h"
#include "../../engine/combat/character_volumes.h"
#include "../../engine/core/finite.h"
#include "../props/breakable_system.h"
#include <cmath>
#include <algorithm>

namespace ds::gameplay {
// Samples ORIGINAL poses only inside each TAE1 interval. Caller supplies its
// existing pose scratch, restored before rendering. No allocation, no extension
// of the active window across an inactive gap, one CombatWorld swing/dedup set.
// Root placement between two observed controller poses is a port interpolation.
struct PlayerMeleeFrame {
    float time=0;
    Vec3 feet;
    float yaw=0;
};
struct PlayerMeleeSamples {uint32_t hits=0,poses=0;float last_time=0;Vec3 last_a{},last_b{};float radius=0;};
inline PlayerMeleeSamples sweepPlayerMeleeFrame(CombatWorld& combat,int swing,const CharacterData& c,
        int animation,int blade,const PlayerMeleeFrame& from,const PlayerMeleeFrame& to,Mat34* model,Mat34* skin,
        BreakableSystem* breakables=nullptr,uint8_t atk_obj=0) {
    PlayerMeleeSamples result;
    auto finite=[](const PlayerMeleeFrame& p){return std::isfinite(p.feet.x)&&std::isfinite(p.feet.y)&&
        std::isfinite(p.feet.z)&&std::isfinite(p.yaw);};
    if(animation<0 || uint32_t(animation)>=c.anim_count || blade<0 || uint32_t(blade)>=c.hit_volume_count ||
       !model || !skin || !std::isfinite(from.time) || !std::isfinite(to.time) || from.time<0 || to.time<from.time ||
       to.time-from.time>0.1f || !finite(from) || !finite(to) || !combat.swingActive(swing))return result;
    const auto& a=c.anims[animation];const auto& v=c.hit_volumes[blade];
    if(v.bone>=c.bone_count || a.first_event>c.event_count || a.event_count>c.event_count-a.first_event)return result;
    unsigned tracked=0;
    for(unsigned k=0;k<a.event_count;++k) {
        const auto& e=c.events[a.first_event+k];
        if(e.type!=1)continue;
        if(++tracked>8)break; // same bounded event budget as TaeAttackDriver
        if(!(e.start<=to.time && e.end>from.time && e.end>e.start))continue;
        const float begin=std::fmax(from.time,e.start),end=std::fmin(to.time,e.end);
        const int steps=std::min(6,std::max(1,int(std::ceil((end-begin)*60))));
        Vec3 previous_a,previous_b;
        for(int step=0;step<=steps;++step) {
            float time=begin+(end-begin)*float(step)/steps;
            // TAE end is exclusive; don't sample a looping clip's next cycle.
            time=std::fmin(time,std::nextafter(e.end,e.start));
            evaluatePose(c,animation,time,model,skin);
            const float u=to.time>from.time?(time-from.time)/(to.time-from.time):1;
            const Vec3 feet=from.feet+(to.feet-from.feet)*u;
            const float yaw=from.yaw+std::remainder(to.yaw-from.yaw,6.2831853f)*u+3.14159265f;
            const float cy=std::cos(yaw),sy=std::sin(yaw);
            auto place=[&](const float* p) {
                const auto& m=skin[v.bone].m;
                const Vec3 q(m[0][0]*p[0]+m[0][1]*p[1]+m[0][2]*p[2]+m[0][3],
                             m[1][0]*p[0]+m[1][1]*p[1]+m[1][2]*p[2]+m[1][3],
                             m[2][0]*p[0]+m[2][1]*p[1]+m[2][2]*p[2]+m[2][3]);
                return feet+Vec3(cy*q.x+sy*q.z,q.y,-sy*q.x+cy*q.z);
            };
            const Vec3 low=place(v.a),high=place(v.b);
            result.hits+=combat.sweep(swing,step?previous_a:low,step?previous_b:high,low,high,v.radius);
            // The same blade capsule against breakable props (AtkParam atkObj of the attack; 0: none).
            if(breakables && atk_obj)
                breakables->sweepCapsule(step?previous_a:low,step?previous_b:high,low,high,v.radius,atk_obj,
                                         BreakSource::PlayerMelee);
            previous_a=low;previous_b=high;++result.poses;result.last_time=time;
            result.last_a=low;result.last_b=high;result.radius=v.radius;
        }
    }
    return result;
}
// TAE307 body kick uses a character dummy, not a weapon namespace. The source
// interval/dispatch is validated at admission; this samples that same interval
// through the existing pose and CombatWorld sweep/dedup owners.
inline PlayerMeleeSamples sweepPlayerBodyFrame(CombatWorld& combat,int swing,const CharacterData& c,
        int animation,int dummy,float radius,float start,float end,const PlayerMeleeFrame& from,
        const PlayerMeleeFrame& to,Mat34* model,Mat34* skin,BreakableSystem* breakables=nullptr,uint8_t atk_obj=0) {
    PlayerMeleeSamples result;
    if(animation<0 || uint32_t(animation)>=c.anim_count || dummy<0 || uint32_t(dummy)>=c.dummy_count ||
       !model || !skin || !combat.swingActive(swing) || !std::isfinite(radius) || radius<=0 ||
       !std::isfinite(from.time) || !std::isfinite(to.time) || from.time<0 || to.time<from.time ||
       to.time-from.time>.1f || !(end>start) || start>to.time || end<=from.time)return result;
    const float begin=std::fmax(start,from.time),finish=std::fmin(end,to.time);
    const int steps=std::max(1,std::min(6,int(std::ceil((finish-begin)*60))));Vec3 previous;
    for(int k=0;k<=steps;++k){const float time=std::fmin(begin+(finish-begin)*float(k)/steps,std::nextafter(end,start));
        const float u=to.time>from.time?(time-from.time)/(to.time-from.time):1;
        const Vec3 feet=from.feet+(to.feet-from.feet)*u;const float yaw=from.yaw+std::remainder(to.yaw-from.yaw,6.2831853f)*u+3.14159265f;
        if(!std::isfinite(feet.x)||!std::isfinite(feet.y)||!std::isfinite(feet.z)||!std::isfinite(yaw))return result;
        Mat34 world{};const float cy=std::cos(yaw),sy=std::sin(yaw);
        world.m[0][0]=cy;world.m[0][2]=sy;world.m[1][1]=1;world.m[2][0]=-sy;world.m[2][2]=cy;
        world.m[0][3]=feet.x;world.m[1][3]=feet.y;world.m[2][3]=feet.z;
        evaluatePose(c,animation,time,model,skin);Vec3 point;
        if(!dummyWorldPosition(c,unsigned(dummy),{nullptr,{},model},world,&point))continue;
        result.hits+=combat.sweep(swing,k?previous:point,k?previous:point,point,point,radius);
        // The same body sphere against breakable props (AtkParam atkObj of the kick; 0: none).
        if(breakables && atk_obj)
            breakables->sweepCapsule(k?previous:point,k?previous:point,point,point,radius,atk_obj,BreakSource::PlayerMelee);
        previous=point;++result.poses;result.last_time=time;result.last_a=result.last_b=point;result.radius=radius;
    }
    return result;
}
// A character dummy at one source time inside [from,to] (TAE2 bullet origin), with the
// pose and root interpolation of the samplers above. *facing is the controller yaw.
inline bool playerDummyAt(const CharacterData& c,int animation,int dummy,float time,const PlayerMeleeFrame& from,
        const PlayerMeleeFrame& to,Mat34* model,Mat34* skin,Vec3* point,float* facing) {
    if(animation<0 || uint32_t(animation)>=c.anim_count || dummy<0 || uint32_t(dummy)>=c.dummy_count ||
       !model || !skin || !point || !facing || !ds::isFinite(time) || !ds::isFinite(from.time) || !ds::isFinite(to.time) ||
       time<from.time || time>to.time || to.time-from.time>.1f)return false;
    const float u=to.time>from.time?(time-from.time)/(to.time-from.time):1;
    const Vec3 feet=from.feet+(to.feet-from.feet)*u;
    const float yaw=from.yaw+std::remainder(to.yaw-from.yaw,6.2831853f)*u;
    if(!ds::isFinite(feet) || !ds::isFinite(yaw))return false;
    Mat34 world{};const float cy=std::cos(yaw+3.14159265f),sy=std::sin(yaw+3.14159265f);
    world.m[0][0]=cy;world.m[0][2]=sy;world.m[1][1]=1;world.m[2][0]=-sy;world.m[2][2]=cy;
    world.m[0][3]=feet.x;world.m[1][3]=feet.y;world.m[2][3]=feet.z;
    evaluatePose(c,animation,time,model,skin);
    if(!dummyWorldPosition(c,unsigned(dummy),{nullptr,{},model},world,point))return false;
    *facing=yaw;
    return true;
}
} // namespace ds::gameplay
