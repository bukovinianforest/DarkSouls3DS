#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "engine/collision/collision_query.h"
#include <cstdio>
#include <limits>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char** argv) {
    if(argc!=2)return 2;char path[1024];std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);
    CollisionData data;CHECK(loadCollision(path,&data)==LoadError::None);
    if(!data.data)return 1;
    CollisionWorld world;CHECK(world.init(&data));CollisionQuery q;CHECK(q.init(&world));
    EngineWorldCollision adapter;CHECK(adapter.bind(&q));
    GroundHit support;
    CHECK(q.groundQuery({-70,-60,-56},0.1f,40,0,&support));
    CHECK(!std::strcmp(data.parts[support.surface.part].name,"h8000B2_0000"));
    const auto camera_part=support.surface.part;
    Vec3 well;
    for(uint32_t t=0;t<data.triangle_count;++t) {
        const auto& tri=data.triangles[t];
        if(std::strcmp(data.parts[tri.part].name,"h8100B2_0001"))continue;
        well=(vec3(data.vertices+3*tri.v[0])+vec3(data.vertices+3*tri.v[1])+vec3(data.vertices+3*tri.v[2]))*(1.f/3);
        break;
    }
    CharacterController player;PlayerInput input;input.move_z=1;
    constexpr float west=1.570796327f;
    const Vec3 ledge(-62,-59.22f,-56);
    player.setStart(ledge,west,&adapter);CHECK(player.grounded());
    for(unsigned frame=0;frame<600;++frame)player.update(input,west,1.f/60,&adapter);
    CHECK(player.health()==100 && player.grounded());
    CHECK(std::fabs(player.position().y+76.220f)<0.01f); // the reproduced false floor
    MapFallTriggers triggers;
    const firelink_source::FallPart missing[]={{"missing",15}};
    CHECK(!triggers.bind(world,missing));CHECK(world.partEnabled(camera_part));
    CHECK(triggers.bind(world,firelink_source::kFallParts));CHECK(triggers.triangleCount()==49);
    CHECK(!world.partEnabled(camera_part));
    CHECK(triggers.crossing({-70,-60,-56},{-70,-80,-56}).part<0); // 13 is not a lethal plane
    auto hit=triggers.crossing({-70,-80,-56},{-70,-90,-56});CHECK(hit.part>=0 && hit.filter==15);
    CHECK(triggers.crossing(well+Vec3(0,1,0),well-Vec3(0,1,0)).filter==14);
    CHECK(hit.fraction>0 && hit.fraction<1);
    CHECK(triggers.crossing({-70,-80,-56},{-70,-80,-56}).part<0);
    CHECK(triggers.crossing({std::numeric_limits<float>::quiet_NaN(),0,0},{}).part<0);
    for(float dt:{1.f/60,1.f/30,1.f/20,0.25f}) {
        unsigned crossings=0;Vec3 p(-70,-80,-56);
        while(p.y>-90) {const Vec3 next=p+Vec3(0,-20*dt,0);crossings+=triggers.crossing(p,next).part>=0;p=next;}
        CHECK(crossings==1);
    }
    player.setStart(ledge,west,&adapter);CHECK(player.grounded());
    unsigned killed=0;
    for(unsigned frame=0;frame<600 && player.health()>0;++frame) {
        const auto before=player.position();player.update(input,west,1.f/60,&adapter);
        if(triggers.crossing(before,player.position()).part>=0)killed+=player.kill();
    }
    CHECK(killed==1 && player.state()==CharacterState::Dead);CHECK(!player.kill());
    CHECK(player.heal(100)==0);CHECK(!player.damage(20));
    std::printf("Ledge fall reached source lethal surface: y=%.3f HP=%.1f\n",player.position().y,player.health());
    const auto& checkpoint=firelink_source::kCheckpoint;
    player.setStart({checkpoint.x,checkpoint.y,checkpoint.z},checkpoint.yaw,&adapter);
    CHECK(player.grounded() && player.health()==100);
    PlayerInput roll;roll.roll=true;player.update(roll,0,1.f/60,&adapter);roll.roll=false;
    for(unsigned i=0;i<8;++i)player.update(roll,0,1.f/60,&adapter);
    CHECK(player.invulnerable());CHECK(player.kill());CHECK(!player.invulnerable());
    CHECK(player.state()==CharacterState::Dead);
    q.shutdown();world.shutdown();freeCollision(&data);
    // EMEVD 11020352 removes the well's lethal/camera planes after flag 710.
    CHECK(loadCollision(path,&data)==LoadError::None);CHECK(world.init(&data));
    CHECK(triggers.bind(world,firelink_source::kFallParts,[](const auto& p){return p.disable_flag!=710;}));
    CHECK(triggers.triangleCount()==45);
    CHECK(triggers.crossing(well+Vec3(0,1,0),well-Vec3(0,1,0)).part<0);
    CHECK(triggers.crossing({-70,-80,-56},{-70,-90,-56}).filter==15);
    world.shutdown();freeCollision(&data);
    std::printf("Firelink fall triggers: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
