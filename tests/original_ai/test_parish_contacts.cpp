#include "gameplay/ai/original_hollow.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/npc_guard.h"
#include "gameplay/combat/npc_attack.h"
#include "gameplay/combat/npc_projectiles.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/character_volumes.h"
#include "engine/anim/character.h"
#include "runtime/player_session.h"
#include <cstdio>
#include <string>
#include <set>
#include <cmath>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
static int clipIndex(const CharacterData& c,uint32_t id){for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==id)return int(i);return -1;}
#include "source_encounter_fixture.inc"
// Read both home regions and the long-distance 3003 -> approach -> 3008 queue
// through the same source bridge used by the runtime.
static void boarPlans(const char* root) {
    const auto* npc=parish_special::byKey(1010310);
    OriginalAi vm;
    CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));
    CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),"m10_01_00_00"));
    if(!npc || !vm.data()){CHECK(false);return;}
    Vec3 home,closed_home;
    CHECK(vm.data()->point(1012772,home));
    CHECK(vm.data()->point(1012773,closed_home));
    auto run=[&](int request,Vec3 feet,Vec3 player,const Vec3* destination) {
        OriginalHollow bridge;HollowAiSettings s;
        CHECK(bridge.attach(vm,npc->entity,npc->profile.goal,npc->profile.think,s.attack_range,
                            npc->profile.admirer,"m10_01_00_00",npc->part));
        bridge.configure(s);
        HollowAiInput in;in.feet=feet;in.home=home;in.player=player;in.player_radius=.32f;
        in.event_request[0]=request;in.nav_valid[0]=in.nav_valid[1]=true;
        HollowMeleePlan plan;
        CHECK(s.source_plan(s.source_context,in,plan));
        if(destination) {
            CHECK(plan.count==0 && plan.tactic==HollowTactic::MovePoint);
            CHECK(length(plan.destination-*destination)<.0001f);
        } else {
            CHECK(plan.count==1 && plan.clips[0]==3003);
            s.source_complete(s.source_context,1);
            CHECK(s.source_plan(s.source_context,in,plan));
            CHECK(plan.count==0 && plan.tactic==HollowTactic::ApproachPlayer && plan.reach==8);
            s.source_complete(s.source_context,1);
            CHECK(s.source_plan(s.source_context,in,plan));
            CHECK(plan.count==1 && plan.clips[0]==3008);
        }
        CHECK(!bridge.error() && bridge.unsupported()==0);
    };
    run(0,home,home+Vec3(0,0,16),nullptr);
    run(-1,home+Vec3(0,0,4),Vec3(),&home);
    run(1,closed_home+Vec3(0,0,4),home,&closed_home);
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    boarPlans(argv[1]);
    for(const auto& source:parish_special::kNpcs)sourceActor(argv[1],source,"m10_01_00_00",true);
    std::printf("Parish source contacts: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
