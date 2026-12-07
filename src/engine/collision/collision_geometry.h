// Exact primitive tests used by CollisionQuery (internal to src/engine/collision, host-tested).
// Motion is always a translation `d` over the parameter t in [0, 1].
#pragma once

#include <cmath>

#include "../math3d.h"

namespace ds {
namespace geom {

// Closest point of triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5).
inline Vec3 closestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    Vec3 ab = b - a, ac = c - a, ap = p - a;
    float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    Vec3 bp = p - b;
    float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    Vec3 cp = p - c;
    float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    float denom = 1.0f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

inline float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }

// Closest points of segments p1q1 and p2q2 (Ericson 5.1.9); returns the squared distance.
inline float closestSegSeg(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, Vec3* c1, Vec3* c2) {
    Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    float s, t;
    if (a <= 1e-12f && e <= 1e-12f) {
        s = t = 0;
    } else if (a <= 1e-12f) {
        s = 0;
        t = clamp01(f / e);
    } else {
        float c = dot(d1, r);
        if (e <= 1e-12f) {
            t = 0;
            s = clamp01(-c / a);
        } else {
            float b = dot(d1, d2), denom = a * e - b * b;
            s = denom > 1e-12f * a * e ? clamp01((b * f - c * e) / denom) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0) {
                t = 0;
                s = clamp01(-c / a);
            } else if (t > 1) {
                t = 1;
                s = clamp01((b - c) / a);
            }
        }
    }
    *c1 = p1 + d1 * s;
    *c2 = p2 + d2 * t;
    Vec3 diff = *c1 - *c2;
    return dot(diff, diff);
}

// Segment pq against triangle abc: true and the parameter if it passes through the triangle.
inline bool segmentTriangle(const Vec3& p, const Vec3& q, const Vec3& a, const Vec3& b, const Vec3& c, float* t) {
    Vec3 d = q - p, e1 = b - a, e2 = c - a;
    Vec3 h = cross(d, e2);
    float det = dot(e1, h);
    if (std::fabs(det) < 1e-12f) return false;
    float inv = 1.0f / det;
    Vec3 s = p - a;
    float u = dot(s, h) * inv;
    if (u < 0 || u > 1) return false;
    Vec3 qv = cross(s, e1);
    float v = dot(d, qv) * inv;
    if (v < 0 || u + v > 1) return false;
    float tt = dot(e2, qv) * inv;
    if (tt < 0 || tt > 1) return false;
    *t = tt;
    return true;
}

// Closest points of segment pq and triangle abc; returns the squared distance.
inline float closestSegTri(const Vec3& p, const Vec3& q, const Vec3& a, const Vec3& b, const Vec3& c, Vec3* on_seg,
                           Vec3* on_tri) {
    float t;
    if (segmentTriangle(p, q, a, b, c, &t)) {
        *on_seg = *on_tri = p + (q - p) * t;
        return 0.0f;
    }
    Vec3 s1, t1;
    Vec3 cp = closestPointOnTriangle(p, a, b, c);
    float best = dot(p - cp, p - cp);
    *on_seg = p;
    *on_tri = cp;
    cp = closestPointOnTriangle(q, a, b, c);
    float d = dot(q - cp, q - cp);
    if (d < best) {
        best = d;
        *on_seg = q;
        *on_tri = cp;
    }
    const Vec3* v[3] = {&a, &b, &c};
    for (int k = 0; k < 3; k++) {
        d = closestSegSeg(p, q, *v[k], *v[(k + 1) % 3], &s1, &t1);
        if (d < best) {
            best = d;
            *on_seg = s1;
            *on_tri = t1;
        }
    }
    return best;
}

// First t in [0, 1] at which o + t * d reaches distance r of point c, entering from outside.
inline bool raySphere(const Vec3& o, const Vec3& d, const Vec3& c, float r, float* t) {
    Vec3 m = o - c;
    float a = dot(d, d), b = dot(m, d), cc = dot(m, m) - r * r;
    if (cc <= 0 || b >= 0 || a <= 1e-20f) return false;  // inside, or not approaching
    float disc = b * b - a * cc;
    if (disc < 0) return false;
    float tt = (-b - std::sqrt(disc)) / a;
    if (tt < 0 || tt > 1) return false;
    *t = tt;
    return true;
}

// First t in [0, 1] at which o + t * d reaches the lateral surface of the cylinder of radius r around
// segment pq (axial projection inside the segment), entering from outside.
inline bool rayCylinder(const Vec3& o, const Vec3& d, const Vec3& p, const Vec3& q, float r, float* t) {
    Vec3 u = q - p, m = o - p;
    float L2 = dot(u, u);
    if (L2 <= 1e-12f) return false;
    float md = dot(m, u) / L2, dd = dot(d, u) / L2;
    Vec3 dp = d - u * dd, mp = m - u * md;
    float a = dot(dp, dp), b = dot(mp, dp), c = dot(mp, mp) - r * r;
    if (c <= 0 || b >= 0 || a <= 1e-20f) return false;
    float disc = b * b - a * c;
    if (disc < 0) return false;
    float tt = (-b - std::sqrt(disc)) / a;
    if (tt < 0 || tt > 1) return false;
    float s = md + dd * tt;
    if (s < 0 || s > 1) return false;
    *t = tt;
    return true;
}

