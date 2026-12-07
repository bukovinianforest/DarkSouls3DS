#pragma once
#include "gameplay/character/character_controller.h"
#include "gameplay/ai/humanoid_motion.h"
#include <cmath>
namespace ds::gameplay {
// Development input producer only. All distances/tactics/timeouts here choose
// ordinary controls; they are not source damage/AI/action-admission constants.
class PlayerMovesetInput {
public:
    struct View {
        Vec3 feet{},target{};float hp=0,sp=0,target_hp=0,time=0;
        CharacterState state=CharacterState::Idle;uint32_t clip=0;
        HumanoidWeaponMode hands=HumanoidWeaponMode::Unbound;
        bool hand_busy=false,grounded=false,locked=false,guard=false,can_attack=false;
        bool target_alive=false,target_guard=false;uint32_t blocked_serial=0,target_guard_hits=0;
        uint32_t enemy_clip=0;float enemy_time=0,enemy_hit_start=-1;
    };
    struct Input {Vec3 direction{};bool r=false,y=false,roll=false,lock=false,guard=false,item=false,exit=false;uint8_t chord=0;}; //1 stance,2 kick,3 jump
    Input tick(int mode,float dt,const View& v){
        Input out;if(!((mode>=55 && mode<=67)||(mode>=83 && mode<=88)) || !(dt>0 && dt<=.025f))return out;
        elapsed_+=dt;phase_time_+=dt;cooldown_=std::fmax(0.f,cooldown_-dt);
        // NPC animations advance on the accepted combat batch, which may span
        // several player fixed ticks. A narrow late-input observation interval
        // can be crossed without ever being sampled inside it. This observes
        // the real crossing; it neither advances the enemy nor forges a hit.
        const bool crossed_hit=v.enemy_hit_start>0 && v.enemy_clip==observed_clip_ &&
            observed_time_<v.enemy_hit_start && v.enemy_time>=v.enemy_hit_start;
        observed_clip_=v.enemy_clip;observed_time_=v.enemy_time;
        if(v.hp<=0){failed_=true;reason_="ordinary-player-death";}
        if(elapsed_>90){failed_=true;reason_="bounded-input-timeout";}
        if(done_ || failed_){out.exit=true;return out;}
        Vec3 gap=v.target-v.feet;gap.y=0;const float distance=length(gap);
        const bool idle=v.state==CharacterState::Idle || v.state==CharacterState::Moving || v.state==CharacterState::Running;
        auto advance=[&](){++phase_;phase_time_=0;sent_=false;saw_=false;};
        auto tap=[&](unsigned which){if(!sent_ && cooldown_<=0){if(which<=3)out.chord=uint8_t(which);else if(which==4)out.r=true;else if(which==5)out.y=true;else if(which==6)out.roll=true;sent_=true;cooldown_=.15f;}};
        auto finish=[&](const char* why){done_=true;reason_=why;out.exit=true;};
        const bool jump=mode>=61 && mode<=65;
        const uint32_t wanted=jump?233600u:233100u;
        if(mode==65){
            if(jump_hp_before_<0 && v.target_alive && v.target_hp>0)jump_hp_before_=v.target_hp;
            jump_contact_seen_|=jump_hp_before_>0 && v.target_hp<jump_hp_before_-.001f;
        }
        // Read-only attack observations select a bounded ordinary B tactic.
        // These leads/directions are test inputs, never immunity or AI rules.
        // Completion proves only that the input/action recovered. Acceptance
        // independently requires CombatWorld overlap and its hurt-gate result.
        if(mode>=83 && mode<=88){
            if(probe_hp_<0)probe_hp_=v.hp;
            const float lead=mode==83?.05f:mode==84?.22f:mode==85?.42f:mode==86?.62f:.22f;
            if(mode==87){
                if(v.hp<probe_hp_ && elapsed_>1)finish("ordinary-unprotected-contact-observed");
                return out;
            }
            if(phase_==0){
                out.guard=true;
                if(elapsed_<.3f)return out;
                if(distance>1.05f && v.target_alive){out.direction=normalize(gap);return out;}
                if(v.enemy_hit_start>0 && v.enemy_time>=v.enemy_hit_start-lead &&
                   (v.enemy_time<v.enemy_hit_start || crossed_hit))advance();
            }
            if(phase_==1){
                out.guard=false;
                const Vec3 toward=distance>.01f?normalize(gap):Vec3(1,0,0);
                out.direction=mode==88?Vec3(-toward.z,0,toward.x):toward;
                tap(6);saw_|=v.state==CharacterState::Rolling;
                if(saw_)advance();
                else if(phase_time_>1){failed_=true;reason_="ordinary-roll-not-admitted";out.exit=true;}
            }else if(phase_==2 && idle && phase_time_>1.1f)finish("ordinary-roll-contact-probe-recovered");
            return out;
        }
        if(mode==55){
            if(phase_==0){if(elapsed_<.3f)return out;if(!v.locked){out.lock=cooldown_<=0;if(out.lock)cooldown_=.5f;return out;}advance();}
            if(phase_==1){tap(1);if(v.hands==HumanoidWeaponMode::RightTwoHand && !v.hand_busy)advance();}
            else if(phase_>=2 && phase_<=4){
                if(phase_==2 && !sent_ && distance>1.3f && v.target_alive){out.direction=normalize(gap);return out;}
                tap(4);const uint32_t expected=phase_==2?234000:phase_==3?234001:234002;
                saw_|=v.clip==expected;if(saw_ && v.can_attack)advance();
            }else if(phase_==5){if(idle && v.sp>65)advance();}
            else if(phase_==6){tap(5);saw_|=v.clip==234300;if(saw_ && v.can_attack)advance();}
            else if(phase_==7){tap(5);saw_|=v.clip==234310;if(saw_ && idle){blocked_start_=v.blocked_serial;advance();}}
            else if(phase_==8){out.guard=true;if(distance>1.4f && v.target_alive)out.direction=normalize(gap);if(v.blocked_serial!=blocked_start_)advance();}
            else if(phase_==9){out.direction=distance>.01f?normalize(gap)*-1:Vec3(1,0,0);if(v.sp>10 || saw_)tap(6);saw_|=v.state==CharacterState::Rolling;if(saw_ && idle)advance();}
            else if(phase_==10){tap(1);if(v.hands==HumanoidWeaponMode::OneHand && !v.hand_busy)advance();}
            else if(phase_==11){tap(4);saw_|=v.clip==233000;if(saw_ && idle)finish("source-two-hand-attacks-guard-roll-one-hand-complete");}
            return out;
        }
        if(mode==66){
            if(phase_==0){if(elapsed_<.3f)return out;tap(4);saw_|=v.clip==233000;if(saw_ && v.time>.25f)advance();}
            else if(phase_==1){tap(4);saw_|=v.clip==233001;if(saw_ && v.can_attack)advance();}
            else if(phase_==2){out.direction=distance>.01f?normalize(gap)*-1:Vec3(1,0,0);tap(6);saw_|=v.state==CharacterState::Rolling;if(saw_ && idle)advance();}
            else if(phase_==3){out.guard=true;if(phase_time_>1)advance();}
            else if(phase_==4){tap(4);saw_|=v.clip==233000;if(saw_ && idle)finish("ordinary-buffer-combo-roll-guard-attack-complete");}
            return out;
        }
        if(mode==67){
            out.guard=phase_==0;
            const float lead=attempts_==0?.65f:attempts_==1?.22f:.02f;
            if(phase_==0 && v.enemy_hit_start>0 && v.enemy_time>v.enemy_hit_start-lead && (v.enemy_time<v.enemy_hit_start || crossed_hit)){advance();}
            if(phase_==1){out.direction=distance>.01f?normalize(gap):Vec3(1,0,0);tap(6);saw_|=v.state==CharacterState::Rolling;if(saw_ && idle)advance();}
            if(phase_==2 && phase_time_>2){++attempts_;if(attempts_>=3)finish("ordinary-roll-source-window-observation-complete");else {phase_=0;phase_time_=0;sent_=saw_=false;}}
            return out;
        }
        if(phase_==0){
            if(elapsed_<.3f)return out;
            if((mode==57 || mode==60 || mode==65) && !v.locked){out.lock=cooldown_<=0;if(out.lock)cooldown_=.5f;return out;}
            if(mode!=58 && mode!=62 && mode!=63 && mode!=59 && mode!=64 && distance>(jump?2.3f:1.1f) && v.target_alive){out.direction=normalize(gap);return out;}
            if(mode==57){if(!v.target_guard){out.guard=true;return out;}guard_start_=v.target_guard_hits;guard_pressure_seen_=false;}
            advance();
        }
        if(mode==60 && phase_==1){tap(4);saw_|=v.clip==233000;if(saw_ && v.can_attack)advance();return out;}
        const unsigned attack_phase=mode==60?2u:1u;
        if(phase_==attack_phase){tap(jump?3:2);saw_|=v.clip==wanted;
            if(mode==57)guard_pressure_seen_|=v.target_guard_hits!=guard_start_;
            if(saw_ && ((mode==59 || mode==64)?v.can_attack:idle)){
                ++attempts_;
                if(mode==57 && !guard_pressure_seen_){phase_=0;phase_time_=0;sent_=saw_=false;return out;}
                // A live opponent may move out of a real Jump Attack. The
                // positive HID fixture retries at most three admitted actions;
                // every attempt still pays source SP and uses normal recovery.
                // Contact acceptance remains the independent CombatWorld log.
                if(mode==65 && !jump_contact_seen_){
                    if(attempts_>=3){failed_=true;reason_="bounded-jump-attempts-missed";out.exit=true;return out;}
                    phase_=attack_phase+2;phase_time_=0;sent_=saw_=false;return out;
                }
                if(mode==59 || mode==64){
                    if(v.sp<=0){advance();reason_="awaiting-exhausted-source-admission";}
                    else {sent_=saw_=false;}
                }else advance();
            }
        }else if(phase_==attack_phase+1){
            if(mode==59 || mode==64){tap(jump?3:2);if(phase_time_>.6f)finish("exhausted-input-attempt-recorded");}
            else if(phase_time_>2)finish(jump?"ordinary-jump-attack-recovery-observed":"ordinary-kick-recovery-and-AI-observed");
        }else if(mode==65 && phase_==attack_phase+2){
            out.guard=true;
            // Reviewed Knight Jump Attack cost52; this is a waiting strategy,
            // never a stamina write or a gameplay admission override.
            if(idle && v.sp>=52 && phase_time_>.5f){phase_=0;phase_time_=0;sent_=saw_=false;}
        }
        return out;
    }
    bool complete()const{return done_;}bool failed()const{return failed_;}unsigned phase()const{return phase_;}
    bool guardImpactObserved()const{return guard_pressure_seen_;}
    const char* reason()const{return reason_;}float seconds()const{return elapsed_;}
private:
    unsigned phase_=0,attempts_=0;uint32_t blocked_start_=0,guard_start_=0,observed_clip_=0;float observed_time_=0;bool guard_pressure_seen_=false;
    float elapsed_=0,phase_time_=0,cooldown_=0;bool sent_=false,saw_=false,done_=false,failed_=false;
    float jump_hp_before_=-1,probe_hp_=-1;bool jump_contact_seen_=false;
    const char* reason_="ordinary-input-in-progress";
};
}
