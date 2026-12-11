#include "debris_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "engine/core/finite.h"

namespace ds {
namespace {

constexpr float kGravity = 9.8f;
constexpr float kNormalRestitution = 0.4f;   // normal speed kept (reflected) on a contact
constexpr float kTangentKeep = 0.5f;         // tangential speed kept on a ground contact
constexpr float kAngularKeep = 0.5f;         // angular velocity kept on a ground contact
constexpr float kSleepSpeed = 0.2f;          // m/s
constexpr float kSleepTime = 0.5f;           // s every piece must stay slower than kSleepSpeed
constexpr float kRestNormalSpeed = 1.0f;     // below this impact speed the normal speed is zeroed (no jitter)
constexpr float kSpread = 1.0f;              // lateral spread of the launch velocity: +-1 m/s per axis
constexpr float kSpin = 4.0f;                // initial angular velocity: +-4 rad/s per axis
constexpr uint32_t kHorizontalEvery = 4;     // wall ray cadence in frames (update calls), staggered by piece index
constexpr float kWallMaxNormalY = 0.7f;      // a horizontal hit steeper than a wall (a slope) is ignored

// 32-bit xorshift (Marsaglia). Never zero.
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 0x9E3779B9u) {}
    float next() {   // [0, 1)
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return float(s >> 8) * (1.0f / 16777216.0f);
    }
};

// The world has no shared quaternion helpers (math3d.h is vectors and Mat4 only), so the little needed
// here stays local: rotate a vector, build a 3x3 and compose a small angular step.
Vec3 rotate(const float q[4], const Vec3& v) {
    const Vec3 u{q[0], q[1], q[2]};
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q[3] + cross(u, t);
}

void integrateRotation(float q[4], const float w[3], float dt) {
    // q += 0.5 * dt * (w, 0) * q, renormalised
    const float wx = w[0], wy = w[1], wz = w[2];
    const float dx = 0.5f * dt * (wx * q[3] + wy * q[2] - wz * q[1]);
    const float dy = 0.5f * dt * (wy * q[3] + wz * q[0] - wx * q[2]);
    const float dz = 0.5f * dt * (wz * q[3] + wx * q[1] - wy * q[0]);
    const float dw = 0.5f * dt * (-wx * q[0] - wy * q[1] - wz * q[2]);
    q[0] += dx; q[1] += dy; q[2] += dz; q[3] += dw;
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    const float inv = n > 1e-12f ? 1.0f / n : 1.0f;
    for (int i = 0; i < 4; ++i) q[i] *= inv;
}

// T(c) R T(-centre): translation = c - R * centre (centre = 0 gives the plain spawn transform).
void writeSkin(Mat34* out, const float q[4], const Vec3& position, const Vec3& centre) {
    const Vec3 t = position - rotate(q, centre);
    const float tv[3] = {t.x, t.y, t.z};
    *out = mat34FromTq(tv, q);
}

}  // namespace

bool DebrisPool::init() {
    shutdown();
    pieces_ = static_cast<Piece*>(std::calloc(size_t(kPiles) * kMaxPieces, sizeof(Piece)));
    return pieces_ != nullptr;
}

void DebrisPool::shutdown() {
    std::free(pieces_);
    pieces_ = nullptr;
    for (Pile& p : pile_) p = Pile();
    serial_ = frame_ = cursor_ = 0;
    accum_ = 0;
    evicted_ = -1;
    rays_ = 0;
}

