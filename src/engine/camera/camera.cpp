#include "camera.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../core/finite.h"

namespace ds {

namespace {


// Rotates v by unit quaternion q.
inline Vec3 rotate(const float q[4], const Vec3& v) {
    Vec3 u(q[0], q[1], q[2]);
    float w = q[3];
    Vec3 t = cross(u, v) * 2.0f;
    return v + t * w + cross(u, t);
}

// Quaternion from an orthonormal rotation matrix with columns (r, u, b) (Shepperd's method).
void quatFromColumns(const Vec3& r, const Vec3& u, const Vec3& b, float q[4]) {
    float m00 = r.x, m11 = u.y, m22 = b.z;
    float tr = m00 + m11 + m22;
    if (tr > 0) {
        float s = std::sqrt(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s;
        q[0] = (u.z - b.y) / s;
        q[1] = (b.x - r.z) / s;
        q[2] = (r.y - u.x) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q[3] = (u.z - b.y) / s;
        q[0] = 0.25f * s;
        q[1] = (u.x + r.y) / s;
        q[2] = (b.x + r.z) / s;
    } else if (m11 > m22) {
        float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q[3] = (b.x - r.z) / s;
        q[0] = (u.x + r.y) / s;
        q[1] = 0.25f * s;
        q[2] = (b.y + u.z) / s;
    } else {
        float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q[3] = (r.y - u.x) / s;
        q[0] = (b.x + r.z) / s;
        q[1] = (b.y + u.z) / s;
        q[2] = 0.25f * s;
    }
    float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) q[i] /= n;
}

}  // namespace

struct CameraSystem::Camera {
    uint16_t gen = 1;
    bool live = false;
    Vec3 pos = Vec3(0, 0, 0);
    float q[4] = {0, 0, 0, 1};
    float fovy = 55.0f * 3.14159265f / 180.0f;
    float aspect = 400.0f / 240.0f;
    float znear = 0.15f, zfar = 80.0f;

