// Host tests of the public camera API (CameraSystem).
#include <cmath>
#include <cstdio>

#include "engine/camera/camera.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define KCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

Vec3 xform(const Mat4& m, const Vec3& p, float* w_out = nullptr) {
    float v[4] = {p.x, p.y, p.z, 1};
    float r[4];
    for (int i = 0; i < 4; i++) r[i] = m.m[i][0] * v[0] + m.m[i][1] * v[1] + m.m[i][2] * v[2] + m.m[i][3] * v[3];
    if (w_out) *w_out = r[3];
    return Vec3(r[0], r[1], r[2]);
}

bool near(const Vec3& a, const Vec3& b, float e = 1e-4f) { return length(a - b) < e; }

}  // namespace

void runCameraTests(int* checks, int* failures) {
    CameraSystem cs;
    KCHECK(cs.init(4));
    CameraHandle c = cs.create();
    KCHECK(c && cs.valid(c) && !cs.active());
    // defaults: looking down -Z from the origin
    CameraBasis b;
    KCHECK(cs.basis(c, &b) && near(b.forward, Vec3(0, 0, -1)) && near(b.up, Vec3(0, 1, 0)) && near(b.right, Vec3(1, 0, 0)));
    // lookAt: the target lands on the view axis at its distance
    KCHECK(cs.setPosition(c, Vec3(3, 2, 5)) && cs.lookAt(c, Vec3(-1, 0.5f, -2)));
    Mat4 v, p, vp;
    KCHECK(cs.viewMatrix(c, &v) && cs.projectionMatrix(c, &p) && cs.viewProjection(c, &vp));
    float d = length(Vec3(-1, 0.5f, -2) - Vec3(3, 2, 5));
    KCHECK(near(xform(v, Vec3(-1, 0.5f, -2)), Vec3(0, 0, -d)));
    KCHECK(near(xform(v, Vec3(3, 2, 5)), Vec3(0, 0, 0)));
    // the basis stays orthonormal and up has no roll after lookAt with world up
    KCHECK(cs.basis(c, &b) && std::fabs(dot(b.forward, b.right)) < 1e-5f && std::fabs(dot(b.right, Vec3(0, 1, 0))) < 1e-5f);
    // same view as the engine's yaw/pitch viewMatrix / Frustum for an equivalent camera
    float yaw, pitch;
    KCHECK(cs.yawPitch(c, &yaw, &pitch));
    Mat4 ref = viewMatrix(Vec3(3, 2, 5), yaw, pitch);
    float diff = 0;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) diff = std::fmax(diff, std::fabs(ref.m[i][j] - v.m[i][j]));
    KCHECK(diff < 1e-4f);
    CameraHandle c2 = cs.create();
    KCHECK(cs.setPosition(c2, Vec3(3, 2, 5)) && cs.setYawPitch(c2, yaw, pitch));
    Mat4 v2;
    cs.viewMatrix(c2, &v2);
    diff = 0;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) diff = std::fmax(diff, std::fabs(v2.m[i][j] - v.m[i][j]));
    KCHECK(diff < 1e-4f);
    // projection: near/far planes map to z/w = -1 / +1
    float zn, zf, w;
    KCHECK(cs.setPerspective(c, 1.0f, 1.5f, 0.5f, 50.0f) && cs.clip(c, &zn, &zf) && zn == 0.5f && zf == 50.0f);
    cs.projectionMatrix(c, &p);
    Vec3 cn = xform(p, Vec3(0, 0, -0.5f), &w);
    KCHECK(std::fabs(cn.z / w + 1) < 1e-4f);
    Vec3 cf = xform(p, Vec3(0, 0, -50.0f), &w);
    KCHECK(std::fabs(cf.z / w - 1) < 1e-3f);
    Vec3 edge = xform(p, Vec3(0, std::tan(0.5f) * 10.0f, -10.0f), &w);  // top of the fov
    KCHECK(std::fabs(edge.y / w - 1) < 1e-4f);
    // frustum queries
    KCHECK(cs.setPosition(c, Vec3(0, 0, 0)) && cs.lookAt(c, Vec3(0, 0, -10)));
    KCHECK(cs.pointVisible(c, Vec3(0, 0, -5)) && !cs.pointVisible(c, Vec3(0, 0, 5)) && !cs.pointVisible(c, Vec3(0, 0, -60)));
    KCHECK(!cs.pointVisible(c, Vec3(0, 0, -0.2f)) && !cs.pointVisible(c, Vec3(10, 0, -5)));
    KCHECK(cs.sphereVisible(c, Vec3(0, 0, 1), 1.5f) && !cs.sphereVisible(c, Vec3(0, 0, 3), 1.0f));
    float mn[3] = {-1, -1, -6}, mx[3] = {1, 1, -4}, mn2[3] = {20, 0, -5}, mx2[3] = {21, 1, -4};
    KCHECK(cs.aabbVisible(c, mn, mx) && !cs.aabbVisible(c, mn2, mx2));
    Frustum fr;
    KCHECK(cs.frustum(c, &fr) && fr.intersectsAabb(mn, mx));
    // roll: rotation about the view axis changes up/right; yaw/pitch (what the renderer uses) ignore it
    float roll[4] = {0, 0, std::sin(0.3f), std::cos(0.3f)};  // 0.6 rad about Z (camera looks down -Z)
    KCHECK(cs.setRotation(c, roll) && cs.basis(c, &b) && near(b.forward, Vec3(0, 0, -1)) && b.right.y > 0.5f);
    KCHECK(cs.yawPitch(c, &yaw, &pitch) && std::fabs(yaw) < 1e-5f && std::fabs(pitch) < 1e-5f);
    float qq[4];
    KCHECK(cs.rotation(c, qq) && std::fabs(qq[2] - std::sin(0.3f)) < 1e-6f);
    // active camera
    KCHECK(cs.setActive(c) && cs.active() == c && cs.setActive(c2) && cs.active() == c2);
    cs.destroy(c2);
    KCHECK(!cs.active() && !cs.valid(c2) && !cs.setActive(c2) && !cs.setPosition(c2, Vec3(0, 0, 0)));
    KCHECK(cs.setActive(CameraHandle()) && !cs.active());
    // invalid input rejected, state unchanged
    float zero[4] = {0, 0, 0, 0}, nanq[4] = {NAN, 0, 0, 1};
    KCHECK(!cs.setRotation(c, zero) && !cs.setRotation(c, nanq) && !cs.setPosition(c, Vec3(INFINITY, 0, 0)));
    KCHECK(!cs.setFov(c, 0) && !cs.setFov(c, 3.2f) && !cs.setClip(c, 1, 0.5f) && !cs.setClip(c, 0, 1) && !cs.setAspect(c, -1));
    KCHECK(!cs.lookAt(c, Vec3(0, 0, 0)) && !cs.lookAt(c, Vec3(0, 5, 0)));  // at itself / straight along up
    KCHECK(cs.fov(c) == 1.0f && cs.setFov(c, 0.8f) && cs.fov(c) == 0.8f);
    // capacity, stale handles, uninitialised system
    CameraHandle hs[4];
    int made = 0;
    for (auto& h : hs) made += (h = cs.create()) ? 1 : 0;
    KCHECK(made == 3 && !cs.create());
    CameraSystem none;
    KCHECK(!none.create() && !none.valid(c) && !none.active());
    printf("camera: lookAt, view/projection, frustum queries, roll, active camera ok\n");
    *checks += g_checks;
    *failures += g_failures;
}
