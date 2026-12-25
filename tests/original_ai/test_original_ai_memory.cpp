#include "lua_allocator_probe.h"
#include "gameplay/ai/original_ai.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "gameplay/progression/optional_encounter_tables.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <cstring>
#include <vector>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "ds_lua_symbols.h"
}
using namespace ds::gameplay;
namespace {
constexpr unsigned kSourceContexts=sizeof(burg_encounter::kNpcs)/sizeof(burg_encounter::kNpcs[0])+2; // Black Knight + Taurus
size_t allocated=0,peak=0,limit=std::numeric_limits<size_t>::max(),failed_request=0;
unsigned refusals=0,checks=0,failures=0;
}
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
extern "C" void* ds_test_lua_realloc(void* block,size_t old_size,size_t size) {
 if(size>old_size && size-old_size>limit-std::min(allocated,limit)) {
  ++refusals;failed_request=size;return nullptr;
 }
 void* result=std::realloc(block,size);
 if(result){allocated=allocated-old_size+size;peak=std::max(peak,allocated);}
 return result;
}
extern "C" void ds_test_lua_free(void* block,size_t old_size) {
 allocated-=old_size;std::free(block);
}
static uint64_t pressure(const char* root,bool exhausted,size_t headroom=256*1024,bool two_hollows=false,size_t budget=0) {
 uint64_t digest=1469598103934665603ull;
 CHECK(allocated==0);peak=refusals=failed_request=0;limit=std::numeric_limits<size_t>::max();
 {
  OriginalAi vm;const std::string base=root;
  CHECK(vm.load((base+"/ai/original.dai").c_str(),kSourceContexts));
  CHECK(vm.loadData((base+"/ai/original.aip").c_str(),"m10_01_00_00"));
  vm.setGarbageBudget(budget);CHECK(vm.garbageBudget()==budget);
  int hollow[2]={-1,-1};
  for(const auto& n:burg_encounter::kNpcs) {
   const int slot=vm.attach("m10_01_00_00",uint32_t(n.entity),n.profile.goal,n.profile.think,n.part);CHECK(slot>=0);
   if(n.key==1304542666u)hollow[0]=slot;
   if(n.key==1523903911u)hollow[1]=slot;
  }
  const auto& n=optional_encounter::kNpcs[0];
  const int actor=vm.attach("m10_01_00_00",uint32_t(n.entity),n.profile.goal,n.profile.think,n.part);
  CHECK(actor>=0);if(actor<0)return 0;
  OriginalAiInput in;in.distance=1;in.distance_xz=1;in.distance_xz_known=true;in.equipment_valid=true;
  in.nav_valid[0]=in.nav_valid[1]=true;
  OriginalGoalPlan plan;
  if(two_hollows){CHECK(hollow[0]>=0 && hollow[1]>=0);for(int slot:hollow)CHECK(vm.decide(slot,in,plan));}
  else CHECK(vm.decide(actor,in,plan));
  const size_t initial=allocated;limit=initial+(exhausted?1:headroom);peak=allocated;
  const uint32_t calls_before=vm.sourceCalls(),collections_before=vm.collections();
  unsigned completed=0;
  for(unsigned i=0;i<(exhausted?1u:1000u);++i) {
   in.seconds=float(i);in.distance=.8f+float(i%9);in.distance_xz=in.distance;in.target_guarding=i%3==0;
   const bool ok=vm.decide(two_hollows?hollow[i%2]:actor,in,plan);
   if(exhausted){CHECK(!ok);CHECK(plan.count==0);CHECK(vm.error()[0]);break;}
    if(!ok){CHECK(false);std::fprintf(stderr,"Pressure failure headroom=%zu i=%u allocated=%zu limit=%zu request=%zu threshold=%zu error=%s\n",headroom,i,allocated,limit,failed_request,vm.collectionThresholdBytes(),vm.error());break;}
   ++completed;
   auto word=[&](uint32_t value){digest^=value;digest*=1099511628211ull;};
   auto real=[&](float value){uint32_t bits;std::memcpy(&bits,&value,sizeof(bits));word(bits);};
   word(plan.count);word(plan.front_count);word(uint32_t(plan.action));word(plan.handled);word(plan.cleared);word(plan.replan);
   for(unsigned j=0;j<plan.count;++j){const auto& g=plan.goals[j];word(g.id);real(g.life);word(g.count);word(g.dash);word(g.nil_mask);word(g.boolean_mask);for(float f:g.params)real(f);}
  }
  if(!exhausted){CHECK(completed==1000);CHECK(refusals==0);CHECK(peak<=limit);}
  else CHECK(refusals>0);
  const uint32_t calls=vm.sourceCalls()-calls_before,collections=vm.collections()-collections_before;
  if(!exhausted) {
   CHECK(calls==1000);
   // Without a budget every call collects; with one, only once the garbage reached it.
   if(!budget)CHECK(collections==calls);
   else {CHECK(collections>0);CHECK(collections*8<calls);CHECK(peak-initial<=budget+16*1024);}
  }
  std::printf("Lua garbage budget=%zu calls=%u collections=%u peak growth=%zu\n",budget,calls,collections,peak-initial);
  std::printf("Lua allocator pressure exhausted=%u decisions=%u initial=%zu peak=%zu limit=%zu request=%zu refusals=%u\n",unsigned(exhausted),completed,initial,peak,limit,failed_request,refusals);
  std::printf("Lua source plan fields two_hollows=%u headroom=%zu decisions=%u digest=%016llx\n",unsigned(two_hollows),headroom,completed,(unsigned long long)digest);
  limit=std::numeric_limits<size_t>::max();vm.shutdown();vm.shutdown();
 }
 CHECK(allocated==0);
 return digest;
}
static void resetPressure(const char* root,size_t headroom) {
 CHECK(allocated==0);peak=refusals=failed_request=0;limit=std::numeric_limits<size_t>::max();
 {
  OriginalAi vm;const std::string base=root;
  CHECK(vm.load((base+"/ai/original.dai").c_str(),kSourceContexts));
  CHECK(vm.loadData((base+"/ai/original.aip").c_str(),"m10_01_00_00"));
  int actors[kSourceContexts]{};unsigned count=0;
  for(const auto& n:burg_encounter::kNpcs)
   actors[count++]=vm.attach("m10_01_00_00",uint32_t(n.entity),n.profile.goal,n.profile.think,n.part);
  const auto& knight=optional_encounter::kNpcs[0];
  actors[count++]=vm.attach("m10_01_00_00",uint32_t(knight.entity),knight.profile.goal,knight.profile.think,knight.part);
  actors[count++]=vm.attach("m10_01_00_00",1010700,225000,225000);
  OriginalAiInput in;in.distance=1;in.distance_xz=1;in.distance_xz_known=true;in.equipment_valid=true;
  in.nav_valid[0]=in.nav_valid[1]=true;
  for(unsigned i=0;i<count;++i){CHECK(actors[i]>=0);OriginalGoalPlan plan;CHECK(vm.decide(actors[i],in,plan));}
  const size_t initial=allocated;limit=initial+headroom;peak=initial;
  bool ok=true;
  for(unsigned cycle=0;cycle<8 && ok;++cycle)for(unsigned i=0;i<count;++i) {
   vm.reset(actors[i]);
   if(vm.error()[0]){std::fprintf(stderr,"Reset pressure headroom=%zu cycle=%u actor=%u error=%s allocated=%zu limit=%zu failed_request=%zu\n",headroom,cycle,i,vm.error(),allocated,limit,failed_request);ok=false;break;}
   OriginalGoalPlan plan;
   if(!vm.decide(actors[i],in,plan)){std::fprintf(stderr,"Reset decision headroom=%zu cycle=%u actor=%u error=%s\n",headroom,cycle,i,vm.error());ok=false;break;}
  }
  CHECK(ok);CHECK(refusals==0);CHECK(peak<=limit);
  std::printf("Lua reset pressure actors=%u cycles=8 headroom=%zu initial=%zu peak=%zu limit=%zu refusals=%u\n",count,headroom,initial,peak,limit,refusals);
  // A reset denied even its protected-call scratch must remain fail closed;
  // releasing the envelope permits an explicit later reset, never a synthetic
  // decision or a silently retained set of stale script globals.
  limit=allocated;vm.reset(actors[count-1]);CHECK(vm.error()[0]);
  OriginalGoalPlan failed;CHECK(!vm.decide(actors[count-1],in,failed));CHECK(failed.count==0);CHECK(refusals>0);
  limit=std::numeric_limits<size_t>::max();vm.reset(actors[count-1]);CHECK(!vm.error()[0]);CHECK(vm.decide(actors[count-1],in,failed));
  limit=std::numeric_limits<size_t>::max();vm.shutdown();CHECK(allocated==0);
 }
}
static void budgetLowered(const char* root) {
 CHECK(allocated==0);limit=std::numeric_limits<size_t>::max();
 {
  OriginalAi vm;const std::string base=root;
  CHECK(vm.load((base+"/ai/original.dai").c_str(),kSourceContexts));
  CHECK(vm.loadData((base+"/ai/original.aip").c_str(),"m10_01_00_00"));
  const auto& n=optional_encounter::kNpcs[0];
  const int actor=vm.attach("m10_01_00_00",uint32_t(n.entity),n.profile.goal,n.profile.think,n.part);CHECK(actor>=0);
  OriginalAiInput in;in.distance=1;in.distance_xz=1;in.distance_xz_known=true;in.equipment_valid=true;
  in.nav_valid[0]=in.nav_valid[1]=true;
  OriginalGoalPlan plan;
  vm.setGarbageBudget(512*1024);CHECK(vm.decide(actor,in,plan));
  const size_t live=allocated;const uint32_t collections=vm.collections();
  for(unsigned i=0;i<20;++i){in.seconds=float(i);CHECK(vm.decide(actor,in,plan));}
  CHECK(vm.collections()==collections);CHECK(allocated>live+32*1024); // garbage kept
  const size_t kept=allocated-live;
  vm.setGarbageBudget(0);CHECK(vm.decide(actor,in,plan));
  CHECK(vm.collections()>collections);CHECK(allocated<live+16*1024); // collected at the boundary
  vm.setGarbageBudget(4*1024);const uint32_t small=vm.collections();
  for(unsigned i=0;i<20;++i){in.seconds=float(i);CHECK(vm.decide(actor,in,plan));}
  CHECK(vm.collections()>small);CHECK(allocated<live+24*1024);
  std::printf("Lua garbage budget lowered: kept %zu B, collected at the next boundary\n",kept);
  vm.shutdown();
 }
 CHECK(allocated==0);
}
// The numbers every script reads (GOAL_*, AI_*) exist once: an actor costs its functions and its own globals.
static void sharedConstants(const char* root) {
 CHECK(allocated==0);limit=std::numeric_limits<size_t>::max();
 {
  OriginalAi vm;const std::string base=root;
  CHECK(vm.load((base+"/ai/original.dai").c_str(),kSourceContexts));
  CHECK(vm.loadData((base+"/ai/original.aip").c_str(),"m10_01_00_00"));
  size_t first=0;unsigned actors=0;
  for(const auto& n:burg_encounter::kNpcs) {
   CHECK(vm.attach("m10_01_00_00",uint32_t(n.entity),n.profile.goal,n.profile.think,n.part)>=0);
   vm.collect();if(!actors++)first=allocated;
  }
  const size_t each=(allocated-first)/(actors-1);CHECK(each<20*1024); // 46 KiB with a copy of the constants each
  std::printf("Lua environment of one more actor: %zu B over %u actors\n",each,actors-1);
  vm.shutdown();
 }
 CHECK(allocated==0);
 // Which chunks count as constants, and the numbers read out of them without running them.
 struct Seen {std::vector<std::pair<std::string,double>> values;
  static void add(void* user,const char* name,lua_Number value){static_cast<Seen*>(user)->values.push_back({name,value});}};
 lua_State* L=lua_open();CHECK(L);
 const auto visit=[&](const char* source,Seen& seen){
  CHECK(luaL_loadbuffer(L,source,std::strlen(source),"chunk")==0);
  const int constants=ds_lua_visit_constants(L,-1,Seen::add,&seen);CHECK(ds_lua_visit_constants(L,-1,nullptr,nullptr)==constants);
  lua_pop(L,1);return constants;
 };
 Seen seen;CHECK(visit("A=1 B=2 A=3 C=A D=C",seen)==1);
 const std::vector<std::pair<std::string,double>> expected={{"A",1},{"B",2},{"A",3},{"C",3},{"D",3}};CHECK(seen.values==expected);
 for(const char* other:{"A=1 function f() end","A=B","B=A A=1","A={}","A=1 A=A+1","A='x'","A=true","A=1 f()","A=1 if B then A=2 end","local a=1 A=a A=nil"}) {
  Seen none;CHECK(visit(other,none)==0);CHECK(none.values.empty());
 }
 lua_close(L);CHECK(allocated==0);
}
int main(int argc,char** argv) {
 if(argc!=2)return 2;
 const auto baseline=pressure(argv[1],false),tight=pressure(argv[1],false,32*1024);CHECK(baseline==tight);pressure(argv[1],true);
 const auto hollow_baseline=pressure(argv[1],false,256*1024,true),hollow_tight=pressure(argv[1],false,32*1024,true);CHECK(hollow_baseline==hollow_tight);
 resetPressure(argv[1],32*1024);
 // A budget must leave the source decisions unchanged and stay inside an envelope sized for it.
 CHECK(pressure(argv[1],false,256*1024,false,128*1024)==baseline);
 CHECK(pressure(argv[1],false,256*1024,true,128*1024)==hollow_baseline);
 budgetLowered(argv[1]);
 sharedConstants(argv[1]);
 std::printf("Original AI bounded memory: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
