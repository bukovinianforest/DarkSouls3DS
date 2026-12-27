// Real source DSC/BVH, player filter, capsule mover and fixed clock. HOST only.
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/character/character_controller.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);std::abort();}}while(0)
int main(int argc,char**argv){
    CHECK(argc==2);const std::string root=std::string(argv[1])+"/maps/m10_01_00_00/";
    for(unsigned reload=0;reload<2;++reload){
        CollisionData data;CollisionBvh bvh;CollisionWorld world;CollisionQuery query;
        CHECK(loadCollision((root+"collision.dsc").c_str(),&data)==LoadError::None);
        CHECK(loadCollisionBvh((root+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
        CHECK(world.init(&data));CollisionQueryConfig config;config.bvh=&bvh;CHECK(query.init(&world,config));
        PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&data));EngineWorldCollision collision;
        CHECK(collision.bind(&query));CHECK(collision.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
        CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&layers;
        const Vec3 expected[]={{18.4096f,-15.7348f,104.6891f},{17.7952f,-15.7355f,104.2441f},{15.5f,-15.7377f,103.3f}};
        for(const auto& point:expected){
            GroundHit hit;CHECK(query.groundQuery(point+Vec3(0,.1f,0),.2f,.3f,0,filter,&hit));
            CHECK(std::fabs(hit.point.y-point.y)<.0005f);CHECK(hit.normal.y>.99f);
            CHECK(!std::strcmp(data.parts[hit.surface.part].name,"h1110B1"));
            CHECK(hit.surface.flags&1u); // DSC triangle bit 0 is walkable
            std::printf("RC31 support reload=%u XZ=%.7f/%.7f Y=%.7f part=%s material=%u normal_y=%.7f\n",
                reload,point.x,point.z,hit.point.y,data.parts[hit.surface.part].name,unsigned(hit.surface.material),hit.normal.y);
        }
        const Vec3 upper[]={{18.8583f,-15.5684f,105.0007f},{18.4096f,-15.7348f,104.6891f},
                            {17.7952f,-15.7355f,104.2441f},{15.5f,-15.7377f,103.3f}};
        // Original lower-Burg MSB placements on unchanged adjacent h1086B1.
        const Vec3 lower[]={{11.802f,-34.843f,100.442f},{11.851f,-34.840f,99.495f},{12.893f,-34.834f,98.652f}};
        for(unsigned route=0;route<2;++route)for(unsigned schedule=0;schedule<5;++schedule){
            const Vec3* path=route?lower:upper;const unsigned count=route?3:4;
            CharacterController player;player.setStart(path[0],0,&collision);FixedStep clock;
            unsigned waypoint=1,grounded=0,sweeps=0;float min_y=player.position().y;
            for(unsigned frame=0;frame<3000 && waypoint<count;++frame){
                Vec3 delta=path[waypoint]-player.position();delta.y=0;
                if(length(delta)<.16f && player.grounded() && std::fabs(player.position().y-path[waypoint].y)<.45f){++waypoint;continue;}
                const Vec3 direction=normalize(delta);PlayerInput input;input.move_x=direction.x;input.move_z=-direction.z;
                const double mixed[]={1./120,1./60,1./30,1./20,.1,.2};
                const double dt=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20:schedule==3?mixed[frame%6]:(frame%41==0?.8:1./60);
                for(int step=0,n=clock.advance(dt);step<n;++step)player.update(input,0,FixedStep::kStep,&collision);
                min_y=std::fmin(min_y,player.position().y);CHECK(player.position().y>path[0].y-.65f);
                grounded+=player.grounded();
                CollisionHit hit;CollisionFilter wall=filter;wall.non_walkable_only=true;const float radius=player.settings().radius;
                query.sweepCapsule(player.position()+Vec3(0,radius,0),player.position()+Vec3(0,player.settings().height-radius,0),
                                   radius,direction*.08f,wall,&hit);++sweeps;
            }
            std::printf("RC31 movement reload=%u route=%s schedule=%u reached=%u/%u min_y=%.7f grounded_samples=%u sweep_probes=%u final=(%.7f %.7f %.7f)\n",
                reload,route?"source-lower":"owner-upper",schedule,waypoint,count,min_y,grounded,sweeps,
                player.position().x,player.position().y,player.position().z);
            CHECK(waypoint==count);CHECK(player.grounded());CHECK(grounded>0 && sweeps>0);
        }
        query.shutdown();world.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);
    }
    std::puts("RC31 collision HOST PASS support/capsule/sweep/grounded/continuous movement/60-30-20-mixed-stalls/reload; native HID remains separate");
}