int DebrisPool::spawn(uint32_t breakable, uint16_t debris_model, const dsf::DebrisPiece* pieces, uint32_t piece_count,
                      const Vec3& position, const float rotation[4], const Vec3& hit_direction) {
    if (!pieces_ || piece_count > kMaxPieces || (piece_count && !pieces) || !rotation) return -1;
    if (!isFinite(position) || !isFinite(hit_direction) || !allFinite(rotation, 4)) return -1;
    for (uint32_t i = 0; i < piece_count; ++i)
        if (!allFinite(pieces[i].centre, 3) || !isFinite(pieces[i].radius)) return -1;
    float q[4] = {rotation[0], rotation[1], rotation[2], rotation[3]};
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(n > 1e-6f)) return -1;
    for (float& c : q) c /= n;

    int slot = -1;
    for (uint32_t i = 0; i < kPiles && slot < 0; ++i)
        if (!pile_[i].active) slot = int(i);
    if (slot < 0) {   // all in use: evict the oldest, its slot is reused at once
        slot = 0;
        for (uint32_t i = 1; i < kPiles; ++i)
            if (pile_[i].serial < pile_[slot].serial) slot = int(i);
        evicted_ = slot;
    }

    Pile& pile = pile_[slot];
    pile = Pile();
    pile.active = true;
    pile.model = debris_model;
    pile.count = piece_count;
    pile.serial = ++serial_;
    pile.position[0] = position.x; pile.position[1] = position.y; pile.position[2] = position.z;
    std::memcpy(pile.rotation, q, sizeof(q));

    const Vec3 dir = normalize(hit_direction);
    Rng rng(breakable * 2654435761u);
    Piece* pc = pieces_ + size_t(slot) * kMaxPieces;
    for (uint32_t i = 0; i < piece_count; ++i) {
        const dsf::DebrisPiece& src = pieces[i];
        Piece& p = pc[i];
        p = Piece();
        p.bone = src.bone;
        p.fixed = src.fixed ? 1 : 0;
        std::memcpy(p.centre, src.centre, sizeof(p.centre));
        p.radius = src.radius;
        std::memcpy(p.quat, q, sizeof(q));
        p.last_ray_y = position.y;
        const Vec3 c = position + rotate(q, vec3(src.centre));
        p.pos[0] = c.x; p.pos[1] = c.y; p.pos[2] = c.z;
        // Draw order per piece is fixed (u, 3 spread, 3 spin) so a run is reproducible from the seed.
        const float u = rng.next();
        float spread[3], spin[3];
        for (float& s : spread) s = (rng.next() * 2.0f - 1.0f) * kSpread;
        for (float& s : spin) s = (rng.next() * 2.0f - 1.0f) * kSpin;
        if (!p.fixed) {
            const Vec3 v = dir * (2.0f + 2.0f * u);
            p.vel[0] = v.x + spread[0]; p.vel[1] = v.y + spread[1]; p.vel[2] = v.z + spread[2];
            std::memcpy(p.ang, spin, sizeof(spin));
        }
    }
    return slot;
}

namespace {
inline bool slowPiece(const float v[3]) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < kSleepSpeed * kSleepSpeed; }
}  // namespace

