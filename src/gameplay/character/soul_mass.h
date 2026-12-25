// Homing soul masses (magic_source::kOrbs): shots that wait on an arch over their caster, trail after him and start when he
// faces somebody. Native: places 0x4205C0, a new cast removes the old masses 0x420720, the wait 0x428220, following and
// looking around 0x425D40 and 0x4280C0. Each mass is a shot of its own from then on (ProjectilePool).
#pragma once
#include <cmath>
#include <cstdint>
#include "magic_source_tables.h"
#include "../../engine/math3d.h"

namespace ds::gameplay {
class SoulMasses {
public:
    static constexpr unsigned kGroups=4;   // the player and his helpers
    struct Group {
        int owner=-1;                      // the caller's id of the caster, -1: free
        const magic_source::Spell* spell=nullptr;
        const magic_source::Orbs* orbs=nullptr;
        float power=0,age=0;
        uint8_t count=0,waiting=0;         // cast; a bit per mass that has not started
        Vec3 at[magic_source::kMaxOrbs]{};
    };
    // A player's masses grow with his intelligence; everybody else has the bullet's own number.
    static unsigned playerCount(const magic_source::Orbs& orbs,int intelligence) {
        unsigned n=1;
        for(const uint8_t mind:magic_source::kOrbMinds)n+=intelligence>=mind;
        return n<orbs.count?n:orbs.count;
    }
    // yaw: the character's, its front is (sin, 0, cos).
    static Vec3 place(const Group& g,unsigned i,const Vec3& feet,float yaw) {
        const float angle=g.count>1?(float(i)/float(g.count-1)-.5f)*magic_source::kOrbArc:0;
        const float side=std::sin(angle)*magic_source::kOrbRadius,up=std::cos(angle)*magic_source::kOrbRadius;
        return feet+Vec3(std::cos(yaw)*side,magic_source::kOrbHeight+up,-std::sin(yaw)*side)*magic_source::kOrbCaster;
    }
    bool cast(int owner,uint32_t spell,float power,unsigned count,const Vec3& feet,float yaw) {
        const auto* orbs=magic_source::orbs(spell);
        if(owner<0 || !orbs || !count)return false;
        Group* free=nullptr;
        for(auto& g:groups_)if(g.owner==owner){free=&g;break;}else if(g.owner<0 && !free)free=&g;
        if(!free)return false;
        *free=Group();
        free->owner=owner;free->spell=magic_source::spell(spell);free->orbs=orbs;free->power=power;
        free->count=uint8_t(count<magic_source::kMaxOrbs?count:magic_source::kMaxOrbs);
        free->waiting=uint8_t((1u<<free->count)-1);
        for(unsigned i=0;i<free->count;++i)free->at[i]=place(*free,i,feet,yaw);
        return true;
    }
    // One step of a group: its masses close a tenth of the way to their places 60 times a second. False: its time is over.
    static bool follow(Group& g,const Vec3& feet,float yaw,float dt) {
        g.age+=dt;
        if(g.age>=g.orbs->life || !g.waiting){g=Group();return false;}
        const float share=1-std::pow(.9f,dt*60);
        for(unsigned i=0;i<g.count;++i)g.at[i]=g.at[i]+(place(g,i,feet,yaw)-g.at[i])*share;
        return true;
    }
    static bool looking(const Group& g){return g.age>=magic_source::kOrbDelay;}
    // Is `body` in the eyes' cone and reach? The caller tests the line of sight.
    static bool sees(const Group& g,const Vec3& feet,float yaw,const Vec3& body) {
        const Vec3 way=body-(feet+Vec3(0,magic_source::kOrbHeight*magic_source::kOrbCaster,0));
        const float ahead=way.x*std::sin(yaw)+way.z*std::cos(yaw),side=way.x*std::cos(yaw)-way.z*std::sin(yaw);
        const float reach=g.orbs->eye,half=float(M_PI)/360.f;
        return dot(way,way)<=reach*reach && ahead>0 && std::fabs(std::atan2(side,ahead))<=g.orbs->wide*half &&
               std::fabs(std::atan2(way.y,std::sqrt(ahead*ahead+side*side)))<=g.orbs->high*half;
    }
    Group* groups(){return groups_;}
    const Group* groups()const{return groups_;}
    void clear(int owner){for(auto& g:groups_)if(g.owner==owner)g=Group();}
    void reset(){for(auto& g:groups_)g=Group();}
private:
    Group groups_[kGroups];
};
} // namespace ds::gameplay
