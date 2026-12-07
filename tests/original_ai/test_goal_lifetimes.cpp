#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/original_boss.h"
#include "probe_pack.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}} while(0)

// Test Lua supplies exactly the original GOAL parameters. No actor position or
// attack is changed by the provider: all lifecycle decisions run through the FSM.
static bool load(OriginalAi& vm,const std::string& path,uint32_t id,const std::string& body) {
    const auto code="REGISTER_GOAL("+std::to_string(id)+",'LifeProbe')\n"
        "function LifeProbe_Activate(ai,goal) "+body+" end\n"
        "function LifeProbe_Interupt(ai,goal) return false end\n"
        "function OnIf_"+std::to_string(id)+"(ai,goal,code) end\n";
    const auto bytes=probePack(code.c_str(),"m18_01_00_00",id);
    {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());}
    return vm.load(path.c_str());
}

static void hollow(const std::string& path,const char* flag,bool side,int expected) {
    OriginalAi vm;
    const auto goal=std::string(side?"goal:AddSubGoal(2017,.05,0,1,30,false,":"goal:AddSubGoal(2015,.05,0,.5,0,false,-1,0,")+
        flag+");goal:AddSubGoal(2104,10,3000,0,0)";
    if(!load(vm,path,123456,goal)){CHECK(false);return;}
    OriginalHollow source;HollowAiSettings s;s.reaction_delay=0;s.detection_range=20;
    s.melee=HollowMeleePolicy::Sword;
    if(!source.attach(vm,1810201,123456,1,2)){CHECK(false);return;}
    source.configure(s);HollowAiController ai;if(!ai.init(s)){CHECK(false);return;}
    HollowAiInput in;in.dt=1.f/60;in.player={0,0,6};in.line_of_sight=true;
    HollowAiOutput out;unsigned ticks=0;
    for(;ticks<30 && !out.completed_goal;++ticks)out=ai.update(in);
    CHECK(out.completed_goal==(side?2017u:2015u));CHECK(out.goal_result==expected);
    const int completed_result=out.goal_result;
    CHECK(!source.error());
    if(expected==1) {
        for(unsigned i=0;i<4 && !out.may_attack;++i)out=ai.update(in);
        CHECK(out.may_attack && out.attack_clip==3000 && source.decisions()==1);
    }
    std::printf("Hollow %s flag=%s result=%d ticks=%u\n",side?"Side":"Approach",flag,completed_result,ticks);
}

static void cancelMovement(const std::string& path,bool dead) {
    OriginalAi vm;
    if(!load(vm,path,123456,"goal:AddSubGoal(2015,10,0,.5,0,false,-1,0,true);goal:AddSubGoal(2104,10,3000,0,0)")) {
        CHECK(false);return;
    }
    OriginalHollow source;HollowAiSettings s;s.reaction_delay=0;s.detection_range=20;s.melee=HollowMeleePolicy::Sword;
    if(!source.attach(vm,1810201,123456,1,2)){CHECK(false);return;}
    source.configure(s);HollowAiController ai;if(!ai.init(s)){CHECK(false);return;}
    HollowAiInput in;in.dt=1.f/60;in.player={0,0,6};in.line_of_sight=true;
    HollowAiOutput out;
    for(unsigned i=0;i<8;++i)out=ai.update(in);
    CHECK(out.state==HollowAiState::Tactic && out.move);
    in.dead=dead;in.navigation_failed=!dead;out=ai.update(in);
    CHECK(!out.may_attack);
    if(dead)CHECK(out.state==HollowAiState::Dead && !out.move);
    else CHECK(out.completed_goal==2015 && out.goal_result==-1);
    in.navigation_failed=false;
    for(unsigned i=0;i<3;++i)CHECK(!ai.update(in).may_attack);
    if(dead) {
        in.dead=false;ai.reset(in.home);
        for(unsigned i=0;i<8;++i)out=ai.update(in);
        CHECK(out.state==HollowAiState::Tactic && out.move && !out.may_attack);
    }
    CHECK(!source.error());
}

