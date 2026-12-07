// Per-map, source-bound entrypoint audit. QUEUE_EMITTED is not native-goal/gameplay acceptance.
#include "gameplay/ai/original_ai.h"
#include <cstdio>
#include <set>
#include <string>
using namespace ds::gameplay;
int main(int argc,char** argv) {
    if(argc!=3)return 2;
    OriginalAi catalog;if(!catalog.load(argv[1]))return 1;
    std::set<std::string> maps;
    char map[32];uint32_t goal=0;
    for(uint32_t r=0;r<catalog.records();++r)if(catalog.script(r,map,sizeof(map),&goal))maps.insert(map);
    for(const auto& m:maps) {
        // Common-only goals are reached as dependencies in real map contexts.
        if(m=="aiCommon"||m=="eventCommon")continue;
        OriginalAi vm;
        if(!vm.load(argv[1])||!vm.loadData(argv[2],m.c_str())){std::fprintf(stderr,"%s\n",vm.error());return 1;}
        unsigned attached=0;
        for(uint32_t r=0;r<catalog.records();++r) {
            if(!catalog.script(r,map,sizeof(map),&goal)||m!=map)continue;
            if(attached==24){vm.shutdown();if(!vm.load(argv[1])||!vm.loadData(argv[2],m.c_str()))return 1;attached=0;}
            const auto* binding=vm.data()->bindingByGoal(goal);const auto* think=vm.data()->thinkByGoal(goal);
            const uint32_t entity=binding?binding->entity:0,tid=binding?binding->think:think?think->id:goal;
            const int actor=vm.attach(map,entity,goal,tid,binding?binding->part:nullptr);if(actor>=0)++attached;
            for(unsigned i=0;i<32;++i) {
                OriginalAiInput in;in.distance=0.5f+float(i%16);in.health_ratio=i<16?1:.25f;
                in.target_guarding=(i%2)==0;in.seconds=float(i);in.equipment_valid=true;
                // Explicit synthetic nav flags; this audit does not demonstrate world navigation.
                in.nav_valid[0]=in.nav_valid[1]=true;in.nav_flags[0]=in.nav_flags[1]=0;
                if(binding){in.home=in.feet=ds::Vec3(binding->position[0],binding->position[1],binding->position[2]);in.yaw=binding->yaw;}
                in.player=in.feet+ds::Vec3(0,0,in.distance);in.positions_valid=true;in.battle_state=2;
                if(m=="m18_01_00_00"){in.regions[0]=1812990;in.region_count=1;}
                OriginalGoalPlan p;const bool ok=actor>=0&&vm.decide(actor,in,p);
                std::printf("%s\t%u\t%u\t%u\t%u\t%s\t%d\t%u\t%s\n",map,goal,tid,entity,i,ok?"QUEUE_EMITTED":"UNSUPPORTED",p.action,p.count,ok?"":vm.error());
                if(!ok)break;
            }
        }
    }
}
