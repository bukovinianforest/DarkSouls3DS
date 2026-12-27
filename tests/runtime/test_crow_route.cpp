#include "gameplay/testing/crow_return_input.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "engine/collision/collision_query.h"
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"line%d %s\n",__LINE__,#x);std::abort();}}while(0)
int main(int argc,char**argv) {
    CHECK(argc==2);std::string dir=std::string(argv[1])+"/maps/m10_02_00_00/";
    CollisionData data;CollisionBvh bvh;CollisionWorld world;CollisionQuery query;CollisionQueryConfig config;
    CHECK(loadCollision((dir+"collision.dsc").c_str(),&data)==LoadError::None);
    CHECK(loadCollisionBvh((dir+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
    config.bvh=&bvh;CHECK(world.init(&data));MapFallTriggers falls;CHECK(falls.bind(world,firelink_source::kFallParts));
    CHECK(query.init(&world,config));EngineWorldCollision collision;CHECK(collision.bind(&query));
    PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&data));CHECK(collision.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
    // Real source controller, collision, BVH and layer policy. The driver emits
    // input only; endpoint acceptance never grants the full crow-world route.
    for(float dt:{1.f/60,1.f/30,1.f/20}) {
        CharacterController player;const auto& start=firelink_source::kCheckpoint;
        player.setStart({start.x,start.y,start.z},0,&collision);CrowReturnInput driver;FixedStep clock;bool exited=false;
        for(unsigned frame=0;frame<6000 && !exited;++frame) {
            CrowReturnInput::View view;view.map=1002;view.feet=player.position();view.alive=player.health()>0;view.grounded=player.grounded();
            const auto input=driver.tick(dt,view,5);exited=input.exit;CHECK(!input.a);
            if(exited)break;
            PlayerInput hid;hid.move_x=input.direction.x;hid.move_z=-input.direction.z;
            for(int n=clock.advance(dt);n>0;--n)player.update(hid,0,FixedStep::kStep,&collision);
        }
        CHECK(exited && driver.segmentComplete());CHECK(player.grounded() && player.health()==100);
        // Native lower lift region1022000, not an invented pickup/teleport.
        const Vec3 lower_lift(-7.22f,-44.65f,-106.79f);
        CHECK(std::fabs(player.position().y-lower_lift.y)<.5f);
        CHECK(length(player.position()-lower_lift)>player.settings().radius);
        SurfaceHit support;CHECK(collision.ground(player.position()+Vec3(0,.5f,0),1,&support));CHECK(support.normal.y>.65f);
        CHECK(!collision.ground(lower_lift+Vec3(0,.5f,0),3,&support));
        std::printf("source lift approach dt=%.6f points=%u feet=(%.6f %.6f %.6f); segment complete, nest access still pending\n",
                    dt,driver.waypoint(),player.position().x,player.position().y,player.position().z);
    }
    query.shutdown();world.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);
    std::printf("Crow source portal route: %u checks, 0 failures\n",checks);
}
