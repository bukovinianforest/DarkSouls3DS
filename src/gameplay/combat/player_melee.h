#pragma once
#include "../../engine/anim/character.h"
#include "../../engine/combat/combat_world.h"
#include "../../engine/combat/character_volumes.h"
#include "../../engine/core/finite.h"
#include "../props/breakable_system.h"
#include <cmath>
#include <algorithm>
#include <cstring>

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
// A bone's bind (model-space) matrix: the inverse of its DSA inv_bind (3x4 affine, row-major).
inline bool bindWorld(const dsf::CharBone& bone,Mat34* out) {
    if(!out)return false;
    const float (*m)[4]=reinterpret_cast<const float(*)[4]>(bone.inv_bind);
    const float c00=m[1][1]*m[2][2]-m[1][2]*m[2][1],c01=m[1][2]*m[2][0]-m[1][0]*m[2][2],c02=m[1][0]*m[2][1]-m[1][1]*m[2][0];
    const float det=m[0][0]*c00+m[0][1]*c01+m[0][2]*c02;
    if(!ds::isFinite(det) || std::fabs(det)<1e-12f)return false;
    const float k=1.f/det;
    Mat34 r{};
    r.m[0][0]=c00*k;r.m[0][1]=(m[0][2]*m[2][1]-m[0][1]*m[2][2])*k;r.m[0][2]=(m[0][1]*m[1][2]-m[0][2]*m[1][1])*k;
    r.m[1][0]=c01*k;r.m[1][1]=(m[0][0]*m[2][2]-m[0][2]*m[2][0])*k;r.m[1][2]=(m[0][2]*m[1][0]-m[0][0]*m[1][2])*k;
    r.m[2][0]=c02*k;r.m[2][1]=(m[0][1]*m[2][0]-m[0][0]*m[2][1])*k;r.m[2][2]=(m[0][0]*m[1][1]-m[0][1]*m[1][0])*k;
    for(int i=0;i<3;++i)r.m[i][3]=-(r.m[i][0]*m[0][3]+r.m[i][1]*m[1][3]+r.m[i][2]*m[2][3]);
    for(const auto& row:r.m)for(float v:row)if(!ds::isFinite(v))return false;
    *out=r;return true;
}
// The left-hand attack's damaging interval: TAE307 InvokePCBehavior type 2 (the left weapon; judge
// 400 on the generated row) in a 5000/5002/5003 clip (KB gameplay_semantics 60), where a right-hand
// clip carries TAE1.
inline bool leftHandAttackEvent(const dsf::TaeEvent& e) {
    if(e.type!=307 || e.param_size<12)return false;
    int32_t q[2];std::memcpy(q,e.params,sizeof(q));
    return q[0]==0 && q[1]==2;
}
inline bool leftAttackWindow(const CharacterData& c,int anim,float* w0,float* w1) {
    if(anim<0 || uint32_t(anim)>=c.anim_count || !w0 || !w1)return false;
    const auto& a=c.anims[anim];bool found=false;
    const dsf::TaeEvent* evs=characterClipEvents(c,uint32_t(anim));
    if(a.event_count && !evs)return false;
    for(uint32_t k=0;k<a.event_count;++k) {
        const auto& e=evs[k];
        if(!leftHandAttackEvent(e))continue;
        *w0=found && *w0<e.start?*w0:e.start;*w1=found && *w1>e.end?*w1:e.end;found=true;
    }
    return found;
}
// A right-hand weapon held in the left hand. Its mesh and HITV are baked in bind-pose model space on
// R_Weapon with the right-hand part frame Rz(pi); DS1 holds every left-slot part in Rx(pi)
// (DSAnimStudio NewChrAsm DS1 branch, KB gameplay_semantics 67, HYPOTHESIS; the converter's shield
// frame, dsconv/player.py held_part_rotations). frame = bind(L_Weapon) * diag(-1,1,-1) *
// inv_bind(R_Weapon): Rx(pi)*Rz(pi)^-1 = diag(-1,1,-1), unchanged by the converter's Z mirror. A point
// of the right-hand bind pose goes to skin[L_Weapon] * frame * p.
inline bool leftHandFrame(const CharacterData& c,Mat34* frame,int* left_bone,int* right_bone) {
    int l=-1,r=-1;
    for(uint32_t i=0;c.bones && i<c.bone_count;++i) {
        if(!std::strcmp(c.bones[i].name,"L_Weapon"))l=int(i);
        else if(!std::strcmp(c.bones[i].name,"R_Weapon"))r=int(i);
    }
    Mat34 bind_l{};
    if(l<0 || r<0 || !frame || !bindWorld(c.bones[l],&bind_l))return false;
    Mat34 flip{},inv_r{};flip.m[0][0]=-1;flip.m[1][1]=1;flip.m[2][2]=-1;
    std::memcpy(inv_r.m,c.bones[r].inv_bind,sizeof(inv_r.m));
    *frame=mul34(bind_l,mul34(flip,inv_r));
    if(left_bone)*left_bone=l;
    if(right_bone)*right_bone=r;
    return true;
}
// TAE1 AttackBehavior (AttackType, AttackIndex, BehaviorJudgeID): the judge selects the
// BehaviorParam_PC row, so it names the kPlayerMotions hit an event belongs to.
inline bool attackBehaviorJudge(const dsf::TaeEvent& e,int32_t* judge) {
    if(e.type!=1 || e.param_size<12 || !judge)return false;
    std::memcpy(judge,e.params+8,sizeof(*judge));
    return true;
}
// The union of a clip's TAE1 intervals with one judge (*other: whether a TAE1 event of another judge
// exists). False if none has it.
inline bool judgeAttackWindow(const CharacterData& c,int anim,int32_t judge,float* w0,float* w1,bool* other=nullptr) {
    if(anim<0 || uint32_t(anim)>=c.anim_count || !w0 || !w1)return false;
    const auto& a=c.anims[anim];bool found=false;
    if(other)*other=false;
    const dsf::TaeEvent* evs=characterClipEvents(c,uint32_t(anim));
    if(a.event_count && !evs)return false;
    for(uint32_t k=0;k<a.event_count;++k) {
        const auto& e=evs[k];int32_t j=-1;
        if(!attackBehaviorJudge(e,&j))continue;
        if(j!=judge){if(other)*other=true;continue;}
        *w0=found && *w0<e.start?*w0:e.start;*w1=found && *w1>e.end?*w1:e.end;found=true;
    }
    return found;
}
// A clip with two attack behaviours (kPlayerMotions hit 0 and hit 1, task 10b) is swept one hit at a
// time: hit 0's TAE1 events on the attack's swing, then hit 1's on a fresh swing of the same channel
// (channel 0; the projectile pool owns 1-3), so each hit strikes a target at most once and a target
// struck by hit 0 can be struck by hit 1. A clip whose second behaviour has no row (an unshipped
// area hit) sweeps hit 0's judge only. Single-behaviour clips keep judge -1: every TAE1 event, as before.
struct PlayerHitSequence {
    int32_t judge=-1;          // TAE1 judge swept now (-1: every TAE1 event)
    int32_t second_judge=-1;   // hit 1's judge (-1: no second hit)
    float second_start=0;      // hit 1's first TAE1 start: the swing changes here
    int first_swing=-1;        // hit 0's swing once hit 1 began
    uint8_t hit=0;             // the hit being swept
    bool multi() const {return second_judge>=0;}
    bool secondDue(float time) const {return multi() && hit==0 && time>=second_start;}
    // Which hit a contact of `swing` belongs to (current: the attack's live swing); -1: neither.
    int hitOf(int swing,int current) const {
        if(swing<0)return -1;
        if(swing==current)return hit;
        return hit==1 && swing==first_swing?0:-1;
    }
};
inline PlayerMeleeSamples sweepPlayerMeleeFrame(CombatWorld& combat,int swing,const CharacterData& c,
        int animation,int blade,const PlayerMeleeFrame& from,const PlayerMeleeFrame& to,Mat34* model,Mat34* skin,
        BreakableSystem* breakables=nullptr,uint8_t atk_obj=0,const Mat34* left_frame=nullptr,int left_bone=-1,
        int32_t judge=-1) {
    // left_frame: the blade held in the left hand (leftHandFrame); skin[left_bone]*left_frame
    // replaces skin[v.bone] and the TAE307 type-2 intervals replace TAE1. Without it the right-hand
    // path and its arithmetic are untouched. judge >= 0: only the TAE1 events of that BehaviorJudgeID
    // (one hit of a two-behaviour clip, PlayerHitSequence); -1 keeps every TAE1 event.
    PlayerMeleeSamples result;
    auto finite=[](const PlayerMeleeFrame& p){return std::isfinite(p.feet.x)&&std::isfinite(p.feet.y)&&
        std::isfinite(p.feet.z)&&std::isfinite(p.yaw);};
    if(animation<0 || uint32_t(animation)>=c.anim_count || blade<0 || uint32_t(blade)>=c.hit_volume_count ||
       !model || !skin || !std::isfinite(from.time) || !std::isfinite(to.time) || from.time<0 || to.time<from.time ||
       to.time-from.time>0.1f || !finite(from) || !finite(to) || !combat.swingActive(swing))return result;
    const auto& a=c.anims[animation];const auto& v=c.hit_volumes[blade];
    const dsf::TaeEvent* evs=characterClipEvents(c,uint32_t(animation));
    if(v.bone>=c.bone_count || (a.event_count && !evs))return result;
    if(left_frame && (left_bone<0 || uint32_t(left_bone)>=c.bone_count))return result;
    Mat34 held{};const Mat34* bone_skin=left_frame?&held:&skin[v.bone];
    unsigned tracked=0;
    for(unsigned k=0;k<a.event_count;++k) {
        const auto& e=evs[k];
        if(left_frame ? !leftHandAttackEvent(e) : e.type!=1)continue;
        if(judge>=0 && !left_frame) {int32_t j=-1;if(!attackBehaviorJudge(e,&j) || j!=judge)continue;}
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
            if(left_frame)held=mul34(skin[left_bone],*left_frame);
            const float u=to.time>from.time?(time-from.time)/(to.time-from.time):1;
            const Vec3 feet=from.feet+(to.feet-from.feet)*u;
            const float yaw=from.yaw+std::remainder(to.yaw-from.yaw,6.2831853f)*u+3.14159265f;
            const float cy=std::cos(yaw),sy=std::sin(yaw);
            auto place=[&](const float* p) {
                const auto& m=bone_skin->m;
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