static void emptyCallback(const std::string& path) {
    OriginalAi vm;if(!load(vm,path,123456,"goal:AddSubGoal(1000,0,1)")){CHECK(false);return;}
    OriginalHollow source;HollowAiSettings s;s.reaction_delay=.25f;s.detection_range=20;
    if(!source.attach(vm,1810201,123456,1,2)){CHECK(false);return;}
    source.configure(s);HollowAiController ai;if(!ai.init(s)){CHECK(false);return;}
    HollowAiInput in;in.dt=1.f/60;in.player={0,0,6};in.line_of_sight=true;
    HollowAiOutput out;
    for(unsigned tick=0;tick<60 && !source.decisions();++tick)out=ai.update(in);
    CHECK(source.decisions()==1 && source.ifCalls()==1);
    CHECK(out.state==HollowAiState::Chase && !out.move && !out.may_attack);
    for(unsigned decision=2;decision<=5;++decision) {
        out=ai.update(in);
        CHECK(source.decisions()==decision && source.ifCalls()==decision);
        CHECK(out.state==HollowAiState::Chase && !out.move && !out.may_attack);
    }
    CHECK(!source.error());
}

// Captured runtime chain: LeaveTarget expires in a crowd, then a fresh source
// decision owns the next action. This is not another acquisition of the player.
static void sourceContinuation(const std::string& path,bool failed,bool navigation,bool visible=true) {
    OriginalAi vm;
    const std::string first=failed?"goal:AddSubGoal(2016,.1,0,3,0,true,-1)":
        "goal:AddSubGoal(2000,.1)";
    CHECK(load(vm,path,123456,"if ai:GetNumber(0)==0 then ai:SetNumber(0,1);"+first+
        ";goal:AddSubGoal(2104,10,3001,0,0) else goal:AddSubGoal(2104,10,3000,0,0) end"));
    OriginalHollow source;HollowAiSettings s;s.reaction_delay=.25f;s.detection_range=20;
    s.melee=HollowMeleePolicy::Sword;CHECK(source.attach(vm,1810201,123456,1,2));source.configure(s);
    HollowAiController ai;CHECK(ai.init(s));
    HollowAiInput in;in.dt=1.f/30;in.player={0,0,1};in.line_of_sight=true;
    HollowAiOutput out;
    for(unsigned i=0;i<30 && !source.decisions();++i)out=ai.update(in);
    CHECK(source.decisions()==1 && out.state==HollowAiState::Tactic);
    // Preserve the actual initial reaction delay, then no new Alert on child end.
    CHECK(out.completed_goal==0);
    in.navigation_failed=navigation;
    in.line_of_sight=visible;
    for(unsigned i=0;i<10 && !out.completed_goal;++i)out=ai.update(in);
    CHECK(out.completed_goal==(failed?2016u:2000u));CHECK(out.goal_result==(failed?-1:1));
    CHECK(out.state!=HollowAiState::Alert);
    if(visible) {
        CHECK(out.may_attack && out.attack_clip==(failed?3000u:3001u));
        CHECK(source.decisions()==(failed?2u:1u));
    } else {
        CHECK(!out.may_attack && source.decisions()==1);
        in.navigation_failed=false;in.line_of_sight=true;out=ai.update(in);
        CHECK(out.may_attack && out.attack_clip==3000 && source.decisions()==2);
    }
    CHECK(!source.error());
    in.dead=true;out=ai.update(in);CHECK(!out.may_attack && out.state==HollowAiState::Dead);
}

static void animationContinuation(const std::string& path) {
    OriginalAi vm;CHECK(load(vm,path,123456,
        "goal:AddSubGoal(2104,10,3000,0,0);goal:AddSubGoal(2000,.3);goal:AddSubGoal(2104,10,3001,0,0)"));
    OriginalHollow source;HollowAiSettings s;s.reaction_delay=0;s.detection_range=20;
    CHECK(source.attach(vm,1810201,123456,1,2));source.configure(s);
    HollowAiController ai;CHECK(ai.init(s));
    HollowAiInput in;in.dt=1.f/30;in.player={0,0,1};in.line_of_sight=true;
    HollowAiOutput out;for(unsigned i=0;i<8 && !out.may_attack;++i)out=ai.update(in);
    CHECK(out.attack_clip==3000 && out.may_attack);
    in.attack_active=true;in.animation=3000;out=ai.update(in);
    in.attack_finished=in.attack_hit=true;out=ai.update(in); // confirmed hit: success retains the queued Wait
    in.attack_active=in.attack_finished=in.attack_hit=false;in.recovering=true;out=ai.update(in);
    CHECK(out.state==HollowAiState::Recover && !out.may_attack);
    in.recovering=false;out=ai.update(in);
    CHECK(out.state==HollowAiState::Tactic && ai.sourceGoal()==2000 && !out.move && !out.may_attack);
    CHECK(ai.sourceRemaining()>=.299f); // do not debit the predecessor's dt or remove legal Wait
    for(unsigned i=0;i<8;++i)CHECK(!ai.update(in).may_attack);
    for(unsigned i=0;i<3 && !out.may_attack;++i)out=ai.update(in);
    CHECK(out.may_attack && out.attack_clip==3001 && source.decisions()==1);
    CHECK(!source.error());
}

