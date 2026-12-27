#include "gameplay/testing/crow_world_input.h"
#include "gameplay/testing/crow_return_input.h"
#include "engine/anim/character.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"line%d %s\n",__LINE__,#x);}}while(0)
int main(int argc,char**argv) {
    if(argc!=2)return 2;const std::string root=std::string(argv[1])+"/maps/m10_02_00_00/";
    CollisionData data;CollisionBvh bvh;CollisionWorld world;CollisionQuery query;CollisionQueryConfig config;
    CHECK(loadCollision((root+"collision.dsc").c_str(),&data)==LoadError::None);
    CHECK(loadCollisionBvh((root+"collision.bvh").c_str(),data,&bvh)==LoadError::None);config.bvh=&bvh;
    CHECK(world.init(&data));MapFallTriggers falls;CHECK(falls.bind(world,firelink_source::kFallParts));CHECK(query.init(&world,config));
    EngineWorldCollision collision;CHECK(collision.bind(&query));PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&data));
    CHECK(collision.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
    CharacterData character{};
    CHECK(loadCharacter((root+"chars/c0000/c0000.dsa").c_str(),&character)==LoadError::None);
    CharacterController::ActionClip clips[3]{};
    for(unsigned i=0;i<3;++i) {
        for(unsigned j=0;j<character.anim_count;++j)if(character.anims[j].id==7815+i) {
            clips[i].clip_id=7815+i;clips[i].duration=character.anims[j].duration;
        }
        CHECK(clips[i].clip_id==7815+i && clips[i].duration>0);
    }
    for(unsigned schedule=0;schedule<5;++schedule) {
        ProgressionState progression;progression.newGame();CHECK(progression.initializeKnightEquipment());
        const auto revision=progression.revision();CombatSettings native;applyKnightResources(progression.weapon(),progression.shield(),&native,progression.stats());
        CharacterController player;player.setResourceMaximums(progression.stats().maxHealth(),float(progression.stats().maxStamina()));player.setCombatSettings(native);
        const auto& start=firelink_source::kCheckpoint;player.setStart({start.x,start.y,start.z},start.yaw,&collision);
        CrowWorldInput driver;FixedStep clock;float simulated=0,elapsed=0;unsigned frames=0,jumps=0;float minimum_sp=player.stamina();bool queued_jump=false,checked_support_loss=false;
        for(;frames<18000 && !driver.complete() && !driver.failed();++frames) {
            const float mixed[]={1.f/120,1.f/60,1.f/30,1.f/20,.1f,.2f};
            const float dt=schedule<3?1.f/(schedule==0?60: schedule==1?30:20):schedule==3?1.f/30:mixed[frames%6];
            elapsed+=dt;
            CrowWorldInput::View view{player.position(),player.state(),player.health()>0,player.grounded()};
            if(!checked_support_loss && driver.phase()==CrowWorldInput::Phase::Prepare) {
                // Fault-inject only a copy of the observer, leaving the actual
                // route/controller untouched. A lost-support sample must fail
                // explicitly rather than request a retroactive jump.
                auto interrupted=driver;auto unsupported=view;unsupported.grounded=false;
                const float preparation=float(crow_world_route::kSteps[driver.waypoint()].prepare)/60;
                const auto denied=interrupted.tick(preparation,unsupported);
                CHECK(denied.exit && !denied.jump && interrupted.failed());
                CHECK(std::string(interrupted.reason())=="jump-support-lost");
                CHECK(interrupted.jumps()==driver.jumps());checked_support_loss=true;
            }
            const auto request=driver.tick(simulated,view);queued_jump|=request.jump;PlayerInput input;
            const float yaw=schedule>=3?1.4f:0;const auto forward=forwardFromAngles(yaw,0),right=cross(forward,Vec3(0,1,0));
            input.move_x=dot(request.direction,right);input.move_z=dot(request.direction,forward);input.run=request.run;input.jump=queued_jump;
            const int steps=clock.advance(dt);simulated=float(steps)*FixedStep::kStep;
            for(int n=0;n<steps;++n) {
                const auto before=player.position();const auto state=player.state();player.update(input,yaw,FixedStep::kStep,&collision);input.jump=queued_jump=false;
                jumps+=state!=CharacterState::Jumping && player.state()==CharacterState::Jumping;
                if(falls.crossing(before,player.position()).part>=0)player.kill();minimum_sp=std::min(minimum_sp,player.stamina());
            }
        }
        std::printf("crow world schedule=%u frames=%u t=%.3f step=%u phase=%u reason=%s jumps=%u/%u hp=%.3f sp_min=%.3f feet=(%.7f %.7f %.7f) nest=%u\n",
            schedule,frames,elapsed,driver.waypoint(),unsigned(driver.phase()),driver.reason(),jumps,driver.jumps(),player.health(),minimum_sp,
            player.position().x,player.position().y,player.position().z,unsigned(CrowNest::inside(1002,player.position())));
        CHECK(driver.complete());CHECK(!driver.failed());CHECK(player.health()==100 && player.grounded());CHECK(CrowNest::inside(1002,player.position()));
        CHECK(progression.revision()==revision);CHECK(!progression.flag(11020300) && !progression.flag(11020302));
        CHECK(jumps==driver.jumps());
        CHECK(checked_support_loss);
    }
    // The actual return driver must reach the real nest before requesting A.
    // Real source action clips then own enter/hold/depart. This is a host
    // controller/event integration check, not evidence of movie/map playback.
    for(bool returned_before:{false,true}) {
        ProgressionState progression;progression.newGame();CHECK(progression.initializeKnightEquipment());
        if(returned_before)CHECK(progression.setFlag(11020000));
        const auto revision=progression.revision();CombatSettings native;
        applyKnightResources(progression.weapon(),progression.shield(),&native,progression.stats());
        CharacterController player;player.setResourceMaximums(progression.stats().maxHealth(),float(progression.stats().maxStamina()));player.setCombatSettings(native);
        const auto& start=firelink_source::kCheckpoint;player.setStart({start.x,start.y,start.z},start.yaw,&collision);
        CrowReturnInput driver;CrowNest nest;CHECK(nest.configure(clips));FixedStep clock;
        unsigned taps=0,enters=0,holds=0;bool queued_jump=false;float elapsed=0;
        for(unsigned frame=0;frame<6000 && !nest.departureReady() && !driver.failed();++frame) {
            const float dt=1.f/30;elapsed+=dt;
            CrowReturnInput::View view{player.position(),1002,player.health()>0,player.grounded(),
                nest.available(1002,progression,player),nest.phase(),player.state()};
            const auto request=driver.tick(dt,view,6);CHECK(!request.exit);
            if(request.a) {
                CHECK(driver.world().complete());CHECK(CrowNest::inside(1002,player.position()));
                CHECK(nest.interact(1002,progression,player));++taps;
            }
            queued_jump|=request.jump;PlayerInput input;
            input.move_x=request.direction.x;input.move_z=-request.direction.z;
            input.run=request.run;input.jump=queued_jump;
            const int steps=clock.advance(dt);
            for(int n=0;n<steps;++n) {
                const auto before=player.position();player.update(input,0,FixedStep::kStep,&collision);input.jump=queued_jump=false;
                if(falls.crossing(before,player.position()).part>=0)player.kill();
                enters+=player.actionClipId()==7815;holds+=player.actionClipId()==7816;
                nest.tick(FixedStep::kStep,false,progression,player);
            }
            driver.simulated(float(steps)*FixedStep::kStep);
        }
        CHECK(driver.world().complete() && !driver.failed());CHECK(nest.departureReady());CHECK(nest.departureScene()==100230);
        CHECK(taps==1 && enters>0 && holds>0);CHECK(player.health()==100 && player.grounded());
        CHECK(!progression.flag(11020300) && !progression.flag(11020302));CHECK(progression.revision()==revision);
        std::printf("crow integrated returned_before=%u t=%.3f taps=%u enter_ticks=%u hold_ticks=%u scene=%u\n",
            unsigned(returned_before),elapsed,taps,enters,holds,nest.departureScene());
        // Read-only arrival observation follows the existing bounded exit.
        CrowReturnInput::View arrival{player.position(),1801,true,true,false,CrowNest::Phase::Idle,CharacterState::Idle};
        bool exited=false;for(unsigned n=0;n<300 && !exited;++n)exited=driver.tick(1.f/30,arrival,6).exit;
        CHECK(exited && !driver.failed());
    }
    {
        const char* data_path="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/a514d089d817b1b2";
        const char* save_path="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m6-c31-test";
        CHECK(CrowReturnInput::fixture(6,data_path,save_path));CHECK(!CrowReturnInput::fixture(0,data_path,save_path));
        CHECK(!CrowReturnInput::fixture(7,data_path,save_path));CHECK(!CrowReturnInput::fixture(6,"romfs:/",save_path));
        CHECK(!CrowReturnInput::fixture(6,data_path,"sdmc:/3ds/DarkSouls3DS/save"));
        CrowWorldInput driver;CrowWorldInput::View view{{-47,-59,-53},CharacterState::Idle,true,true};
        const auto first=driver.tick(1.f/60,view);const auto held=driver.tick(0,view);
        CHECK(length(first.direction-held.direction)==0 && first.run==held.run && !held.jump);
        CHECK(!driver.tick(-1,view).jump && !driver.tick(NAN,view).jump);
        CrowWorldInput blocked;bool exited=false;
        for(unsigned n=0;n<1000 && !exited;++n)exited=blocked.tick(1.f/30,view).exit;
        CHECK(exited && blocked.failed());CHECK(std::string(blocked.reason())=="waypoint-blocked");
        CrowWorldInput dead;view.alive=false;CHECK(dead.tick(1.f/30,view).exit && dead.failed());
        CHECK(std::string(dead.reason())=="invalid-player");
        CrowReturnInput wrong_map;CrowReturnInput::View wrong{view.feet,1801,true,true,false,CrowNest::Phase::Idle,CharacterState::Idle};
        for(unsigned n=0;n<90;++n)wrong_map.tick(1.f/30,wrong,6);
        CHECK(wrong_map.failed());
    }
    freeCharacter(&character);
    query.shutdown();world.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);
    std::printf("Crow world route: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
