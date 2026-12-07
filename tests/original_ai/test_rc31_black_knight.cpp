#include "gameplay/ai/original_ai.h"
#include "gameplay/ai/original_hollow.h"
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace ds; using namespace ds::gameplay;
static unsigned checks;
#define CHECK(x) do { ++checks; if(!(x)) { std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x); std::abort(); } } while(0)
static HollowMeleePlan waitPlan;
static bool sourcePlan(void*,const HollowAiInput&,HollowMeleePlan& out){out=waitPlan;return true;}
static void retention(HollowAiSettings settings,bool expected,int loss=0) {
    settings.reaction_delay=0;settings.source_context=nullptr;settings.source_plan=sourcePlan;
    settings.source_interrupt=nullptr;settings.source_complete=nullptr;settings.source_reset=nullptr;
    settings.require_source_plan=true;
    waitPlan={};waitPlan.tactic=HollowTactic::Wait;waitPlan.duration=.1f;
    HollowAiController ai;CHECK(ai.init(settings));ai.reset({});
    HollowAiInput in;in.dt=1.f/30;in.home=in.feet={};in.player={0,0,1.74f};
    in.player_alive=true;in.line_of_sight=true;
    // Retention must not grant initial acquisition through the actor's back.
    in.yaw=3.14159265f;
    for(int i=0;i<120;++i)CHECK(!ai.update(in).target_visible);
    in.yaw=0;
    for(int i=0;i<15;++i)CHECK(ai.update(in).target_visible);
    in.yaw=3.14159265f;
    if(loss==1)in.line_of_sight=false;
    if(loss==2)in.player.z=7;
    if(loss==3){in.feet.z=80;in.player.z=81.74f;}
    bool home=false;
    for(int i=0;i<150;++i){
        const auto out=ai.update(in);home|=out.state==HollowAiState::ReturnHome;
        if(expected)CHECK(out.target_visible && out.state!=HollowAiState::ReturnHome);
    }
    CHECK(expected ? !home : home);
}
int main(int argc,char** argv){
    CHECK(argc==2);const std::string root=argv[1];
    OriginalAi vm;CHECK(vm.load((root+"/ai/original.dai").c_str()));
    CHECK(vm.loadData((root+"/ai/original.aip").c_str(),"m10_01_00_00"));
    OriginalHollow source;
    CHECK(source.attach(vm,1010350,279000,279000,2,false,"m10_01_00_00","c2792_0000"));
    HollowAiSettings settings;source.configure(settings);
    CHECK(settings.retained_target_range==6 && settings.retained_home_range==75);
    // Real source Lua, including off-NVM observations from the physical failure.
    HollowAiInput in;in.dt=1.f/30;in.home=in.feet={7.7f,-15.733f,100};
    in.player={9.44f,-15.733f,100};in.player_alive=true;in.line_of_sight=true;
    in.player_radius=.32f;in.health_ratio=.2f;in.player_guarding=true;
    for(unsigned i=0;i<120;++i){
        in.nav_valid[0]=in.nav_valid[1]=(i%3==0);
        in.nav_flags[0]=(i%2)?0x0100:0;in.nav_flags[1]=0;
        in.yaw=float(i%9)*.4f;in.player.z=100+float(i%5);
        source.advance(in.dt);HollowMeleePlan plan;
        CHECK(settings.source_plan(settings.source_context,in,plan));
        CHECK(source.error()==nullptr && plan.unsupported_action!=UINT32_MAX);
        settings.source_complete(settings.source_context,1);
    }
    CHECK(source.decisions()>10);
    retention(settings,true);
    retention(settings,false,1);
    retention(settings,false,2);
    retention(settings,false,3);
    HollowAiSettings ordinary;retention(ordinary,false);
    // Original Leave remains a retreat, rather than a fabricated attack.
    waitPlan={};waitPlan.tactic=HollowTactic::Leave;waitPlan.source_goal=2016;
    waitPlan.reach=4;waitPlan.duration=5;
    settings.source_context=nullptr;settings.source_plan=sourcePlan;
    settings.source_interrupt=nullptr;settings.source_complete=nullptr;settings.source_reset=nullptr;
    settings.reaction_delay=0;
    HollowAiController retreat;CHECK(retreat.init(settings));retreat.reset({});
    in={};in.dt=1.f/30;in.player_alive=in.line_of_sight=true;in.player={0,0,1.74f};
    bool left=false;
    for(int i=0;i<30;++i){const auto out=retreat.update(in);left|=out.source_retreat && out.move;}
    CHECK(left);
    std::printf("RC31 Black Knight: %u checks PASS; original Lua NVM misses, acquisition/retention/LOS/range/home/retreat\n",checks);
}
