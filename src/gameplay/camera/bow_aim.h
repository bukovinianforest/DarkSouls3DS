#pragma once
#include "../../engine/collision/collision_query.h"
#include "../core/world_collision.h"
#include <algorithm>
#include <cmath>

namespace ds::gameplay {
// Old 3DS control/camera policy, not a reconstruction of the native precision camera.
// The normal camera keeps updating underneath; this mode owns only its own API camera.
class BowAim {
public:
    struct Settings {
        float yaw_speed=2.0f,pitch_speed=1.4f,pitch_limit=1.1f;
        float height=1.45f,back=1.6f,side=0.45f,radius=0.12f;
        float range=80.0f,fov=45.0f;
    } settings;
    void reset() { active_=false; }
    bool active() const { return active_; }
    float yaw() const { return yaw_; }
    float pitch() const { return pitch_; }
    Vec3 eye() const { return eye_; }
    Vec3 target() const { return target_; }
    Vec3 facing(Vec3 feet) const { return feet+forwardFromAngles(yaw_,0)*settings.range; }
    bool update(bool held,bool permitted,Vec3 feet,float initial_yaw,float initial_pitch,
                float stick_x,float stick_y,float dt,const CollisionQuery& collision) {
        if(!held||!permitted||!collision.valid()||!std::isfinite(dt)||dt<0) {reset();return false;}
        if(!active_) {yaw_=initial_yaw;pitch_=std::clamp(initial_pitch,-settings.pitch_limit,settings.pitch_limit);}
        active_=true;
        yaw_=std::remainder(yaw_-stick_x*settings.yaw_speed*std::min(dt,0.1f),6.283185307f);
        pitch_=std::clamp(pitch_+stick_y*settings.pitch_speed*std::min(dt,0.1f),-settings.pitch_limit,settings.pitch_limit);
        const Vec3 forward=forwardFromAngles(yaw_,pitch_),horizontal=forwardFromAngles(yaw_,0);
        const Vec3 anchor=feet+Vec3(0,settings.height,0);
        const Vec3 delta=horizontal*(-settings.back)+cross(horizontal,Vec3(0,1,0))*settings.side;
        CollisionHit hit;
        eye_=anchor+delta;
        if(collision.sweepSphere(anchor,settings.radius,delta,{},&hit))
            eye_=anchor+delta*std::max(0.0f,hit.fraction-0.02f);
        target_=eye_+forward*settings.range;
        if(collision.raycast(eye_,forward,settings.range,{},&hit))target_=hit.point;
        return true;
    }
private:
    bool active_=false;
    float yaw_=0,pitch_=0;
    Vec3 eye_,target_;
};
} // namespace ds::gameplay
