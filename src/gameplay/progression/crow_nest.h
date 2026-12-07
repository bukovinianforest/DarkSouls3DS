#pragma once
#include "crow_return_source.h"
#include "progression_state.h"
#include "gameplay/character/character_controller.h"
namespace ds::gameplay {
// EMEVD11020020/21 and the single-player branch of11810150. No map,
// inventory or cinematic ownership. Temporary11025060 is session-local.
class CrowNest {
public:
    enum class Phase : uint8_t { Idle, Enter, Wait, Leave, Depart, Failed };
    bool configure(const CharacterController::ActionClip* clips) {
        ready_=false;
        for(unsigned i=0;i<3;++i) {
            if(!clips || clips[i].clip_id!=7815+i || !(clips[i].duration>0) || !std::isfinite(clips[i].duration))return false;
            clips_[i]=clips[i];clips_[i].stamina_cost=0;clips_[i].cancel_time=clips_[i].chain_time=-1;
            clips_[i].source_windows=false;clips_[i].window_count=0;clips_[i].stamina={};
        }
        clips_[1].loop_in_place=true;clips_[1].count=0;
        ready_=true;return true;
    }
    static const crow_return_source::Region* nest(uint32_t map) {
        for(const auto& r:crow_return_source::kNests)if(r.map==map)return &r;
        return nullptr;
    }
    static bool inside(uint32_t map,Vec3 feet) {
        const auto* r=nest(map);if(!r || !std::isfinite(feet.x) || !std::isfinite(feet.y) || !std::isfinite(feet.z))return false;
        return std::fabs(feet.x-r->x)<=r->width*.5f && std::fabs(feet.z-r->z)<=r->depth*.5f &&
            feet.y>=r->y && feet.y<=r->y+r->height;
    }
    bool available(uint32_t map,const ProgressionState& s,const CharacterController& p) const {
        return ready_ && (phase_==Phase::Idle || phase_==Phase::Failed) && inside(map,p.position()) &&
            (map!=1801 || s.flag(11810000)) && p.grounded() && p.health()>0 &&
            (p.state()==CharacterState::Idle || p.state()==CharacterState::Moving || p.state()==CharacterState::Running);
    }
    bool interact(uint32_t map,const ProgressionState& s,CharacterController& p) {
        if(!available(map,s,p) || !p.startAction(clips_[0],p.position(),p.yaw()))return false;
        map_=map;phase_=Phase::Enter;elapsed_=0;frames_=0;return true;
    }
    void tick(float dt,bool a,ProgressionState const& state,CharacterController& p) {
        if(!std::isfinite(dt) || dt<0 || !busy())return;
        elapsed_+=dt;
        if(p.health()<=0 || p.state()==CharacterState::Staggered ||
           (phase_!=Phase::Leave && !inside(map_,p.position()))) {abort(p);return;}
        if(phase_==Phase::Enter) {
            if(p.state()==CharacterState::Acting && p.actionClipId()==7815) {
                if(elapsed_>clips_[0].duration+2)abort(p);
                return;
            }
            if(p.state()==CharacterState::Acting || !p.startAction(clips_[1],p.position(),p.yaw())) {abort(p);return;}
            phase_=Phase::Wait;elapsed_=0;frames_=0;
            //11810150 single-player does not have Firelink's first-use wait.
            if(map_==1801)depart(p);
            return;
        }
        if(phase_==Phase::Leave) {
            if(p.state()!=CharacterState::Acting || p.actionClipId()!=7817)phase_=Phase::Idle;
            else if(elapsed_>clips_[2].duration+2)abort(p);
            return;
        }
        if(phase_!=Phase::Wait || p.actionClipId()!=7816) {abort(p);return;}
        ++frames_;
        // Source WaitFrames3 gates cancellation; it is not a fabricated clip duration.
        if(a && frames_>=3) {
            p.cancelAction(7816);
            if(!p.startAction(clips_[2],p.position(),p.yaw())) {abort(p);return;}
            phase_=Phase::Leave;elapsed_=0;return;
        }
        if(state.flag(11020000) || elapsed_>=20.0f)depart(p);
    }
    void abort(CharacterController& p) {
        for(uint32_t id:{7815u,7816u,7817u})p.cancelAction(id);
        phase_=Phase::Failed;elapsed_=0;frames_=0;
    }
    bool busy() const {return phase_==Phase::Enter || phase_==Phase::Wait || phase_==Phase::Leave;}
    bool temporaryFlag() const {return map_==1002 && phase_==Phase::Wait;}
    bool departureReady() const {return phase_==Phase::Depart;}
    uint32_t departureScene() const {return map_==1002?100230:180126;}
    Phase phase()const{return phase_;}
    bool ready()const{return ready_;}
private:
    void depart(CharacterController& p) {p.cancelAction(7816);phase_=Phase::Depart;}
    CharacterController::ActionClip clips_[3]{};
    Phase phase_=Phase::Idle;uint32_t map_=0,frames_=0;float elapsed_=0;bool ready_=false;
};
}
