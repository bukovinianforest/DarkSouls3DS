#pragma once
#include "taurus_input_test.h"
#include "burg_taurus_world_input.h"
#include "taurus_victory_tactics.h"

namespace ds::gameplay {
// Development HID intent only. Call once per executed fixed step, using current
// actor observations. Never owns actor position, animations, HP or progression.
class TaurusTowerInput {
public:
    static constexpr int kMode=BurgInputTest::kTowerPursuit;
    static constexpr bool enabled(int mode){return mode==kMode || mode==BurgInputTest::kPlungeFixture || mode==BurgInputTest::kPlungeMissFixture || mode==BurgInputTest::kPlungeVictoryFixture;}
    enum class Phase { Entry, Up, AwaitJump, UpperCombat, Down, AwaitReturn, Done, Failed, Plunge, PlungeCombat };
    struct View {
        TaurusInputTest::View actor{};
        bool player_upper=false,boss_upper=false,boss_bridge=false,boss_grounded=false,lua_error=false;
        uint32_t decisions=0;
        CharacterState player_state=CharacterState::Idle;
        uint32_t player_action=0;
        bool fog_prompt=false,activated=false,battle_started=false;
        TaurusVictoryInput::Feedback items{};
    };
    struct Input : BurgCombatTest::Input { int8_t ladder=0; };
    Input tick(float dt,const View& v,bool plunge=false,bool miss=false,bool victory=false) {
        Input out;
        if(!(dt>0) || !std::isfinite(dt) || dt>.025f)return out;
        elapsed_+=dt;phase_time_+=dt;tap_-=dt;
        if(v.actor.hp<=0)fail("player-death");
        if(!plunge && (v.actor.defeated || v.actor.boss_hp<=0))fail("unexpected-boss-death");
        if(plunge && v.actor.defeated && !victory){reason_="boss-defeated-contact-verification-required";enter(Phase::Done);}
        if(v.lua_error)fail("source-AI-error");
        // Waiting for a Lua choice and observing its admitted action are two
        // bounded test stages. A late3009 must receive its full source lifecycle
        // instead of being preempted by the earlier wait timer. Reset once only;
        // stalled/repeated clips and the overall180s limit remain bounded.
        if((phase_==Phase::AwaitJump && !saw_up_ && v.actor.clip==3009) ||
           (phase_==Phase::AwaitReturn && !saw_down_ && v.actor.clip==3008))phase_time_=0;
        if(elapsed_>(victory?720:180) || (phase_!=Phase::PlungeCombat && phase_time_>65))fail("bounded-phase-timeout");
        saw_up_|=v.actor.clip==3009;saw_down_|=v.actor.clip==3008;
        const bool landed_up=saw_up_ && v.boss_upper && v.boss_grounded && v.actor.clip!=3009 && v.actor.clip!=3008;
        const bool attack=v.actor.clip>=3000 && v.actor.clip<=3013 && v.actor.clip!=3008 && v.actor.clip!=3009;
        switch(phase_) {
        case Phase::Entry: {
            const auto input=entry_.tick(dt,{v.actor.player,v.player_state,v.player_action,v.decisions,
                v.actor.hp>0,v.actor.grounded,v.fog_prompt,v.activated});
            out.direction=input.direction;out.a=input.a;
            if(entry_.failed())fail(entry_.reason());
            else if(entry_.complete()) {
                if(!v.battle_started)fail("source-battle-event-missing");
                else enter(Phase::Up);
            }
            break;
        }
        case Phase::Up:
            if(v.actor.climbing)climbed_=true;
            if(climbed_ && v.player_upper && v.actor.grounded && !v.actor.climbing) {
                enter(plunge?Phase::Plunge:Phase::AwaitJump);break;
            }
            static_cast<BurgCombatTest::Input&>(out)=up_.tick(dt,v.actor,24);
            if(v.actor.climbing)out.ladder=1;
            else {
                Vec3 gap=v.actor.player-Vec3(48.95f,16,117.10f);gap.y=0;
                out.run=!out.a && length(out.direction)>.01f && length(gap)>.6f;
            }
            break;
        case Phase::Plunge: {
            auto actor=v.actor;actor.source_upper=v.player_upper;actor.running=v.player_state==CharacterState::Running;
            static_cast<BurgCombatTest::Input&>(out)=up_.tick(dt,actor,24,miss);
            if(v.player_action==233800 || v.player_action==233801 || v.player_action==233810) {
                plunge_seen_=true;capture_ready_=true;
            }
            if(plunge_seen_ && phase_time_>5 && v.actor.grounded && v.player_action==0) {
                reason_="ordinary-falling-action-ended-contact-acceptance-separate";enter(victory?Phase::PlungeCombat:Phase::Done);
            }
            break;
        }
        case Phase::PlungeCombat:
            static_cast<BurgCombatTest::Input&>(out)=plunge_tactics_.tick(dt,v.actor,v.items);
            if(out.exit){reason_="ordinary-plunge-and-combat-victory";enter(Phase::Done);}
            break;
        case Phase::AwaitJump:
            out.guard=true;
            if(!v.actor.locked && !lock_sent_){out.lock=true;lock_sent_=true;}
            if(landed_up){landing_decisions_=v.decisions;capture_ready_=true;enter(Phase::UpperCombat);}
            break;
        case Phase::UpperCombat:
            out.guard=true;
            saw_upper_attack_|=attack;
            // This focused pursuit run retreats through the ordinary ladder
            // when fresh upper combat starts. Waiting for guard recoil at the
            // parapet can legitimately knock the player off; it is not an AI
            // or collision failure. Contacts are separate acceptance criteria.
            if(saw_upper_attack_ && v.decisions>landing_decisions_){enter(Phase::Down);tap_=0;}
            break;
        case Phase::Down:
            // Release lock by ordinary D-Pad up, so movement can face the ladder.
            if(v.actor.locked) {
                if(!unlock_sent_){out.lock=true;unlock_sent_=true;}
                break;
            }
            if(v.actor.climbing){out.ladder=-1;down_climbed_=true;}
            else if(v.actor.player.y>22) {
                // A small ordinary stick deflection turns without walking off
                // the narrow ladder stand before A is admitted.
                out.direction=Vec3(-.976281f,0,.216507f)*.12f;
                if(tap_<=0){out.a=true;tap_=.15f;}
            } else if(v.actor.grounded) {
                if(!down_climbed_)fail("ordinary-ladder-descent-not-observed");
                else enter(Phase::AwaitReturn);
            }
            break;
        case Phase::AwaitReturn: {
            Vec3 gap=Vec3(42,15.8f,120)-v.actor.player;gap.y=0;
            if(length(gap)>.3f)out.direction=normalize(gap);else out.guard=true;
            if(saw_down_ && v.boss_bridge && v.boss_grounded && v.actor.clip!=3008 && v.actor.clip!=3009) {
                if(!down_landed_){down_landed_=true;return_decisions_=v.decisions;}
                else if(v.decisions>return_decisions_){reason_="source-up-combat-down-AI-complete";enter(Phase::Done);}
            }
            break;
        }
        case Phase::Done: case Phase::Failed:out.exit=true;break;
        }
        return out;
    }
    Phase phase()const{return phase_;}
    const char* reason()const{return reason_;}
    bool failed()const{return phase_==Phase::Failed;}
    bool complete()const{return phase_==Phase::Done;}
    bool captureReady()const{return capture_ready_;}
    bool upStarted()const{return saw_up_;}
    bool downStarted()const{return saw_down_;}
    bool upperAttack()const{return saw_upper_attack_;}
    bool downClimbed()const{return down_climbed_;}
    bool swordAttempted()const{return sword_sent_;}
    float seconds()const{return elapsed_;}
private:
    void enter(Phase p){phase_=p;phase_time_=0;}
    void fail(const char* why){if(phase_!=Phase::Failed && phase_!=Phase::Done){reason_=why;enter(Phase::Failed);}}
    TaurusInputTest up_{};
    TaurusVictoryInput plunge_tactics_{};
    BurgTaurusWorldInput entry_=BurgTaurusWorldInput::arenaApproachFixture();
    Phase phase_=Phase::Entry;
    const char* reason_="ordinary-HID-in-progress";
    float elapsed_=0,phase_time_=0,tap_=0;
    uint32_t landing_decisions_=0,return_decisions_=0;
    bool plunge_seen_=false,climbed_=false,saw_up_=false,saw_down_=false,lock_sent_=false,capture_ready_=false;
    bool saw_upper_attack_=false,sword_sent_=false,down_landed_=false,unlock_sent_=false,down_climbed_=false;
};
}
