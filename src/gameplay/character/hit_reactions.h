#pragma once
#include <cmath>
#include <cstdint>
#include <iterator>
#include "engine/math3d.h"
#include "gameplay/combat/impact_source_tables.h"

namespace ds::gameplay {
// How a character answers a blow: c0000.esd's reaction states (one per AtkParam dmgLevel), the side rule of the native
// query 0x37D220 and the slide 0x3287D0 / 0x37B700. docs/runtime/combat-reactions.md has the sources.

// Where a blow comes from, seen by the one it hits; the order of the game's clip variants.
enum class BlowSide : uint8_t { Left, Right, Front, Behind };
// `travel`: the way the blow goes (from the attacker to the victim). `yaw`: the victim's facing, forward = (-sin, -cos).
inline BlowSide blowSide(float yaw,const Vec3& travel) {
    const float length=std::sqrt(travel.x*travel.x+travel.z*travel.z);
    if(!(length>1e-4f))return BlowSide::Front;
    const float ahead=(-std::sin(yaw)*travel.x-std::cos(yaw)*travel.z)/length;
    const float right=(std::cos(yaw)*travel.x-std::sin(yaw)*travel.z)/length;
    constexpr float kDiagonal=.70710678f;
    if(ahead>=kDiagonal)return BlowSide::Behind;
    if(ahead<=-kDiagonal)return BlowSide::Front;
    return right>0?BlowSide::Left:BlowSide::Right;
}

// kSlides rows (KnockBackParam columns).
enum class Slide : uint8_t { Min, S, M, L, BlowS, BlowM, Strike, Uppercut, Push, Breath, HeadShot, GuardS, GuardL, GuardLL, GuardBreak, None };

struct Reaction {
    uint32_t clip=0;               // 0: the blow is felt without a reaction
    float turn=0;                  // what the victim turns by first, radians (to the left): see throwClip
    Slide slide=Slide::None;
};
// The clips that throw a character away have two side variants which are the front one turned by a quarter: the port keeps
// the front clip and turns the character itself.
inline Reaction throwClip(uint32_t base,BlowSide side,Slide slide) {
    constexpr float kQuarter=1.57079633f;
    return {base+(side==BlowSide::Behind?3u:2u),side==BlowSide::Left?kQuarter:side==BlowSide::Right?-kQuarter:0.f,slide};
}
// `level`: AtkParam dmgLevel 0..11. `variant`: any changing number; picks one of the three smallest flinches.
inline Reaction damageReaction(unsigned level,BlowSide side,unsigned variant) {
    const unsigned s=unsigned(side);
    switch(level) {
        case 1:return {2000+s,0,Slide::S};
        case 2:return {2004+s,0,Slide::M};
        case 3:return {2010+s,0,Slide::L};
        case 4:case 10:return throwClip(2014,side,Slide::BlowM);
        case 5:return throwClip(2050,side,Slide::Push);
        case 6:return {2040,0,Slide::Strike};
        case 7:return throwClip(2024,side,Slide::BlowS);
        case 8:return {2020+variant%3,0,Slide::Min};
        case 9:return {2045,0,Slide::Uppercut};
        case 11:return throwClip(2085,side,Slide::Breath);
        default:return {};
    }
}
// A guard that ran out of stamina. `two_hand_family`: the first clip id of the stance with both hands (100000), or 0. `removed`: the blow went through it (sourceGuardBreakRemovesGuard).
inline Reaction guardBreakReaction(unsigned level,BlowSide side,unsigned guard_motion,bool removed,
                                   uint32_t two_hand_family=0) {
    if(removed && (level==4 || level==7 || level==10))return throwClip(2024,side,Slide::BlowS);
    if(removed && level==6)return {2040,0,Slide::Strike};
    if(two_hand_family)return {two_hand_family+160,0,Slide::GuardBreak};
    return {160+(guard_motion<3?guard_motion:0)*2,0,Slide::GuardBreak};
}
// The blow that kills; no death state slides. `physical`: AtkParam atkAttribute; `fire`: spAttribute 2.
inline Reaction deathReaction(unsigned level,BlowSide side,unsigned physical,bool fire) {
    if(level==4 || level==7 || level==10)return throwClip(6050,side,Slide::None);
    if(level==6)return {6055,0,Slide::None};
    if(level==9)return {6060,0,Slide::None};
    const uint32_t behind=side==BlowSide::Behind;
    if(fire)return {6040+behind,0,Slide::None};
    return {(physical==1?6010u:physical==2?6030u:physical==3?6020u:6000u)+behind,0,Slide::None};
}
constexpr uint32_t kPetrifiedClip=6083,kLadderDeathClip=6065;

// The clip packs of the reactions (tools/asset_converter/dsconv/weapon_packs.py REACTION_PACK, DEATH_PACK, DEATH_CLIPS).
constexpr uint8_t kReactionPack=242,kDeathPack=140;
inline constexpr uint16_t kDeathClips[]={6000,6001,6010,6011,6020,6021,6030,6031,6040,6041,6052,6053,6055,6060,6083};
inline uint8_t deathPack(uint32_t clip) { // 0: none
    for(unsigned i=0;i<std::size(kDeathClips);++i)if(kDeathClips[i]==clip)return uint8_t(kDeathPack+i);
    return 0;
}

// The way a blow slides its victim: full speed for `hold` seconds, then evenly slower for `fade`, `distance` in all.
struct SlideMotion {
    float distance=0,hold=0,fade=0;
    bool braced=false; // the guard clips let through 30 % of the speed in their first 0.1 s (TAE 226)
    float at(float t) const { return braced?free(t)-.7f*free(std::fmin(t,.1f)):free(t); }
    float free(float t) const {
        const float whole=hold+fade*.5f;
        if(!(distance>0) || !(whole>0) || !(t>0))return 0;
        if(t<=hold)return distance*t/whole;
        const float s=std::fmin(t-hold,fade);
        return distance*(hold+s-(fade>0?s*s/(2*fade):0))/whole;
    }
};
inline SlideMotion slideMotion(Slide column,float distance) {
    if(column==Slide::None || !(distance>0))return {};
    const auto& row=impact_source::kSlides[unsigned(column)];
    return {distance,row.hold,row.fade,column>=Slide::GuardS};
}
// What the attacker's own facing leaves of a push: nothing behind it, the squared cosine ahead.
inline float pushFacing(float attacker_yaw,const Vec3& travel) {
    const float length=std::sqrt(travel.x*travel.x+travel.z*travel.z);
    if(!(length>1e-4f))return 1;
    const float ahead=(-std::sin(attacker_yaw)*travel.x-std::cos(attacker_yaw)*travel.z)/length;
    return ahead>0?ahead*ahead:0;
}
template<class Row,unsigned N> const Row* impactRow(const Row (&rows)[N],uint32_t id) {
    unsigned a=0,b=N;
    while(a<b){const unsigned m=(a+b)/2;if(rows[m].id<id)a=m+1;else b=m;}
    return a<N && rows[a].id==id?&rows[a]:nullptr;
}
inline impact_source::Attack npcImpact(uint32_t attack) {
    const auto* r=impactRow(impact_source::kNpcAttacks,attack);return r?*r:impact_source::Attack{attack,0,100,0};
}
inline impact_source::Attack playerImpact(uint32_t attack) {
    const auto* r=impactRow(impact_source::kPlayerAttacks,attack);return r?*r:impact_source::Attack{attack,0,100,0};
}
inline impact_source::Npc npcSteadiness(uint32_t npc) {
    const auto* r=impactRow(impact_source::kNpcs,npc);return r?*r:impact_source::Npc{npc,0,0,0};
}
} // namespace ds::gameplay