static void boss(const std::string& path,const char* flag,bool side,int expected) {
    OriginalAi vm;
    const auto goal=std::string(side?"goal:AddSubGoal(2017,.05,0,1,30,false,":"goal:AddSubGoal(2015,.05,0,.5,0,false,-1,0,")+
        flag+");goal:AddSubGoal(2104,10,3000,0,0)";
    if(!load(vm,path,223200,goal)){CHECK(false);return;}
    OriginalBoss source;AsylumDemonController ai;
    if(!source.attach(vm,ai)){CHECK(false);return;}
    ai.reset();CHECK(ai.enterEncounter() && ai.beginEntrance());
    AsylumDemonInput in;in.dt=1.f/60;in.boss_feet={3.1f,198,18.7f};
    in.player_feet=in.boss_feet+ds::Vec3(0,0,6);in.target_distance=5;
    in.target_distance_known=true;in.source_regions_valid=in.balcony_clips_available=true;
    in.player_in_arena=true;in.regions=Arena|Ground;in.clip_id=9060;in.clip_finished=true;
    ai.update(in);in.clip_id=0;in.clip_finished=false;
    AsylumDemonCommand out;
    for(unsigned tick=0;tick<30 && out.source_event==AsylumGoalEvent::None;++tick) {
        source.advance(in.dt);out=ai.update(in);if(out.play_clip)in.clip_id=out.clip_id;
    }
    CHECK(out.source_goal==(side?2017u:2015u));
    CHECK(out.source_event==(expected==1?AsylumGoalEvent::Completed:AsylumGoalEvent::Expired));
    CHECK(!source.error());
    if(expected==1) {
        for(unsigned tick=0;tick<4 && in.clip_id!=3000;++tick) {
            out=ai.update(in);if(out.play_clip)in.clip_id=out.clip_id;
        }
        CHECK(in.clip_id==3000 && source.decisions()==1);
    }
}


// A projection request issued after source admission can fail immediately. The
// one-shot event belongs to this goal on its first positive scheduler tick.
static void firstNavigationFailure(const std::string& path,float dt) {
    OriginalAi vm;CHECK(load(vm,path,123456,
        "if ai:GetNumber(0)==0 then ai:SetNumber(0,1);goal:AddSubGoal(2017,3.2,0,1,45,false,true);"
        "goal:AddSubGoal(2104,10,3000,0,0) else goal:AddSubGoal(2000,1) end"));
    OriginalHollow source;HollowAiSettings s;s.reaction_delay=0;s.detection_range=20;
    CHECK(source.attach(vm,1810201,123456,1,2));source.configure(s);
    HollowAiController ai;CHECK(ai.init(s));HollowAiInput in;in.dt=dt;in.player={0,0,2};in.line_of_sight=true;
    HollowAiOutput out;for(unsigned i=0;i<30 && ai.sourceGoal()!=2017;++i)out=ai.update(in);
    CHECK(ai.sourceGoal()==2017 && out.state==HollowAiState::Tactic && source.decisions()==1);
    in.navigation_failed=true;out=ai.update(in);in.navigation_failed=false;
    CHECK(out.completed_goal==2017 && out.goal_result==-1);
    CHECK(!out.may_attack && ai.sourceGoal()==2000 && source.decisions()==2);
    CHECK(!source.error());
}

