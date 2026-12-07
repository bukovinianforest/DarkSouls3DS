#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/humanoid_equipment.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/npc_guard.h"
#include "engine/anim/character.h"
#include "engine/anim/pose.h"
#include "engine/combat/character_volumes.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}} while(0)
static int clipIndex(const CharacterData& c,uint32_t id) {
    for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==id)return int(i);
    return -1;
}
static void equipmentLifecycle(const CharacterData& c) {
    float times[4]{};const uint32_t ids[]={40,86,91,30};
    for(unsigned i=0;i<4;++i) {const int index=clipIndex(c,ids[i]);CHECK(index>=0);if(index<0)return;times[i]=c.anims[index].duration;}
    for(unsigned schedule=0;schedule<5;++schedule) {
        HumanoidEquipment e;CHECK(e.configure(times[0],times[1],times[2],times[3]));
        CHECK(e.mode()==HumanoidWeaponMode::OneHand);
        for(unsigned round=0;round<10;++round)for(bool two:{true,false}) {
            uint32_t id=e.start(8,10);CHECK(id==(two?91u:40u));
            CHECK(e.mode()==(two?HumanoidWeaponMode::OneHand:HumanoidWeaponMode::RightTwoHand));
            CHECK(e.start(8,10)==0); // repeated queued requests cannot restart the clock
            for(unsigned phase=0;phase<2;++phase) {
                const unsigned index=(two?2u:0u)+phase;float t=0;unsigned frame=0;
                while(t<times[index]) {
                    float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?.05f:frame%2?.05f:1.f/30;
                    if(schedule==4 && frame==2)dt=.4f;
                    t=std::fmin(times[index],t+dt);++frame;
                    const auto next=e.sample(id,t,t>=times[index],dt);
                    if(t<times[index])CHECK(next==0);
                    else if(phase==0){CHECK(next==(two?30u:86u));id=next;}
                }
                CHECK(e.mode()==(two?HumanoidWeaponMode::RightTwoHand:phase?HumanoidWeaponMode::OneHand:HumanoidWeaponMode::RightTwoHand));
            }
            CHECK(e.result()==HumanoidEquipment::Result::Completed);
        }
        CHECK(e.start(8,10)==91);e.cancel(); // interrupted before the exit command
        CHECK(e.mode()==HumanoidWeaponMode::OneHand && e.result()==HumanoidEquipment::Result::Failed);
        CHECK(e.start(8,10)==91);CHECK(e.sample(91,times[2],true,times[2])==30);
        e.cancel();CHECK(e.mode()==HumanoidWeaponMode::RightTwoHand); // committed exit199 survives later interruption
        e.reset();CHECK(e.mode()==HumanoidWeaponMode::OneHand && !e.running());
        CHECK(e.start(0,1)==0 && e.start(8,0)==0 && e.start(8,NAN)==0);
        CHECK(e.start(8,10)==91);e.sample(40,0,false,0);CHECK(e.result()==HumanoidEquipment::Result::Failed);
        e.reset();CHECK(e.start(8,10)==91);e.sample(91,0,true,0);CHECK(e.result()==HumanoidEquipment::Result::Failed);
    }
    const auto* npc=sourceNpcVariant(6024);CHECK(npc && npc->hp==793 && npc->stamina==109);
    CHECK(npc && npc->poise==46 && npc->defense[0]>95);
    CHECK(humanoid_source::kShieldStability==66);
    const auto one=sourceNpcHit(2300000,{}),two=sourceNpcHit(2300200,{});
    CHECK(one.damage>0 && two.damage>one.damage && one.poise_damage==20 && two.poise_damage==30);
    CHECK(humanoid_source::kSwordArOne[0]>80 && humanoid_source::kSwordArOne[1]>80);
    CHECK(humanoid_source::kSwordArTwo[0]>humanoid_source::kSwordArOne[0]);
    CHECK(humanoid_source::kSwordArTwo[1]==humanoid_source::kSwordArOne[1]);
    NpcGuard guard;guard.resetHumanoid(npc);
    CHECK(sourceHumanoidResourceReady(c));
    auto missing=c;missing.dummy_count=0;CHECK(!sourceHumanoidResourceReady(missing));
    missing=c;missing.anims=nullptr;CHECK(!sourceHumanoidResourceReady(missing));
    missing=c;missing.hit_volume_count=0;CHECK(!sourceHumanoidResourceReady(missing));
    guard.update(true,false,.01f);guard.setNativeActive(true);
    float damage=50;bool broken=false;
    CHECK(guard.hit(1,false,25,&damage,&broken,1));
    CHECK(damage==0 && !broken && guard.stamina()==101); // trunc25*(1-.66)=8
    CHECK(guard.spend(100) && guard.stamina()==1);
    damage=50;guard.update(true,false,.01f);guard.setNativeActive(true);
    CHECK(guard.hit(1,false,25,&damage,&broken,1));
    CHECK(broken && damage==0 && guard.stamina()==-7); // native level1 retains shield cut on breaking impact
    guard.update(true,false,.1f);guard.setNativeActive(true);
    CHECK(!guard.active() && !guard.spend(1)); // no free block/attack at exhausted SP
    guard.regenerate(0,10);CHECK(guard.stamina()==-7);
    guard.regenerate(100,1);CHECK(guard.stamina()==45); // (45+20)*.8, native integer debit/carry
    guard.setHumanoidMode(HumanoidWeaponMode::RightTwoHand);
    guard.update(true,false,.1f);guard.setNativeActive(true);damage=50;
    CHECK(guard.hit(1,false,25,&damage,&broken,1));CHECK(!broken && damage==25);
    CHECK(guard.guardLevel()==2 && guard.guardMotion()==2);
    damage=50;CHECK(!guard.hit(-1,false,25,&damage,&broken,1));CHECK(damage==50);
    CHECK(!guard.hit(1,true,25,&damage,&broken,1));
    guard.resetHumanoid(npc);CHECK(guard.stamina()==109 && !guard.active());
    CHECK(guard.spend(108));guard.update(true,false,.1f);guard.setNativeActive(true);damage=50;
    CHECK(guard.hit(1,false,25,&damage,&broken,4));CHECK(broken && damage==50); // native level4 threshold200 clears guard
    guard.setHumanoidMode(HumanoidWeaponMode(255));guard.update(true,false,.1f);guard.setNativeActive(true);
    CHECK(!guard.canAct() && !guard.active());
}
static void sourceEquipmentQueue(const char* root,const CharacterData& c) {
    OriginalAi vm;CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));
    CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),"m18_01_00_00"));
    OriginalHollow source;HollowAiSettings settings;settings.require_source_plan=true;
    CHECK(source.attach(vm,6024,6020,6020,2,false,"m18_01_00_00","c0000_0003"));source.configure(settings);
    float durations[4]{};const uint32_t ids[]={40,86,91,30};
    for(unsigned i=0;i<4;++i){const int clip=clipIndex(c,ids[i]);CHECK(clip>=0);if(clip<0)return;durations[i]=c.anims[clip].duration;}
    HumanoidEquipment equipment;CHECK(equipment.configure(durations[0],durations[1],durations[2],durations[3]));
    HollowAiInput in;in.dt=1.f/60;in.player_radius=.32f;in.self_radius=.35f;in.line_of_sight=true;in.action_available=true;
    in.nav_valid[0]=in.nav_valid[1]=true;
    unsigned switches=0,one=0,two=0;
    for(unsigned tick=0;tick<400;++tick) {
        in.player={0,0,2.5f+float(tick%7)};in.humanoid_weapon_mode=equipment.mode();
        in.action_finished=false;in.action_failed=false;in.animation=0;
        in.player_guarding=tick%2==0;
        source.advance(in.dt);HollowMeleePlan plan;
        CHECK(settings.source_plan(settings.source_context,in,plan));if(source.error())break;
        if(plan.animation_action) {
            CHECK(plan.source_goal==2250 && plan.animation_action==8 && plan.count==0);
            const auto before=equipment.mode();uint32_t clip=equipment.start(8,plan.duration);CHECK(clip!=0);
            CHECK(equipment.mode()==before);++switches;
            for(unsigned budget=0;equipment.running() && budget<4;++budget) {
                const int index=clipIndex(c,clip);CHECK(index>=0);if(index<0)break;
                const float duration=c.anims[index].duration;
                clip=equipment.sample(clip,duration,true,duration);source.advance(duration);
            }
            CHECK(equipment.result()==HumanoidEquipment::Result::Completed && equipment.mode()!=before);
            in.humanoid_weapon_mode=equipment.mode();in.action_finished=true;
            source.completeAction(in);settings.source_complete(settings.source_context,1);
        } else if(plan.count) {
            for(unsigned i=0;i<plan.count;++i) {
                CHECK((plan.clips[i]>=234000)==(equipment.mode()==HumanoidWeaponMode::RightTwoHand));
                (equipment.mode()==HumanoidWeaponMode::OneHand?one:two)++;
                CHECK(clipIndex(c,plan.clips[i])>=0);
            }
            settings.source_complete(settings.source_context,1);
        }
    }
    CHECK(switches>2 && one>0 && two>0 && !source.error());
    std::printf("Oscar unmodified Lua queue: %u completed hand switches, %u one-hand and %u two-hand attacks (component completion fixture)\n",switches,one,two);
}
static void selection() {
    CHECK(!straightSwordNpcMotion(0,HumanoidWeaponMode::Unbound));
    CHECK(!straightSwordNpcMotion(0,HumanoidWeaponMode(255)));
    for(const auto mode:{HumanoidWeaponMode::OneHand,HumanoidWeaponMode::RightTwoHand}) {
        const bool two=mode==HumanoidWeaponMode::RightTwoHand;
        const uint32_t first=two?234000:233000,heavy=two?234300:233300;
        const auto a=straightSwordNpcMotion(0,mode);
        const auto b=straightSwordNpcMotion(1,mode);
        CHECK(a.clip==first && a.esd_state==(two?107:46));
        CHECK(b.clip==heavy && b.esd_state==(two?115:89));
        auto next=straightSwordNpcMotion(0,mode,first,true);
        CHECK(next.clip==first+1 && next.esd_state==(two?109:48));
        CHECK(straightSwordNpcMotion(0,mode,next.clip,true).clip==first+2);
        CHECK(straightSwordNpcMotion(0,mode,first+2,true).clip==first+1);
        CHECK(straightSwordNpcMotion(0,mode,heavy,true).clip==first+1);
        CHECK(straightSwordNpcMotion(0,mode,heavy+1,true).clip==first+1);
        CHECK(!straightSwordNpcMotion(0,mode,two?233000:234000,true));
        CHECK(!straightSwordNpcMotion(1,mode,first,true)); // unreviewed heavy-chain transition
        for(unsigned request=2;request<=29;++request)CHECK(!straightSwordNpcMotion(request,mode));
        for(unsigned clip=700;clip<=733;++clip) {
            CHECK(!straightSwordNpcMotion(0,mode,clip,false));
            CHECK(!straightSwordNpcMotion(0,mode,clip,true));
        }
    }
}
static void sourcePlans(const char* root,const CharacterData& c) {
    for(const auto mode:{HumanoidWeaponMode::OneHand,HumanoidWeaponMode::RightTwoHand}) {
        OriginalAi vm;
        CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));
        CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),"m18_01_00_00"));
        const auto* binding=vm.data()?vm.data()->binding(6024):nullptr;
        CHECK(binding && binding->npc==6021 && binding->goal==6020 && binding->initial==6021);
        if(!binding)continue;
        CHECK(binding->weapon_right==209008 && binding->category_right==0 && !std::strcmp(binding->model,"c0000"));
        OriginalHollow source;HollowAiSettings settings;settings.require_source_plan=true;
        CHECK(source.attach(vm,6024,6020,6020,2,false,"m18_01_00_00","c0000_0003"));source.configure(settings);
        HollowAiInput in;in.dt=1.f/60;in.player_radius=.32f;in.line_of_sight=true;
        in.nav_valid[0]=in.nav_valid[1]=true;in.humanoid_weapon_mode=mode;
        unsigned attacks=0,heavy=0,combos=0,unsupported=0;
        for(unsigned tick=0;tick<300;++tick) {
            in.feet=in.home={0,0,0};in.player={0,0,1.5f+float(tick%6)};in.animation=0;
            source.advance(in.dt);HollowMeleePlan plan;
            const bool ok=settings.source_plan(settings.source_context,in,plan);
            if(!ok){std::fprintf(stderr,"Oscar source plan error: %s\n",source.error());CHECK(ok);break;}
            if(plan.unsupported_action){++unsupported;CHECK(plan.count==0);continue;}
            if(!plan.count)continue;
            ++attacks;combos+=plan.count>1;
            CHECK(plan.source_attack && plan.source_timed_attacks);
            for(unsigned k=0;k<plan.count;++k) {
                CHECK(plan.clips[k]>=233000 && plan.clips[k]<=234301);
                CHECK((plan.clips[k]>=234000)==(mode==HumanoidWeaponMode::RightTwoHand));
                const int clip=clipIndex(c,plan.clips[k]);CHECK(clip>=0);
                bool mapped=false;
                if(clip>=0)for(unsigned j=0;j<c.anims[clip].event_count;++j) {
                    const auto& e=c.events[c.anims[clip].first_event+j];if(e.type!=1)continue;
                    uint32_t judge=0;std::memcpy(&judge,e.params+8,4);
                    const auto* a=findAttack(c,judge);mapped|=a && a->hit_count>0;
                }
                CHECK(mapped);
                heavy+=plan.clips[k]==233300 || plan.clips[k]==234300;
                if(k)CHECK(plan.clips[k]==plan.clips[0]+k); // this source queues at most two normals
            }
            settings.source_complete(settings.source_context,1); // component completion fixture
        }
        CHECK(attacks>0 && heavy>0 && combos>0 && unsupported>0);
        CHECK(!source.error());
        std::printf("Oscar real Lua fixed mode=%u attack_plans=%u heavy=%u combos=%u unsupported=%u (no action executor in this component fixture)\n",
                    unsigned(mode),attacks,heavy,combos,unsupported);
    }
    // Missing equipment state must be observable, not silently declared one-handed.
    OriginalAi vm;CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));
    CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),"m18_01_00_00"));
    OriginalHollow source;HollowAiSettings settings;
    CHECK(source.attach(vm,6024,6020,6020,2,false,"m18_01_00_00","c0000_0003"));source.configure(settings);
    HollowAiInput in;in.player={0,0,2};HollowMeleePlan plan;
    CHECK(!settings.source_plan(settings.source_context,in,plan));CHECK(source.error()!=nullptr);CHECK(plan.count==0);
}
static void contacts(const CharacterData& c) {
    std::vector<Mat34> pose(c.bone_count),skin(c.bone_count);Mat34 world{};
    world.m[0][0]=world.m[1][1]=world.m[2][2]=1;
    unsigned clips=0;
    for(unsigned clip=0;clip<c.anim_count;++clip) {
        const auto& a=c.anims[clip];const dsf::TaeEvent* window=nullptr;
        if(a.id<233000)continue; // e.g. guard-break110 retains its distinct flags64/judge450 event
        for(unsigned k=0;k<a.event_count;++k)if(c.events[a.first_event+k].type==1) {
            CHECK(window==nullptr);window=&c.events[a.first_event+k];
        }
        if(!window)continue;++clips;
        uint32_t judge=0;std::memcpy(&judge,window->params+8,4);
        const auto* attack=findAttack(c,judge);CHECK(attack && attack->hit_count>0);if(!attack)continue;
        CHECK(attack->ref_type==dsf::kAttackRefAtkParam && attack->ref_id>=2300000 && attack->ref_id<=2300300);
        evaluatePose(c,int(clip),(window->start+window->end)*.5f,pose.data(),skin.data());
        PoseSource source;source.model=pose.data();BodyPart volumes[4];
        const auto n=attackVolumes(c,*attack,source,world,volumes);CHECK(n==attack->hit_count && n>0);if(!n)continue;
        const Vec3 point=(volumes[0].a+volumes[0].b)*.5f;
        for(unsigned schedule=0;schedule<5;++schedule) {
            CombatWorld combat;CHECK(combat.init());
            const int actor=combat.add({.32f,1.7f,1},{});
            const int target=combat.add({.05f,.1f,0},{point.x,point.y-.05f,point.z});CHECK(actor>=0 && target>=0);
            TaeAttackDriver driver;float time=0;unsigned hits=0,frame=0;
            while(time<a.duration+.05f) {
                float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?.05f:frame%2?.05f:1.f/30;
                if(schedule==4 && time<window->start && time+dt>=window->start-.1f)dt=.4f;
                const float next=std::fmin(time+dt,a.duration+.06f);
                evaluatePose(c,int(clip),std::fmin(next,a.duration),pose.data(),skin.data());
                driver.update(combat,actor,c,int(clip),time,next,source,world);
                HitEvent event[4];const auto count=combat.takeHits(event,4);hits+=count;
                if(next<window->start)CHECK(count==0);
                for(unsigned h=0;h<count;++h) {
                    CHECK(event[h].attacker==actor && event[h].target==target);
                    CHECK(driver.attackOfSwing(event[h].swing)==attack);
                    CHECK(next>=window->start && time<window->end);
                }
                time=next;++frame;CHECK(frame<1000);if(frame>=1000)break;
            }
            CHECK(hits==1);CHECK(driver.stats().windows_opened==1 && driver.stats().windows_closed==1);
            CHECK(driver.stats().unknown_judges==0 && driver.stats().untracked_events==0);
            driver.endAll(combat);const TaeAttackDriver::Window* active=nullptr;CHECK(driver.activeWindows(&active)==0);
        }
    }
    CHECK(clips==12);
    std::printf("Oscar source TAE/contacts: %u clips x 5 schedules; geometric contacts only, no final damage claim\n",clips);
}
int main(int argc,char** argv) {
    if(argc!=3)return 2;selection();CharacterData c;
    CHECK(loadCharacter(argv[2],&c)==LoadError::None);
    if(c.data) {
        CHECK(c.instance_count==1 && c.instances[0].entity_id==6024);
        CHECK(c.combat==nullptr && c.body_volume_count==0); // humanoid stats/body are not zero-filled NpcParam
        CHECK(c.attack_count==10 && c.dummy_count==4);
        equipmentLifecycle(c);sourceEquipmentQueue(argv[1],c);contacts(c);sourcePlans(argv[1],c);freeCharacter(&c);CHECK(c.data==nullptr);
    }
    std::printf("Humanoid motions: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
