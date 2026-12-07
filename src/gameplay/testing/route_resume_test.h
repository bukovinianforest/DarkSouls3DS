#pragma once

#include "engine/math3d.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ds::gameplay {

// Acceptance input lifecycle, not gameplay logic. Observations are copies; no state mutators.
// Reuses the existing checkpoint -> boulder -> Oscar -> fog waypoint/input drivers.
class RouteResumeTest {
public:
    enum class Phase { Route, AwaitDeath, AwaitRespawn, RetryRoute, Fight, Exit, Done, Failed };
    struct View {
        Vec3 feet{};
        float hp=0, boss_hp=0;
        uint32_t checkpoint=0, deaths=0, hits=0, estus=0, capacity=0, key=0;
        bool alive=false, grounded=false, intro=false, escaped=false, rested=false;
        bool defeated=false, complete=false, final_arena=false, boss_active=false, exit_open=false;
    };
    struct Input {
        Vec3 direction{};
        bool interact=false, exit=false, restart_route=false;
    };
    static bool isolated(const char* assets,const char* save) {
        const char* a="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/";
        const char* s="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m4-route-";
        return assets && save && !std::strncmp(assets,a,std::strlen(a)) && assets[std::strlen(a)] &&
            !std::strncmp(save,s,std::strlen(s)) && save[std::strlen(s)] &&
            !std::strstr(assets,"..") && !std::strstr(save,"..") &&
            !std::strchr(assets,'\\') && !std::strchr(save,'\\');
    }
    bool begin(const View& v,bool retry) {
        *this=RouteResumeTest(); retry_=retry;
        if (!finite(v) || !v.alive || !v.grounded || v.checkpoint!=1812961 ||
            !v.intro || !v.escaped || !v.rested || v.defeated || v.complete || v.key ||
            std::fabs(v.boss_hp-813)>0.01f || length(v.feet-Vec3(33.9f,193.15f,25.2f))>3) {
            fail("requires a legitimate live-boss east-bonfire checkpoint");return false;
        }
        deaths_=v.deaths;hits_=v.hits;started_=true;return true;
    }
    Input tick(float dt,const View& v) {
        Input out;
        if(phase_==Phase::Done || phase_==Phase::Failed){out.exit=true;return out;}
        if(!started_ || !std::isfinite(dt) || dt<=0 || !finite(v)){fail("invalid clock or telemetry");out.exit=true;return out;}
        elapsed_+=dt;phase_time_+=dt;tap_-=dt;
        if(elapsed_>600 || phase_time_>limit()){fail("bounded route timeout");out.exit=true;return out;}
        if(phase_!=Phase::AwaitDeath && phase_!=Phase::AwaitRespawn && v.deaths!=deaths_) {
            fail("unexpected death outside planned boss retry");out.exit=true;return out;
        }
        switch(phase_) {
        case Phase::Route: case Phase::RetryRoute:
            if(v.final_arena && v.boss_active && v.alive) {
                hits_=v.hits;
                enter(phase_==Phase::Route && retry_ ? Phase::AwaitDeath : Phase::Fight);
            }
            break;
        case Phase::AwaitDeath:
            if(v.defeated || v.key){fail("boss defeated during planned death");break;}
            if(v.deaths!=deaths_) {
                if(v.deaths!=deaths_+1 || v.alive || v.hits<=hits_ || v.boss_hp<=0) {
                    fail("planned boss death lacks live-boss combat evidence");break;
                }
                deaths_=v.deaths;enter(Phase::AwaitRespawn);
            }
            break;
        case Phase::AwaitRespawn:
            if(v.deaths!=deaths_){fail("unexpected extra death");break;}
            if(v.alive && v.grounded) {
                if(v.checkpoint!=1812961 || std::fabs(v.hp-100)>0.01f || v.defeated || v.key ||
                    std::fabs(v.boss_hp-813)>0.01f || !v.capacity || v.estus!=v.capacity ||
                    length(v.feet-Vec3(33.9f,193.15f,25.2f))>3) {
                    fail("boss/checkpoint/Estus retry reset mismatch");break;
                }
                enter(Phase::RetryRoute);out.restart_route=true;
            }
            break;
        case Phase::Fight:
            if(v.boss_hp<812 && v.boss_hp>0) damaged_=true;
            if(v.defeated && v.key==1 && v.boss_hp==0) {
                if(!damaged_){fail("victory without observed ordinary damage");break;}
                enter(Phase::Exit);
            }
            break;
        case Phase::Exit: {
            if(!v.defeated || v.key!=1){fail("victory rewards lost or duplicated");break;}
            if(v.complete) {
                if(!v.exit_open){fail("completion before exit door opened");break;}
                enter(Phase::Done);break;
            }
            // The straight source exit path, also recorded in the prior physical manual run.
            const Vec3 points[]={{3.186f,0,31.8f},{3.186f,0,37},{3.5f,0,48},{3.5f,0,65},
                                 {3.5f,0,80},{3.5f,0,96}};
            if(!v.exit_open) {
                waypoint_=0;
                if(tap_<=0){out.interact=true;tap_=1.5f;}
            }
            while(waypoint_<5 && (waypoint_!=0 || v.exit_open) &&
                  flatDistance(v.feet,points[waypoint_])<0.5f)++waypoint_;
            Vec3 d(points[waypoint_].x-v.feet.x,0,points[waypoint_].z-v.feet.z);
            const float n=length(d);if(n>0.25f)out.direction=d*(1/n);
            // Face the door even when within interaction range; do not write player yaw.
            else if(!v.exit_open)out.direction=Vec3(0,0,0.08f);
            break;
        }
        default:break;
        }
        out.exit=phase_==Phase::Done || phase_==Phase::Failed;return out;
    }
    bool waitForDeath() const {return phase_==Phase::AwaitDeath;}
    bool exiting() const {return phase_==Phase::Exit;}
    Phase phase() const {return phase_;}
    float elapsed() const {return elapsed_;}
    const char* reason() const {return reason_;}
    static const char* name(Phase p){
        static const char* names[]={"route","await-death","await-respawn","retry-route","fight","exit","done","failed"};
        return names[unsigned(p)];
    }
private:
    static float flatDistance(Vec3 a,Vec3 b){return std::sqrt((a.x-b.x)*(a.x-b.x)+(a.z-b.z)*(a.z-b.z));}
    static bool finite(const View& v){return std::isfinite(v.feet.x)&&std::isfinite(v.feet.y)&&std::isfinite(v.feet.z)&&
        std::isfinite(v.hp)&&std::isfinite(v.boss_hp);}
    void enter(Phase p){phase_=p;phase_time_=0;}
    void fail(const char* why){phase_=Phase::Failed;reason_=why;}
    float limit() const {return phase_==Phase::AwaitRespawn ? 12 : phase_==Phase::AwaitDeath ? 90 : 180;}
    Phase phase_=Phase::Route;
    bool retry_=false,started_=false,damaged_=false;
    uint32_t deaths_=0,hits_=0,waypoint_=0;
    float elapsed_=0,phase_time_=0,tap_=0;
    const char* reason_="none";
};

} // namespace ds::gameplay
