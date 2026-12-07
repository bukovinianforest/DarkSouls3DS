#pragma once
#include <algorithm>
#include "crow_world_route.h"
#include "gameplay/progression/crow_nest.h"

namespace ds::gameplay {
// Read-only feedback + ordinary movement/run/jump requests. No controller,
// collision, event, inventory, map or progression mutation is exposed here.
class CrowWorldInput {
public:
    struct View {Vec3 feet{};CharacterState state=CharacterState::Idle;bool alive=false,grounded=false;};
    struct Input {Vec3 direction{};bool run=false,jump=false,exit=false;};
    enum class Phase:uint8_t {Walk,Prepare,Air,Settle,Correct,Complete,Failed};
    Input tick(float dt,const View& v) {
        if(dt==0) {auto held=last_;held.jump=false;return held;}
        last_=advance(dt,v);return last_;
    }
    bool complete()const{return phase_==Phase::Complete;}
    bool failed()const{return phase_==Phase::Failed;}
    unsigned waypoint()const{return index_;}
    unsigned jumps()const{return jump_requests_;}
    Phase phase()const{return phase_;}
    float phaseSeconds()const{return phase_time_;}
    const char* reason()const{return reason_;}
private:
    Input advance(float dt,const View& v) {
        Input out;
        if(!(dt>0) || !std::isfinite(dt))return out;
        elapsed_+=dt;phase_time_+=dt;
        if(!v.alive || !std::isfinite(v.feet.x) || !std::isfinite(v.feet.y) || !std::isfinite(v.feet.z))
            return fail("invalid-player");
        if(elapsed_>240)return fail("route-timeout");
        if(phase_==Phase::Failed){out.exit=true;return out;}
        if(CrowNest::inside(1002,v.feet) && v.grounded) {phase_=Phase::Complete;return out;}
        for(unsigned changes=0;changes<8;++changes) {
            if(index_==sizeof(crow_world_route::kSteps)/sizeof(*crow_world_route::kSteps))return fail("outside-native-nest");
            const auto& step=crow_world_route::kSteps[index_];
            const float angle=float(step.direction)*6.283185307f/16;
            const Vec3 run(std::cos(angle),0,std::sin(angle));
            if(phase_==Phase::Walk && step.prepare) {phase_=Phase::Prepare;phase_time_=0;}
            if(phase_==Phase::Prepare) {
                out.direction=run;out.run=true;
                if(phase_time_+1e-6f>=float(step.prepare)/60) {
                    if(!v.grounded)return fail("jump-support-lost");
                    out.jump=true;phase_=Phase::Air;phase_time_=0;jump_seen_=false;++jump_requests_;
                }
                return out;
            }
            if(phase_==Phase::Air) {
                jump_seen_|=v.state==CharacterState::Jumping;
                if(!jump_seen_ && phase_time_>.25f)return fail("jump-not-admitted");
                if(phase_time_>3)return fail("landing-timeout");
                if(jump_seen_ && v.grounded && phase_time_+1e-6f>=float(step.frames+1)/60) {
                    phase_=Phase::Settle;phase_time_=0;return out;
                }
                out.direction=run;out.run=true;return out;
            }
            if(phase_==Phase::Settle) {
                if(phase_time_+1e-6f<.2f)return out;
                phase_=Phase::Correct;phase_time_=0;
            }
            Vec3 delta=Vec3(step.x,v.feet.y,step.z)-v.feet;const float distance=length(delta);
            if(distance<step.radius && std::fabs(v.feet.y-step.y)<.65f) {
                ++index_;phase_=Phase::Walk;phase_time_=blocked_=0;anchor_=v.feet;continue;
            }
            if(length(v.feet-anchor_)>.2f){anchor_=v.feet;blocked_=0;}else blocked_+=dt;
            if(blocked_>8)return fail("waypoint-blocked");
            if(distance>.005f)out.direction=delta*(std::max(.2f,std::min(1.f,distance*4.f))/distance);
            return out;
        }
        return out;
    }
    Input fail(const char* reason){phase_=Phase::Failed;reason_=reason;Input out;out.exit=true;return out;}
    Phase phase_=Phase::Walk;unsigned index_=0,jump_requests_=0;
    float elapsed_=0,phase_time_=0,blocked_=0;Vec3 anchor_{};
    bool jump_seen_=false;const char* reason_="ordinary-input";
    Input last_{};
};
}
