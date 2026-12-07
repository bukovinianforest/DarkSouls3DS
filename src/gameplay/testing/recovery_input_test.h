#pragma once

#include "engine/math3d.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ds::gameplay {

// Development acceptance input only. No world, inventory, combat or save mutators are available here.
// Starts from a COPY of a physical checkpoint save; production configuration is refused.
class RecoveryInputTest {
public:
    enum class Mode { FullCycle, SaveActive, ResumeActive };
    enum class Phase { Rest, Approach, FirstDeath, FirstRespawn, Recover, VerifyRecovery,
                       SecondDeath, SecondRespawn, ApproachAgain, ThirdDeath, ThirdRespawn, VerifyStand, Done, Failed };
    struct View {
        Vec3 feet{}, recovery{};
        uint32_t souls=0, recoverable=0, deaths=0, hits_taken=0, checkpoint=0, estus=0, capacity=0;
        bool alive=false, grounded=false, target_present=false, target_alive=false, recover_ready=false;
    };
    struct Input { Vec3 direction{}; bool interact=false, exit=false; };
    static bool isolated(const char* assets, const char* saves) {
        const char* a="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/";
        const char* s="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m4-recovery-";
        return assets && saves && !std::strncmp(assets,a,std::strlen(a)) && assets[std::strlen(a)] &&
            !std::strncmp(saves,s,std::strlen(s)) && saves[std::strlen(s)] &&
            !std::strstr(assets,"..") && !std::strstr(saves,"..") &&
            !std::strchr(assets,'\\') && !std::strchr(saves,'\\');
    }
    bool begin(const View& v,Mode mode=Mode::FullCycle) {
        *this=RecoveryInputTest();
        mode_=mode;
        const bool resume=mode==Mode::ResumeActive;
        if (unsigned(mode)>unsigned(Mode::ResumeActive) || !finite(v.feet) || !finite(v.recovery) ||
            !v.alive || !v.grounded || v.checkpoint!=1812961 || !v.target_present || !v.capacity ||
            length(v.feet-Vec3(33.9f,193.15f,25.2f))>3.0f ||
            (resume ? (v.souls || !v.recoverable || !v.target_alive || v.estus!=v.capacity) :
                      (!v.souls || v.recoverable || v.target_alive || v.estus>=v.capacity))) {
            fail("checkpoint save does not match recovery test mode"); return false;
        }
        baseline_=resume ? v.recoverable : v.souls;
        deaths_=v.deaths;hits_=v.hits_taken;started_=true;
        if(resume)enter(Phase::Recover);
        return true;
    }
    Phase phase() const { return phase_; }
    const char* reason() const { return reason_; }
    uint32_t expectedSouls() const { return baseline_; }
    float elapsed() const { return elapsed_; }
    static const char* name(Phase p) {
        static const char* names[]={"rest","approach","death1","respawn1","recover","verify-recovery",
            "death2","respawn2","approach-again","death3","respawn3","verify-stand","done","failed"};
        return names[unsigned(p)];
    }
    Input tick(float dt,const View& v) {
        Input out;
        if (phase_==Phase::Done || phase_==Phase::Failed) {out.exit=true;return out;}
        if (!started_ || !std::isfinite(dt) || dt<=0 || !finite(v.feet) || !finite(v.recovery)) {
            fail("invalid telemetry or clock");out.exit=true;return out;
        }
        elapsed_+=dt; phase_time_+=dt; tap_-=dt;
        if (elapsed_>210 || phase_time_>phaseLimit()) {fail("bounded scenario timeout");out.exit=true;return out;}
        switch (phase_) {
        case Phase::Rest:
            if (v.target_alive && v.estus==v.capacity) enter(Phase::Approach);
            else if(tap_<=0){out.interact=true;tap_=0.8f;}
            break;
        case Phase::Approach: case Phase::ApproachAgain:
            if (corridor(v.feet,&out.direction)) {
                if(mode_==Mode::ResumeActive) {stand_=v.feet;enter(Phase::VerifyStand);}
                else enter(phase_==Phase::Approach ? Phase::FirstDeath : Phase::ThirdDeath);
            }
            break;
        case Phase::FirstDeath: case Phase::SecondDeath: case Phase::ThirdDeath:
            if (v.deaths>deaths_) {
                const uint32_t expected=phase_==Phase::ThirdDeath ? 0 : baseline_;
                if(v.deaths!=deaths_+1 || v.souls || v.recoverable!=expected) {fail("death souls mismatch");break;}
                if(v.hits_taken<=hits_) {fail("no combat hits before death");break;}
                hits_=v.hits_taken;
                ++deaths_;
                enter(phase_==Phase::FirstDeath ? Phase::FirstRespawn :
                      phase_==Phase::SecondDeath ? Phase::SecondRespawn : Phase::ThirdRespawn);
            }
            break;
        case Phase::FirstRespawn: case Phase::SecondRespawn: case Phase::ThirdRespawn:
            if (v.alive && v.grounded) {
                if (v.checkpoint!=1812961 || v.estus!=v.capacity || !v.target_alive || v.souls ||
                    v.recoverable!=(phase_==Phase::ThirdRespawn ? 0 : baseline_) ||
                    length(v.feet-Vec3(33.9f,193.15f,25.2f))>3.0f) {fail("respawn state mismatch");break;}
                waypoint_=0;
                enter(phase_==Phase::FirstRespawn ? (mode_==Mode::SaveActive ? Phase::Done : Phase::Recover) :
                      phase_==Phase::SecondRespawn ? Phase::ApproachAgain : Phase::Done);
            }
            break;
        case Phase::Recover:
            if(v.souls==baseline_ && !v.recoverable) {enter(Phase::VerifyRecovery);break;}
            if(!v.alive || v.souls || v.recoverable!=baseline_) {fail("recovery state mismatch");break;}
            if(v.recover_ready && tap_<=0){out.interact=true;tap_=0.8f;}
            else if(corridor(v.feet,&out.direction)) out.direction=toward(v.feet,v.recovery);
            break;
        case Phase::VerifyRecovery:
            if (!v.alive || v.souls!=baseline_ || v.recoverable) {fail("duplicate recovery or premature death");break;}
            if(tap_<=0){out.interact=true;tap_=0.8f;}
            if(phase_time_>=1.0f) enter(mode_==Mode::ResumeActive ? Phase::ApproachAgain : Phase::SecondDeath);
            break;
        case Phase::VerifyStand:
            if(!v.alive || !v.grounded || length(v.feet-stand_)>=0.03f) {fail("idle position drift");break;}
            if(phase_time_>=2.0f)enter(Phase::Done);
            break;
        default: break;
        }
        out.exit=phase_==Phase::Done || phase_==Phase::Failed;
        return out;
    }
private:
    static bool finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
    static Vec3 toward(Vec3 from,Vec3 to){
        Vec3 d(to.x-from.x,0,to.z-from.z);const float n=length(d);return n>0.2f ? d*(1.0f/n) : Vec3();
    }
    bool corridor(Vec3 feet,Vec3* direction){
        // Same collision-verified lane as the existing bonfire -> boulder input test.
        static const Vec3 points[]={{34.411f,0,22.155f},{39,0,20.65f},{39,0,19},{39,0,3}};
        while(waypoint_<4){
            const Vec3 d(points[waypoint_].x-feet.x,0,points[waypoint_].z-feet.z);
            if(length(d)>=0.6f){*direction=toward(feet,points[waypoint_]);return false;}
            ++waypoint_;
        }
        return true;
    }
    float phaseLimit() const {
        if(phase_==Phase::Rest)return 12;
        if(phase_==Phase::FirstDeath || phase_==Phase::SecondDeath || phase_==Phase::ThirdDeath)return 60;
        return 35;
    }
    void enter(Phase p){phase_=p;phase_time_=tap_=0;}
    void fail(const char* reason){reason_=reason;enter(Phase::Failed);}
    Phase phase_=Phase::Rest;
    Mode mode_=Mode::FullCycle;
    Vec3 stand_{};
    float elapsed_=0,phase_time_=0,tap_=0;
    uint32_t baseline_=0,deaths_=0,hits_=0;
    unsigned waypoint_=0;
    bool started_=false;
    const char* reason_="none";
};
} // namespace ds::gameplay