// Ray pass at the start of an update that will run `steps` steps. At most kRayBudget rays for everything:
// first one ground ray per piece that needs one (sweeping all awake pieces of all piles round-robin from
// cursor_, which moves on past the last piece served), then wall rays from what is left. Pieces the
// budget skips keep their cached planes for this update. Under overload the wall rays starve first.
void DebrisPool::refreshRays(const CollisionQuery& query, uint32_t steps) {
    const CollisionFilter filter;
    const Vec3 down(0, -1, 0);
    const float span = float(steps) * kStep;
    uint32_t budget = kRayBudget;
    constexpr uint32_t total = kPiles * kMaxPieces;
    const uint32_t start = cursor_ % total;
    uint32_t next_cursor = start;
    auto eligible = [&](uint32_t flat, Pile** pile_out, Piece** piece_out, uint32_t* index) {
        const uint32_t s = flat / kMaxPieces, i = flat % kMaxPieces;
        Pile& pl = pile_[s];
        if (!pl.active || pl.sleeping || i >= pl.count) return false;
        Piece& p = pieces_[flat];
        if (p.fixed || p.frozen || (p.grounded && slowPiece(p.vel))) return false;
        *pile_out = &pl; *piece_out = &p; *index = i;
        return true;
    };
    Pile* pl; Piece* p; uint32_t i;
    for (uint32_t k = 0; k < total && budget > 0; ++k) {
        const uint32_t flat = (start + k) % total;
        if (!eligible(flat, &pl, &p, &i)) continue;
        const Vec3 pos(p->pos[0], p->pos[1], p->pos[2]);
        const float drop = std::max(0.0f, -p->vel[1]) * span + 0.5f * kGravity * span * span;
        // Start at the highest centre since the last ray (a skipped piece may have fallen through).
        const float top = std::max(pos.y, p->last_ray_y);
        CollisionHit hit;
        --budget; ++rays_; ++p->ground_rays;
        if (query.raycast(Vec3(pos.x, top + p->radius, pos.z), down, (top - pos.y) + 2.0f * p->radius + drop, filter, &hit)) {
            const Vec3 n = normalize(hit.normal);
            p->has_ground = 1;
            p->ground_point[0] = hit.point.x; p->ground_point[1] = hit.point.y; p->ground_point[2] = hit.point.z;
            p->ground_normal[0] = n.x; p->ground_normal[1] = n.y; p->ground_normal[2] = n.z;
        } else {
            p->has_ground = 0;
            p->grounded = 0;
        }
        p->last_ray_y = pos.y;
        next_cursor = (flat + 1) % total;
    }
    for (uint32_t k = 0; k < total && budget > 0; ++k) {
        const uint32_t flat = (start + k) % total;
        if (!eligible(flat, &pl, &p, &i) || (frame_ + i) % kHorizontalEvery != 0) continue;
        const Vec3 h(p->vel[0], 0, p->vel[2]);
        const float speed = length(h);
        if (speed <= 0.05f) continue;
        const Vec3 pos(p->pos[0], p->pos[1], p->pos[2]);
        CollisionHit hit;
        --budget; ++rays_; ++p->wall_rays;
        // Reach: everything this piece can fly before its next wall ray (4 updates of up to `steps` steps).
        if (query.raycast(pos, h * (1.0f / speed), p->radius + speed * span * float(kHorizontalEvery), filter, &hit) &&
            std::fabs(hit.normal.y) <= kWallMaxNormalY) {
            const Vec3 n = normalize(Vec3(hit.normal.x, 0, hit.normal.z));
            p->has_wall = 1;
            p->wall_point[0] = hit.point.x; p->wall_point[1] = hit.point.y; p->wall_point[2] = hit.point.z;
            p->wall_normal[0] = n.x; p->wall_normal[1] = n.y; p->wall_normal[2] = n.z;
        } else {
            p->has_wall = 0;   // missed, or a slope rather than a wall
        }
    }
    cursor_ = next_cursor;
}

void DebrisPool::stepPile(Pile& pile, Piece* pc) {
    bool all_slow = true;
    const float kill_y = pile.position[1] - kKillDepth;
    for (uint32_t i = 0; i < pile.count; ++i) {
        Piece& p = pc[i];
        if (p.fixed || p.frozen) continue;
        p.vel[1] -= kGravity * kStep;
        Vec3 pos = Vec3(p.pos[0], p.pos[1], p.pos[2]) + Vec3(p.vel[0], p.vel[1], p.vel[2]) * kStep;

        // Ground plane from the last ray: the piece rests with its centre one radius above it.
        p.grounded = 0;
        if (p.has_ground) {
            const Vec3 n = vec3(p.ground_normal);
            const float d = dot(pos - vec3(p.ground_point), n);
            if (d < p.radius) {
                pos += n * (p.radius - d);
                const Vec3 v(p.vel[0], p.vel[1], p.vel[2]);
                const float vn = dot(v, n);
                if (vn < 0) {
                    const Vec3 vt = v - n * vn;
                    const float keep = -vn < kRestNormalSpeed ? 0.0f : -vn * kNormalRestitution;
                    const Vec3 nv = vt * kTangentKeep + n * keep;
                    p.vel[0] = nv.x; p.vel[1] = nv.y; p.vel[2] = nv.z;
                }
                for (float& w : p.ang) w *= kAngularKeep;
                p.grounded = 1;
            }
        }
        // Wall plane: stay one radius in front of it and reflect the horizontal speed.
        if (p.has_wall) {
            const Vec3 n = vec3(p.wall_normal);
            const float d = dot(pos - vec3(p.wall_point), n);
            if (d < p.radius) {
                pos.x += n.x * (p.radius - d); pos.z += n.z * (p.radius - d);
                const float vn = p.vel[0] * n.x + p.vel[2] * n.z;
                if (vn < 0) {
                    p.vel[0] -= n.x * vn * (1.0f + kNormalRestitution);
                    p.vel[2] -= n.z * vn * (1.0f + kNormalRestitution);
                }
            }
        }
        p.pos[0] = pos.x; p.pos[1] = pos.y; p.pos[2] = pos.z;
        if (pos.y < kill_y) {   // fell out of the world (no floor below): freeze, counts as resting
            p.frozen = 1;
            p.vel[0] = p.vel[1] = p.vel[2] = 0;
            p.ang[0] = p.ang[1] = p.ang[2] = 0;
            continue;
        }
        integrateRotation(p.quat, p.ang, kStep);
        if (!slowPiece(p.vel)) all_slow = false;
    }
    pile.awake += kStep;
    pile.rest = all_slow ? pile.rest + kStep : 0.0f;
    if (pile.rest >= kSleepTime || pile.awake >= kMaxAwakeSeconds) pile.sleeping = true;
}

