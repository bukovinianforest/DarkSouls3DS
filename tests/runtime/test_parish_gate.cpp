// Real exported gate motion, private collision/NVM/BVH and production contact code.
#include "gameplay/progression/parish_gate.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/combat_world.h"
#include "engine/nav/agent_motion.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace ds;
namespace pg=ds::gameplay::parish_gate;

int main(int argc,char** argv) {
    assert(argc==3);
    const std::string base=argv[1],overlay=argv[2];
    CollisionData data;CollisionBvh bvh;CharacterData gate;
    assert(loadCollision((base+"/collision.dsc").c_str(),&data)==LoadError::None);
    assert(loadCollisionBvh((overlay+"/collision.bvh").c_str(),data,&bvh)==LoadError::None);
    assert(loadCharacter((overlay+"/objs/o1201/o1201.dsa").c_str(),&gate)==LoadError::None);
    int part=-1;for(unsigned i=0;i<data.part_count;++i)if(!std::strcmp(data.parts[i].name,"o1201_1000"))part=int(i);
    assert(part>=0);
    const std::vector<float> before(data.vertices,data.vertices+3*data.vertex_count);
    CollisionWorld world;NavMesh nav;
    assert(world.init(&data));
    CollisionBvh static_bvh;
    assert(loadCollisionBvh((base+"/collision.bvh").c_str(),data,&static_bvh)==LoadError::None);
    assert(!world.coversVerticalTravel(static_bvh,part,pg::kLowestOffset,pg::kHighestOffset));
    assert(world.coversVerticalTravel(bvh,part,pg::kLowestOffset,pg::kHighestOffset));
    freeCollisionBvh(&static_bvh);
    assert(world.bindVerticalPart(part)&&nav.init(&data));
    CollisionQuery tree,file;CollisionQueryConfig conf;conf.broad_phase=CollisionBroadPhase::Bvh;conf.bvh=&bvh;
    assert(tree.init(&world,conf)&&file.init(&world));
    const Vec3 gate_origin(7.89543676f,19.755859375f,-40.37539673f);
    NavFilter walk;walk.allow_ladder=walk.allow_drop=walk.allow_unknown=false;
    assert(pg::navPhase(nav,false));assert(nav.passable(1130,walk)&&nav.passable(1131,walk));
    NavQuery query;assert(query.init(&nav,4096));
    NavLocateResult start,goal;
    assert(locateOnNavmesh(nav,{4.74f,17.75f,-24.854f},1,1.5f,1,walk,&start)!=NavLocate::None);
    assert(locateOnNavmesh(nav,{2.858925f,19.81427f,-43.49108f},1,1.5f,1,walk,&goal)!=NavLocate::None);
    NavPath guard_path;
    assert(query.findPath(start.point,goal.point,walk,&guard_path)==NavStatus::Success);
    CombatWorld combat;assert(combat.init(4,8));
    const int owner=combat.add({.01f,.02f,2},gate_origin);
    const int player=combat.add({.35f,1.7f,0},gate_origin);
    const int soldier=combat.add({.4f,1.5f,1},gate_origin+Vec3(-1.37f,0,0));
    assert(owner>=0&&player>=0&&soldier>=0);
    const int swing=combat.beginSwing(owner);unsigned hits=0;
    for(const unsigned id:{2u,4u}) {
        int clip=-1;for(unsigned i=0;i<gate.anim_count;++i)if(gate.anims[i].id==id)clip=int(i);
        assert(clip>=0&&pg::navPhase(nav,id==2));
        assert(nav.passable(1130,walk)==(id==4)&&nav.passable(1131,walk)==(id==4));
        const auto& motion=gate.anims[clip];
        float last_height=0;
        for(int frame=0;frame<motion.frame_count;++frame) {
            float height;assert(pg::gateHeight(gate,clip,frame/motion.fps,height));
            assert(world.setVerticalOffset(part,height-pg::kRaisedHeight));
            // Every authored frame, including the gate rebound, agrees in both broad phases.
            const Vec3 edge=gate_origin+Vec3(0,height,0);
            for(const float bias:{-.02f,.02f,1.f}) {
                const Vec3 ray=edge+Vec3(0,bias,-.5f);
                CollisionHit a,b;
                const bool grid_hit=file.raycast(ray,{0,0,1},1,{},&a) && a.surface.part==part;
                const bool tree_hit=tree.raycast(ray,{0,0,1},1,{},&b) && b.surface.part==part;
                assert(grid_hit==tree_hit);
                if(bias>0)assert(grid_hit); // top of this source panel is 8.78 m above its foot
            }
            if(id==2 && frame>=16 && frame<=30) {
                for(const auto& d:pg::kDummies) {
                    const Vec3 p0=gate_origin+d+Vec3(0,last_height,0),p1=gate_origin+d+Vec3(0,height,0);
                    hits+=combat.sweep(swing,p0,p0,p1,p1,.6f);
                }
            }
            last_height=height;
        }
    }
    assert(hits==2);
    assert(!pg::requestGuard(true,false,false,true)&&pg::requestGuard(true,false,false,false));
    assert(!pg::canUseLever(false,false,true,true,false,false));
    assert(!pg::canUseLever(true,true,true,true,false,false));
    assert(!pg::canUseLever(true,false,false,true,false,false));
    assert(pg::canUseLever(true,false,true,true,false,false));
    assert(pg::boarCommand(true,false,false)==-1 && pg::boarCommand(true,true,false)==1);
    assert(pg::boarCommand(true,false,true)==1 && pg::boarCommand(false,true,true)==-1);
    query.shutdown();nav.shutdown();tree.shutdown();file.shutdown();world.shutdown();
    assert(!std::memcmp(before.data(),data.vertices,sizeof(float)*before.size()));
    std::printf("Gate collision/pose 262 authored frames, grid and swept BVH; gate NVM 1130/1131 toggled; guard path %.3fm; hazard hits=%u (player and soldier); guard stop and boar command predicates passed.\n",guard_path.length,hits);
    freeCharacter(&gate);freeCollisionBvh(&bvh);freeCollision(&data);
}
