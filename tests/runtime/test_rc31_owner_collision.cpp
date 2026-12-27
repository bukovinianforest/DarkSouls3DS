// Actual converted source geometry, ordinary controller motion, stationary seam
// support and unload/reload. No support plane or grounded-state injection.
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/character/character_controller.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace ds;using namespace ds::gameplay;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);std::abort();}}while(0)
static void drive(CharacterController& player,EngineWorldCollision& world,Vec3 target){
    for(unsigned i=0;i<600;++i){
        Vec3 d=target-player.position();d.y=0;
        if(length(d)<.035f)break;
        d=normalize(d);PlayerInput in;in.move_x=d.x;in.move_z=-d.z;
        player.update(in,0,1.f/60,&world);
    }
    std::fprintf(stderr,"movement target=(%.6f %.6f %.6f) actual=(%.6f %.6f %.6f) grounded=%u\n",
        target.x,target.y,target.z,player.position().x,player.position().y,player.position().z,player.grounded());
    CHECK(length(Vec3(player.position().x-target.x,0,player.position().z-target.z))<.05f);
    for(unsigned i=0;i<180;++i)player.update({},0,1.f/60,&world);
    CHECK(player.grounded());CHECK(std::fabs(player.position().y-target.y)<.06f);
}
int main(int argc,char** argv){
    CHECK(argc==2);const std::string root=std::string(argv[1])+"/maps/m10_01_00_00/";
    for(unsigned reload=0;reload<2;++reload){
        CollisionData data;CollisionBvh bvh;CollisionWorld cw;CollisionQuery query;
        CHECK(loadCollision((root+"collision.dsc").c_str(),&data)==LoadError::None);
        CHECK(loadCollisionBvh((root+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
        CHECK(cw.init(&data));CollisionQueryConfig config;config.bvh=&bvh;CHECK(query.init(&cw,config));
        PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&data));
        EngineWorldCollision world;CHECK(world.bind(&query));CHECK(world.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
        CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&layers;
        const Vec3 seam(-39.5168f,-19.85432f,72.3249f);
        GroundHit hit;CHECK(query.groundQuery(seam+Vec3(0,.1f,0),.2f,.3f,0,filter,&hit));
        CHECK(std::fabs(hit.point.y-seam.y)<.002f && hit.normal.y>.99f);
        CHECK(!std::strcmp(data.parts[hit.surface.part].name,"h1050B1"));
        CharacterController player;
        for(unsigned direction=0;direction<2;++direction){
            // Original NVM polygon centroids 3384/3402 on either side of the doorway.
            // A horizontal X-only path intersects the doorway's angled jamb.
            Vec3 a(-38.547512f,-19.846037f,73.705559f),b(-40.451962f,-19.854477f,72.049950f);
            player.setStart(direction?b:a,0,&world);
            drive(player,world,seam);drive(player,world,direction?a:b);
            std::printf("door reload=%u direction=%u grounded=%u feet=%.6f %.6f %.6f\n",
                reload,direction,player.grounded(),player.position().x,player.position().y,player.position().z);
        }
        // Preserve the already accepted upper and lower routes.
        const Vec3 upper[]={{18.4096f,-15.7348f,104.6891f},{17.7952f,-15.7355f,104.2441f},{15.5f,-15.7377f,103.3f}};
        player.setStart(upper[0],0,&world);drive(player,world,upper[1]);drive(player,world,upper[2]);
        const Vec3 lower[]={{11.802f,-34.843f,100.442f},{11.851f,-34.840f,99.495f},{12.893f,-34.834f,98.652f}};
        player.setStart(lower[0],0,&world);drive(player,world,lower[1]);drive(player,world,lower[2]);
        query.shutdown();cw.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);
    }
    std::puts("RC31 doorway/capsule/idle seam/both directions/upper/lower/reload PASS");
}
