#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/original_boss.h"
#include "gameplay/ai/common_goal_policy.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/combat/combat_pressure.h"
#include "gameplay/combat/equipment_source_tables.h"
#include "engine/anim/character.h"
#include <cstdio>
#include <cmath>
#include <string>
#include <algorithm>
using namespace ds;
using namespace ds::gameplay;
// Deterministic source-decision/executor fixture, not world/hardware acceptance.
// Locomotion is unobstructed kinematic input; contacts are not fabricated.
static int anim(const CharacterData& c,uint32_t id) {
    for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==id)return int(i);
    return -1;
}
static bool scenario(const char* pack,const char* profiles,const CharacterData& c,
                     unsigned count,float distance,bool guard,bool item) {
    OriginalAi vm;
    if(!vm.load(pack)||!vm.loadData(profiles,"m18_01_00_00"))return false;
    OriginalHollow source[3];HollowAiController ai[3];CombatPressure pressure[3];
    HollowAiInput in[3];HollowAiOutput out[3];NpcState state[3];NpcCommand cmd[3];
    int clip[3]={-1,-1,-1};float time[3]{};uint32_t clips[3][10]{};
    NpcAttackSettings config;config.attack_count=10;
    for(float& seconds:config.attack_seconds)seconds=1;
    NpcAttackGroup group;if(!group.init(int(count),config))return false;
    for(unsigned i=0;i<count;++i) {
        const uint32_t entity=count==1?1810103:1810201+i;
        const auto* b=vm.data()->binding(entity);const auto* v=combat_source::npcVariant(entity);
        if(!b||!v)return false;
        HollowAiSettings s;s.seed=entity;s.melee=HollowMeleePolicy::Sword;
        s.detection_range=v->eye;s.field_of_view_degrees=v->fov;
        if(!source[i].attach(vm,entity,b->goal,b->think,s.attack_range,v->admirer))return false;
        source[i].configure(s);
        for(unsigned k=0;k<10;++k) {
            uint32_t id=b->animation_offset+3000+k;
            if(anim(c,id)<0)id=3000+k;
            const int a=anim(c,id);clips[i][k]=id;s.melee_clips[k]=id;
            if(a>=0)group.setAttackSeconds(int(i),int(k),c.anims[a].duration);
        }
        if(!ai[i].init(s))return false;
        const float angle=count==1?0:float(i)*6.2831853f/float(count);
        in[i].feet=in[i].home=Vec3(std::sin(angle)*distance,0,-std::cos(angle)*distance);
        in[i].yaw=std::atan2(-in[i].feet.x,-in[i].feet.z);
        in[i].player_radius=.32f;in[i].line_of_sight=true;in[i].dt=1.f/60;
        in[i].damage_events_valid=true;
    }
    for(unsigned tick=0;tick<3600;++tick) {
        for(unsigned i=0;i<count;++i) {
            auto& input=in[i];input.attack_active=group.phase(i)==NpcAttackPhase::Attacking;
            input.recovering=group.phase(i)==NpcAttackPhase::Cooldown;
            input.nearby_friends=uint8_t(count-1);
            input.attack_role=input.attack_active||group.attackers()<3?0:1;
            input.player_guarding=guard;input.player_using_item=item&&tick%600<120;
            input.animation=clip[i]>=0?c.anims[clip[i]].id:0;
            input.attack_finished=input.attack_active&&clip[i]>=0&&time[i]+input.dt>=c.anims[clip[i]].duration;
            input.source_combo=clip[i]>=0&&sourceActionFlag(c,unsigned(clip[i]),time[i],23);
            source[i].advance(input.dt);out[i]=ai[i].update(input);
            if(source[i].error()){std::fprintf(stderr,"%s\n",source[i].error());return false;}
            if(out[i].completed_goal) {
                pressure[i].completed(out[i].goal_result,out[i].completed_goal);
                if(count==1 && distance==2.4f && !guard && !item)
                    std::fprintf(stderr,"hollow tick=%u goal=%u result=%d distance=%.4f clip=%u time=%.4f\n",tick,
                        out[i].completed_goal,out[i].goal_result,length(input.feet),input.animation,time[i]);
            }
            state[i]={};state[i].feet=input.feet;state[i].yaw=input.yaw;
            state[i].busy=!out[i].may_attack&&!input.attack_active;
            state[i].source_recovery=true;state[i].source_attack_facing=out[i].source_attack_facing;
            state[i].attack_turn_remaining=out[i].attack_turn_remaining;state[i].attack_turn_tolerance=out[i].attack_turn_tolerance;
            state[i].combo_continue=out[i].combo_continue;state[i].source_combo_window=out[i].source_combo_window;
            for(unsigned k=0;k<10;++k)if(clips[i][k]==out[i].attack_clip)state[i].requested_attack=int(k);
            if(out[i].preferred_range>0)group.setAttackRange(i,out[i].preferred_range,out[i].preferred_range+1,1);
        }
        group.update(state,Vec3(),true,1.f/60,cmd);
        if(group.attackers()>3)return false;
        for(unsigned i=0;i<count;++i) {
            auto& input=in[i];input.yaw=cmd[i].yaw;
            if(cmd[i].start>=0) {
                ++pressure[i].admissions;clip[i]=anim(c,clips[i][cmd[i].start]);time[i]=0;
                pressure[i].started(clips[i][cmd[i].start]);
            } else {
                if(input.attack_active && clip[i]>=0) {
                    Vec3 delta;float yaw=0;
                    if(rootMotionDelta(c,unsigned(clip[i]),time[i],time[i]+input.dt,&delta,&yaw)) {
                        input.feet+=Vec3(delta.x*std::cos(input.yaw)+delta.z*std::sin(input.yaw),0,
                                         delta.z*std::cos(input.yaw)-delta.x*std::sin(input.yaw));input.yaw+=yaw;
                    }
                }
                time[i]+=input.dt;
            }
            if(count==1&&distance==1.5f&&!guard&&!item&&cmd[i].admission==NpcAdmission::Range&&pressure[i].previous_rejection!=NpcAdmission::Range)
                std::fprintf(stderr,"range tick=%u feet=(%.3f %.3f %.3f) state=%u reach=%.3f may=%d clip=%u cmd=%d\n",tick,input.feet.x,input.feet.y,input.feet.z,unsigned(out[i].state),out[i].preferred_range,int(out[i].may_attack),out[i].attack_clip,cmd[i].start);
            pressure[i].sample(unsigned(out[i].state),input.dt,out[i].target_visible,
                out[i].move||out[i].state==HollowAiState::Tactic||input.attack_active||input.recovering,
                out[i].may_attack,cmd[i].admission,input.navigation_failed,source[i].decisions());
            if(out[i].move) {
                Vec3 d=out[i].destination-input.feet;d.y=0;const float len=length(d);
                if(len>.001f) {
                    input.feet+=d*(std::fmin(len,(out[i].run?3.f:1.5f)*input.dt)/len);
                    input.yaw=std::atan2(d.x,d.z);
                }
            }
            if(out[i].face_target&&!input.attack_active) {
                const float want=std::atan2(-input.feet.x,-input.feet.z);
                input.yaw+=std::clamp(std::remainder(want-input.yaw,6.2831853f),-3.14159f*input.dt,3.14159f*input.dt);
            }
        }
    }
    for(unsigned i=0;i<count;++i) {
        const auto& p=pressure[i];const auto& g=source[i].goalCounters();
        std::printf("{\"kind\":\"hollow_states\",\"group\":%u,\"distance\":%.2f,\"npc\":%u,\"guard\":%s,\"item\":%s,\"states\":[",count,distance,i,guard?"true":"false",item?"true":"false");
        for(unsigned k=0;k<16;++k)std::printf("%s%.3f",k?",":"",p.state_seconds[k]);
        std::printf("],\"rejections\":[");for(unsigned k=0;k<unsigned(NpcAdmission::Count);++k)std::printf("%s%u",k?",":"",p.rejections[k]);std::puts("]}");
        std::printf("{\"group\":%u,\"distance\":%.2f,\"guard\":%s,\"item\":%s,\"npc\":%u,\"visible\":%.3f,\"idle_visible\":%.3f,\"admissions\":%u,\"decisions\":%u,\"goals_queued\":%u,\"goals_decoded\":%u,\"completed\":%u,\"failed\":%u,\"max_gap\":%.4f,\"interrupts\":%u,\"responses\":%u,\"unsupported\":%u}\n",
            count,distance,guard?"true":"false",item?"true":"false",i,p.visible_seconds,p.idle_visible_seconds,
            p.admissions,source[i].decisions(),g.queued,g.decoded,p.goals_completed,p.goals_failed,p.max_decision_gap_seconds,
            source[i].interruptCalls(),source[i].interruptResponses(),source[i].unsupported());
    }
    return true;
}
static bool bossScenario(const char* pack,const char* profiles,const CharacterData& c,float initial_distance,float angle,bool item,bool dummy) {
    OriginalAi vm;if(!vm.load(pack)||!vm.loadData(profiles,"m18_01_00_00"))return false;
    AsylumDemonController controller;OriginalBoss source;if(!source.attach(vm,controller))return false;
    controller.reset();controller.enterEncounter();controller.beginEntrance();
    AsylumDemonInput in;in.dt=1.f/60;in.clip_id=9060;in.clip_finished=true;
    controller.update(in);in.clip_finished=false;in.clip_id=0;
    in.source_regions_valid=true;in.balcony_clips_available=true;in.backstep_available=true;in.run_available=true;
    in.target_visible=true;in.regions=Arena|Ground;
    in.boss_feet=Vec3(3.1f,198,18.7f);
    in.player_feet=in.boss_feet+Vec3(std::sin(angle)*initial_distance,0,std::cos(angle)*initial_distance);
    bool loop=true;float time=0;int clip=anim(c,0);CombatPressure p;uint32_t combos=0;
    for(unsigned tick=0;tick<7200;++tick) {
        in.clip_id=clip>=0?c.anims[clip].id:0;in.clip_time=time;
        in.clip_finished=clip>=0&&!loop&&time+in.dt>=c.anims[clip].duration;
        in.source_combo=clip>=0&&sourceActionFlag(c,unsigned(clip),time,23);
        in.player_using_item=item&&tick%600<120;
        in.observe_dummy3=dummy;
        const auto delta=in.player_feet-in.boss_feet;
        in.target_distance_known=c.combat&&sourceAttackDistance(delta,c.combat->body_radius,.32f,in.target_distance);
        in.target_distance_xz=std::fmax(0.f,length(delta)-(c.combat?c.combat->body_radius:0)-.32f);
        source.advance(in.dt);const auto command=controller.update(in);
        if(source.error()){std::fprintf(stderr,"%s\n",source.error());return false;}
        if(command.source_event!=AsylumGoalEvent::None)p.completed(command.source_event==AsylumGoalEvent::Completed?1:-1,command.source_goal);
        if(command.source_combo)++combos;
        p.sample(unsigned(controller.state()),in.dt,in.target_visible,controller.state()!=AsylumDemonState::Idle,
                 command.play_clip&&command.clip_id>=3000,NpcAdmission::None,false,source.decisions());
        if(command.play_clip) {
            const int next=anim(c,command.clip_id);if(next<0){std::fprintf(stderr,"boss missing %u\n",command.clip_id);return false;}
            if(command.clip_id>=3000&&command.clip_id<3024){++p.admissions;p.started(command.clip_id);}
            clip=next;time=0;loop=command.loop;
        }
        in.boss_yaw+=command.turn;
        if(clip>=0) {
            Vec3 motion;float yaw=0;
            const float end=std::fmin(time+in.dt,c.anims[clip].duration);
            if(rootMotionDelta(c,unsigned(clip),time,end,&motion,&yaw)) {
                in.boss_feet+=Vec3(motion.x*std::cos(in.boss_yaw)+motion.z*std::sin(in.boss_yaw),0,
                                  motion.z*std::cos(in.boss_yaw)-motion.x*std::sin(in.boss_yaw));in.boss_yaw+=yaw;
            }
            time=end;if(loop&&time>=c.anims[clip].duration)time=0;
        }
    }
    std::printf("{\"kind\":\"boss\",\"distance\":%.1f,\"angle\":%.1f,\"item\":%s,\"dummy3\":%s,\"decisions\":%u,\"interrupts\":%u,\"responses\":%u,\"queued\":%u,\"decoded\":%u,\"admissions\":%u,\"combo\":%u,\"failed\":%u,\"idle\":%.3f,\"choices\":[",
        initial_distance,angle,item?"true":"false",dummy?"true":"false",source.decisions(),source.interruptCalls(),source.interruptResponses(),source.goalCounters().queued,
        source.goalCounters().decoded,p.admissions,combos,p.goals_failed,p.idle_visible_seconds);
    for(unsigned k=0;k<24;++k)std::printf("%s%u",k?",":"",source.goalCounters().choices[k]);std::printf("],\"played\":[");
    for(unsigned k=0;k<24;++k)std::printf("%s%u",k?",":"",p.played[k]);std::printf("],\"states\":[");
    for(unsigned k=0;k<16;++k)std::printf("%s%.3f",k?",":"",p.state_seconds[k]);std::puts("]}");
    return source.decisions()>0&&p.admissions>0;
}
int main(int argc,char** argv) {
    if(argc!=5)return 2;
    // Optional diagnostics are observational, bounded and resettable.
    CombatPressure telemetry;
    telemetry.sample(16,NAN,true,false,true,NpcAdmission::Slots,true,0);
    if(telemetry.visible_seconds!=0)return 1;
    for(unsigned i=0;i<3;++i)telemetry.sample(1,.1f,true,false,true,NpcAdmission::Slots,true,0);
    if(telemetry.opportunities!=1 || telemetry.rejections[unsigned(NpcAdmission::Slots)]!=1)return 1;
    telemetry.completed(1,2100);telemetry.sample(1,.1f,true,true,false,NpcAdmission::None,false,1);
    if(telemetry.decision_gaps!=1 || telemetry.max_decision_gap_seconds!=.1f)return 1;
    telemetry.contact(3,false,false,true,true);telemetry.contact(0,true,false,false,false);
    if(telemetry.damage!=3 || telemetry.punished_items!=1 || telemetry.blocks!=1)return 1;
    telemetry.started(13000,10000);
    if(telemetry.animation_starts!=1 || telemetry.played[0]!=1)return 1;
    telemetry={};if(telemetry.visible_seconds!=0 || telemetry.goals_completed)return 1;
    CombatDecisionSample decision;decision.delay=CombatDelay::SourceWait;
    if(!telemetry.decisionChanged(decision,.1f))return 1;
    decision.seconds+=.1f;decision.distance=9;decision.remaining=2;
    if(telemetry.decisionChanged(decision,.1f))return 1; // no per-frame timer log
    decision.goal=2000;if(!telemetry.decisionChanged(decision,.1f))return 1;
    if(std::fabs(telemetry.delay_seconds[unsigned(CombatDelay::SourceWait)]-.3f)>1e-6f)return 1;
    decision.windows=1;if(!telemetry.decisionChanged(decision,NAN))return 1;
    if(std::fabs(telemetry.delay_seconds[unsigned(CombatDelay::SourceWait)]-.3f)>1e-6f)return 1;
    telemetry={};if(telemetry.decision_seen || telemetry.delay_seconds[0])return 1;
    CharacterData c;loadCharacter(argv[3],&c);if(!c.info)return 2;
    bool ok=true;
    for(unsigned count:{1u,2u,3u})for(float d:{1.5f,2.4f,4.f,8.f})
        ok=scenario(argv[1],argv[2],c,count,d,false,false)&&ok;
    ok=scenario(argv[1],argv[2],c,1,1.5f,true,false)&&ok;
    ok=scenario(argv[1],argv[2],c,1,1.5f,false,true)&&ok;
    freeCharacter(&c);loadCharacter(argv[4],&c);if(!c.info)return 2;
    for(float distance:{4.f,8.f,12.f})for(float angle:{0.f,1.5707963f,3.14159265f})
        ok=bossScenario(argv[1],argv[2],c,distance,angle,false,false)&&ok;
    ok=bossScenario(argv[1],argv[2],c,8,0,true,false)&&ok;
    ok=bossScenario(argv[1],argv[2],c,4,3.14159265f,false,true)&&ok;
    freeCharacter(&c);return ok?0:1;
}