void DebrisPool::update(const CollisionQuery& collision, float dt) {
    evicted_ = -1;
    rays_ = 0;
    ++frame_;   // once per call: the wall-ray cadence is per frame, not per step or per pile
    if (!pieces_ || !isFinite(dt) || dt <= 0 || !collision.valid()) return;
    bool any = false;
    for (const Pile& p : pile_) any = any || (p.active && !p.sleeping);
    if (!any) { accum_ = 0; return; }   // sleeping piles do no work, and no time piles up
    accum_ += dt;
    uint32_t steps = 0;
    while (accum_ >= kStep - 1e-6f && steps < kMaxStepsPerUpdate) { accum_ -= kStep; ++steps; }
    // Leftover under one step carries over; time beyond the cap is dropped (slow motion, not a spiral).
    if (accum_ > kStep) accum_ = kStep;
    if (accum_ < 0) accum_ = 0;
    if (!steps) return;
    refreshRays(collision, steps);
    for (uint32_t n = 0; n < steps; ++n)
        for (uint32_t s = 0; s < kPiles; ++s)
            if (pile_[s].active && !pile_[s].sleeping) stepPile(pile_[s], pieces_ + size_t(s) * kMaxPieces);
}

uint32_t DebrisPool::groundRaysCast(int pile, uint32_t piece) const {
    return valid(pile) && piece < pile_[pile].count ? pieces_[size_t(pile) * kMaxPieces + piece].ground_rays : 0;
}
uint32_t DebrisPool::horizontalRaysCast(int pile, uint32_t piece) const {
    return valid(pile) && piece < pile_[pile].count ? pieces_[size_t(pile) * kMaxPieces + piece].wall_rays : 0;
}

bool DebrisPool::release(int pile) {
    if (!valid(pile)) return false;
    pile_[pile] = Pile();
    return true;
}

bool DebrisPool::active(int pile) const { return valid(pile); }
bool DebrisPool::sleeping(int pile) const { return valid(pile) && pile_[pile].sleeping; }
uint16_t DebrisPool::model(int pile) const { return valid(pile) ? pile_[pile].model : 0; }
uint32_t DebrisPool::pieces(int pile) const { return valid(pile) ? pile_[pile].count : 0; }

void DebrisPool::skin(int pile, Mat34* out, uint32_t bone_count) const {
    if (!valid(pile) || !out) return;
    const Pile& pl = pile_[pile];
    const Vec3 spawn(pl.position[0], pl.position[1], pl.position[2]);
    for (uint32_t b = 0; b < bone_count; ++b) writeSkin(&out[b], pl.rotation, spawn, Vec3());
    const Piece* pc = pieces_ + size_t(pile) * kMaxPieces;
    for (uint32_t i = 0; i < pl.count; ++i) {
        const Piece& p = pc[i];
        if (p.bone >= bone_count) continue;
        writeSkin(&out[p.bone], p.quat, Vec3(p.pos[0], p.pos[1], p.pos[2]), vec3(p.centre));
    }
}

}  // namespace ds