inline bool rayCapsule(const Vec3& o, const Vec3& d, const Vec3& p, const Vec3& q, float r, float* t) {
    float best = 2, x;
    if (rayCylinder(o, d, p, q, r, &x) && x < best) best = x;
    if (raySphere(o, d, p, r, &x) && x < best) best = x;
    if (raySphere(o, d, q, r, &x) && x < best) best = x;
    if (best > 1) return false;
    *t = best;
    return true;
}

struct SweepContact {
    float t = 2;  // > 1: none
    Vec3 point;   // on the triangle
    Vec3 normal;  // from the triangle towards the shape
};

inline void keep(SweepContact* best, float t, const Vec3& point, const Vec3& normal) {
    if (t < best->t) {
        best->t = t;
        best->point = point;
        best->normal = normal;
    }
}

// Sphere (c0, r) moving by d against triangle abc with unit normal n. Assumes the sphere starts
// separated from the triangle. `backfaces` = false ignores the triangle when approached from behind.
inline void sweepSphereTriangle(const Vec3& c0, float r, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c,
                                const Vec3& n, bool backfaces, SweepContact* best) {
    float dist0 = dot(c0 - a, n);
    if (dist0 < 0 && !backfaces) return;
    Vec3 sn = dist0 >= 0 ? n : -n;
    float side = std::fabs(dist0);
    float v = dot(d, sn);
    if (side >= r && v < 0) {  // face
        float t = (side - r) / -v;
        if (t <= 1) {
            Vec3 p = c0 + d * t - sn * r;
            // p is on the face plane. Closest-point reconstruction introduces
            // scale-dependent roundoff even strictly inside the triangle; an
            // absolute squared-distance gate can therefore drop valid sweeps.
            // Test the three oriented edges directly, including their boundary.
            if (dot(cross(b-a,p-a),n)>=0 && dot(cross(c-b,p-b),n)>=0 && dot(cross(a-c,p-c),n)>=0)
                keep(best, t, closestPointOnTriangle(p, a, b, c), sn);
        }
    }
    const Vec3* v3[3] = {&a, &b, &c};
    for (int k = 0; k < 3; k++) {  // edges and vertices (capsules around the edges)
        float t;
        if (!rayCapsule(c0, d, *v3[k], *v3[(k + 1) % 3], r, &t) || t >= best->t) continue;
        Vec3 center = c0 + d * t, on_edge, on_center;
        closestSegSeg(*v3[k], *v3[(k + 1) % 3], center, center, &on_edge, &on_center);
        Vec3 nn = normalize(center - on_edge);
        if (!backfaces && dot(nn, n) < 0) continue;
        keep(best, t, on_edge, nn);
    }
}

// Capsule (segment a0b0, radius r) moving by d against triangle abc. Assumes it starts separated.
// Earliest contact of a convex capsule with a triangle is: an end sphere against the triangle, a
// triangle vertex against the capsule, or the capsule's segment against a triangle edge.
inline void sweepCapsuleTriangle(const Vec3& a0, const Vec3& b0, float r, const Vec3& d, const Vec3& a,
                                 const Vec3& b, const Vec3& c, const Vec3& n, bool backfaces, SweepContact* best) {
    sweepSphereTriangle(a0, r, d, a, b, c, n, backfaces, best);
    Vec3 axis = b0 - a0;
    if (dot(axis, axis) <= 1e-12f) return;
    sweepSphereTriangle(b0, r, d, a, b, c, n, backfaces, best);
    const Vec3* v3[3] = {&a, &b, &c};
    Vec3 nd = -d;
    for (int k = 0; k < 3; k++) {  // triangle vertex against the moving capsule
        float t;
        if (!rayCapsule(*v3[k], nd, a0, b0, r, &t) || t >= best->t) continue;
        Vec3 s0 = a0 + d * t, s1 = b0 + d * t, on_seg, on_v;
        closestSegSeg(s0, s1, *v3[k], *v3[k], &on_seg, &on_v);
        Vec3 nn = normalize(on_seg - *v3[k]);
        if (!backfaces && dot(nn, n) < 0) continue;
        keep(best, t, *v3[k], nn);
    }
    for (int k = 0; k < 3; k++) {  // segment interior against edge interior: slab of the two lines
        const Vec3& p = *v3[k];
        const Vec3& q = *v3[(k + 1) % 3];
        Vec3 e = q - p;
        Vec3 m = cross(axis, e);
        float m2 = dot(m, m);
        // Nearly parallel (< ~0.6 deg): the closest points are then within (L sin)^2 / 2r (< 0.2 mm for
        // a 1.2 m capsule axis) of an endpoint pair, which the end-sphere and vertex tests above cover;
        // the line-line formulas below lose precision there.
        if (m2 <= 1e-4f * dot(axis, axis) * dot(e, e)) continue;
        float ml = std::sqrt(m2);
        Vec3 mn = m * (1.0f / ml);
        float s0 = dot(a0 - p, mn), v = dot(d, mn);
        if (std::fabs(s0) < r || s0 * v >= 0) continue;
        float t = (std::fabs(s0) - r) / std::fabs(v);
        if (t > 1 || t >= best->t) continue;
        // closest points of the two infinite lines at time t must lie inside both segments
        // (cross-product form: no cancellation of large products)
        Vec3 po = p - (a0 + d * t);
        float sa = dot(cross(po, e), m) / m2, sb = dot(cross(po, axis), m) / m2;
        if (sa < 0 || sa > 1 || sb < 0 || sb > 1) continue;
        Vec3 nn = s0 > 0 ? mn : -mn;
        if (!backfaces && dot(nn, n) < 0) continue;
        keep(best, t, p + e * sb, nn);
    }
}

}  // namespace geom
}  // namespace ds
