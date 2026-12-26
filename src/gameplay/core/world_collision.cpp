#include "world_collision.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_window.h"
#include "engine/collision/collision_world.h"

namespace ds::gameplay {
namespace {
float clamp01(float x) { return std::fmax(0.0f, std::fmin(1.0f, x)); }
Vec3 onSegment(const Vec3& p, const Vec3& a, const Vec3& b) {
    Vec3 e = b - a;
    float ee = dot(e, e);
    return a + e * (ee > 1e-12f ? clamp01(dot(p - a, e) / ee) : 0);
}
bool inside(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& n) {
    return dot(cross(b - a, p - a), n) >= -1e-7f &&
           dot(cross(c - b, p - b), n) >= -1e-7f &&
           dot(cross(a - c, p - c), n) >= -1e-7f;
}
Vec3 onTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    Vec3 n = cross(b - a, c - a);
    float nn = dot(n, n);
    if (nn > 1e-12f) {
        Vec3 q = p - n * (dot(p - a, n) / nn);
        if (inside(q, a, b, c, n)) return q;
    }
    Vec3 best = onSegment(p, a, b);
    for (Vec3 q : {onSegment(p, b, c), onSegment(p, c, a)})
        if (dot(p - q, p - q) < dot(p - best, p - best)) best = q;
    return best;
}
// Closest points on two finite segments, including parallel and degenerate segments.
Vec3 segmentDifference(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    Vec3 u = b - a, v = d - c, w = a - c;
    float aa = dot(u, u), bb = dot(u, v), cc = dot(v, v), dd = dot(u, w), ee = dot(v, w);
    float s = 0, t = 0;
    if (aa < 1e-12f) return a - onSegment(a, c, d);
    if (cc < 1e-12f) return onSegment(c, a, b) - c;
    float den = aa * cc - bb * bb;
    if (den > 1e-12f) s = clamp01((bb * ee - cc * dd) / den);
    t = (bb * s + ee) / cc;
    if (t < 0) { t = 0; s = clamp01(-dd / aa); }
    else if (t > 1) { t = 1; s = clamp01((bb - dd) / aa); }
    return (a + u * s) - (c + v * t);
}
Vec3 capsuleDifference(const Vec3& lo, const Vec3& hi, const Vec3& a, const Vec3& b, const Vec3& c) {
    Vec3 n = cross(b - a, c - a);
    float den = dot(hi - lo, n);
    if (std::fabs(den) > 1e-9f) {
        float t = dot(a - lo, n) / den;
        if (t >= 0 && t <= 1 && inside(lo + (hi - lo) * t, a, b, c, n)) return Vec3();
    }
    Vec3 best = lo - onTriangle(lo, a, b, c);
    Vec3 candidates[] = {hi - onTriangle(hi, a, b, c), segmentDifference(lo, hi, a, b),
                         segmentDifference(lo, hi, b, c), segmentDifference(lo, hi, c, a)};
    for (const Vec3& q : candidates) if (dot(q, q) < dot(best, best)) best = q;
    return best;
}
struct QueryTimer {
    uint64_t (*clock)();
    uint64_t& total;
    uint64_t start;
    QueryTimer(uint64_t (*c)(), uint64_t& t) : clock(c), total(t), start(c ? c() : 0) {}
    ~QueryTimer() { if (clock) total += clock() - start; }
};
}  // namespace

StaticWorldCollision::~StaticWorldCollision() { free(stamps_); }

bool StaticWorldCollision::bind(const CollisionWorld* world, const CollisionQuery* filtered_query) {
    free(stamps_);
    stamps_ = nullptr;
    world_ = nullptr;
    filtered_query_ = nullptr;accept_ = nullptr;filter_user_ = nullptr;
    stamp_ = 0;has_zone_only_ = false;
    if (!world || !world->valid() || !world->data()->grid_offsets) return false;  // dropCollisionGrid
    stamps_ = static_cast<uint32_t*>(calloc(world->data()->triangle_count + 1, sizeof(uint32_t)));
    if (!stamps_) return false;
    world_ = world;
    filtered_query_ = filtered_query && filtered_query->valid() ? filtered_query : nullptr;
    for (uint32_t p = 0; p < world->partCount(); p++)  // GroupSwitch planes: characters pass through them
        if (world->partFlags(p) & dsf::kCollPartZoneOnly) { has_zone_only_ = true; break; }
    return true;
}

bool StaticWorldCollision::setTriangleFilter(bool (*accept)(uint32_t, void*), void* user) {
    if(accept && (!filtered_query_ || !filtered_query_->valid()))return false;
    accept_=accept;filter_user_=user;return true;
}

bool StaticWorldCollision::valid() const { return world_ && world_->valid() && stamps_; }

