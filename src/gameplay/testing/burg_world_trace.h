#pragma once
#include <algorithm>
#include "engine/collision/collision_query.h"
namespace ds::gameplay {
// Development-only bounded tail; allocated once during mode40 startup. Probe
// results are read-only observations, not the controller's internal contacts.
struct BurgWorldTrace {
    struct Sample {
        uint64_t step=0;uint32_t frame=0,waypoint=0,down=0,held=0,up=0;int steps=0,nav=-1;
        Vec3 before{},after{},direction{},normal{};float ms=0,yaw=0,hp=0,sp=0,ground_y=0;
        SurfaceId ground{},sweep{};bool grounded=false,ground_hit=false,sweep_hit=false,penetrating=false;
    };
    static constexpr unsigned kCapacity=128;
    Sample samples[kCapacity]{};unsigned total=0;
    void add(const Sample& sample){samples[total++%kCapacity]=sample;}
    unsigned count()const{return std::min(total,kCapacity);}
    const Sample& at(unsigned index)const {
        const unsigned start=total>kCapacity?total%kCapacity:0;
        return samples[(start+index)%kCapacity];
    }
};
}
