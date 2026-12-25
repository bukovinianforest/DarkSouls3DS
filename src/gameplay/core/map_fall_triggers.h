#pragma once
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_geometry.h"
#include <cstring>
#include <memory>
#include <new>

namespace ds::gameplay {
// Source MSB hit filters: 13 changes the death camera; 14/15 are lethal surfaces.
// Capture their original triangles before removing them from solid collision.
// The map owns the switches. This adapter retains no pointers into it: it copies the triangles into one
// allocation of their exact size while the map loads (2 to 1024 of them over the game's maps).
// Camera choreography is not reproduced here; crossing a lethal surface enters
// the existing death lifecycle. Ordinary landing damage is a separate policy.
class MapFallTriggers {
public:
    static constexpr unsigned kMaxParts=8,kMaxTriangles=2048,kGroup=8;
    struct Hit { int part=-1; uint8_t filter=0; float fraction=1; };
    template<class Part, unsigned N> bool bind(CollisionWorld& world,const Part (&source)[N]) {
        return bind(world,source,[](const Part&){return true;});
    }
    template<class Part, unsigned N,class Enabled>
    bool bind(CollisionWorld& world,const Part (&source)[N],Enabled enabled) {
        count_=group_count_=part_count_=0;
        if(N>kMaxParts || !world.valid())return false;
        const auto& data=*world.data();
        uint32_t parts[kMaxParts]{};
        // Validate the complete binding before changing any collision state.
        for(unsigned s=0;s<N;++s) {
            if(source[s].hit_filter<13 || source[s].hit_filter>15)return false;
            unsigned found=0;
            for(uint32_t p=0;p<data.part_count;++p)if(!std::strcmp(data.parts[p].name,source[s].name)) {
                parts[s]=p;++found;
            }
            if(found!=1 || !world.partEnabled(parts[s]))return false;
            for(unsigned j=0;j<s;++j)if(parts[j]==parts[s])return false;
        }
        uint8_t filters[kMaxParts]{};
        bool lethal[kMaxParts]{};
        for(unsigned s=0;s<N;++s) {
            filters[s]=source[s].hit_filter;lethal[s]=filters[s]!=13 && enabled(source[s]);
        }
        return capture(world,parts,filters,lethal,N);
    }
    // Every filter 13/14/15 part of the map, read from the hit filters the converter stores in
    // collision.dsc: for maps without a hand-written table. True with no part when the map has none.
    bool bindSourceFilters(CollisionWorld& world) {
        count_=group_count_=part_count_=0;
        if(!world.valid())return false;
        const auto& data=*world.data();
        uint32_t parts[kMaxParts]{};
        uint8_t filters[kMaxParts]{};
        bool lethal[kMaxParts]{};
        unsigned n=0;
        for(uint32_t p=0;p<data.part_count;++p) {
            const unsigned filter=dsf::collPartSourceFilter(data.parts[p].flags);
            if(filter<13 || filter>15)continue;
            if(n==kMaxParts || !world.partEnabled(p))return false;
            parts[n]=p;filters[n]=uint8_t(filter);lethal[n++]=filter!=13;
        }
        return capture(world,parts,filters,lethal,n);
    }
    Hit crossing(Vec3 from,Vec3 to) const {
        Hit hit;
        if(!std::isfinite(from.x)||!std::isfinite(from.y)||!std::isfinite(from.z)||
           !std::isfinite(to.x)||!std::isfinite(to.y)||!std::isfinite(to.z))return hit;
        const Vec3 low=vmin(from,to),high=vmax(from,to);
        for(unsigned s=0;s<group_count_;++s) {
            const Group& group=groups_[s];
            if(off_>>group.surface&1)continue;
            if(apart(low,high,group.min,group.max))continue; // almost always: these lie far below the floors
            // The bounds of the whole part have no slack: a step that ends a hair above a flat plane has not
            // crossed it yet, whatever the rounding of the exact test says.
            const Surface& surface=surfaces_[group.surface];
            if(apart(low,high,surface.min,surface.max))continue;
            for(unsigned i=group.first;i<group.end;++i) {
                const auto& t=triangles_[i];float fraction;
                if(geom::segmentTriangle(from,to,t.v[0],t.v[1],t.v[2],&fraction) &&
                   (hit.part<0 || fraction<hit.fraction))hit={surface.part,surface.filter,fraction};
            }
        }
        return hit;
    }
    unsigned triangleCount() const { return count_; }
    // A map script switches one of these parts (EMEVD 2011[01]). False: the part is none of them. They never become solid.
    bool setEnabled(uint32_t part,bool on) {
        for(unsigned s=0;s<part_count_;++s)if(parts_[s]==part) {
            if(on)off_&=uint8_t(~(1u<<s));else off_|=uint8_t(1u<<s);
            return true;
        }
        return false;
    }
private:
    static bool apart(const Vec3& low,const Vec3& high,const Vec3& min,const Vec3& max) {
        return low.y>max.y||high.y<min.y||low.x>max.x||high.x<min.x||low.z>max.z||high.z<min.z;
    }
    // Copies the triangles of the lethal parts, then takes all n parts out of the collision world.
    bool capture(CollisionWorld& world,const uint32_t* parts,const uint8_t* filters,const bool* lethal,unsigned n) {
        const auto& data=*world.data();
        unsigned total=0,groups=0;
        for(unsigned s=0;s<n;++s) {
            unsigned own=0;
            for(uint32_t t=0;lethal[s] && t<data.triangle_count;++t)own+=data.triangles[t].part==parts[s];
            if(lethal[s] && !own)return false;
            total+=own;groups+=(own+kGroup-1)/kGroup;
        }
        triangles_.reset();groups_.reset();
        if(total>kMaxTriangles)return false;
        if(total){triangles_.reset(new(std::nothrow) Triangle[total]);groups_.reset(new(std::nothrow) Group[groups]);}
        if(total && (!triangles_ || !groups_))return false;
        const Vec3 slack(.01f,.01f,.01f);           // more than the rounding of the exact test
        for(unsigned s=0;s<n;++s) {
            Group* group=nullptr;
            for(uint32_t t=0;lethal[s] && t<data.triangle_count;++t) {
                const auto& tri=data.triangles[t];if(tri.part!=parts[s])continue;
                auto& copy=triangles_[count_];
                for(unsigned v=0;v<3;++v)copy.v[v]=vec3(data.vertices+3*tri.v[v]);
                const Vec3 low=vmin(copy.v[0],vmin(copy.v[1],copy.v[2])),high=vmax(copy.v[0],vmax(copy.v[1],copy.v[2]));
                Surface& surface=surfaces_[s];
                if(!group)surface={int(parts[s]),filters[s],low,high};
                surface.min=vmin(surface.min,low);surface.max=vmax(surface.max,high);
                if(!group || group->end-group->first==kGroup) {
                    group=&groups_[group_count_++];
                    *group={count_,count_,s,low-slack,high+slack};
                }
                group->min=vmin(group->min,low-slack);group->max=vmax(group->max,high+slack);
                group->end=++count_;
            }
        }
        for(unsigned s=0;s<n;++s)if(!world.setPartEnabled(parts[s],false)) {
            for(unsigned j=0;j<s;++j)world.setPartEnabled(parts[j],true);
            count_=group_count_=0;return false;
        }
        part_count_=n;off_=0;
        for(unsigned s=0;s<n;++s)parts_[s]=parts[s];
        return true;
    }
    struct Triangle { Vec3 v[3]; };
    struct Surface { int part;uint8_t filter;Vec3 min,max; };
    // A few triangles of a surface that follow each other in the source, and what they lie in.
    struct Group { unsigned first,end,surface;Vec3 min,max; };
    std::unique_ptr<Triangle[]> triangles_;
    std::unique_ptr<Group[]> groups_;
    Surface surfaces_[kMaxParts]{};
    unsigned group_count_=0,count_=0,part_count_=0;
    uint32_t parts_[kMaxParts]{};
    uint8_t off_=0;             // a bit per part, a script's switch
    static_assert(kMaxParts<=8);
};
}
