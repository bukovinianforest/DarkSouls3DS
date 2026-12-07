#include "gameplay/ai/original_ai.h"
#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/original_boss.h"
#include "engine/assets/scene_file.h"
#include "probe_pack.h"
#include "gameplay/ai/common_goal_policy.h"
#include <cstdio>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>
using namespace ds::gameplay;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static void put(std::vector<uint8_t>& b,size_t o,uint32_t v){for(int i=0;i<4;++i)b[o+i]=uint8_t(v>>(8*i));}
int main(int argc,char**argv) {
    if(argc!=3)return 2;
    OriginalAi vm;CHECK(vm.load(argv[1])&&vm.loadData(argv[2],"m18_01_00_00"));
    const auto* d=vm.data();CHECK(d&&d->binding(1810112));
    CHECK(d->binding(1810112)->goal==250005&&d->binding(1810112)->think==250021);
    CHECK(d->binding(6023)->weapon_right==209008&&d->binding(6023)->category_left==1);
    CHECK(d->think(250021)&&!(d->think(250021)->excel_mask&(1u<<5)));
    ds::Vec3 p;CHECK(d->point(1812011,p)&&std::fabs(p.x+15.45f)<.001f&&std::fabs(p.y-184.7f)<.001f&&std::fabs(p.z-46.8f)<.001f);
    bool inside=false;CHECK(d->contains(1812011,p+ds::Vec3(0,.5f,0),inside)&&inside);
    CHECK(d->contains(1812011,p+ds::Vec3(0,-.1f,0),inside)&&!inside);
    CHECK(!d->contains(999999,p,inside));
    CHECK(vm.attach("m18_01_00_00",1810112,250000,250021)<0); // reject wrong source model/think binding
    const int archer=vm.attach("m18_01_00_00",1810112,250005,250021);CHECK(archer>=0);
    OriginalAiInput in;in.distance=8;in.positions_valid=true;in.equipment_valid=true;in.health_ratio=1;
    const auto* b=d->binding(1810112);in.feet=in.home=ds::Vec3(b->position[0],b->position[1],b->position[2]);
    ds::Vec3 trigger,destination;CHECK(d->point(1812101,trigger)&&d->point(1812102,destination));
    in.player=trigger+ds::Vec3(10,.1f,0);OriginalGoalPlan plan;
    CHECK(vm.decide(archer,in,plan)&&plan.count);CHECK(vm.observe(archer,in)==0);
    in.player=trigger+ds::Vec3(0,.1f,0);in.interrupts=vm.observe(archer,in);CHECK(in.interrupts==(1u<<16));
    CHECK(vm.decide(archer,in,plan,true)&&plan.handled&&plan.cleared&&plan.count==1);
    CHECK(plan.goals[0].id==2015&&plan.goals[0].params[0]==102&&plan.goals[0].life==30);
    CHECK(vm.point(archer,102,in,p)&&ds::length(p-destination)<.001f);
    CHECK(vm.observe(archer,in)==0); // no per-frame region-interrupt spam
    vm.reset(archer);CHECK(!vm.point(archer,102,in,p));
    // The original region command now becomes a destination for the existing nav/FSM, no teleport.
    OriginalHollow source;HollowAiSettings settings;settings.ranged=true;settings.reaction_delay=0;
    CHECK(source.attach(vm,1810112,250005,250021,30));source.configure(settings);
    HollowAiInput hi;hi.feet=hi.home=in.feet;hi.player=in.player;hi.dt=1.f/30;hi.line_of_sight=true;
    HollowMeleePlan hp;CHECK(settings.source_plan(settings.source_context,hi,hp));
    bool handled=false;CHECK(settings.source_interrupt(settings.source_context,hi,1u<<16,hp,handled)&&handled);
    CHECK(hp.tactic==HollowTactic::MovePoint&&ds::length(hp.destination-destination)<.001f&&hp.run);
    // Source Torimaki roles retain their approach stage instead of skipping directly to orbiting.
    OriginalHollow surround;HollowAiSettings surround_settings;
    CHECK(surround.attach(vm,1810103,250000,250004,2,true));surround.configure(surround_settings);
    hi.attack_role=1;hi.player=hi.feet+ds::Vec3(0,0,20);
    CHECK(surround_settings.source_plan(surround_settings.source_context,hi,hp));
    CHECK(!hp.count&&hp.tactic==HollowTactic::ApproachPlayer&&hp.reach==4.5f&&hp.run);
    // Original Lua distType values resolve against each actor's own NpcThinkParam,
    // while the body radius comes from that actor's source MSB/NpcParam binding.
    for(uint32_t entity:{1810103u,1810201u,1810113u}) {
        const auto* binding=d->binding(entity);CHECK(binding);
        OriginalHollow melee;HollowAiSettings ms;
        CHECK(melee.attach(vm,entity,binding->goal,binding->think,2));melee.configure(ms);
        CHECK(ms.source_body_radius==binding->radius);
        HollowAiInput mi;mi.feet=mi.home=ds::Vec3(binding->position[0],binding->position[1],binding->position[2]);
        mi.player=mi.feet+ds::Vec3(0,0,.8f);mi.player_radius=.35f;mi.dt=1.f/30;mi.line_of_sight=true;
        HollowMeleePlan mp;
        for(int i=0;i<24&&!mp.count;++i)CHECK(ms.source_plan(ms.source_context,mi,mp));
        CHECK(mp.count && !melee.error());
        for(unsigned i=0;i<mp.count;++i) {
            CHECK(mp.attack_distance_known&(1u<<i));
            CHECK(mp.attack_distance[i]==d->think(binding->think)->distance[1]); // original DIST_Middle
        }
    }
    // Ordinary Lua GetDist must use the same recovered radius/XYZ query as its
    // CommonAttack adapter. Retain the existing XZ observation independently.
    {
        char temp[]="/tmp/ds-ai-native-distance-XXXXXX";CHECK(mkdtemp(temp));
        const std::string path=std::string(temp)+"/distance.dai";
        const auto bytes=probePack("REGISTER_GOAL(250000,'DistanceProbe') function DistanceProbe_Activate(ai,goal) "
            "goal:AddSubGoal(2102,10,3000,0,ai:GetDist(0)) "
            "goal:AddSubGoal(2211,10,3001,0,ai:GetDistXZ(0)) end","m18_01_00_00",250000);
        {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());}
        OriginalAi query;CHECK(query.load(path.c_str())&&query.loadData(argv[2],"m18_01_00_00"));
        OriginalHollow adapter;HollowAiSettings settings;
        CHECK(adapter.attach(query,1810103,250000,250004,2));adapter.configure(settings);
        const auto* binding=d->binding(1810103);CHECK(binding);
        HollowAiInput qi;qi.feet=qi.home=ds::Vec3(binding->position[0],binding->position[1],binding->position[2]);
        qi.player_radius=.32f;
        for(float height:{0.f,2.f}) {
            qi.player=qi.feet+ds::Vec3(0,height,1.5f);HollowMeleePlan plan;
            CHECK(settings.source_plan(settings.source_context,qi,plan)&&plan.count==2&&plan.attack_distance_known==3);
            float expected=0;CHECK(sourceAttackDistance(qi.player-qi.feet,binding->radius,qi.player_radius,expected));
            CHECK(std::fabs(plan.attack_distance[0]-expected)<1e-5f);
            CHECK(std::fabs(plan.attack_distance[1]-1.5f)<1e-5f);
        }
        std::filesystem::remove_all(temp);
    }
    // A valid original false return suppresses the old independent C++ damage-response roll.
    unsigned interrupt_calls=0;HollowAiSettings exclusive;exclusive.melee=HollowMeleePolicy::Sword;
    exclusive.reaction_delay=0;exclusive.source_context=&interrupt_calls;
    exclusive.source_interrupt=[](void* p,const HollowAiInput&,uint32_t,HollowMeleePlan&,bool& h){++*static_cast<unsigned*>(p);h=false;return true;};
    HollowAiController fsm;CHECK(fsm.init(exclusive));HollowAiInput fi;
    fi.player=ds::Vec3(0,0,1);fi.dt=1.f/30;fi.line_of_sight=true;
    for(int i=0;i<600;++i){fi.staggered=(i%2)==0;auto out=fsm.update(fi);CHECK(out.state!=HollowAiState::Evade);}
    CHECK(interrupt_calls>0);fi.dead=true;const unsigned before_dead=interrupt_calls;
    CHECK(fsm.update(fi).state==HollowAiState::Dead&&interrupt_calls==before_dead);
    fsm.reset(ds::Vec3());CHECK(fsm.state()==HollowAiState::Idle);
    // Boss uses actual source interruption; at least one original UseItem response in a bounded
    // sequence, with explicit safe unsupported reports instead of synthetic damage.
    AsylumDemonController boss;OriginalBoss original;CHECK(original.attach(vm,boss));boss.reset();
    CHECK(boss.enterEncounter()&&boss.beginEntrance());AsylumDemonInput bi;
    bi.source_regions_valid=bi.balcony_clips_available=bi.backstep_available=true;bi.regions=Arena|Ground;
    bi.player_alive=bi.player_in_arena=bi.target_visible=true;bi.boss_feet=ds::Vec3(3.1f,197,18.7f);
    bi.player_feet=bi.boss_feet+ds::Vec3(0,0,8);bi.target_distance=8;bi.dt=1.f/30;bi.clip_id=9060;bi.clip_finished=true;
    boss.update(bi);unsigned reactions=0;
    for(int i=0;i<500;++i){bi.player_using_item=(i%2)==0;original.advance(bi.dt);auto out=boss.update(bi);
        if(out.play_clip)bi.clip_id=out.clip_id;if(out.interrupt==AsylumBossInterrupt::Source)++reactions;
        CHECK(!original.error());}
    CHECK(reactions>0);CHECK(boss.takeDamage(1000));CHECK(boss.state()==AsylumDemonState::Dying);
    boss.resetAfterPlayerDeath();CHECK(boss.hp()==813);
    bi.player_using_item=true;bi.clip_id=0;boss.update(bi);CHECK(!original.error());
    // File corruption, valid-checksum invalid basis, bounds and nonfinite payloads.
    std::ifstream input(argv[2],std::ios::binary);std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),{});
    char tmp[]="/tmp/ds-aip-XXXXXX";CHECK(mkdtemp(tmp));const std::string path=std::string(tmp)+"/bad.aip";
    auto write=[&](const auto& blob){std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(blob.data()),blob.size());};
    auto bad=bytes;bad.back()^=1;write(bad);OriginalAiData malformed;CHECK(!malformed.load(path.c_str(),"m18_01_00_00"));
    bad=bytes;put(bad,44,0);write(bad);CHECK(!malformed.load(path.c_str(),"m18_01_00_00"));
    auto u32=[&](size_t o){uint32_t v=0;for(int i=0;i<4;++i)v|=uint32_t(bytes[o+i])<<(8*i);return v;};
    bad=bytes;put(bad,u32(36)+52,0x7fc00000);put(bad,52,ds::crc32(bad.data()+64,bad.size()-64));write(bad);
    CHECK(!malformed.load(path.c_str(),"m18_01_00_00"));
    bad=bytes;bad.resize(100);write(bad);CHECK(!malformed.load(path.c_str(),"m18_01_00_00"));
    std::filesystem::remove_all(tmp);
    std::printf("Source DSAP, region/archer FSM binding, boss native interrupts and malformed inputs passed; source reactions=%u\n",reactions);
}
