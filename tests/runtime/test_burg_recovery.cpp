// Real HKX + normal controller inputs. Progression setup/UI acknowledgement is
// an explicit host fixture; runtime acceptance must still use the normal A path.
#include "gameplay/testing/burg_combat_test.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/character/player_items.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "gameplay/progression/burg_source_tables.h"
#include "engine/collision/collision_query.h"
#include "runtime/burg_transition.h"
#include "runtime/player_session.h"
#include "gameplay/testing/seam_residency_input.h"
#include <cstring>
#include <cstdio>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
struct Map {
    CollisionData data{};CollisionWorld world;CollisionQuery query;EngineWorldCollision api;
    StaticWorldCollision legacy;PlayerCollisionLayers layers;MapFallTriggers falls;
    bool load(const char* root,const char* name,uint32_t id) {
        char path[1024];std::snprintf(path,sizeof(path),"%s/%s/collision.dsc",root,name);
        if(loadCollision(path,&data)!=LoadError::None || !world.init(&data) || !query.init(&world) ||
           !api.bind(&query) || !legacy.bind(&world,&query) || !layers.bindSourceFilters(&data))return false;
        if(id==1002){if(!falls.bind(world,firelink_source::kFallParts))return false;}
        else if(!falls.bind(world,burg_source::kFallParts))return false;
        return api.setTriangleFilter(PlayerCollisionLayers::accept,&layers) &&
               legacy.setTriangleFilter(PlayerCollisionLayers::accept,&layers);
    }
    ~Map(){api.bind(nullptr);legacy.bind(nullptr);layers.clear();query.shutdown();world.shutdown();freeCollision(&data);}
};
int main(int argc,char**argv) {
    if(argc!=2)return 2;
    Map firelink,burg;CHECK(firelink.load(argv[1],"m10_02_00_00",1002));CHECK(burg.load(argv[1],"m10_01_00_00",1001));
    if(!firelink.api.valid() || !burg.api.valid())return 1;
    // The walls of light stand until the player walks through them (EMEVD 11010090); this route begins behind that.
    for(uint32_t p=0;p<burg.data.part_count;++p)
        for(const char* wall:{"o1416_0000","o1419_0000"})if(!std::strcmp(burg.data.parts[p].name,wall))burg.world.setPartEnabled(p,false);
    // What characters pass on each map: the NPC-only barrier, water, and the zone, fall and exit planes.
    for(const Map* map:{&firelink,&burg}) {
        unsigned npc_only=0,passable=0;
        for(uint32_t p=0;p<map->data.part_count;++p) {
            const unsigned filter=dsf::collPartSourceFilter(map->data.parts[p].flags);
            npc_only+=filter==11 || filter==19;passable+=!PlayerCollisionLayers::solidForPlayer(filter);
        }
        std::printf("%s passable parts=%u npc_only=%u\n",map==&burg?"burg":"firelink",passable,npc_only);
        CHECK(npc_only==1 && map->layers.count()==passable);
    }
    // Exact first blocking contact: this blue source barrier is for NPCs only.
    const Vec3 blocked(-26.42802f,-33.69989f,-7.81813f);
    const Vec3 delta=normalize(Vec3(.75843f,0,1.21087f))*.5f;
    CollisionFilter all;CollisionHit hit;
    CHECK(firelink.query.sweepCapsule(blocked+Vec3(0,.6f,0),blocked+Vec3(0,1.3f,0),.32f,delta,all,&hit));
    CHECK(hit.surface.part==45 && !std::strcmp(firelink.data.parts[hit.surface.part].name,"h7500B0_0000"));
    CHECK(firelink.world.partEnabled(45));CHECK(!firelink.layers.accepts(hit.surface.triangle));
    all.accept=PlayerCollisionLayers::accept;all.user=&firelink.layers;
    const bool other=firelink.query.sweepCapsule(blocked+Vec3(0,.6f,0),blocked+Vec3(0,1.3f,0),.32f,delta,all,&hit);
    CHECK(!other || hit.surface.part!=45); // another solid contact must remain eligible
    // Same underlying query still blocks NPCs after the filtered player query.
    CHECK(firelink.query.sweepCapsule(blocked+Vec3(0,.6f,0),blocked+Vec3(0,1.3f,0),.32f,delta,CollisionFilter(),&hit));
    for(auto* collision:{static_cast<WorldCollision*>(&firelink.api),static_cast<WorldCollision*>(&firelink.legacy)}) {
        SurfaceHit wall;CHECK(!collision->raycast(blocked+Vec3(0,.7f,0),normalize(delta),.8f,&wall));
        const Vec3 solid(-41.54051f,-33.69999f,1.62727f);
        CHECK(collision->raycast(solid+Vec3(0,.8f,0),normalize(Vec3(-1.77f,0,3.61f)),1,&wall));
        CHECK(wall.part==23); // ordinary source solid wall remains collidable
    }
    PlayerCollisionLayers invalid;CHECK(!invalid.bind(&firelink.data,1001));CHECK(invalid.count()==0);
    CHECK(!invalid.accepts(0));CHECK(!firelink.layers.accepts(firelink.data.triangle_count));
    StaticWorldCollision no_query;CHECK(no_query.bind(&firelink.world));CHECK(!no_query.setTriangleFilter(PlayerCollisionLayers::accept,&firelink.layers));
    CHECK(!no_query.bind(nullptr));
    using Phase=BurgCombatTest::Phase;
    // Physical Full failure: last movement frame overhung the old Firelink
    // floor. A bounded rollback must retain the earlier supported position.
    runtime::BurgDepartureAnchor departure;
    const Vec3 supported(-45.1860f,-33.6703f,8.4349f),overhang(-47.1106f,-33.6969f,10.6645f);
    departure.observe(supported,firelink.api);CHECK(departure.valid());
    SurfaceHit support;
    CHECK(!firelink.api.ground(overhang+Vec3(0,.4f,0),.8f,&support));
    departure.observe(overhang,firelink.api);CHECK(length(departure.position()-supported)==0);
    CHECK(firelink.api.ground(departure.position()+Vec3(0,.4f,0),.8f,&support));
    CharacterController rollback;rollback.setStart(supported,0,&firelink.api);
    const auto hp=rollback.health();
    CHECK(rollback.shortMove(departure.position(),2.204f,&firelink.api));CHECK(rollback.health()==hp&&rollback.grounded());
    // Both original HKX receiving edges, ordinary movement, same authoritative
    // controller across six handoffs. No mid-run coordinate correction.
    for(unsigned rate:{60u,30u,20u}) {
        runtime::PlayerSession session;SeamResidencyInput driver;
        uint32_t map=world_maps::Burg;auto* collision=&burg.api;
        CHECK(session.place({-49.196f,-33.5898f,11.604f},0,*collision));
        auto& controller=session.controller();unsigned transitions=0;FixedStep clock;
        for(unsigned frame=0;frame<rate*180 && !driver.complete() && !driver.failed();++frame) {
            const auto in=driver.tick(1.f/rate,map,controller.position(),controller.health()>0);
            const int steps=clock.advance(1./rate);
            for(int step=0;step<steps;++step) {
                const Vec3 before=controller.position();PlayerInput pi;
                const Vec3 forward=forwardFromAngles(0,0);
                pi.move_x=dot(in.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(in.direction,forward);
                controller.update(pi,0,FixedStep::kStep,collision);
                if(runtime::crossesBurgSeam(map,before,controller.position())) {
                    const Vec3 same=controller.position();map=map==world_maps::Burg?world_maps::Firelink:world_maps::Burg;
                    collision=map==world_maps::Burg?&burg.api:&firelink.api;
                    CHECK(session.place(same,controller.yaw(),*collision));
                    const Vec3 resolved=controller.position()-same;
                    std::printf("seam receiving placement rate=%u map=%lu collision_resolved_delta=(%.9g %.9g %.9g)\n",rate,(unsigned long)map,resolved.x,resolved.y,resolved.z);
                    // The unchanged capsule solver may depenetrate by a few
                    // float ULPs at these ~50m source coordinates.
                    CHECK(std::fabs(resolved.x)<.0001f && std::fabs(resolved.z)<.0001f);
                    CHECK(std::fabs(resolved.y)<=controller.settings().step_height);
                    CHECK(controller.grounded() && controller.health()==hp);++transitions;
                }
            }
        }
        std::printf("source receiving-edge crossings rate=%u changes=%u observations=%u complete=%u failed=%u feet=(%.7f %.7f %.7f)\n",rate,transitions,driver.crossings(),unsigned(driver.complete()),unsigned(driver.failed()),controller.position().x,controller.position().y,controller.position().z);
        CHECK(driver.complete() && !driver.failed() && transitions==6 && driver.crossings()==6);
    }
    if(std::getenv("DS_SEAM_ONLY"))return failures?1:0;
    // Failure is terminal and cannot emit an interaction after invalid observations.
    BurgCombatTest::View bad;bad.alive=true;bad.map=1801;bad.recovery_souls=321;bad.recovery_map=1001;
    BurgCombatTest rejected;CHECK(rejected.tick(.1f,bad,9).exit);bad.map=1002;
    CHECK(rejected.tick(.1f,bad,9).exit && rejected.phase()==Phase::Failed);
    BurgCombatTest empty;bad.recovery_souls=0;CHECK(empty.tick(.1f,bad,9).exit);
    BurgCombatTest dead;bad.recovery_souls=321;bad.alive=false;CHECK(dead.tick(.1f,bad,9).exit);

    for(bool legacy:{false,true})for(unsigned schedule=0;schedule<4;++schedule) {
        WorldCollision* old=legacy?static_cast<WorldCollision*>(&firelink.legacy):&firelink.api;
        WorldCollision* next=legacy?static_cast<WorldCollision*>(&burg.legacy):&burg.api;
        const auto spawn=firelink_source::kCheckpoint;
        CharacterController player;player.setStart({spawn.x,spawn.y,spawn.z},spawn.yaw,old);
        ProgressionState state;state.newGame(7);CHECK(state.initializeKnightEquipment());
        state.enterMap(1001);state.addSouls(321);CHECK(state.loseSouls({-16.9745731f,-13.3672333f,63.9349213f}));state.enterMap(1002);
        BurgCombatTest input;FixedStep clock;unsigned frame=0,pickups=0;bool crossed=false,finished=false;float elapsed=0;
        while(elapsed<180) {
            const float mixed[]={1.f/20,1.f/30,1.f/30,1.f/20,1.f/60};
            const float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:mixed[frame%5];++frame;elapsed+=dt;
            BurgCombatTest::View view;view.feet=player.position();view.alive=player.health()>0;view.grounded=player.grounded();
            view.hp=player.health();view.souls=state.souls();view.map=state.currentMap();view.checkpoint=1022960;
            view.recovery_souls=state.recovery().souls;view.recovery_map=state.snapshot().recovery_map;view.recovery=state.recovery().position;
            const auto command=input.tick(dt,view,9);auto* collision=crossed?next:old;
            if(command.a && state.recoveryOnCurrentMap() && canRecoverSouls(state,player,*collision)) {
                CHECK(state.recoverSouls()==321);++pickups;
            }
            if(command.exit){finished=input.phase()==Phase::Done;break;}
            PlayerInput move;move.move_x=command.direction.x;move.move_z=-command.direction.z;
            for(int n=clock.advance(dt);n>0;--n) {
                const auto from=player.position();player.update(move,0,FixedStep::kStep,collision);
                CHECK((crossed?burg.falls:firelink.falls).crossing(from,player.position()).part<0);
                CHECK(player.position().y>-70 && player.health()>0);
                if(!crossed && runtime::crossesBurgSeam(1002,from,player.position())) {
                    const Vec3 anchor=player.position();CHECK(player.shortMove(anchor,player.yaw(),next));
                    CHECK(length(player.position()-anchor)<.2f);CHECK(state.enterMap(1001));
                    crossed=true;collision=next;input=BurgCombatTest{}; // runtime recreates per-map driver
                }
            }
        }
        std::printf("Recovery return legacy=%u schedule=%u t=%.3f crossed=%u pickups=%u phase=%u waypoint=%u feet=(%.4f %.4f %.4f)\n",
            unsigned(legacy),schedule,elapsed,unsigned(crossed),pickups,unsigned(input.phase()),input.waypoint(),player.position().x,player.position().y,player.position().z);
        std::fflush(stdout);
        CHECK(finished && crossed && pickups==1);CHECK(state.souls()==321 && !state.hasRecovery());CHECK(player.grounded());
        CHECK(state.recoverSouls()==0);CHECK(state.souls()==321);
    }
    std::printf("Burg recovery: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