    CameraBasis basis() const {
        CameraBasis b;
        b.forward = rotate(q, Vec3(0, 0, -1));
        b.right = rotate(q, Vec3(1, 0, 0));
        b.up = rotate(q, Vec3(0, 1, 0));
        return b;
    }
};

bool CameraSystem::init(uint32_t max_cameras) {
    shutdown();
    if (max_cameras == 0 || max_cameras > handle_slots::kMaxSlots) return false;
    slots_ = static_cast<Camera*>(malloc(sizeof(Camera) * max_cameras));
    if (!slots_) return false;
    for (uint32_t i = 0; i < max_cameras; i++) new (&slots_[i]) Camera();
    max_ = max_cameras;
    active_ = CameraHandle();
    return true;
}

void CameraSystem::shutdown() {
    free(slots_);
    slots_ = nullptr;
    max_ = 0;
    active_ = CameraHandle();
}

CameraHandle CameraSystem::handleOf(uint32_t slot) const {
    return handle_slots::handleOf<CameraHandle>(slots_, slot);
}

CameraSystem::Camera* CameraSystem::get(CameraHandle h) {
    return const_cast<Camera*>(static_cast<const CameraSystem*>(this)->get(h));
}

const CameraSystem::Camera* CameraSystem::get(CameraHandle h) const {
    return handle_slots::find(static_cast<const Camera*>(slots_), max_, h);
}

CameraHandle CameraSystem::create() {
    for (uint32_t i = 0; slots_ && i < max_; i++) {
        if (slots_[i].live) continue;
        handle_slots::acquire(slots_[i]);
        return handleOf(i);
    }
    return CameraHandle();
}

void CameraSystem::destroy(CameraHandle h) {
    Camera* c = get(h);
    if (!c) return;
    if (active_ == h) active_ = CameraHandle();
    handle_slots::release(*c);
}

bool CameraSystem::valid(CameraHandle h) const { return get(h) != nullptr; }

bool CameraSystem::setPosition(CameraHandle h, const Vec3& p) {
    Camera* c = get(h);
    if (!c || !isFinite(p)) return false;
    c->pos = p;
    return true;
}

bool CameraSystem::position(CameraHandle h, Vec3* out) const {
    const Camera* c = get(h);
    if (!c) return false;
    *out = c->pos;
    return true;
}

bool CameraSystem::setRotation(CameraHandle h, const float q[4]) {
    Camera* c = get(h);
    if (!c || !q) return false;
    float n = 0;
    for (int i = 0; i < 4; i++) {
        if (!isFinite(q[i])) return false;
        n += q[i] * q[i];
    }
    if (!(n > 1e-12f)) return false;
    n = 1.0f / std::sqrt(n);
    for (int i = 0; i < 4; i++) c->q[i] = q[i] * n;
    return true;
}

bool CameraSystem::rotation(CameraHandle h, float q[4]) const {
    const Camera* c = get(h);
    if (!c) return false;
    memcpy(q, c->q, sizeof(c->q));
    return true;
}

bool CameraSystem::lookAt(CameraHandle h, const Vec3& target, const Vec3& up) {
    Camera* c = get(h);
    if (!c || !isFinite(target) || !isFinite(up)) return false;
    Vec3 f = target - c->pos;
    float fl = length(f);
    if (!(fl > 1e-6f)) return false;
    f = f * (1.0f / fl);
    Vec3 r = cross(f, up);
    float rl = length(r);
    if (!(rl > 1e-6f)) return false;  // looking along `up`
    r = r * (1.0f / rl);
    Vec3 u = cross(r, f);
    quatFromColumns(r, u, -f, c->q);  // camera axes: +X right, +Y up, +Z backwards
    return true;
}

bool CameraSystem::setYawPitch(CameraHandle h, float yaw, float pitch) {
    if (!isFinite(yaw) || !isFinite(pitch)) return false;
    Camera* c = get(h);
    if (!c) return false;
    Vec3 f = forwardFromAngles(yaw, pitch);
    Vec3 r = normalize(cross(f, Vec3(0, 1, 0)));
    if (!(length(r) > 0.5f)) r = Vec3(std::cos(yaw), 0, -std::sin(yaw));  // straight up/down
    Vec3 u = cross(r, f);
    quatFromColumns(r, u, -f, c->q);
    return true;
}

bool CameraSystem::yawPitch(CameraHandle h, float* yaw, float* pitch) const {
    const Camera* c = get(h);
    if (!c) return false;
    Vec3 f = c->basis().forward;
    float fy = f.y < -1 ? -1 : (f.y > 1 ? 1 : f.y);
    *pitch = std::asin(fy);
    *yaw = std::atan2(-f.x, -f.z);
    return true;
}

bool CameraSystem::basis(CameraHandle h, CameraBasis* out) const {
    const Camera* c = get(h);
    if (!c) return false;
    *out = c->basis();
    return true;
}

bool CameraSystem::setPerspective(CameraHandle h, float fovy, float aspect, float znear, float zfar) {
    Camera* c = get(h);
    if (!c || !isFinite(fovy) || !isFinite(aspect) || !isFinite(znear) || !isFinite(zfar) || !(fovy > 0) ||
        !(fovy < 3.1f) || !(aspect > 0) || !(znear > 0) || !(zfar > znear))
        return false;
    c->fovy = fovy;
    c->aspect = aspect;
    c->znear = znear;
    c->zfar = zfar;
    return true;
}

bool CameraSystem::setFov(CameraHandle h, float fovy) {
    const Camera* c = get(h);
    return c && setPerspective(h, fovy, c->aspect, c->znear, c->zfar);
}

bool CameraSystem::setClip(CameraHandle h, float znear, float zfar) {
    const Camera* c = get(h);
    return c && setPerspective(h, c->fovy, c->aspect, znear, zfar);
}

bool CameraSystem::setAspect(CameraHandle h, float aspect) {
    const Camera* c = get(h);
    return c && setPerspective(h, c->fovy, aspect, c->znear, c->zfar);
}

float CameraSystem::fov(CameraHandle h) const {
    const Camera* c = get(h);
    return c ? c->fovy : 0.0f;
}

bool CameraSystem::clip(CameraHandle h, float* znear, float* zfar) const {
    const Camera* c = get(h);
    if (!c) return false;
    *znear = c->znear;
    *zfar = c->zfar;
    return true;
}

bool CameraSystem::setActive(CameraHandle h) {
    if (!h) {
        active_ = CameraHandle();
        return true;
    }
    if (!get(h)) return false;
    active_ = h;
    return true;
}

CameraHandle CameraSystem::active() const { return get(active_) ? active_ : CameraHandle(); }

bool CameraSystem::viewMatrix(CameraHandle h, Mat4* out) const {
    const Camera* c = get(h);
    if (!c) return false;
    CameraBasis b = c->basis();
    Mat4 v = Mat4::identity();
    v.m[0][0] = b.right.x;    v.m[0][1] = b.right.y;    v.m[0][2] = b.right.z;    v.m[0][3] = -dot(b.right, c->pos);
    v.m[1][0] = b.up.x;       v.m[1][1] = b.up.y;       v.m[1][2] = b.up.z;       v.m[1][3] = -dot(b.up, c->pos);
    v.m[2][0] = -b.forward.x; v.m[2][1] = -b.forward.y; v.m[2][2] = -b.forward.z; v.m[2][3] = dot(b.forward, c->pos);
    *out = v;
    return true;
}

bool CameraSystem::projectionMatrix(CameraHandle h, Mat4* out) const {
    const Camera* c = get(h);
    if (!c) return false;
    float f = 1.0f / std::tan(c->fovy * 0.5f);
    Mat4 p{};
    p.m[0][0] = f / c->aspect;
    p.m[1][1] = f;
    p.m[2][2] = (c->zfar + c->znear) / (c->znear - c->zfar);
    p.m[2][3] = 2.0f * c->zfar * c->znear / (c->znear - c->zfar);
    p.m[3][2] = -1.0f;
    *out = p;
    return true;
}

bool CameraSystem::viewProjection(CameraHandle h, Mat4* out) const {
    Mat4 v, p;
    if (!viewMatrix(h, &v) || !projectionMatrix(h, &p)) return false;
    *out = p * v;
    return true;
}

bool CameraSystem::frustum(CameraHandle h, Frustum* out) const {
    const Camera* c = get(h);
    if (!c) return false;
    CameraBasis b = c->basis();
    out->buildBasis(c->pos, b.forward, b.right, b.up, c->fovy, c->aspect, c->znear, c->zfar);
    return true;
}

bool CameraSystem::pointVisible(CameraHandle h, const Vec3& p) const { return sphereVisible(h, p, 0.0f); }

bool CameraSystem::sphereVisible(CameraHandle h, const Vec3& center, float radius) const {
    Frustum fr;
    if (!frustum(h, &fr) || !isFinite(center) || !isFinite(radius) || radius < 0) return false;
    for (int i = 0; i < 6; i++)
        if (fr.p[i][0] * center.x + fr.p[i][1] * center.y + fr.p[i][2] * center.z + fr.p[i][3] < -radius) return false;
    return true;
}

bool CameraSystem::aabbVisible(CameraHandle h, const float mn[3], const float mx[3]) const {
    Frustum fr;
    if (!frustum(h, &fr)) return false;
    return fr.intersectsAabb(mn, mx);
}

}  // namespace ds
