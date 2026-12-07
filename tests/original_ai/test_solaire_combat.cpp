// Focused component evidence: real GOAL6000 queues, source motions, no native acceptance claim.
#include "gameplay/ai/original_hollow.h"
#include "gameplay/combat/humanoid_combat.h"
#include "engine/anim/pose.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <set>
#include <vector>
using namespace ds;using namespace ds::gameplay;
int main(int argc,char**argv) {
    assert(argc==3);CharacterData c;assert(loadCharacter(argv[2],&c)==LoadError::None);
    unsigned attack_plans=0,attacks=0,steps=0,switches=0;std::set<unsigned> unsupported;
    for(const auto mode:{HumanoidWeaponMode::OneHand,HumanoidWeaponMode::RightTwoHand}) {
        OriginalAi vm;const std::string root=argv[1];
        assert(vm.load((root+"/ai/original.dai").c_str()));
        assert(vm.loadData((root+"/ai/original.aip").c_str(),"m10_01_00_00"));
        const auto* binding=vm.data()->bindingByPart("c0000_0002");
        assert(binding&&binding->entity==6001&&binding->weapon_right==206003&&binding->weapon_left==1472003);
        OriginalHollow source;HollowAiSettings settings;
        assert(source.attach(vm,6001,6000,6000,2,false,"m10_01_00_00","c0000_0002"));source.configure(settings);
        HollowAiInput in;in.dt=1.f/30;in.player_radius=.32f;in.self_radius=.35f;
        in.line_of_sight=true;in.action_available=true;in.humanoid_weapon_mode=mode;
        for(unsigned tick=0;tick<200;++tick) {
            in.player={0,0,1.5f+float(tick%8)};in.player_guarding=tick%2==0;
            in.health_ratio=tick<100?1:.4f;in.animation=0;source.advance(in.dt);
            HollowMeleePlan plan;const bool ok=settings.source_plan(settings.source_context,in,plan);
            if(!ok)std::fprintf(stderr,"Solaire original GOAL6000: %s\n",source.error());
            assert(ok&&!source.error());
            if(plan.unsupported_action) {
                assert(!plan.count);
                if(unsupported.insert(source.unsupportedToken()).second)
                    std::printf("Unsupported source action goal=%u token=%.1f\n",source.unsupportedGoal(),source.unsupportedToken());
                continue;
            }
            if(plan.animation_action){assert(plan.animation_action==8);++switches;}
            if(plan.step_clip)++steps;
            if(plan.count)++attack_plans;
            for(unsigned i=0;i<plan.count;++i) {
                ++attacks;const auto id=plan.clips[i];
                assert((id>=234000)==(mode==HumanoidWeaponMode::RightTwoHand));
                int clip=-1;for(unsigned a=0;a<c.anim_count;++a)if(c.anims[a].id==id)clip=int(a);
                assert(clip>=0&&sourceHumanoidAttackCost(id,6001)>0);
                bool mapped=false;const auto& a=c.anims[clip];
                for(unsigned e=0;e<a.event_count;++e) {
                    const auto& event=c.events[a.first_event+e];if(event.type!=1)continue;
                    uint32_t judge=0;std::memcpy(&judge,event.params+8,4);
                    const auto* hit=findAttack(c,judge);mapped|=hit&&hit->hit_count>0;
                }
                assert(mapped);
            }
            // Explicit component completion, not a simulated live native actor.
            settings.source_complete(settings.source_context,1);
        }
    }
    assert(attack_plans>0&&attacks>0);
    // Every supported battle/death clip has actual source keyed motion.
    for(unsigned id:{6000u,6001u,6010u,6020u,6030u,2000u,233000u,233300u,234000u,234300u,720u,100u}) {
        int clip=-1;for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==id)clip=int(i);assert(clip>=0);
        std::vector<Mat34> a(c.bone_count),b(c.bone_count),skin(c.bone_count);
        evaluatePose(c,clip,0,a.data(),skin.data());evaluatePose(c,clip,c.anims[clip].duration*.6f,b.data(),skin.data());
        float difference=0;for(unsigned i=0;i<c.bone_count;++i)for(unsigned r=0;r<3;++r)for(unsigned k=0;k<4;++k)
            difference=std::fmax(difference,std::fabs(a[i].m[r][k]-b[i].m[r][k]));
        assert(difference>.000001f);std::printf("Source clip%u keyed motion %.7f\n",id,difference);
    }
    std::printf("Solaire GOAL6000 component: plans=%u attacks=%u steps=%u switches=%u unsupported tokens:",attack_plans,attacks,steps,switches);
    for(auto t:unsupported)std::printf(" %u",t);std::puts("");freeCharacter(&c);
}