bool StaticWorldCollision::raycast(const Vec3& origin, const Vec3& direction, float distance, SurfaceHit* hit) const {
    QueryTimer timer(clock_, query_ticks_);
    if (!valid()) return false;
    if(accept_) {
        CollisionFilter filter;filter.accept=accept_;filter.user=filter_user_;CollisionHit h;
        if(!filtered_query_->raycast(origin,direction,distance,filter,&h))return false;
        if(hit)*hit={h.distance,h.point,h.normal,int(h.surface.part)};
        return true;
    }
    if(has_zone_only_ && filtered_query_) {  // CollisionWorld::raycast cannot skip parts; the visual probe needs it as is
        CollisionHit q;
        if(!filtered_query_->raycast(origin,direction,distance,CollisionFilter(),&q))return false;
        if(hit)*hit={q.distance,q.point,q.normal,int(q.surface.part)};
        return true;
    }
    RayHit h;
    if (!world_->raycast(origin, direction, distance, &h)) return false;
    if (hit) *hit = {h.t, h.point, h.normal, int(h.part)};
    return true;
}

bool StaticWorldCollision::groundSupport(const Vec3& origin, float distance, float radius, SurfaceHit* hit) const {
    if (!rubble_support_) return ground(origin, distance, hit);
    if (!valid() || !(distance >= 0.0f) || !(radius >= 0.0f) || !std::isfinite(distance) || !std::isfinite(radius))
        return false;
    // Match CollisionQuery's footprint support without changing the legacy world API. The center and
    // eight points on the capsule's horizontal footprint find the highest nearby walkable surface.
    constexpr float kPi = 3.14159265358979323846f;
    bool found = false;
    SurfaceHit best{};
    auto probe = [&](float x, float z) {
        SurfaceHit candidate;
        if (!ground(origin + Vec3(x, 0, z), distance, &candidate) || candidate.normal.y < 0.65f) return;
        if (!found || candidate.point.y > best.point.y) { best = candidate; found = true; }
    };
    probe(0, 0);
    if (radius > 0.0f) {
        for (int i = 0; i < 8; ++i) {
            const float angle = (2.0f * kPi * float(i)) / 8.0f;
            probe(std::cos(angle) * radius, std::sin(angle) * radius);
        }
    }
    if (found && hit) *hit = best;
    return found;
}

int StaticWorldCollision::resolveCapsule(Vec3* feet, float radius, float height) const {
    QueryTimer timer(clock_, query_ticks_);
    if (!valid() || !feet || !(radius > 0) || height < 2 * radius) return 0;
    const CollisionData& data = *world_->data();
    const auto& grid = *data.info;
    int contacts = 0;
    for (int iteration = 0; iteration < 4; iteration++) {
        int x0 = int(std::floor((feet->x - radius - grid.grid_origin[0]) / grid.grid_cell));
        int x1 = int(std::floor((feet->x + radius - grid.grid_origin[0]) / grid.grid_cell));
        int z0 = int(std::floor((feet->z - radius - grid.grid_origin[1]) / grid.grid_cell));
        int z1 = int(std::floor((feet->z + radius - grid.grid_origin[1]) / grid.grid_cell));
        if (x1 < 0 || z1 < 0 || x0 >= int(grid.grid_nx) || z0 >= int(grid.grid_nz)) break;
        x0 = x0 < 0 ? 0 : x0; z0 = z0 < 0 ? 0 : z0;
        x1 = x1 >= int(grid.grid_nx) ? int(grid.grid_nx) - 1 : x1;
        z1 = z1 >= int(grid.grid_nz) ? int(grid.grid_nz) - 1 : z1;
        if (++stamp_ == 0) { memset(stamps_, 0, data.triangle_count * sizeof(uint32_t)); stamp_ = 1; }
        bool moved = false;
        for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
            uint32_t cell = uint32_t(z) * grid.grid_nx + uint32_t(x);
            for (uint32_t k = data.grid_offsets[cell]; k < data.grid_offsets[cell + 1]; k++) {
                uint32_t ti = data.grid_indices[k];
                if (stamps_[ti] == stamp_) continue;
                stamps_[ti] = stamp_;
                if(accept_ && !accept_(ti,filter_user_))continue;
                const auto& tri = data.triangles[ti];
                if(has_zone_only_ && tri.part < data.part_count && (data.parts[tri.part].flags & dsf::kCollPartZoneOnly))continue;
                Vec3 a = vec3(data.vertices + 3 * tri.v[0]);
                Vec3 b = vec3(data.vertices + 3 * tri.v[1]);
                Vec3 c = vec3(data.vertices + 3 * tri.v[2]);
                Vec3 lo = *feet + Vec3(0, radius, 0), hi = *feet + Vec3(0, height - radius, 0);
                Vec3 difference = capsuleDifference(lo, hi, a, b, c);
                float squared = dot(difference, difference);
                if (squared >= radius * radius - 1e-7f) continue;
                float distance = std::sqrt(squared);
                Vec3 normal = distance > 1e-6f ? difference * (1.0f / distance) : normalize(cross(b - a, c - a));
                if (distance <= 1e-6f && dot(normal, (lo + hi) * 0.5f - a) < 0) normal = -normal;
                *feet += normal * (radius - distance + 1e-5f);
                moved = true;
                contacts++;
            }
        }
        if (!moved) break;
    }
    return contacts;
}

