#include <cstring>
// Real collision + ordinary CharacterController inputs, with explicit mock UI
// acknowledgements. This verifies the approach routes and the acceptance driver's
// lifecycle; actual dialogue/awards/save acceptance is covered by emulator logs.
#include "gameplay/testing/firelink_input_test.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "engine/collision/collision_query.h"
#include "engine/nav/navmesh.h"
#include "engine/nav/nav_query.h"
#include "gameplay/progression/firelink_encounter_tables.h"
#include <cstdio>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char**argv) {
    if(argc!=2)return 2;char path[1024];std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);
    CollisionData data;CHECK(loadCollision(path,&data)==LoadError::None);if(!data.data)return 1;
    CollisionWorld world;CHECK(world.init(&data));
    // The aqueduct's one-way door stands open here: this is the walk through the tunnel, the door has its own test.
    for(uint32_t p=0;p<data.part_count;++p)if(!std::strncmp(data.parts[p].name,"o1308",5))world.setPartEnabled(p,false);
   CollisionQuery q;CHECK(q.init(&world));
    EngineWorldCollision adapter;CHECK(adapter.bind(&q));MapFallTriggers falls;CHECK(falls.bind(world,firelink_source::kFallParts));
    using Phase=FirelinkInputTest::Phase;
    for(bool recovery:{false,true})for(float dt:{1.f/60,1.f/30,1.f/20}) {
        CharacterController player;const auto spawn=firelink_source::kArrival;
        player.setStart({spawn.x,spawn.y,spawn.z},spawn.yaw,&adapter);
        FirelinkInputTest driver;FirelinkInputTest::View v;v.map=1002;v.extended=true;v.recovery_test=recovery;
        v.souls=1234;v.checkpoint=1022960;Vec3 safe=player.position();float dead=0;unsigned recovered=0;FixedStep clock;
        bool finished=false;unsigned phases=0;
        for(unsigned frame=0;frame<unsigned(305/dt);++frame) {
            v.feet=player.position();v.alive=player.health()>0;v.grounded=player.grounded();
            v.npc_hint=driver.phase()==Phase::TalkPetrus?6070:(driver.phase()==Phase::TalkAnastacia?6060:6270);
            v.recover_ready=v.recovery_active&&length(v.feet-v.recovery)<1.4f;
            auto input=driver.tick(dt,v);phases|=1u<<unsigned(driver.phase());
            if(input.exit){finished=driver.phase()==Phase::Done;break;}
            // Explicit fixture acknowledgements: no claim that this is a live ESD/UI test.
            if(input.a) {
                if(driver.phase()==Phase::Rest){v.rested=true;v.menu=true;}
                else if(driver.phase()==Phase::Talk)v.crest_done=true;
                else if(driver.phase()==Phase::TalkPetrus)v.petrus_done=true;
                else if(driver.phase()==Phase::TalkAnastacia)v.anastacia_done=true;
                else if(driver.phase()==Phase::TakeTreasure && !v.treasure_done){v.humanity_goods+=3;v.treasure_done=true;}
                else if(v.recover_ready){v.souls=v.recoverable;v.recoverable=0;v.recovery_active=false;++recovered;}
            }
            if(input.b)v.menu=false;
            PlayerInput move;const auto forward=forwardFromAngles(0,0);
            move.move_x=dot(input.direction,cross(forward,Vec3(0,1,0)));move.move_z=dot(input.direction,forward);
            for(int step=clock.advance(dt);step>0;--step) {
                const auto from=player.position();player.update(move,0,FixedStep::kStep,&adapter);
                if(falls.crossing(from,player.position()).part>=0 && player.kill()) {
                    v.recovery=safe;v.recoverable=v.souls;v.souls=0;v.recovery_active=true;++v.deaths;
                }
            }
            if(player.health()<=0) {
                dead+=dt;if(dead>4){player.setStart({spawn.x,spawn.y,spawn.z},spawn.yaw,&adapter);dead=0;}
            } else if(player.grounded()) {
                SurfaceHit h;if(adapter.ground(player.position()+Vec3(0,.15f,0),.5f,&h)&&h.normal.y>=.65f)safe=h.point;
            }
        }
        CHECK(finished);CHECK(v.souls==1234);CHECK(v.rested && !v.menu);CHECK(player.health()>0 && player.grounded());
        if(recovery) {CHECK(v.deaths==1);CHECK(recovered==1);CHECK(!v.recovery_active && v.recoverable==0);}
        else {CHECK(v.crest_done && v.petrus_done && v.anastacia_done);CHECK(v.deaths==0);CHECK(v.treasure_done && v.humanity_goods==3);CHECK(phases&(1u<<unsigned(Phase::Upstairs)));}
        std::printf("Firelink input locomotion mode=%s dt=%.6f t=%.2f phase=%u reason=%s\n",
                    recovery?"death/recovery":"NPC stairs",dt,driver.elapsed(),unsigned(driver.phase()),driver.reason());
    }
    // Player movement along the real aqueduct corridor, independent of free
    // camera and NPC navigation. Only initial placement is a fixture.
    NavMesh nav;CHECK(nav.init(&data));NavQuery query;CHECK(query.init(&nav,4096));
    const Vec3 rat(-16.723f,-33.949f,-11.753f);
    const auto& merchant=firelink_encounter::kMerchant;
    const Vec3 target=Vec3(merchant.x,merchant.y,merchant.z)+Vec3(std::sin(merchant.yaw),0,std::cos(merchant.yaw))*1.5f;
    NavPoint a,b;CHECK(nav.projectPoint(rat,1,2,NavFilter(),&a));CHECK(nav.projectPoint(target,1,2,NavFilter(),&b));
    NavPath tunnel;CHECK(query.findPath(a,b,NavFilter(),&tunnel,4096)==NavStatus::Success);
    for(float dt:{1.f/60,1.f/30,1.f/20}) {
        CharacterController player;player.setStart(rat,0,&adapter);FixedStep clock;
        unsigned waypoint=1;float elapsed=0,min_y=rat.y;
        while(waypoint<tunnel.point_count && elapsed<120 && player.health()>0) {
            Vec3 delta=tunnel.points[waypoint]-player.position();delta.y=0;
            if(length(delta)<.12f){++waypoint;continue;}
            const Vec3 direction=delta*(1.f/length(delta));
            PlayerInput input;const auto forward=forwardFromAngles(0,0);
            input.move_x=dot(direction,cross(forward,Vec3(0,1,0)));input.move_z=dot(direction,forward);
            for(int step=clock.advance(dt);step>0;--step)player.update(input,0,FixedStep::kStep,&adapter);
            if(player.position().y<min_y)min_y=player.position().y;
            elapsed+=dt;
        }
        CHECK(waypoint==tunnel.point_count);CHECK(player.health()>0 && player.grounded());
        CHECK(min_y>-34.5f);CHECK(length(player.position()-target)<.5f);
        std::printf("Aqueduct ordinary movement dt=%.6f t=%.2f waypoint=%u/%u min_y=%.4f feet=(%.4f %.4f %.4f)\n",dt,elapsed,waypoint,tunnel.point_count,min_y,player.position().x,player.position().y,player.position().z);
    }
    query.shutdown();nav.shutdown();q.shutdown();world.shutdown();freeCollision(&data);
    std::printf("Firelink locomotion: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
