// Public camera API: handle-based cameras with position, quaternion rotation, lookAt, perspective
// projection, an active camera, view/projection matrices and frustum visibility queries.
// Platform independent. The debug FreeCamera stays the default view while no API camera is active.
//
// Conventions (same as the renderer): runtime space, Y up; a camera looks down its local -Z with +Y
// up; rotation is a unit quaternion (x, y, z, w) from camera space to world space. The projection
// matrix is the standard right-handed OpenGL one (clip z in [-w, w]); the renderer builds its own
// PICA200 projection from fov/near/far. The renderer takes position, yaw and pitch of the active
// camera, so roll is not rendered (queries and matrices here do include it).
#pragma once

#include <cstdint>

#include "../core/handle.h"
#include "../math3d.h"

namespace ds {

// Generational handle (core/handle.h): stale after destroy(), 0 = invalid.
using CameraHandle = SlotHandle<struct CameraHandleTag>;

struct CameraBasis {
    Vec3 forward, right, up;  // unit vectors in world space
};

class CameraSystem {
public:
    CameraSystem() = default;
    ~CameraSystem() { shutdown(); }
    CameraSystem(const CameraSystem&) = delete;
    CameraSystem& operator=(const CameraSystem&) = delete;

    bool init(uint32_t max_cameras = 8);
    void shutdown();

    // New cameras: at the origin looking down -Z, 55 deg vertical fov, 400/240 aspect, 0.15..80 m.
    CameraHandle create();
    void destroy(CameraHandle h);  // destroying the active camera leaves none active
    bool valid(CameraHandle h) const;

    bool setPosition(CameraHandle h, const Vec3& p);
    bool position(CameraHandle h, Vec3* out) const;
    bool setRotation(CameraHandle h, const float q[4]);  // normalised; zero / non-finite rejected
    bool rotation(CameraHandle h, float q[4]) const;
    bool lookAt(CameraHandle h, const Vec3& target, const Vec3& up = Vec3(0, 1, 0));  // false if degenerate
    bool setYawPitch(CameraHandle h, float yaw, float pitch);  // FreeCamera convention, no roll
    bool yawPitch(CameraHandle h, float* yaw, float* pitch) const;  // roll dropped
    bool basis(CameraHandle h, CameraBasis* out) const;

    bool setPerspective(CameraHandle h, float fovy_rad, float aspect, float znear, float zfar);
    bool setFov(CameraHandle h, float fovy_rad);  // 0 < fov < pi
    bool setClip(CameraHandle h, float znear, float zfar);  // 0 < near < far
    bool setAspect(CameraHandle h, float aspect);
    float fov(CameraHandle h) const;
    bool clip(CameraHandle h, float* znear, float* zfar) const;

    bool setActive(CameraHandle h);  // invalid handle: no active camera
    CameraHandle active() const;

    bool viewMatrix(CameraHandle h, Mat4* out) const;
    bool projectionMatrix(CameraHandle h, Mat4* out) const;
    bool viewProjection(CameraHandle h, Mat4* out) const;
    bool frustum(CameraHandle h, Frustum* out) const;
    // Visibility against the camera frustum (false for an invalid handle).
    bool pointVisible(CameraHandle h, const Vec3& p) const;
    bool sphereVisible(CameraHandle h, const Vec3& center, float radius) const;
    bool aabbVisible(CameraHandle h, const float mn[3], const float mx[3]) const;

private:
    struct Camera;
    Camera* get(CameraHandle h);
    const Camera* get(CameraHandle h) const;
    CameraHandle handleOf(uint32_t slot) const;

    Camera* slots_ = nullptr;
    uint32_t max_ = 0;
    CameraHandle active_;
};

}  // namespace ds
