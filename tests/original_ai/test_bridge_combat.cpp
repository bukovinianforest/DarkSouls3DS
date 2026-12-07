#include "gameplay/ai/original_hollow.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "engine/anim/character.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
using namespace ds;using namespace ds::gameplay;
int main(int argc,char**argv) {
    assert(argc==2);setvbuf(stdout,nullptr,_IONBF,0);const std::string root=argv[1];unsigned actors=0;
    for(uint32_t key:burg_encounter::kBridgeKeys) {
        const auto* npc=burg_encounter::byKey(key);assert(npc);
        const auto& n=*npc;OriginalAi vm;
        assert(vm.load((root+"/ai/original.dai").c_str()));
        assert(vm.loadData((root+"/ai/original.aip").c_str(),"m10_01_00_00"));
        const auto* b=vm.data()->bindingByPart(n.part);assert(b&&b->npc==n.profile.npc&&b->goal==n.profile.goal);
        OriginalHollow source;HollowAiSettings settings;
        assert(source.attach(vm,uint32_t(n.entity),n.profile.goal,n.profile.think,2,n.profile.admirer,"m10_01_00_00",n.part));source.configure(settings);
        CharacterData c;assert(loadCharacter((root+"/maps/m10_01_00_00/chars/"+n.model+"/"+n.model+".dsa").c_str(),&c)==LoadError::None);
        HollowAiInput input;input.dt=1.f/30;input.line_of_sight=true;input.action_available=true;input.player_alive=true;
        input.player_radius=.32f;input.self_radius=n.radius;unsigned plans=0,attacks=0,unsupported=0;
        for(unsigned tick=0;tick<48;++tick) {
            input.player={0,0,tick%4==0?1.f:tick%4==1?3.f:tick%4==2?8.f:15.f};source.advance(input.dt);
            HollowMeleePlan plan;assert(settings.source_plan(settings.source_context,input,plan));++plans;
            if(tick<4) {const auto& q=source.queuedGoals();printf("Bridge queue part=%s tick=%u count=%u cursor=%u action=%d",n.part,tick,q.count,source.queuedCursor(),q.action);
                for(unsigned j=0;j<q.count;++j)printf(" %u(%.2f)",q.goals[j].id,q.goals[j].params[0]);puts("");}
            if(plan.unsupported_action) {++unsupported;printf("Bridge unsupported part=%s goal=%u token=%.1f\n",n.part,source.unsupportedGoal(),source.unsupportedToken());continue;}
            for(unsigned k=0;k<plan.count;++k) {
                const auto requested=plan.clips[k];int clip=-1;
                for(unsigned a=0;a<c.anim_count;++a)if(c.anims[a].id==n.profile.offset+requested)clip=int(a);
                if(clip<0)for(unsigned a=0;a<c.anim_count;++a)if(c.anims[a].id==requested)clip=int(a);
                assert(clip>=0);++attacks;
            }
            // Component completion consumes the source child's lifetime. An
            // immediate1/30s acknowledgement left its original timer pending
            // and was not evidence that the actor cannot attack.
            float remaining=std::max(0.f,plan.duration);
            while(remaining>0){const float step=std::min(.5f,remaining);source.advance(step);remaining-=step;}
            settings.source_complete(settings.source_context,1);
        }
        printf("Bridge source AI part=%s entity=%d key=%u NPC=%u Think=%u GOAL=%u plans=%u attacks=%u unsupported=%u\n",n.part,n.entity,n.key,n.profile.npc,n.profile.think,n.profile.goal,plans,attacks,unsupported);
        // Source255000 can retain its leave/side/If queue in these observations.
        // Do not fabricate an attack to satisfy a count. Its actual exported
        // attack family is checked independently of this recorded decision.
        for(unsigned k=0;k<n.count;++k) {
            bool present=false;for(unsigned i=0;i<c.anim_count;++i)present|=c.anims[i].id==n.clips[k];assert(present);
        }
        assert(plans);++actors;freeCharacter(&c);
    }
    assert(actors==10);puts("Bridge source bindings, exported attack families and decoded queues PASS; printed zero-attack cases are not melee acceptance");
}
