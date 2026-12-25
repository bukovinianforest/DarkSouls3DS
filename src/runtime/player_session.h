#pragma once
#include "gameplay/character/character_controller.h"
#include "gameplay/ai/humanoid_equipment.h"
#include "gameplay/progression/player_effects.h"
namespace ds::runtime {
// The application owns one authoritative controller across map sessions. Its clip
// bindings contain values, not pointers into map animation/geometry buffers.
class PlayerSession {
public:
    ds::gameplay::CharacterController& controller() { return controller_; }
    const ds::gameplay::CharacterController& controller() const { return controller_; }
    ds::gameplay::HumanoidEquipment& hands(){return hands_;}
    const ds::gameplay::HumanoidEquipment& hands()const{return hands_;}
    ds::gameplay::PlayerEffects& effects(){return effects_;}
    const ds::gameplay::PlayerEffects& effects()const{return effects_;}
    bool stageResume(float health,const ds::gameplay::PlayerEffects::Snapshot& effects) {
        if(placed_ || !ds::isFinite(health) || (health<0 && health!=-1.f) || !effects_.restore(effects))return false;
        resume_health_=health;resume_pending_=true;return true;
    }
    bool applyResumeHealth() {
        if(!resume_pending_)return true;
        if(resume_health_>0 && !controller_.resumeHealth(resume_health_))return false;
        resume_pending_=false;return true;
    }
    bool canTravel() const {
        using ds::gameplay::CharacterState;
        const auto state=controller_.state();
        return !hands_.running() && controller_.health()>0 && state!=CharacterState::Dead && state!=CharacterState::Climbing &&
            (state!=CharacterState::Acting || controller_.canChain());
    }
    bool place(const ds::Vec3& feet, float yaw, const ds::gameplay::WorldCollision& collision, bool end_action=false) {
        if (!placed_ || respawn_) {
            if(respawn_) {
                ds::gameplay::SurfaceHit support;
                if(!collision.valid() || !collision.ground(feet+ds::Vec3(0,.5f,0),2,&support) || support.normal.y<.65f)
                    return false;
            }
            controller_.setStart(feet,yaw,&collision);placed_=true;respawn_=false;return true;
        }
        return controller_.shortMove(feet,yaw,&collision,end_action);
    }
    // Arriving over a border: the feet are on the first centimetres of this map's floor, where its edge can push the
    // capsule off again. The exact place comes first, then the nearest one within half a metre that holds the player.
    static constexpr float kArriveAbove=.42f,kArriveBelow=.4f; // the controller's own step up (with its probe) and snap down
    bool arrive(const ds::Vec3& feet, float yaw, const ds::gameplay::WorldCollision& collision, bool end_action=false) {
        constexpr float kStep[]={0,.15f,.3f,.45f};
        for(float r:kStep)for(int d=0;d<(r>0?8:1);++d) {
            const ds::Vec3 at=feet+ds::Vec3(r*std::sin(d*.7853982f),0,r*std::cos(d*.7853982f));
            ds::gameplay::SurfaceHit floor;
            if(!collision.ground(at+ds::Vec3(0,kArriveAbove,0),kArriveAbove+kArriveBelow,&floor) || floor.normal.y<.65f)continue;
            if(place(at,yaw,collision,end_action) && ds::length(controller_.position()-feet)<=.55f)return true;
        }
        return place(feet,yaw,collision,end_action);
    }
    void requestRespawn() { respawn_=true; }
private:
    ds::gameplay::CharacterController controller_;
    ds::gameplay::HumanoidEquipment hands_;
    ds::gameplay::PlayerEffects effects_;
    float resume_health_=-1;
    bool resume_pending_=false;
    bool placed_=false;
    bool respawn_=false;
};
} // namespace ds::runtime
