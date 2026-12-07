#pragma once
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_geometry.h"
#include <cstring>

namespace ds::gameplay {
// Source MSB hit filters: 13 changes the death camera; 14/15 are lethal surfaces.
// Capture their original triangles before removing them from solid collision.
// The map owns the switches. This bounded adapter retains no pointers into it.
// Camera choreography is not reproduced here; crossing a lethal surface enters
// the existing death lifecycle. Ordinary landing damage is a separate policy.
class MapFallTriggers {
public:
    static constexpr unsigned kMaxParts=8,kMaxTriangles=128;
    struct Hit { int part=-1; uint8_t filter=0; float fraction=1; };
    template<class Part, unsigned N> bool bind(CollisionWorld& world,const Part (&source)[N]) {
        return bind(world,source,[](const Part&){return true;});
    }
    template<class Part, unsigned N,class Enabled>
    bool bind(CollisionWorld& world,const Part (&source)[N],Enabled enabled) {
        count_=0;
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
        for(unsigned s=0;s<N;++s) {
            if(source[s].hit_filter==13 || !enabled(source[s]))continue;
            unsigned found=0;
            for(uint32_t t=0;t<data.triangle_count;++t) {
                const auto& tri=data.triangles[t];if(tri.part!=parts[s])continue;
                if(count_==kMaxTriangles){count_=0;return false;}
                auto& copy=triangles_[count_++];copy.part=uint16_t(parts[s]);copy.filter=source[s].hit_filter;
                for(unsigned v=0;v<3;++v)copy.v[v]=vec3(data.vertices+3*tri.v[v]);
                ++found;
            }
            if(!found){count_=0;return false;}
        }
        for(unsigned s=0;s<N;++s)if(!world.setPartEnabled(parts[s],false)) {
            for(unsigned j=0;j<s;++j)world.setPartEnabled(parts[j],true);
            count_=0;return false;
        }
        return true;
    }
    Hit crossing(Vec3 from,Vec3 to) const {
        Hit hit;
        if(!std::isfinite(from.x)||!std::isfinite(from.y)||!std::isfinite(from.z)||
           !std::isfinite(to.x)||!std::isfinite(to.y)||!std::isfinite(to.z))return hit;
        for(unsigned i=0;i<count_;++i) {
            const auto& t=triangles_[i];float fraction;
            if(geom::segmentTriangle(from,to,t.v[0],t.v[1],t.v[2],&fraction) &&
               (hit.part<0 || fraction<hit.fraction))hit={int(t.part),t.filter,fraction};
        }
        return hit;
    }
    unsigned triangleCount() const { return count_; }
private:
    struct Triangle { Vec3 v[3];uint16_t part;uint8_t filter; };
    Triangle triangles_[kMaxTriangles]{};
    unsigned count_=0;
};
}
