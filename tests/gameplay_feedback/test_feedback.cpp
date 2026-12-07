#include "gameplay/ai/hollow_ai.h"
#include "gameplay/audio/tae_sound.h"
#include "gameplay/combat/npc_attack.h"
#include "engine/anim/character.h"
#include "engine/audio/audio_system.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
using namespace ds;
using namespace ds::gameplay;
static int checks=0, failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);}} while(0)
static HollowAiInput observed() {
    HollowAiInput in;in.player=Vec3(0,0,1.5f);in.line_of_sight=true;in.dt=1.0f/60;return in;
}
static void enterApproach(HollowAiController& ai,HollowAiInput& in) {
    for(int i=0;i<4;++i)ai.update(in);
    CHECK(ai.state()==HollowAiState::Approach);
}
void runAudioTests(const char*,int*,int*);
int main(int argc,char** argv) {
    // The actor has observed the target, but waypoint steering faces it the wrong way.
    HollowAiSettings settings;settings.melee=HollowMeleePolicy::Sword;settings.reaction_delay=0;
    settings.field_of_view_degrees=90;settings.detection_range=30;settings.seed=1810103;
    HollowAiController ai;CHECK(ai.init(settings));auto in=observed();enterApproach(ai,in);
    in.yaw=3.14159265f;
    auto out=ai.update(in);
    CHECK(out.state==HollowAiState::Approach && out.face_target && !out.target_visible && !out.may_attack);
    CHECK(out.destination.z==1.5f); // memory, not the unobserved live player position
    for(int i=0;i<100;++i) {
        const float want=std::atan2(out.destination.x-in.feet.x,out.destination.z-in.feet.z);
        const float diff=std::remainder(want-in.yaw,6.2831853f);
        if(out.face_target)in.yaw+=std::fmax(-3.14159265f*in.dt,std::fmin(3.14159265f*in.dt,diff));
        out=ai.update(in);
    }
    CHECK(out.target_visible && out.may_attack); // turns, reacquires, can attack instead of returning home
    in.line_of_sight=false;
    for(int i=0;i<200;++i) {out=ai.update(in);CHECK(!out.may_attack);}
    CHECK(out.state==HollowAiState::ReturnHome || out.state==HollowAiState::Idle);

    // A real hit from behind updates memory, but never grants wall-penetrating visibility.
    ai.reset(Vec3());in=observed();in.player=Vec3(0,0,-2);in.staggered=true;in.line_of_sight=false;
    out=ai.update(in);CHECK(out.state==HollowAiState::Stagger);
    CHECK(ai.lastKnownPlayer().z==-2 && !out.target_visible && !out.may_attack);
    in.staggered=false;out=ai.update(in);CHECK(out.state==HollowAiState::Chase && out.move);
    ai.markDead();in.staggered=true;in.player.z=9;out=ai.update(in);
    CHECK(out.state==HollowAiState::Dead && ai.lastKnownPlayer().z==-2);
    ai.reset(Vec3(2,0,2));CHECK(ai.lastKnownPlayer().z==2 && ai.state()==HollowAiState::Idle);
    ai.reset(Vec3());in=observed();in.player.z=12;enterApproach(ai,in);
    out=ai.update(in);CHECK(out.run && out.move && !out.face_target);

    // Exercise the real FSM + existing concurrency/cooldown group together for three actors.
    // This is a logic regression, not physical combat acceptance or a navigation simulation.
    HollowAiController group[3];NpcAttackGroup attacks;NpcAttackSettings cfg;
    cfg.attack_count=9;for(int i=0;i<9;++i)cfg.attack_seconds[i]=0.3f+0.05f*i;
    CHECK(attacks.init(3,cfg));NpcState states[3];NpcCommand commands[3];unsigned starts=0,clips=0,combos=0;
    for(unsigned i=0;i<3;++i){settings.seed=1810103+i;CHECK(group[i].init(settings));}
    for(unsigned tick=0;tick<2400;++tick) {
        for(int i=0;i<3;++i) {
            auto input=observed();input.player.z=0.8f;
            input.attack_active=attacks.phase(i)==NpcAttackPhase::Attacking;
            input.recovering=attacks.phase(i)==NpcAttackPhase::Cooldown;
            const int attack=attacks.attack(i);
            input.attack_finished=input.attack_active && attack>=0 && attacks.phaseTime(i)+input.dt>=cfg.attack_seconds[attack];
            const auto decision=group[i].update(input);
            states[i]=NpcState();states[i].alive=true;states[i].busy=!decision.may_attack && !input.attack_active;
            states[i].requested_attack=decision.attack_clip ? int(decision.attack_clip)-3000 : -1;
            states[i].combo_continue=decision.combo_continue;combos+=decision.combo_continue;
            if(decision.preferred_range>0)attacks.setAttackRange(i,decision.preferred_range,decision.preferred_range+1,1);
        }
        attacks.update(states,Vec3(0,0,0.8f),true,1.0f/60,commands);
        CHECK(attacks.attackers()<=3);
        for(const auto& cmd:commands)if(cmd.start>=0){CHECK(cmd.start<9);++starts;clips|=1u<<cmd.start;}
    }
    CHECK(starts>20 && combos>0 && (clips&(clips-1))!=0);

    // Original queues own the full animation and subsequent Wait/Side/Approach.
    // The legacy demo's unrelated 2-second cooldown must not delay those goals.
    {
        NpcAttackSettings timing;timing.attack_count=2;timing.attack_seconds[0]=timing.attack_seconds[1]=.1f;
        timing.cooldown_min=timing.cooldown_max=2;
        NpcAttackGroup mixed;CHECK(mixed.init(2,timing));NpcState state[2];NpcCommand command[2];
        state[0].source_recovery=true;
        mixed.update(state,Vec3(0,0,1),true,.01f,command);
        CHECK(command[0].start==0&&command[1].start==1);
        mixed.update(state,Vec3(0,0,1),true,.1f,command);
        CHECK(mixed.phase(0)==NpcAttackPhase::Cooldown&&command[0].start==-1); // explicit handoff, no replay
        state[0].busy=state[1].busy=true; // an original Wait is still authoritative
        mixed.update(state,Vec3(0,0,1),true,.01f,command);
        CHECK(mixed.phase(0)==NpcAttackPhase::Idle&&mixed.phase(1)==NpcAttackPhase::Cooldown);
        for(unsigned i=0;i<15;++i) {
            mixed.update(state,Vec3(0,0,1),true,1.f/60,command);
            CHECK(command[0].start==-1);
        }
        state[0].busy=false;state[0].requested_attack=1;
        mixed.update(state,Vec3(0,0,1),true,.01f,command);
        CHECK(command[0].start==1&&command[1].start==-1);
        mixed.interrupt(0);state[0].busy=true;
        mixed.update(state,Vec3(0,0,1),true,.01f,command);
        CHECK(mixed.phase(0)==NpcAttackPhase::Idle&&command[0].start==-1);
        state[0].alive=false;mixed.update(state,Vec3(0,0,1),true,.01f,command);
        CHECK(mixed.phase(0)==NpcAttackPhase::Idle&&command[0].start==-1);
        mixed.reset();state[0].alive=true;state[0].busy=false;
        mixed.update(state,Vec3(0,0,1),true,.01f,command);CHECK(command[0].start==1);
    }

    const int32_t bytes[4]={1,223204000,10,1};TaeSoundCue cue;
    for(auto typ:{128u,129u,130u}) {
        CHECK(decodeTaeSound(typ,reinterpret_cast<const uint8_t*>(bytes),16,&cue));
        CHECK(cue.type==1 && cue.id==223204000);
        CHECK(typ==128 ? cue.dummy==-1 && cue.slot==-1 : cue.dummy==10 && cue.slot==1);
        CHECK(!decodeTaeSound(typ,reinterpret_cast<const uint8_t*>(bytes),typ==128 ? 7:15,&cue));
    }
    CHECK(!decodeTaeSound(131,reinterpret_cast<const uint8_t*>(bytes),16,&cue));
    CHECK(!decodeTaeSound(128,nullptr,16,&cue));CHECK(!decodeTaeSound(128,reinterpret_cast<const uint8_t*>(bytes),16,nullptr));
    int32_t invalid[4]={-1,2,0,0};CHECK(!decodeTaeSound(129,reinterpret_cast<const uint8_t*>(invalid),16,&cue));
    invalid[0]=1;invalid[1]=-1;CHECK(!decodeTaeSound(130,reinterpret_cast<const uint8_t*>(invalid),16,&cue));
    CHECK(taeSoundCrossed(0,0,0,false,false));
    CHECK(taeSoundCrossed(0.1f,0.05f,0.15f,true,false));
    CHECK(!taeSoundCrossed(0.1f,0.15f,0.15f,true,false));
    CHECK(!taeSoundCrossed(0.8f,0.7f,0.1f,true,false)); // repeated roll: no phantom tail
    CHECK(taeSoundCrossed(0.05f,0.7f,0.1f,true,false));
    CHECK(taeSoundCrossed(0.8f,0.7f,0.1f,true,true)); // actual locomotion loop: tail + head
    CHECK(taeSoundCrossed(0.05f,0.7f,0.1f,true,true));
    CHECK(!taeSoundCrossed(0.5f,0.7f,0.1f,true,true));
    runAudioTests(argc>1 ? argv[1] : nullptr,&checks,&failures);
    if(argc>1) {
        const std::string map=argv[1];SoundBankData bank;
        CHECK(loadSoundBank((map+"/sounds.dsb").c_str(),&bank)==LoadError::None);
        struct LookupBackend:AudioBackend {
            uint32_t voiceCount()const override{return 1;}
            bool upload(const SoundBankData&)override{return true;}
            void release()override{}
            bool start(uint32_t,uint32_t,float,float)override{return true;}
            void setGains(uint32_t,float,float)override{}
            void stop(uint32_t)override{}
            bool playing(uint32_t)const override{return false;}
        } backend;
        AudioSystem audio;CHECK(audio.init(&backend,&bank));unsigned extra=0,boss128=0,boss_extended=0;
        for(const char* model:{"c0000","c2232","c2500","c2550","o8530","o8540","o8541","o8542","o8544"}) {
            CharacterData data;const std::string path=map+(model[0]=='c' ? "/chars/":"/objs/")+model+"/"+model+".dsa";
            CHECK(loadCharacter(path.c_str(),&data)==LoadError::None);
            if(!std::strcmp(model,"c0000")) {
                bool impact=false;unsigned cues=0;
                for(uint32_t a=0;a<data.anim_count;++a)if(data.anims[a].id==140) {
                    impact=true;
                    for(uint32_t i=0;i<data.anims[a].event_count;++i) {
                        const auto& event=data.events[data.anims[a].first_event+i];TaeSoundCue cue;
                        if(!decodeTaeSound(event.type,event.params,event.param_size<16?event.param_size:16,&cue))continue;
                        ++cues;CHECK(audio.findEvent(cue.type,cue.id)>=0);
                    }
                }
                CHECK(impact&&cues>0);
            }
            for(uint32_t e=0;e<data.event_count;++e) {
                const auto& ev=data.events[e];TaeSoundCue sound;
                if(!decodeTaeSound(ev.type,ev.params,ev.param_size<16 ? ev.param_size:16,&sound))continue;
                if(ev.type==129 || ev.type==130) {
                    ++extra;CHECK(audio.findEvent(sound.type,sound.id)>=0);
                    if(model[0]=='c' && sound.dummy>=0) {
                        bool found=false;for(uint32_t d=0;d<data.dummy_count;++d)found|=data.dummies[d].ref_id==sound.dummy;
                        CHECK(found);
                    }
                }
                if(!std::strcmp(model,"c2232") && ev.type==128) {
                    ++boss128;CHECK(audio.findEvent(sound.type,sound.id)>=0);
                }
            }
            if(!std::strcmp(model,"c2232")) {
                // Original c2232 TAE: run 500 adds two 223201001 cues at .4/1.1s;
                // step 701 adds 7, and 3020/3021/3022 add 1 each. Preserve core 127.
                for(uint32_t i=0;i<data.anim_count;++i) {
                    const auto& a=data.anims[i];
                    if(a.id!=500 && a.id!=701 && a.id!=3020 && a.id!=3021 && a.id!=3022)continue;
                    unsigned count=0;
                    for(uint32_t e=0;e<a.event_count;++e)count+=data.events[a.first_event+e].type==128;
                    CHECK(count==(a.id==500 ? 2u:a.id==701 ? 7u:1u));boss_extended+=count;
                }
            }
            freeCharacter(&data);
        }
        CHECK(extra==80 && boss128==127+boss_extended);
        std::printf("real assets: %u new sound cues and %u preserved boss128 cues resolve\n",extra,boss128);
        audio.shutdown();freeSoundBank(&bank);
    }
    std::printf("feedback: %d checks, %d failures; %u attack starts, %u combo continuations, clips=0x%x\n",checks,failures,starts,combos,clips);
    return failures ? 1:0;
}
