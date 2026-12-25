#include "gameplay/ai/original_ai.h"
#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/original_boss.h"
#include "probe_pack.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <filesystem>
#include <fstream>
using namespace ds::gameplay;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line %d: %s (%s)\n",__LINE__,#x,vm.error());return 1;}}while(0)
#include "test_conditionals.inc"
#include "test_combat_reactions.inc"
#include "test_attack_facing.inc"
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    OriginalAi vm;
    CHECK(vm.load(argv[1]));CHECK(vm.records()==619);
    uint32_t compiled=0;CHECK(vm.validateAll(compiled));CHECK(compiled==310);
    std::printf("Original Lua chunks validated: %u\n",compiled);
    for(uint32_t goal: {250000u,250001u,250004u,250005u,255001u,223200u}) {
        const int actor=vm.attach("m18_01_00_00",1810000+goal,goal,goal==250005 ? 250021 : goal);
        CHECK(actor>=0);
        for(int i=0;i<100;++i) {
            OriginalAiInput in;in.distance=float(i%20);in.seconds=float(i);in.regions[0]=1812990;in.region_count=1;
            OriginalGoalPlan p;CHECK(vm.decide(actor,in,p));CHECK(p.count<=24);
            if(i==0)std::printf("goal=%u action=%d native goals=%u\n",goal,p.action,p.count);
        }
    }
    std::printf("Lua bytes after 600 decisions: %zu\n",vm.memoryBytes());
    AsylumDemonController boss;OriginalBoss boss_source;CHECK(boss_source.attach(vm,boss));
    boss.reset();CHECK(boss.enterEncounter());CHECK(boss.beginEntrance());
    AsylumDemonInput bi;bi.dt=1.f/30;bi.source_regions_valid=true;bi.balcony_clips_available=true;
    bi.regions=Arena|Ground;bi.clip_id=9060;bi.clip_finished=true;bi.player_feet=ds::Vec3(0,0,1);bi.target_distance=1;
    boss.update(bi);uint32_t boss_attacks=0;
    for(int frame=0;frame<1200;++frame) {
        boss_source.advance(bi.dt);auto cmd=boss.update(bi);
        if(cmd.play_clip){bi.clip_id=cmd.clip_id;if(cmd.clip_id>=3000&&cmd.clip_id<3100)++boss_attacks;}
        CHECK(!boss_source.error());
    }
    CHECK(boss_source.decisions()>0&&boss_attacks>0);
    CHECK(boss.takeDamage(1000));CHECK(boss.state()==AsylumDemonState::Dying);
    boss.resetAfterPlayerDeath();CHECK(boss.hp()==813);
    std::printf("Boss source decisions=%u attacks=%u\n",boss_source.decisions(),boss_attacks);
    // Adapters use the existing FSM, including death/reset and source post-action queue order.
    for(uint32_t goal: {250000u,250001u,250004u,250005u,255001u}) {
        OriginalHollow source;HollowAiSettings settings;settings.reaction_delay=0;
        settings.melee=goal==250004?HollowMeleePolicy::Passive:goal==250001?HollowMeleePolicy::Torch:goal==255001?HollowMeleePolicy::Heavy:HollowMeleePolicy::Sword;
        if(goal==250005){settings.ranged=true;settings.melee=HollowMeleePolicy::Legacy;settings.attack_range=settings.approach_range=30;}
        CHECK(source.attach(vm,goal+1900000,goal,goal==250005?250020:goal,settings.attack_range));
        source.configure(settings);HollowAiController ai;CHECK(ai.init(settings));
        HollowAiInput in;in.dt=1.f/30;in.line_of_sight=true;in.player=ds::Vec3(0,0,0.5f);
        uint32_t clips=0,requests=0,retreats=0;bool active=false;float time=0;
        for(int frame=0;frame<3600;++frame) {
            source.advance(in.dt);in.attack_active=active;in.attack_finished=active&&time>=0.4f;
            auto out=ai.update(in);
            if(out.source_retreat){++retreats;CHECK(out.preferred_range>0&&!out.may_attack);}
            if(out.may_attack && (!active||out.combo_continue)){active=true;time=0;++clips;}
            else if(in.attack_finished){active=false;time=0;}
            if(active)time+=in.dt;
            if(out.state==HollowAiState::Approach)++requests;
            if(goal==250004)CHECK(!out.may_attack);
            CHECK(!source.error());
        }
        CHECK(source.decisions()>0);if(goal!=250004)CHECK(clips>0&&requests>0);
        else CHECK(retreats>0);
        in.dead=true;auto dead=ai.update(in);CHECK(dead.state==HollowAiState::Dead&&!dead.may_attack);
        ai.reset(ds::Vec3());CHECK(ai.state()==HollowAiState::Idle);
        std::printf("FSM goal=%u decisions=%u attacks=%u unsupported=%u\n",goal,source.decisions(),clips,source.unsupported());
    }
    // Twelve additional real-script environments interleave decisions in the same VM.
    // This tests isolation/capacity, not navigation or a physical group-combat acceptance run.
    for(int i=0;i<12;++i) {
        const int a=vm.attach("m18_01_00_00",1810201+i,250000,250004);CHECK(a>=0);
        for(int tick=0;tick<30;++tick) {
            OriginalAiInput observation;observation.distance=0.5f+float(tick%12);
            observation.admirer=true;observation.seconds=float(tick);OriginalGoalPlan plan;
            CHECK(vm.decide(a,observation,plan)&&plan.count>0);
        }
    }
    CHECK(vm.attach("m18_01_00_00",1,250000,250004)<0);
    CHECK(vm.memoryBytes()<6*1024*1024);
    std::printf("24 isolated real-script contexts within cap: %zu Lua bytes\n",vm.memoryBytes());
    // Synthetic Lua5.0 program tests VM safety/semantics without copyrighted fixture contents.
    char dir[]="/tmp/ds-ai-test-XXXXXX";CHECK(mkdtemp(dir));const auto path=std::string(dir)+"/probe.dai";
    auto bytes=probePack();
    auto write=[&](){std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());};write();
    OriginalAi probe;CHECK(probe.load(path.c_str()));const int a=probe.attach("probe",1,123456,1),b=probe.attach("probe",2,123456,1);CHECK(a>=0&&b>=0);
    {
        OriginalAi roster;CHECK(roster.load(path.c_str(),34));CHECK(roster.actorStorageBytes()>0);
        for(unsigned i=0;i<34;++i)CHECK(roster.attach("probe",100+i,123456,1)>=0);
        CHECK(roster.attach("probe",999,123456,1)<0);
        roster.shutdown();CHECK(!roster.actorStorageBytes() && !roster.memoryBytes());
        CHECK(!roster.load(path.c_str(),0) && !roster.actorStorageBytes());
        CHECK(!roster.load(path.c_str(),OriginalAi::kMaxActorCapacity+1) && !roster.actorStorageBytes());
    }
    OriginalAiInput in;OriginalGoalPlan plan;
    CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==1);
    CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==2);
    CHECK(probe.decide(b,in,plan)&&plan.goals[0].life==1);
    probe.reset(a);CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==1);
    in.event_request[0]=1;CHECK(!probe.decide(a,in,plan)&&std::strstr(probe.error(),"budget"));
    in.event_request[0]=2;CHECK(!probe.decide(a,in,plan)&&std::strstr(probe.error(),"UnsupportedProbe"));
    in.event_request[0]=3;CHECK(!probe.decide(a,in,plan)&&std::strstr(probe.error(),"queue full"));
    in.event_request[0]=4;CHECK(probe.decide(a,in,plan)&&plan.count==2); // Lua5.1 would iterate 20 times
    in.event_request[0]=5;in.seconds=10;CHECK(probe.decide(a,in,plan));
    in.event_request[0]=8;in.seconds=15;CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==5);
    in.event_request[0]=6;in.seconds=19;CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==2);
    in.seconds=20;CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==1);
    in.event_request[0]=7;CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==1);
    CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==2);
    CHECK(probe.decide(b,in,plan)&&plan.goals[0].life==1);
    probe.reset(a);CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==1);
    CHECK(probe.decide(b,in,plan)&&plan.goals[0].life==2);
    in.event_request[0]=9;CHECK(probe.decide(a,in,plan)&&plan.count==4);
    CHECK(plan.goals[0].life==7&&plan.goals[1].life==9&&plan.goals[2].life==10&&plan.goals[3].life==20);
    in.event_request[0]=10;CHECK(probe.decide(a,in,plan)&&plan.goals[0].life==-1);
    in.event_request[0]=11;CHECK(probe.decide(a,in,plan)&&plan.count==2&&plan.goals[0].life==1&&plan.goals[1].life==2);
    CHECK(plan.goals[0].boolean_mask==1&&plan.goals[0].nil_mask==2&&plan.goals[1].boolean_mask==2&&plan.goals[1].nil_mask==4);
    in.event_request[0]=12;in.distance=-.25f;
    CHECK(probe.decide(a,in,plan)&&plan.goals[0].params[0]==-.25f);
    in.distance_xz_known=true;in.distance_xz=4;
    CHECK(probe.decide(a,in,plan)&&plan.goals[0].params[0]==-.25f&&plan.goals[0].params[1]==4);
    in.distance_xz=NAN;CHECK(!probe.decide(a,in,plan));in.distance_xz_known=false;
    in.distance=NAN;CHECK(!probe.decide(a,in,plan));in.distance=INFINITY;CHECK(!probe.decide(a,in,plan));
    in.distance=0;
    in.interrupts=0;CHECK(probe.decide(a,in,plan,true)&&!plan.handled&&!plan.count);
    in.interrupts=1u<<2;CHECK(probe.decide(a,in,plan,true)&&plan.handled&&plan.cleared&&plan.count==1);
    CHECK(probe.onIf(a,in,14,plan)&&plan.goals[0].life==14);
    in.positions_valid=true;in.feet.x=NAN;CHECK(!probe.decide(a,in,plan));CHECK(!probe.onIf(a,in,0,plan));
    in.positions_valid=false;
    for(int mode=0;mode<5;++mode) {
        bytes=probePack();
        if(mode==0)bytes[0]=0;
        if(mode==1)bytes[4]=99;
        if(mode==2)bytes.back()^=1;
        if(mode==3)bytes.resize(bytes.size()-1);
        if(mode==4){probeU32(bytes,32+100,1);probeU32(bytes,24,ds::crc32(bytes.data()+32,9*112));}
        write();OriginalAi bad;CHECK(!bad.load(path.c_str()));
    }
    std::filesystem::remove_all(dir);
    CHECK(testConditionalGoals()==0);
    CHECK(testCombatReactions(argv[1])==0);
    CHECK(testAttackFacing()==0);
    std::puts("Original AI VM, safety, source queue and FSM regression checks passed");
    return 0;
}