// A combat interrupt can replace a movement goal before this tick's switch.
// An old request failure must not cancel that freshly admitted replacement.
struct ReplacementProbe {
    static bool next(void*,const HollowAiInput&,HollowMeleePlan& p) {
        p.source_goal=2017;p.tactic=HollowTactic::Side;p.angle=.5f;p.duration=10;return true;
    }
    static bool interrupt(void*,const HollowAiInput&,uint32_t mask,HollowMeleePlan& p,bool& handled) {
        handled=bool(mask&HollowDamaged);if(handled)next(nullptr,HollowAiInput{},p);return true;
    }
};
static void replacementNavigationFailure(float dt) {
    HollowAiSettings s;s.reaction_delay=0;s.source_plan=ReplacementProbe::next;s.source_interrupt=ReplacementProbe::interrupt;
    HollowAiController ai;CHECK(ai.init(s));HollowAiInput in;in.dt=dt;in.player={0,0,2};in.line_of_sight=true;
    HollowAiOutput out;for(unsigned i=0;i<30 && ai.sourceGoal()!=2017;++i)out=ai.update(in);
    CHECK(ai.sourceGoal()==2017);
    in.navigation_failed=true;in.combat_events=HollowDamaged;out=ai.update(in);
    CHECK(out.cancel_attack && !out.completed_goal && out.state==HollowAiState::Tactic);
    in.combat_events=0;out=ai.update(in);
    CHECK(out.completed_goal==2017 && out.goal_result==-1);
}

int main(int argc,char** argv) {
    char tmp[]="/tmp/ds-goal-lifetimes-XXXXXX";if(!mkdtemp(tmp))return 2;
    const auto path=std::string(tmp)+"/goals.dai";
    {
        OriginalGoal g;g.count=1;g.params[0]=-1;
        CHECK(originalGoalTruthy(g,0) && !originalGoalPositive(g,0));
        g.params[0]=0;CHECK(originalGoalTruthy(g,0) && !originalGoalPositive(g,0));
        g.boolean_mask=1;CHECK(!originalGoalTruthy(g,0));
        g.params[0]=1;CHECK(originalGoalTruthy(g,0) && originalGoalPositive(g,0));
        g.nil_mask=1;CHECK(!originalGoalTruthy(g,0) && !originalGoalPositive(g,0));
        g.count=255;CHECK(!originalGoalTruthy(g,12) && !originalGoalPositive(g,32));
    }
    {
        OriginalAi vm;CHECK(load(vm,path,123456,"goal:AddSubGoal(2000,0);goal:AddSubGoal(1000,0,1)"));
        OriginalHollow source;HollowAiSettings s;
        CHECK(source.attach(vm,1810201,123456,1,2));source.configure(s);
        HollowMeleePlan plan;HollowAiInput in;in.player={0,0,6};
        CHECK(s.source_plan(&source,in,plan) && plan.source_goal==2000);
        s.source_complete(&source,1);
        CHECK(s.source_plan(&source,in,plan) && !plan.source_goal && plan.duration==0);
        CHECK(source.decisions()==1 && source.ifCalls()==1);
    }
    if(argc==2 && std::string(argv[1])=="--navigation-failure-only") {
        for(float dt:{1.f/30,1.f/60}){firstNavigationFailure(path,dt);replacementNavigationFailure(dt);}
        std::filesystem::remove_all(tmp);
        std::printf("First navigation failure: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    for(bool side:{false,true})for(const char* flag:{"true","false","nil","0"}) {
        // ApproachTarget's Lua if treats numeric0 as true; native SidewayMove
        // uses GetParam(4)>0 and therefore treats numeric0 as false.
        const int expected=std::string(flag)=="true"||(!side&&std::string(flag)=="0")?1:-1;
        hollow(path,flag,side,expected);boss(path,flag,side,expected);
    }
    for(float dt:{1.f/30,1.f/60}){firstNavigationFailure(path,dt);replacementNavigationFailure(dt);}
    cancelMovement(path,false);cancelMovement(path,true);
    emptyCallback(path);
    sourceContinuation(path,false,false);
    sourceContinuation(path,true,false);
    sourceContinuation(path,true,true);
    sourceContinuation(path,true,true,false);
    animationContinuation(path);
    std::filesystem::remove_all(tmp);
    std::printf("Source GOAL lifetimes: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
