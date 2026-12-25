// Minimal float math for the CPU side (camera, culling, collision). Column vectors, row-major Mat4:
// m[row][col], v' = M * v. Runtime space is right-handed, Y up, camera looks down -Z.
#pragma once

#include <cmath>

namespace ds {

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}  // constexpr: tables of points are data, not start-up code
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
};

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalize(const Vec3& v) {
    float l = length(v);
    return l > 1e-12f ? v * (1.0f / l) : Vec3(0, 0, 0);
}
inline Vec3 vmin(const Vec3& a, const Vec3& b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z};
}
inline Vec3 vmax(const Vec3& a, const Vec3& b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z};
}
inline Vec3 vec3(const float* p) { return {p[0], p[1], p[2]}; }

struct Mat4 {
    float m[4][4];
    static Mat4 identity() {
        Mat4 r{};
        for (int i = 0; i < 4; i++) r.m[i][i] = 1.0f;
        return r;
    }
    Mat4 operator*(const Mat4& o) const {
        Mat4 r{};
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j] + m[i][3] * o.m[3][j];
        return r;
    }
};

// Camera basis from yaw (radians, 0 = looking down -Z, positive turns left) and pitch (positive up).
inline Vec3 forwardFromAngles(float yaw, float pitch) {
    float cp = std::cos(pitch);
    return {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

inline Mat4 viewMatrix(const Vec3& eye, float yaw, float pitch) {
    Vec3 f = forwardFromAngles(yaw, pitch);
    Vec3 r = normalize(cross(f, Vec3(0, 1, 0)));
    Vec3 u = cross(r, f);
    Mat4 v = Mat4::identity();
    v.m[0][0] = r.x;  v.m[0][1] = r.y;  v.m[0][2] = r.z;  v.m[0][3] = -dot(r, eye);
    v.m[1][0] = u.x;  v.m[1][1] = u.y;  v.m[1][2] = u.z;  v.m[1][3] = -dot(u, eye);
    v.m[2][0] = -f.x; v.m[2][1] = -f.y; v.m[2][2] = -f.z; v.m[2][3] = dot(f, eye);
    return v;
}

// Translate+scale matrix that dequantises 16-bit chunk positions to world space.
inline Mat4 dequantMatrix(const float scale[3], const float offset[3]) {
    Mat4 d = Mat4::identity();
    d.m[0][0] = scale[0]; d.m[1][1] = scale[1]; d.m[2][2] = scale[2];
    d.m[0][3] = offset[0]; d.m[1][3] = offset[1]; d.m[2][3] = offset[2];
    return d;
}

// Six planes (a,b,c,d), inside when a*x+b*y+c*z+d >= 0. Built directly from the camera basis so it
// does not depend on the PICA200-specific projection matrix layout.
struct Frustum {
    float p[6][4];

    void build(const Vec3& eye, float yaw, float pitch, float fovy, float aspect, float znear, float zfar) {
        Vec3 f = forwardFromAngles(yaw, pitch);
        Vec3 r = normalize(cross(f, Vec3(0, 1, 0)));
        Vec3 u = cross(r, f);
        buildBasis(eye, f, r, u, fovy, aspect, znear, zfar);
    }

    // From an orthonormal camera basis (forward, right, up), e.g. a quaternion camera with roll.
    void buildBasis(const Vec3& eye, const Vec3& f, const Vec3& r, const Vec3& u, float fovy, float aspect, float znear,
                    float zfar) {
        float th = std::tan(fovy * 0.5f), tw = th * aspect;
        Vec3 n[6] = {
            f, -f,
            normalize(cross(u, f + r * tw)),    // right plane normal points inward
            normalize(cross(f - r * tw, u)),    // left
            normalize(cross(f + u * th, r)),    // top
            normalize(cross(r, f - u * th)),    // bottom
        };
        float d[6] = {-dot(f, eye) - znear, dot(f, eye) + zfar, 0, 0, 0, 0};
        for (int i = 2; i < 6; i++) d[i] = -dot(n[i], eye);
        for (int i = 0; i < 6; i++) {
            p[i][0] = n[i].x; p[i][1] = n[i].y; p[i][2] = n[i].z; p[i][3] = d[i];
        }
    }

    bool intersectsAabb(const float* mn, const float* mx) const {
        for (int i = 0; i < 6; i++) {
            float x = p[i][0] >= 0 ? mx[0] : mn[0];
            float y = p[i][1] >= 0 ? mx[1] : mn[1];
            float z = p[i][2] >= 0 ? mx[2] : mn[2];
            if (p[i][0] * x + p[i][1] * y + p[i][2] * z + p[i][3] < 0) return false;
        }
        return true;
    }
};

inline float distanceToAabbSq(const Vec3& pt, const float* mn, const float* mx) {
    float dx = pt.x < mn[0] ? mn[0] - pt.x : (pt.x > mx[0] ? pt.x - mx[0] : 0);
    float dy = pt.y < mn[1] ? mn[1] - pt.y : (pt.y > mx[1] ? pt.y - mx[1] : 0);
    float dz = pt.z < mn[2] ? mn[2] - pt.z : (pt.z > mx[2] ? pt.z - mx[2] : 0);
    return dx * dx + dy * dy + dz * dz;
}

}  // namespace ds
