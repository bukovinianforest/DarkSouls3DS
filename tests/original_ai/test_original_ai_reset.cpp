#include "gameplay/ai/original_ai.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "probe_pack.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)

struct Module {const char* archive;const char* name;uint32_t entry;std::string source;};
static std::vector<unsigned char> pack(std::initializer_list<Module> modules) {
    std::vector<std::vector<unsigned char>> chunks;
    const uint32_t start=32+uint32_t(modules.size())*112;
    uint32_t total=start;
    for(const auto& m:modules){chunks.push_back(probeChunk(m.source.c_str()));total+=uint32_t(chunks.back().size());}
    std::vector<unsigned char> bytes(total);std::memcpy(bytes.data(),"DSAI",4);
    probeU32(bytes,4,1);probeU32(bytes,8,32);probeU32(bytes,12,112);
    probeU32(bytes,16,uint32_t(modules.size()));probeU32(bytes,20,total);
    uint32_t i=0,offset=start;
    for(const auto& m:modules) {
        const uint32_t at=32+i*112;const auto& chunk=chunks[i++];
        std::strcpy(reinterpret_cast<char*>(bytes.data()+at),m.archive);
        std::strcpy(reinterpret_cast<char*>(bytes.data()+at+32),m.name);
        probeU32(bytes,at+96,m.entry);probeU32(bytes,at+100,offset);
        probeU32(bytes,at+104,uint32_t(chunk.size()));probeU32(bytes,at+108,ds::crc32(chunk.data(),chunk.size()));
        std::memcpy(bytes.data()+offset,chunk.data(),chunk.size());offset+=uint32_t(chunk.size());
    }
    probeU32(bytes,24,ds::crc32(bytes.data()+32,start-32));probeU32(bytes,28,ds::crc32(bytes.data()+start,total-start));
    return bytes;
}
static bool same(const OriginalGoalPlan& a,const OriginalGoalPlan& b) {
    if(a.count!=b.count||a.front_count!=b.front_count||a.action!=b.action||a.handled!=b.handled||a.cleared!=b.cleared||a.replan!=b.replan)return false;
    for(unsigned i=0;i<a.count;++i) {
        const auto& x=a.goals[i];const auto& y=b.goals[i];
        if(x.id!=y.id||x.life!=y.life||x.count!=y.count||x.dash!=y.dash||x.nil_mask!=y.nil_mask||x.boolean_mask!=y.boolean_mask)return false;
        for(unsigned p=0;p<12;++p)if(x.params[p]!=y.params[p])return false;
    }
    return true;
}
static void fingerprint(uint64_t& hash,const OriginalGoalPlan& plan) {
    auto word=[&](uint32_t v){for(unsigned b=0;b<4;++b){hash^=uint8_t(v>>(b*8));hash*=1099511628211ull;}};
    auto real=[&](float v){uint32_t bits;std::memcpy(&bits,&v,sizeof(bits));word(bits);};
    word(plan.count);word(plan.front_count);word(uint32_t(plan.action));word(plan.handled);word(plan.cleared);word(plan.replan);
    for(unsigned i=0;i<plan.count;++i){const auto& g=plan.goals[i];word(g.id);real(g.life);word(g.count);word(g.dash);word(g.nil_mask);word(g.boolean_mask);for(float v:g.params)real(v);}
}
static void synthetic(const std::string& path,bool selected,bool tie) {
    std::string noise;
    // Unsorted, absent and repeated names exercise lower-bound/range boundaries.
    for(int i=1023;i>=0;--i)noise+="g"+std::to_string(i)+"="+std::to_string(i)+"\n";
    noise+="g0=888\nA_first=77\nzz_last=88\n";
    std::string battle="REGISTER_GOAL(123456,'Probe')\ncounter=0\n";
    if(selected)battle+="function ZOwner() return 400 end\n";
    battle+="function Probe_Activate(ai,goal) counter=counter+1; goal:AddSubGoal(2000,ZOwner(),counter,g0,A_first,zz_last); if A_absent or missing_before_a or zzz_absent then ai:BadMissing() end end\n";
    const auto bytes=pack({
        {"aiCommon","noise.lua",0,noise},
        {"aiCommon","a.lua",9,"function ZOwner() return 100 end"},
        {"probe","other.lua",8,tie?"":"function ZOwner() return 80 end"},
        {"probe","123456_battle.lua",1,battle},
        {"eventCommon","b.lua",9,"function ZOwner() return 200 end"},
        {"other_map","unused.lua",999,"function ZOwner() return 999 end"}});
    {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());}
    OriginalAi vm;CHECK(vm.load(path.c_str()));CHECK(vm.prepareMap("probe"));
    const int a=vm.attach("probe",1,123456,1),b=vm.attach("probe",2,123456,1);CHECK(a>=0&&b>=0);if(a<0||b<0)return;
    // All chunks are prepared. Dirty reset must remain independent of the backing file.
    std::filesystem::resize_file(path,0);
    for(unsigned cycle=0;cycle<12;++cycle) {
        OriginalAiInput in;OriginalGoalPlan x,y;
        CHECK(vm.decide(a,in,x));CHECK(x.count==1&&x.goals[0].life==(selected?400:tie?200:80));
        CHECK(x.goals[0].params[0]==1&&x.goals[0].params[1]==888);
        CHECK(x.goals[0].params[2]==77&&x.goals[0].params[3]==88);
        CHECK(vm.decide(a,in,y));CHECK(y.goals[0].params[0]==2);
        CHECK(vm.decide(b,in,y));CHECK(y.goals[0].params[0]==1);
        vm.reset(a);vm.reset(a);vm.reset(b);
        CHECK(vm.decide(a,in,y));CHECK(same(x,y));vm.reset(a);
    }
    CHECK(!vm.prepareMap("other_map"));
}
static void real(const char* root) {
    OriginalAi vm;const std::string base=root;
    CHECK(vm.load((base+"/ai/original.dai").c_str()));CHECK(vm.loadData((base+"/ai/original.aip").c_str(),"m10_01_00_00"));
    int actors[8];OriginalGoalPlan expected[8][12];
    uint64_t trace=14695981039346656037ull;
    for(unsigned i=0;i<8;++i){const auto& n=burg_encounter::kNpcs[i];actors[i]=vm.attach("m10_01_00_00",uint32_t(n.entity),n.profile.goal,n.profile.think,n.part);CHECK(actors[i]>=0);if(actors[i]<0)return;}
    for(unsigned cycle=0;cycle<8;++cycle) {
        for(unsigned tick=0;tick<12;++tick)for(unsigned i=0;i<8;++i) {
            OriginalAiInput in;in.distance=float(tick);in.distance_xz=in.distance;in.distance_xz_known=true;in.seconds=float(tick);in.target_guarding=tick%3==0;
            OriginalGoalPlan plan;CHECK(vm.decide(actors[i],in,plan));CHECK(plan.count>0);
            fingerprint(trace,plan);
            if(!cycle)expected[i][tick]=plan;else CHECK(same(plan,expected[i][tick]));
        }
        for(unsigned i=0;i<8;++i){vm.reset(actors[i]);vm.reset(actors[i]);}
    }
    std::printf("Burg real-script reset: 8 independent actors, 8 repeated sequences, Lua bytes=%zu trace=%016llx\n",vm.memoryBytes(),(unsigned long long)trace);
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    char temp[]="/tmp/ds-ai-reset-XXXXXX";const char* dir=mkdtemp(temp);CHECK(dir);if(!dir)return 1;
    const std::string path=std::string(dir)+"/probe.dai";
    synthetic(path,false,false);synthetic(path,true,false);synthetic(path,false,true);real(argv[1]);
    std::filesystem::remove_all(dir);
    std::printf("Original AI reset: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
