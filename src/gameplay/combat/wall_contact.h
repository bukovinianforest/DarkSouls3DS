#pragma once
#include "../../engine/collision/collision_query.h"
#include "../../engine/combat/character_volumes.h"
#include "wall_source_tables.h"
#include <algorithm>
#include <iterator>

namespace ds::gameplay {
// The root of the player's weapon against the map, sampled with the blade (sweepPlayerMeleeFrame): where it touches a wall
// the weapon bounces. Which volume does it is a hypothesis from AtkParam (wall_contact.py); floors never stop a swing, which
// is a port policy (non-walkable triangles only).
struct WallProbe {
    const CollisionQuery* map=nullptr;       // null: nothing to ask
    CollisionFilter filter;
    uint32_t attack=0;                       // the AtkParam_Pc row the volumes belong to
    unsigned count=0;
    struct Volume { float a[3],b[3],radius; } volumes[3]; // bind-pose model space, as the blade's hit volume
    bool touched=false;
    Vec3 point{},normal{};

    // Only a wall the weapon goes into stops it, by at least 30 degrees: in a narrow passage a raised hilt grazes the rock
    // beside it. Port policy, as is the next one.
    void meet(const CollisionHit& hit,const Vec3& way) {
        if(-dot(hit.normal,way)<.5f*length(way))return;
        touched=true;point=hit.point;normal=hit.normal;
    }
    // The first sample: a swing can carry the hilt through a wall before its volumes are live, so a wall ahead of the
    // player, between the chest and the root, counts too.
    void begin(const Vec3& chest,const Vec3& a,const Vec3& facing) {
        if(touched || !map)return;
        const Vec3 way=a-chest;const float far=length(way);CollisionHit hit;
        if(far>1e-3f && map->raycast(chest,way*(1/far),far,filter,&hit))meet(hit,facing);
    }
    void sweep(const Vec3& a0,const Vec3& b0,const Vec3& a,const Vec3& b,float radius) {
        if(touched || !map)return;
        CollisionHit hit;
        // The weapon turns: its volume travels as its middle does, the next sample starts from the true place again.
        const Vec3 delta=((a-a0)+(b-b0))*.5f;
        if(dot(delta,delta)>0 && map->sweepCapsule(a0,b0,radius,delta,filter,&hit))meet(hit,delta);
    }
};

// Points the probe at an attack's root volumes on `blade` (hit volume WP_A_<model>; `bind`: its bone in the bind pose).
inline void aimWallProbe(WallProbe* probe,uint32_t attack,unsigned model,const dsf::CharHitVolume& blade,const Mat34& bind) {
    using namespace wall_source;
    if(probe->attack==attack)return;
    probe->attack=attack;probe->count=0;probe->touched=false;
    const auto* own=std::lower_bound(std::begin(kModels),std::end(kModels),model,[](const Model& m,unsigned id){return m.model<id;});
    const auto at=[&](unsigned code,float (&out)[3]) {
        if(code<2){std::copy_n(code?blade.b:blade.a,3,out);return true;}
        if(own==std::end(kModels) || own->model!=model)return false;
        const int16_t* p=own->points[code-2];       // a held part is turned by heldPartFrame()
        const float x=-p[0]*.001f,y=-p[1]*.001f,z=p[2]*.001f;
        for(int i=0;i<3;++i)out[i]=bind.m[i][0]*x+bind.m[i][1]*y+bind.m[i][2]*z+bind.m[i][3];
        return true;
    };
    const auto* row=std::lower_bound(std::begin(kRoots),std::end(kRoots),attack,[](const Root& r,uint32_t id){return r.attack<id;});
    for(;row!=std::end(kRoots) && row->attack==attack && probe->count<std::size(probe->volumes);++row) {
        auto& v=probe->volumes[probe->count];
        if(at(row->from,v.a) && at(row->to,v.b)){v.radius=row->radius_cm*.01f;++probe->count;}
    }
}
}  // namespace ds::gameplay