bool EngineWorldCollision::bind(const CollisionQuery* query) {
    accept_=nullptr;filter_user_=nullptr;window_=nullptr;
    query_ = query && query->valid() ? query : nullptr;
    return query_ != nullptr;
}

bool EngineWorldCollision::setTriangleFilter(bool (*accept)(uint32_t, void*), void* user) {
    if(accept && !valid())return false;
    accept_=accept;filter_user_=user;return true;
}

bool EngineWorldCollision::valid() const { return query_ && query_->valid(); }

void EngineWorldCollision::prepare(const Vec3& lo, const Vec3& hi) const {
    QueryTimer timer(clock_, query_ticks_);
    if (window_) window_->keep(lo, hi, window_margin_);
}

bool EngineWorldCollision::raycast(const Vec3& origin, const Vec3& direction, float distance, SurfaceHit* hit) const {
    QueryTimer timer(clock_, query_ticks_);
    if (!valid()) return false;
    CollisionHit h;  // default filter: every triangle, both faces, as CollisionWorld::raycast
    CollisionFilter filter;filter.accept=accept_;filter.user=filter_user_;filter.skip_part_flags=skip_part_flags_;
    if (!query_->raycast(origin, direction, distance, filter, &h)) return false;
    if (hit) *hit = {h.distance, h.point, h.normal, int(h.surface.part)};
    return true;
}

bool EngineWorldCollision::blocked(const Vec3& origin, const Vec3& direction, float distance, uint32_t* by) const {
    QueryTimer timer(clock_, query_ticks_);
    if (!valid()) return false;
    CollisionFilter filter;filter.accept=accept_;filter.user=filter_user_;filter.skip_part_flags=skip_part_flags_;
    return query_->rayBlocked(origin, direction, distance, filter, by);
}

int EngineWorldCollision::resolveCapsule(Vec3* feet, float radius, float height) const {
    QueryTimer timer(clock_, query_ticks_);
    if (!valid() || !feet || !(radius > 0) || height < 2 * radius) return 0;
    Vec3 push;
    CollisionFilter filter;filter.accept=accept_;filter.user=filter_user_;filter.skip_part_flags=skip_part_flags_;
    uint32_t contacts = query_->computePenetration(*feet + Vec3(0, radius, 0), *feet + Vec3(0, height - radius, 0), radius,
                                                   filter, &push, 4);
    *feet += push;
    return int(contacts);
}

bool EngineWorldCollision::groundSupport(const Vec3& origin, float distance, float radius, SurfaceHit* hit) const {
    if (!rubble_support_) {
        SurfaceHit center;
        if(ground(origin,distance,&center) && center.normal.y>=0.65f) {
            if(hit)*hit=center;
            return true;
        }
        // A capsule can rest on source triangle edges on either side of a
        // missed centre ray. Query its lower sphere, with the same player
        // surface filter, rather than declaring perpetual falling while
        // depenetration holds it up. Admit the contact normal before choosing
        // a winner, so a wall cannot conceal a later walkable support.
        QueryTimer timer(clock_,query_ticks_);
        if(!valid() || !(distance>=0) || !(radius>0) || !std::isfinite(distance) || !std::isfinite(radius))return false;
        CollisionFilter filter;filter.walkable_only=true;filter.accept=accept_;filter.user=filter_user_;filter.skip_part_flags=skip_part_flags_;
        filter.accept_sweep_contact=[](const Vec3&,const Vec3& normal,const Vec3&,void*){return normal.y>=0.65f;};
        CollisionHit support;
        if(!query_->sweepSphere(origin+Vec3(0,radius,0),radius,Vec3(0,-distance,0),filter,&support))return false;
        // The controller needs the feet at time of impact, not the tangent
        // point on the side of the sphere (which is higher than the feet).
        if(hit)*hit={support.distance,origin-Vec3(0,support.distance,0),support.normal,int(support.surface.part)};
        return true;
    }
    QueryTimer timer(clock_, query_ticks_);
    if (!valid() || !(distance >= 0.0f) || !(radius >= 0.0f) || !std::isfinite(distance) || !std::isfinite(radius))
        return false;
    GroundHit ground_hit;
    CollisionFilter filter;filter.walkable_only=true;filter.accept=accept_;filter.user=filter_user_;filter.skip_part_flags=skip_part_flags_;
    if (!query_->groundQuery(origin, 0.0f, distance, radius, filter, &ground_hit) || ground_hit.normal.y < 0.65f) return false;
    if (hit) *hit = {ground_hit.distance, ground_hit.point, ground_hit.normal, int(ground_hit.surface.part)};
    return true;
}

}  // namespace ds::gameplay
