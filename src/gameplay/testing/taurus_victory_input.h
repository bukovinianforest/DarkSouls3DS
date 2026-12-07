#pragma once
#include "taurus_victory_tactics.h"
#include "burg_taurus_world_input.h"

namespace ds::gameplay {
// Development HID intent only. Observations are sampled on executed fixed steps.
// The runtime alone admits inputs, moves actors and owns combat/progression.
class TaurusVictoryRun {
public:
    enum class Phase { Entry, Fight, Done, Failed, DeliberateLoss, WaitRespawn };
    struct View {
        TaurusInputTest::View actor{};
        TaurusVictoryInput::Feedback items{};
        CharacterState player_state=CharacterState::Idle;
        uint32_t player_action=0,decisions=0;
        bool fog_prompt=false,activated=false,battle_started=false,lua_error=false,recovery_prompt=false,recovery_valid=false;
        Vec3 recovery{};
    };
    static TaurusVictoryRun fromBonfire() {
        TaurusVictoryRun result;result.entry_=BurgTaurusWorldInput{};return result;
    }
    static TaurusVictoryRun deathRetryFromBonfire() {
        auto result=fromBonfire();result.death_cycle_=true;return result;
    }
    bool sawDeath()const{return saw_death_;}
    bool retried()const{return retried_;}
    bool firstRouteCompleted()const{return first_route_completed_;}
    BurgCombatTest::Input tick(float dt,const View& v) {
        BurgCombatTest::Input out;
        if(!(dt>0 && dt<=.025f))return out;
        elapsed_+=dt;
        if(v.lua_error)fail("source-AI-error");
        if(v.actor.hp<=0) {
            if(death_cycle_ && phase_==Phase::DeliberateLoss){phase_=Phase::WaitRespawn;saw_death_=true;reason_="awaiting-production-bonfire-respawn";}
            else if(phase_!=Phase::WaitRespawn)fail("ordinary-player-death");
        }
        if(elapsed_>(death_cycle_?1080:720))fail("bounded-combat-timeout");
        if(phase_==Phase::Failed){out.exit=true;return out;}
        if(phase_==Phase::Done){out.exit=true;return out;}
        if(phase_==Phase::WaitRespawn){
            if(v.actor.hp>0 && v.actor.grounded && v.player_state!=CharacterState::Dead){
                if(v.actor.defeated || v.actor.boss_hp<=0){fail("boss-source-reset-missing-after-death");return out;}
                entry_=BurgTaurusWorldInput{};phase_=Phase::Entry;retried_=true;reason_="ordinary-retry-route";
            }
            return out;
        }
        if(phase_==Phase::DeliberateLoss){
            // Observe the live source boss; walk into its ordinary attack range.
            // No guard, invulnerability or forced attack/health manipulation.
            Vec3 gap=v.actor.boss-v.actor.player;gap.y=0;
            if(length(gap)>2)out.direction=normalize(gap);
            capture_ready_=true;return out;
        }
        if(phase_==Phase::Entry) {
            const auto in=entry_.tick(dt,{v.actor.player,v.player_state,v.player_action,v.decisions,
                v.actor.hp>0,v.actor.grounded,v.fog_prompt,v.activated});
            out.direction=in.direction;out.a=in.a;
            if(entry_.failed())fail(entry_.reason());
            // On retry the live source boss may occupy the original approach
            // waypoints. Once ordinary7410 has completed and the player has
            // reached the first post-fog waypoint, fight the real threat rather
            // than demand walking through its body. Never fake the remaining
            // waypoint count: first101 and retry post-fog counts stay separate.
            else if(retried_ && entry_.waypoint()>BurgTaurusWorldInput::kAfterFog && v.actor.grounded && v.actor.active && v.battle_started){phase_=Phase::Fight;reason_="ordinary-post-fog-retry-combat";}
            else if(entry_.complete()) {
                if(!v.battle_started)fail("source-battle-event-missing");
                else {first_route_completed_=true;phase_=death_cycle_ && !saw_death_?Phase::DeliberateLoss:Phase::Fight;}
            }
            return out;
        }
        out=tactics_.tick(dt,v.actor,v.items);
        if(retried_ && v.recovery_prompt)out.a=true; // ordinary source bloodstain interaction only
        if(retried_ && v.actor.defeated && v.recovery_valid){
            // After the real boss death, walk back along the already reviewed
            // bridge support band to the actual dropped bloodstain and press A.
            // A source interaction clears recovery_valid; the driver owns none
            // of its souls, position, map, flags or reward state.
            out.exit=false;
            Vec3 target=v.recovery;
            if(std::fabs(target.x-v.actor.player.x)>1){target.x=v.actor.player.x+std::clamp(target.x-v.actor.player.x,-2.f,2.f);target.z=TaurusVictoryInput::bridgeCenterZ(target.x);}
            Vec3 gap=target-v.actor.player;gap.y=0;
            out.direction=v.recovery_prompt?Vec3{}:length(gap)>.01f?normalize(gap):Vec3{};
            return out;
        }
        if(v.actor.defeated)capture_ready_=true;
        if(out.exit){phase_=Phase::Done;reason_="ordinary-combat-victory";}
        return out;
    }
    Phase phase()const{return phase_;}
    bool failed()const{return phase_==Phase::Failed;}
    bool complete()const{return phase_==Phase::Done;}
    bool captureReady()const{return capture_ready_;}
    const char* reason()const{return reason_;}
    float seconds()const{return elapsed_;}
    unsigned entryWaypoint()const{return entry_.waypoint();}
    BurgTaurusWorldInput::Phase entryPhase()const{return entry_.phase();}
private:
    void fail(const char* why){if(phase_!=Phase::Done){phase_=Phase::Failed;reason_=why;}}
    BurgTaurusWorldInput entry_=BurgTaurusWorldInput::arenaApproachFixture();
    TaurusVictoryInput tactics_{};
    Phase phase_=Phase::Entry;
    float elapsed_=0;
    bool capture_ready_=false,death_cycle_=false,saw_death_=false,retried_=false,first_route_completed_=false;
    const char* reason_="ordinary-HID-in-progress";
};
}
