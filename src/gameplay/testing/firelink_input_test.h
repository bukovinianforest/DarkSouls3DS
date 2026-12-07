#pragma once
#include "engine/math3d.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ds::gameplay {
// A bounded input-only acceptance driver. Observes the ordinary gameplay state;
// never grants items, edits events, moves actors, or invokes interaction methods.
class FirelinkInputTest {
public:
    struct View {
        Vec3 feet{};
        bool grounded=false, alive=false, menu=false, talking=false, rested=false, crest_done=false;
        uint32_t map=0, npc_hint=0;
        bool exit_ready=false;
        bool stop_at_bonfire=false;
        bool extended=false, petrus_done=false, anastacia_done=false, recovery_test=false, recovery_active=false, recover_ready=false;
        Vec3 recovery{};
        uint32_t souls=0, recoverable=0, deaths=0, checkpoint=0, humanity_goods=0;
        bool treasure_done=false;
    };
    struct Input { Vec3 direction{}; bool a=false,b=false,exit=false; };
    enum class Phase { Settle, Bonfire, Rest, LeaveMenu, AroundEast, Approach, Face, Talk, Done, Failed,
                       ToPetrus, TalkPetrus, Return, ToLedge, Fall, Respawn, Recover, Recovered, ToAnastacia, TalkAnastacia, Upstairs, ToTreasure, TakeTreasure, HoldBonfire };
    static bool isolated(const char* data,const char* save) {
        constexpr const char* assets="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/";
        constexpr const char* saves="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m6-";
        return data && save && !std::strncmp(data,assets,std::strlen(assets)) &&
            !std::strncmp(save,saves,std::strlen(saves)) && !std::strstr(data,"..") && !std::strstr(save,"..");
    }
    Phase phase() const { return phase_; }
    float elapsed() const { return elapsed_; }
    const char* reason() const { return reason_; }
    unsigned waypoint() const { return waypoint_; }
    static Vec3 deathLedge() { return kLedgeRoute[0]; }
    static const Vec3* recoveryRoute(unsigned& count) { count=kRecoveryRouteCount;return kRecoveryRoute; }
    Input tick(float dt,const View& v) {
        Input out;extended_=v.extended;
        if(!std::isfinite(dt) || dt<=0 || !std::isfinite(v.feet.x) || !std::isfinite(v.feet.y) || !std::isfinite(v.feet.z))
            fail("invalid input telemetry");
        if(phase_==Phase::HoldBonfire)return out; // hand control back to ordinary UI/HID
        elapsed_+=dt;phase_time_+=dt;tap_-=dt;
        if(phase_==Phase::Failed){out.exit=true;return out;}
        if(v.map==1801) {
            const Vec3 offset=v.feet-Vec3(3.5f,211.65f,92.5f);
            if(!v.exit_ready || !v.alive || length(offset)>4 || elapsed_>15) {
                fail("source exit fixture preconditions or transition timeout");out.exit=true;
            } else if(elapsed_>2 && v.grounded)walk(v.feet,Vec3(3.5f,0,94.8f),out);
            return out;
        }
        if(elapsed_>(v.extended?300:85) || phase_time_>(v.extended?65:25)){fail("bounded input scenario timeout");out.exit=true;return out;}
        const bool death_phase=phase_==Phase::Fall || phase_==Phase::Respawn;
        if(v.map!=1002 || (!death_phase && (!v.alive || v.feet.y < -67))){fail("map, life or floor precondition lost");out.exit=true;return out;}
        switch(phase_) {
        case Phase::Settle: if(phase_time_>2 && v.grounded){initial_goods_=v.humanity_goods;initial_treasure_=v.treasure_done;enter(Phase::Bonfire);}break;
        case Phase::Bonfire:
            if(walk(v.feet,Vec3(-51.1f,0,-54.7f),out))enter(Phase::Rest);
            break;
        case Phase::Rest:
            if(v.menu && v.rested)enter(v.stop_at_bonfire?Phase::HoldBonfire:Phase::LeaveMenu);
            else if(tap_<=0){out.a=true;tap_=1.0f;}
            break;
        case Phase::LeaveMenu:
            if(v.menu && tap_<=0){out.b=true;tap_=1.0f;}
            else if(!v.menu && phase_time_>3)enter(v.recovery_test?Phase::ToLedge:Phase::AroundEast);
            break;
        case Phase::AroundEast:
            if(walk(v.feet,Vec3(-49.3f,0,-55.0f),out))enter(Phase::Approach);
            break;
        case Phase::Approach:
            if(walk(v.feet,Vec3(-50.6f,0,-61.4f),out))enter(Phase::Face);
            break;
        case Phase::Face:
            if(v.npc_hint==6270){enter(Phase::Talk);out.a=true;tap_=1.0f;}
            else walk(v.feet,Vec3(-51.0f,0,-61.65f),out);
            break;
        case Phase::Talk:
            if(v.crest_done && !v.talking)enter(v.extended?Phase::ToPetrus:Phase::Done);
            else if(tap_<=0){out.a=true;tap_=1.0f;}
            break;
        case Phase::ToPetrus:
            if(route(v.feet,kPetrusRoute,false,out))enter(Phase::TalkPetrus);
            break;
        case Phase::TalkPetrus:
            if(v.petrus_done && !v.talking)enter(Phase::Return);
            else if((v.npc_hint==6070 || v.talking) && tap_<=0){out.a=true;tap_=1;}
            else if(!v.talking && v.npc_hint!=6070)walk(v.feet,Vec3(-24.29f,0,-94.0f),out);
            break;
        case Phase::Return:
            if(route(v.feet,kPetrusRoute,true,out))enter(Phase::ToAnastacia);
            break;
        case Phase::ToAnastacia:
            if(route(v.feet,kAnastaciaRoute,false,out))enter(Phase::TalkAnastacia);
            break;
        case Phase::TalkAnastacia:
            if(v.anastacia_done && !v.talking)enter(Phase::Upstairs);
            else if((v.npc_hint==6060 || v.talking) && tap_<=0){out.a=true;tap_=1;}
            else if(!v.talking && v.npc_hint!=6060)walk(v.feet,Vec3(-53.07f,0,-50.8f),out);
            break;
        case Phase::Upstairs:
            if(route(v.feet,kAnastaciaRoute,true,out))enter(Phase::ToTreasure);
            break;
        case Phase::ToTreasure:
            if(route(v.feet,kTreasureRoute,false,out))enter(Phase::TakeTreasure);
            break;
        case Phase::TakeTreasure:
            if(v.treasure_done) {
                if(v.humanity_goods!=initial_goods_+(initial_treasure_?0u:3u))fail("treasure inventory delta mismatch");
                else if(phase_time_>3)enter(Phase::Done);
            }
            if(tap_<=0){out.a=true;tap_=1;}
            break;
        case Phase::ToLedge:
            if(route(v.feet,kLedgeRoute,false,out)) {
                if(v.checkpoint!=1022960 || !v.souls || v.recovery_active)fail("death loop preconditions");
                else {expected_souls_=v.souls;baseline_deaths_=v.deaths;enter(Phase::Fall);}
            }
            break;
        case Phase::Fall:
            if(!v.alive)enter(Phase::Respawn);
            else walk(v.feet,Vec3(-28,0,-45.26f),out);
            break;
        case Phase::Respawn:
            if(v.alive && v.grounded && v.deaths==baseline_deaths_+1) {
                if(!v.recovery_active || v.recoverable!=expected_souls_ || v.souls!=0 || v.checkpoint!=1022960)
                    fail("death did not preserve checkpoint and recoverable souls");
                else enter(Phase::Recover);
            }
            break;
        case Phase::Recover:
            // Return along the same ground route; only the last metres track the
            // observed bloodstain. A remains the ordinary interaction button.
            if(waypoint_<kRecoveryRouteCount) {
                if(walk(v.feet,kRecoveryRoute[waypoint_],out))++waypoint_;
            } else if(v.recover_ready) {out.a=true;enter(Phase::Recovered);}
            else walk(v.feet,v.recovery,out);
            break;
        case Phase::Recovered:
            if(!v.recovery_active && v.souls==expected_souls_)enter(Phase::Done);
            else if(phase_time_>2)fail("bloodstain interaction did not restore souls once");
            break;
        case Phase::Done: if(phase_time_>4)out.exit=true;break;
        case Phase::HoldBonfire: case Phase::Failed: break;
        }
        return out;
    }
private:
    // Walk-only NavQuery corners over the real m10_02 collision.dsc; the last
    // point stops in front of Petrus. These are input targets, never actor poses.
    inline static const Vec3 kPetrusRoute[]={
        {-50.6f,-59.8f,-61.4f}, {-47.57669f,-59.46169f,-58.92372f},
        {-42.13972f,-57.94920f,-61.01804f}, {-41.56364f,-57.58618f,-61.32752f},
        {-30.53892f,-54.84488f,-71.72089f}, {-30.18266f,-54.84488f,-72.08098f},
        {-29.89514f,-54.81797f,-72.59959f}, {-24.29f,-53.22f,-93.5f}
    };
    // NVM stops before Anastacia's talk proxy. The final two metres are on
    // collision-supported floor and are verified with the player controller.
    inline static const Vec3 kAnastaciaRoute[]={
        {-50.6f,-59.8f,-61.4f}, {-55.06623f,-59.77479f,-62.31075f},
        {-56.26466f,-59.73288f,-62.52365f}, {-57.50677f,-60.63076f,-61.46329f},
        {-58.37652f,-61.52864f,-60.36345f}, {-59.04983f,-62.42652f,-59.13343f},
        {-59.50752f,-63.32440f,-57.80801f}, {-59.91557f,-64.55650f,-55.37235f},
        {-58.85399f,-64.67778f,-52.21557f}, {-58.104f,-64.50625f,-50.77065f},
        {-56.49434f,-64.50625f,-48.90462f}, {-54.95551f,-64.47713f,-48.32779f},
        {-53.41621f,-64.50625f,-48.70076f}, {-53.07f,-64.6f,-50.8f}
    };
    inline static const Vec3 kTreasureRoute[]={
        {-49.3f,0,-55.0f}, {-47.41f,-59.82f,-53.3f}, {-39.37f,-58.15f,-52.3f}
    };
    // The east ledge is reached from the source arrival through ordinary movement.
    // The west high ledge used by an older focused fixture is not an approach route.
    inline static const Vec3 kLedgeRoute[]={ {-47.41f,-59.82f,-53.3f} };
    inline static const Vec3 kRecoveryRoute[]={
        {-47.41f,-59.82f,-53.3f}, {-40.0f,-59.0f,-51.5f}
    };
    static constexpr unsigned kRecoveryRouteCount=sizeof(kRecoveryRoute)/sizeof(kRecoveryRoute[0]);
    template<unsigned N> bool route(Vec3 feet,const Vec3 (&points)[N],bool reverse,Input& out) {
        if(waypoint_==N)return true;
        if(walk(feet,points[reverse?N-1-waypoint_:waypoint_],out)){++waypoint_;phase_time_=0;}
        return waypoint_==N;
    }
    bool walk(Vec3 from,Vec3 to,Input& out) const {
        Vec3 d(to.x-from.x,0,to.z-from.z);const float distance=length(d);
        if(distance<0.18f)return true;
        out.direction=d*(std::fmin(extended_?1.0f:0.65f,distance*1.5f)/distance);return false;
    }
    void enter(Phase p){phase_=p;phase_time_=0;tap_=0;waypoint_=0;if(p==Phase::Done)reason_="complete";}
    void fail(const char* reason){reason_=reason;phase_=Phase::Failed;}
    Phase phase_=Phase::Settle;
    bool extended_=false;unsigned waypoint_=0;uint32_t expected_souls_=0,baseline_deaths_=0,initial_goods_=0;bool initial_treasure_=false;
    float elapsed_=0,phase_time_=0,tap_=0;
    const char* reason_="pending";
};
}
