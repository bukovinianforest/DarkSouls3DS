#pragma once
#include "engine/math3d.h"
#include "engine/core/finite.h"
#include <cmath>
namespace ds::visuals {
// Port presentation policy for the ordinary third-person local player only.
// A wall may push the eye inside the player's correctly skinned body. Keep the
// collision solution; suppress that one draw while the near-plane envelope
// intersects the existing movement capsule. No world/NPC/camera mutation.
class LocalPlayerVisibility {
public:
    bool update(bool third_person, Vec3 eye, Vec3 feet, float radius, float height,
                float near_plane, float fovy_degrees, float aspect, float probe_radius) {
        if (!third_person || !isFinite(eye.x) || !isFinite(eye.y) || !isFinite(eye.z) ||
            !isFinite(feet.x) || !isFinite(feet.y) || !isFinite(feet.z) ||
            !isFinite(radius) || !isFinite(height) || !isFinite(near_plane) ||
            !isFinite(fovy_degrees) || !isFinite(aspect) || !isFinite(probe_radius) ||
            radius<=0 || height<2*radius || near_plane<=0 ||
            fovy_degrees<=1 || fovy_degrees>=170 || aspect<=0 || probe_radius<0) {
            hidden_=false;return true;
        }
        const float tangent=std::tan(fovy_degrees*(3.14159265358979f/360.0f));
        // Sphere enclosing the four near-plane corners, not a new camera distance.
        const float near_extent=near_plane*std::sqrt(1+tangent*tangent*(1+aspect*aspect));
        const float lower=feet.y+radius,upper=feet.y+height-radius;
        const float y=eye.y<lower?lower:(eye.y>upper?upper:eye.y);
        const Vec3 delta=eye-Vec3(feet.x,y,feet.z);
        // The existing camera probe width supplies a physical hysteresis shell.
        const float limit=radius+near_extent+(hidden_?probe_radius:0);
        hidden_=dot(delta,delta)<limit*limit;
        return !hidden_;
    }
    bool hidden()const{return hidden_;}
private:
    bool hidden_=false;
};
}
