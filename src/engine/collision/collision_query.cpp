#include "collision_query.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "../assets/scene_file.h"
#include "collision_geometry.h"
#include "collision_window.h"
#include "collision_world.h"
#include "../core/finite.h"

// The per-candidate filter (accept, vertex fetch, box reject) must stay inside the broad-phase loops;
// the exact tests, reached by few candidates, are separate functions so the loops stay small.
#if defined(__GNUC__)
#define DS_HOT_INLINE __attribute__((always_inline))
#define DS_COLD_CALL __attribute__((noinline))
#else
#define DS_HOT_INLINE
#define DS_COLD_CALL
#endif

namespace ds {

namespace {

constexpr float kContactSkin = 1e-4f;  // shapes closer than radius + skin count as touching at the start
constexpr uint32_t kMaxSweepSteps = 8192;


struct TriVerts {
    Vec3 a, b, c, n;  // n: unit normal (cross(b - a, c - a))
    bool degenerate;
};

// Vertices only (cheap rejects come first); finishTri adds the unit normal.
inline TriVerts loadTri(const CollisionData& d, uint32_t tri) {
    const dsf::CollTriangle& t = d.triangles[tri];
    TriVerts v;
    v.a = vec3(d.vertices + 3 * t.v[0]);
    v.b = vec3(d.vertices + 3 * t.v[1]);
    v.c = vec3(d.vertices + 3 * t.v[2]);
    v.degenerate = false;
    return v;
}

inline void finishTri(TriVerts* v) {
    Vec3 n = cross(v->b - v->a, v->c - v->a);
    float l = length(n);
    v->degenerate = !(l > 1e-12f);
    v->n = v->degenerate ? Vec3(0, 1, 0) : n * (1.0f / l);
}

// Whether the segment pq lies beyond one edge of the triangle, looking down on it, by more than `reach`: then all of the
// triangle is farther than that from the segment. Needs the normal; a seventh of the price of the exact distance.
inline bool besideTri(const Vec3& p, const Vec3& q, const TriVerts& v, float reach) {
    const Vec3* const c[4] = {&v.a, &v.b, &v.c, &v.a};
    for (int k = 0; k < 3; k++) {
        const Vec3 edge = *c[k + 1] - *c[k], out = cross(edge, v.n);  // as long as the edge
        const float dp = dot(out, p - *c[k]), dq = dot(out, q - *c[k]), least = dp < dq ? dp : dq;
        if (least > 0 && least * least > reach * reach * dot(edge, edge)) return true;
    }
    return false;
}
inline bool boxOverlap(const TriVerts& v, const Vec3& lo, const Vec3& hi) {
    float x0 = v.a.x < v.b.x ? (v.a.x < v.c.x ? v.a.x : v.c.x) : (v.b.x < v.c.x ? v.b.x : v.c.x);
    float x1 = v.a.x > v.b.x ? (v.a.x > v.c.x ? v.a.x : v.c.x) : (v.b.x > v.c.x ? v.b.x : v.c.x);
    if (x0 > hi.x || x1 < lo.x) return false;
    float z0 = v.a.z < v.b.z ? (v.a.z < v.c.z ? v.a.z : v.c.z) : (v.b.z < v.c.z ? v.b.z : v.c.z);
    float z1 = v.a.z > v.b.z ? (v.a.z > v.c.z ? v.a.z : v.c.z) : (v.b.z > v.c.z ? v.b.z : v.c.z);
    if (z0 > hi.z || z1 < lo.z) return false;
    float y0 = v.a.y < v.b.y ? (v.a.y < v.c.y ? v.a.y : v.c.y) : (v.b.y < v.c.y ? v.b.y : v.c.y);
    float y1 = v.a.y > v.b.y ? (v.a.y > v.c.y ? v.a.y : v.c.y) : (v.b.y > v.c.y ? v.b.y : v.c.y);
    return !(y0 > hi.y || y1 < lo.y);
}

constexpr float kLargeSweep = 1.0f;

// Squared gap between the triangle's box and the box lo..hi (0 when they overlap).
inline float boxGapSq(const TriVerts& v, const Vec3& lo, const Vec3& hi) {
    const Vec3 a = vmin(v.a, vmin(v.b, v.c)) - hi, b = lo - vmax(v.a, vmax(v.b, v.c));
    const float x = std::fmax(0.0f, std::fmax(a.x, b.x)), y = std::fmax(0.0f, std::fmax(a.y, b.y)),
                z = std::fmax(0.0f, std::fmax(a.z, b.z));
    return x * x + y * y + z * z;
}

// Keeps the `max` smallest records according to `less` (insertion into a sorted bounded array).
template <typename T, typename Less>
void insertBounded(T* out, uint32_t* n, uint32_t max, const T& x, Less less) {
    if (max == 0) return;
    if (*n == max && !less(x, out[max - 1])) return;
    uint32_t i = *n < max ? (*n)++ : max - 1;
    while (i > 0 && less(x, out[i - 1])) {
        out[i] = out[i - 1];
        i--;
    }
    out[i] = x;
}

}  // namespace

const char* collisionBroadPhaseString(CollisionBroadPhase b) {
    switch (b) {
        case CollisionBroadPhase::Auto: return "auto";
        case CollisionBroadPhase::FileGrid: return "file grid";
        case CollisionBroadPhase::Grid: return "grid";
        case CollisionBroadPhase::Bvh: return "bvh";
    }
    return "?";
}

namespace {
constexpr uint32_t kOrderCap = 1024;  // computePenetration candidates sorted per batch
}

bool CollisionQuery::init(const CollisionWorld* world) { return init(world, CollisionQueryConfig()); }

bool CollisionQuery::init(const CollisionWorld* world, const CollisionQueryConfig& cfg) {
    shutdown();
    error_ = "";
    if (!world || !world->valid()) {
        error_ = "no collision world";
        return false;
    }
    const CollisionData& d = *world->data();
    CollisionBroadPhase want = cfg.broad_phase;
    if (want == CollisionBroadPhase::Auto) want = cfg.bvh ? CollisionBroadPhase::Bvh : CollisionBroadPhase::FileGrid;
    if (want == CollisionBroadPhase::Bvh) {
        if (!cfg.bvh || cfg.bvh->triangle_count != d.triangle_count || !cfg.bvh->nodes) {
            error_ = "no BVH for this collision (collision.bvh missing or built for other data: re-run the converter)";
            return false;
        }
        bvh_ = cfg.bvh;
    } else if (want == CollisionBroadPhase::Grid) {
        float cell = cfg.grid_cell;
        if (!(cell >= 0.25f && cell <= 64.0f)) {
            error_ = "grid_cell out of range (0.25 .. 64 m)";
            return false;
        }
        // Grid over the triangles' XZ bounds (same rule as the converter: every cell a triangle touches).
        float mnx = 1e30f, mnz = 1e30f, mxx = -1e30f, mxz = -1e30f;
        for (uint32_t i = 0; i < d.vertex_count; i++) {
            mnx = std::fmin(mnx, d.vertices[3 * i]);
            mxx = std::fmax(mxx, d.vertices[3 * i]);
            mnz = std::fmin(mnz, d.vertices[3 * i + 2]);
            mxz = std::fmax(mxz, d.vertices[3 * i + 2]);
        }
        uint32_t nx = uint32_t((mxx - mnx) / cell) + 1, nz = uint32_t((mxz - mnz) / cell) + 1;
        uint64_t cells = uint64_t(nx) * nz;
        if (cells > 4000000) {
            error_ = "grid too fine for this map";
            return false;
        }
        auto range = [&](uint32_t t, uint32_t* x0, uint32_t* z0, uint32_t* x1, uint32_t* z1) {
            const dsf::CollTriangle& tr = d.triangles[t];
            float lx = 1e30f, hx = -1e30f, lz = 1e30f, hz = -1e30f;
            for (int k = 0; k < 3; k++) {
                const float* v = d.vertices + 3 * tr.v[k];
                lx = std::fmin(lx, v[0]);
                hx = std::fmax(hx, v[0]);
                lz = std::fmin(lz, v[2]);
                hz = std::fmax(hz, v[2]);
            }
            *x0 = uint32_t((lx - mnx) / cell);
            *x1 = uint32_t((hx - mnx) / cell);
            *z0 = uint32_t((lz - mnz) / cell);
            *z1 = uint32_t((hz - mnz) / cell);
            if (*x1 >= nx) *x1 = nx - 1;
            if (*z1 >= nz) *z1 = nz - 1;
        };
        uint64_t refs = 0;
        for (uint32_t t = 0; t < d.triangle_count; t++) {
            uint32_t x0, z0, x1, z1;
            range(t, &x0, &z0, &x1, &z1);
            refs += uint64_t(x1 - x0 + 1) * (z1 - z0 + 1);
        }
        owned_grid_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (cells + 1 + refs)));
        if (!owned_grid_) {
            error_ = "out of memory (grid)";
            return false;
        }
        uint32_t* off = owned_grid_;
        uint32_t* idx = owned_grid_ + cells + 1;
        memset(off, 0, sizeof(uint32_t) * (cells + 1));
        for (uint32_t t = 0; t < d.triangle_count; t++) {
            uint32_t x0, z0, x1, z1;
            range(t, &x0, &z0, &x1, &z1);
            for (uint32_t z = z0; z <= z1; z++)
                for (uint32_t x = x0; x <= x1; x++) off[z * nx + x + 1]++;
        }
        for (uint64_t c = 0; c < cells; c++) off[c + 1] += off[c];
        for (uint32_t t = 0; t < d.triangle_count; t++) {  // fill using offsets as cursors, then restore
            uint32_t x0, z0, x1, z1;
            range(t, &x0, &z0, &x1, &z1);
            for (uint32_t z = z0; z <= z1; z++)
                for (uint32_t x = x0; x <= x1; x++) idx[off[z * nx + x]++] = t;
        }
        for (uint64_t c = cells; c > 0; c--) off[c] = off[c - 1];
        off[0] = 0;
        grid_.ox = mnx;
        grid_.oz = mnz;
        grid_.cell = cell;
        grid_.nx = nx;
        grid_.nz = nz;
        grid_.offsets = off;
        grid_.indices = idx;
        grid_.refs = uint32_t(refs);
    } else {
        if (!d.grid_offsets || !d.grid_indices) {
            error_ = "the file's grid was dropped";
            return false;
        }
        want = CollisionBroadPhase::FileGrid;
        grid_.ox = d.info->grid_origin[0];
        grid_.oz = d.info->grid_origin[1];
        grid_.cell = d.info->grid_cell;
        grid_.nx = d.info->grid_nx;
        grid_.nz = d.info->grid_nz;
        grid_.offsets = d.grid_offsets;
        grid_.indices = d.grid_indices;
        grid_.refs = d.grid_index_count;
    }
    // Grid cells share triangles: the stamps de-duplicate them. Every triangle sits in exactly one BVH
    // leaf, so the BVH needs none.
    if (!bvh_) stamps_ = static_cast<uint32_t*>(calloc(d.triangle_count + 1, sizeof(uint32_t)));
    order_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * kOrderCap));
    if ((!bvh_ && !stamps_) || !order_) {
        shutdown();
        error_ = "out of memory";
        return false;
    }
    broad_ = want;
    world_ = world;
    stamp_ = 0;
    return true;
}

void CollisionQuery::shutdown() {
    free(stamps_);
    free(owned_grid_);
    free(order_);
    stamps_ = nullptr;
    owned_grid_ = nullptr;
    order_ = nullptr;
    bvh_ = nullptr;
    for (const CollisionWindow*& w : windows_) w = nullptr;
    grid_ = Grid();
    world_ = nullptr;
}

uint32_t CollisionQuery::indexBytes() const {
    if (broad_ == CollisionBroadPhase::Bvh && bvh_) return bvh_->size;
    return (grid_.nx * grid_.nz + 1 + grid_.refs) * uint32_t(sizeof(uint32_t));
}

uint32_t CollisionQuery::ownedBytes() const {
    if (!world_) return 0;
    uint32_t b = kOrderCap * 4;
    if (stamps_) b += (world_->data()->triangle_count + 1) * 4;
    if (owned_grid_) b += (grid_.nx * grid_.nz + 1 + grid_.refs) * 4;
    return b;
}

void CollisionQuery::nextStamp() const {
    if (++stamp_ == 0 && stamps_) {
        memset(stamps_, 0, (world_->data()->triangle_count + 1) * sizeof(uint32_t));
        stamp_ = 1;
    }
}

void CollisionQuery::newStamp() const {
    nextStamp();
    stats_ = CollisionQueryStats();
}

inline DS_HOT_INLINE bool CollisionQuery::accept(uint32_t tri, const CollisionFilter& f) const {
    const dsf::CollTriangle& t = world_->data()->triangles[tri];
    bool walkable = (t.flags & 1) != 0;
    if ((f.walkable_only && !walkable) || (f.non_walkable_only && walkable)) return false;
    if (f.ignore_part >= 0 && t.part == uint32_t(f.ignore_part)) return false;
    if (t.part < world_->data()->part_count) {
        const uint32_t part_flags = world_->data()->parts[t.part].flags;
        if ((part_flags & f.skip_part_flags) || ((part_flags & dsf::kCollPartZoneOnly) && !f.include_zone_only))
            return false;
    }
    if (f.material_mask && !((f.material_mask[t.material >> 5] >> (t.material & 31)) & 1)) return false;
    if (f.accept && !f.accept(tri, f.user)) return false;
    return true;
}

void CollisionQuery::surfaceOf(uint32_t tri, SurfaceId* s) const {
    const dsf::CollTriangle& t = world_->data()->triangles[tri];
    s->triangle = tri;
    s->part = t.part;
    s->material = t.material;
    s->flags = t.flags;
}

// --- broad phase: grid -------------------------------------------------------------------------

// fn(tri) once for every triangle listed in the grid cells overlapping the XZ box.
template <typename F>
void CollisionQuery::gridBox(float min_x, float min_z, float max_x, float max_z, F&& fn) const {
    const Grid& g = grid_;
    float inv = 1.0f / g.cell;
    float fx0 = std::floor((min_x - g.ox) * inv), fz0 = std::floor((min_z - g.oz) * inv);
    float fx1 = std::floor((max_x - g.ox) * inv), fz1 = std::floor((max_z - g.oz) * inv);
    float nx = float(g.nx), nz = float(g.nz);
    if (!(fx1 >= 0 && fz1 >= 0 && fx0 < nx && fz0 < nz)) return;  // also rejects NaN
    int x0 = fx0 < 0 ? 0 : int(fx0), z0 = fz0 < 0 ? 0 : int(fz0);
    int x1 = fx1 >= nx ? int(g.nx) - 1 : int(fx1), z1 = fz1 >= nz ? int(g.nz) - 1 : int(fz1);
    for (int gz = z0; gz <= z1; gz++)
        for (int gx = x0; gx <= x1; gx++) {
            uint32_t cell = uint32_t(gz) * g.nx + uint32_t(gx);
            stats_.cells++;
            for (uint32_t k = g.offsets[cell]; k < g.offsets[cell + 1]; k++) {
                uint32_t tri = g.indices[k];
                if (stamps_[tri] == stamp_) continue;
                stamps_[tri] = stamp_;
                stats_.triangles++;
                fn(tri);
            }
        }
}

// A shape (XZ bounds lo..hi, inflated) moved by `delta`, in steps no longer than a cell so long
// motions touch only the cells along the path; stops once a step starts beyond *limit.
template <typename F>
void CollisionQuery::gridSweep(const Vec3& lo, const Vec3& hi, const Vec3& delta, float inflate, const float* limit,
                               F&& fn) const {
    const Grid& g = grid_;
    const float cell = g.cell;
    // Clip the motion to the part where the moving box can overlap the grid (long rays and sweeps).
    float ta = 0.0f, tb = 1.0f;
    const float gmin[2] = {g.ox, g.oz};
    const float gmax[2] = {g.ox + cell * float(g.nx), g.oz + cell * float(g.nz)};
    const float bmin[2] = {lo.x - inflate, lo.z - inflate}, bmax[2] = {hi.x + inflate, hi.z + inflate};
    const float dv[2] = {delta.x, delta.z};
    for (int k = 0; k < 2; k++) {
        if (dv[k] > 0) {
            ta = std::fmax(ta, (gmin[k] - bmax[k]) / dv[k]);
            tb = std::fmin(tb, (gmax[k] - bmin[k]) / dv[k]);
        } else if (dv[k] < 0) {
            ta = std::fmax(ta, (gmax[k] - bmin[k]) / dv[k]);
            tb = std::fmin(tb, (gmin[k] - bmax[k]) / dv[k]);
        } else if (bmax[k] < gmin[k] || bmin[k] > gmax[k]) {
            return;
        }
    }
    if (!(ta <= tb)) return;
    float len = std::sqrt(delta.x * delta.x + delta.z * delta.z) * (tb - ta);
    uint32_t steps = uint32_t(len / cell) + 1;
    if (steps > kMaxSweepSteps) steps = kMaxSweepSteps;
    for (uint32_t i = 0; i < steps; i++) {
        float t0 = ta + (tb - ta) * float(i) / float(steps), t1 = ta + (tb - ta) * float(i + 1) / float(steps);
        if (limit && t0 > *limit) return;  // triangles first seen here cannot be hit before t0
        float ax = delta.x * t0, bx = delta.x * t1, az = delta.z * t0, bz = delta.z * t1;
        float min_x = lo.x + (ax < bx ? ax : bx) - inflate, max_x = hi.x + (ax > bx ? ax : bx) + inflate;
        float min_z = lo.z + (az < bz ? az : bz) - inflate, max_z = hi.z + (az > bz ? az : bz) + inflate;
        gridBox(min_x, min_z, max_x, max_z, fn);
    }
}

// Exact 2D DDA over the cells the segment o .. o + delta crosses in XZ (t in [0, 1]).
template <typename F>
void CollisionQuery::gridRay(const Vec3& o, const Vec3& delta, const float* limit, F&& fn) const {
    const CollisionData& d = *world_->data();
    (void)d;
    const Grid& g = grid_;
    const float cell = g.cell;
    const int nx = int(g.nx), nz = int(g.nz);
    float ta = 0, tb = 1;
    const float g0[2] = {g.ox, g.oz};
    const float g1[2] = {g0[0] + cell * float(nx), g0[1] + cell * float(nz)};
    const float oo[2] = {o.x, o.z}, uu[2] = {delta.x, delta.z};
    for (int k = 0; k < 2; k++) {
        if (std::fabs(uu[k]) < 1e-12f) {
            if (oo[k] < g0[k] || oo[k] >= g1[k]) return;
            continue;
        }
        float t0 = (g0[k] - oo[k]) / uu[k], t1 = (g1[k] - oo[k]) / uu[k];
        if (t0 > t1) {
            float t = t0;
            t0 = t1;
            t1 = t;
        }
        ta = std::fmax(ta, t0);
        tb = std::fmin(tb, t1);
    }
    if (!(ta <= tb)) return;
    float sx = o.x + delta.x * ta, sz = o.z + delta.z * ta;
    int gx = int(std::floor((sx - g0[0]) / cell)), gz = int(std::floor((sz - g0[1]) / cell));
    gx = gx < 0 ? 0 : (gx >= nx ? nx - 1 : gx);
    gz = gz < 0 ? 0 : (gz >= nz ? nz - 1 : gz);
    const int step_x = delta.x > 0 ? 1 : -1, step_z = delta.z > 0 ? 1 : -1;
    const float dtx = std::fabs(delta.x) > 1e-12f ? cell / std::fabs(delta.x) : 1e30f;
    const float dtz = std::fabs(delta.z) > 1e-12f ? cell / std::fabs(delta.z) : 1e30f;
    float next_x = std::fabs(delta.x) > 1e-12f ? (g0[0] + cell * float(gx + (delta.x > 0 ? 1 : 0)) - o.x) / delta.x : 1e30f;
    float next_z = std::fabs(delta.z) > 1e-12f ? (g0[1] + cell * float(gz + (delta.z > 0 ? 1 : 0)) - o.z) / delta.z : 1e30f;
    float t_cell = ta;
    for (int guard = 0; guard < nx + nz + 2; guard++) {
        if (limit && t_cell > *limit) return;  // later cells cannot hold a closer hit
        uint32_t c = uint32_t(gz) * g.nx + uint32_t(gx);
        stats_.cells++;
        for (uint32_t k = g.offsets[c]; k < g.offsets[c + 1]; k++) {
            uint32_t tri = g.indices[k];
            if (stamps_[tri] == stamp_) continue;
            stamps_[tri] = stamp_;
            stats_.triangles++;
            fn(tri);
        }
        if (next_x < next_z) {
            if (next_x > tb) return;
            t_cell = next_x;
            next_x += dtx;
            gx += step_x;
        } else {
            if (next_z > tb) return;
            t_cell = next_z;
            next_z += dtz;
            gz += step_z;
        }
        if (gx < 0 || gz < 0 || gx >= nx || gz >= nz) return;
    }
}

// --- broad phase: BVH --------------------------------------------------------------------------

inline const dsf::BvhNode* CollisionQuery::nodesFor(const Vec3& lo, const Vec3& hi) const {
    for (const CollisionWindow* w : windows_)
        if (w && w->covers(lo, hi)) return w->nodes();
    return bvh_->nodes;
}

// Every triangle of the leaves whose (conservative) bounds overlap the 3D box. Each triangle sits in
// exactly one leaf, so no de-duplication is needed. The box is quantised once; node tests are
// integer compares.
template <typename F>
void CollisionQuery::bvhBox(const Vec3& lo, const Vec3& hi, F&& fn) const {
    const CollisionBvh& b = *bvh_;
    const dsf::BvhHeader& h = *b.header;
    const float l[3] = {lo.x, lo.y, lo.z}, u[3] = {hi.x, hi.y, hi.z};
    int32_t qlo[3], qhi[3];
    for (int k = 0; k < 3; k++) {
        float a = std::floor((l[k] - h.origin[k]) / h.step[k]), c = std::ceil((u[k] - h.origin[k]) / h.step[k]);
        if (!(c >= 0.0f) || !(a <= 65535.0f)) return;  // outside the map (also NaN)
        qlo[k] = a < 0 ? 0 : int32_t(a);
        qhi[k] = c > 65535 ? 65535 : int32_t(c);
    }
    const dsf::BvhNode* nodes = nodesFor(lo, hi);
    uint32_t stack[64];
    uint32_t sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const dsf::BvhNode& n = nodes[stack[--sp]];
        stats_.cells++;
        if (n.mn[0] > qhi[0] || n.mx[0] < qlo[0] || n.mn[2] > qhi[2] || n.mx[2] < qlo[2] || n.mn[1] > qhi[1] ||
            n.mx[1] < qlo[1])
            continue;
        if (n.data & dsf::kBvhLeafBit) {
            uint32_t first = n.data & 0xFFFFFF, end = first + ((n.data >> 24) & 0x7F);
            for (uint32_t i = first; i < end; i++) {
                stats_.triangles++;
                fn(b.triangles[i]);
            }
        } else if (sp + 2 <= 64) {
            stack[sp++] = n.data;                                  // right
            stack[sp++] = uint32_t(&n - nodes) + 1;                // left first
        }
    }
}

// A box (lo..hi grown by `inflate`) moving by delta over t in [0, 1]: leaves whose bounds it can
// touch before *limit, nearer child first. A node is entered at the first t where the moving box
// overlaps it (slab test of the box centre against the node grown by the box half size). Works in
// quantised units: axes without motion are integer interval tests, moving ones one multiply-add.
template <typename F>
void CollisionQuery::bvhSweep(const Vec3& lo, const Vec3& hi, const Vec3& delta, float inflate, const float* limit,
                              F&& fn) const {
    const CollisionBvh& b = *bvh_;
    const dsf::BvhHeader& h = *b.header;
    // Everything the box can touch on its way, a millimetre more than the entry tests below ask for.
    const float w = inflate + 1e-3f;
    const Vec3 wide(w, w, w);
    const dsf::BvhNode* nodes = nodesFor(vmin(lo, lo + delta) - wide, vmax(hi, hi + delta) + wide);
    // + 0.1 mm: a hit exactly on a node face must not be pruned by rounding in the entry time
    const float m = inflate + 1e-4f;
    const float c[3] = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const float e[3] = {(hi.x - lo.x) * 0.5f + m, (hi.y - lo.y) * 0.5f + m, (hi.z - lo.z) * 0.5f + m};
    const float d[3] = {delta.x, delta.y, delta.z};
    float near_off[3], far_off[3], inv[3];
    int32_t slo[3] = {0, 0, 0}, shi[3] = {0, 0, 0};
    bool moving[3], back[3] = {};  // back: moves down this axis, so it enters a node through its upper bound
    for (int k = 0; k < 3; k++) {
        const float is = 1.0f / h.step[k];
        const float cq = (c[k] - h.origin[k]) * is, eq = e[k] * is;
        moving[k] = std::fabs(d[k]) > 1e-12f;
        if (moving[k]) {
            inv[k] = 1.0f / (d[k] * is);
            back[k] = inv[k] < 0.0f;
            near_off[k] = back[k] ? eq - cq : -eq - cq;  // entry/exit: (bound + off) * inv
            far_off[k] = back[k] ? -eq - cq : eq - cq;
        } else {
            const float a = std::floor(cq - eq), z = std::ceil(cq + eq);
            if (!(z >= 0.0f) || !(a <= 65535.0f)) return;  // never inside the map on this axis (also NaN)
            slo[k] = a < 0 ? 0 : int32_t(a);
            shi[k] = z > 65535.0f ? 65535 : int32_t(z);
            inv[k] = near_off[k] = far_off[k] = 0.0f;
        }
    }
    auto enter = [&](const dsf::BvhNode& n, float* te) {
        float t0 = 0.0f, t1 = limit ? *limit : 1.0f;
        for (int k = 0; k < 3; k++) {
            if (!moving[k]) {
                if (n.mn[k] > shi[k] || n.mx[k] < slo[k]) return false;
                continue;
            }
            const float a = (float(back[k] ? n.mx[k] : n.mn[k]) + near_off[k]) * inv[k],
                        z = (float(back[k] ? n.mn[k] : n.mx[k]) + far_off[k]) * inv[k];
            if (a > t0) t0 = a;
            if (z < t1) t1 = z;
            if (t0 > t1) return false;
        }
        *te = t0;
        return true;
    };
    struct Item {
        uint32_t node;
        float t;
    };
    Item stack[64];
    uint32_t sp = 0;
    float te;
    if (!enter(nodes[0], &te)) return;
    stack[sp++] = Item{0, te};
    while (sp) {
        Item it = stack[--sp];
        if (limit && it.t > *limit) continue;
        const dsf::BvhNode& n = nodes[it.node];
        stats_.cells++;
        if (n.data & dsf::kBvhLeafBit) {
            uint32_t first = n.data & 0xFFFFFF, end = first + ((n.data >> 24) & 0x7F);
            for (uint32_t i = first; i < end; i++) {
                stats_.triangles++;
                fn(b.triangles[i]);
            }
            continue;
        }
        uint32_t left = it.node + 1, right = n.data;
        float tl, tr;
        bool hl = enter(nodes[left], &tl), hr = enter(nodes[right], &tr);
        if (sp + 2 > 64) continue;
        if (hl && hr) {  // push the farther one first so the nearer one is processed next
            if (tl <= tr) {
                stack[sp++] = Item{right, tr};
                stack[sp++] = Item{left, tl};
            } else {
                stack[sp++] = Item{left, tl};
                stack[sp++] = Item{right, tr};
            }
        } else if (hl) {
            stack[sp++] = Item{left, tl};
        } else if (hr) {
            stack[sp++] = Item{right, tr};
        }
    }
}

// --- dispatch ----------------------------------------------------------------------------------

template <typename F>
void CollisionQuery::visitBox(const Vec3& lo, const Vec3& hi, F&& fn) const {
    const uint32_t turned = world_->turnedCount();
    for (uint32_t pass = 0; pass <= turned; pass++) {  // then each turned part, where it was loaded
        Vec3 l = lo, h = hi;
        if (pass) {
            if (!world_->turned(pass - 1).loadedBox(&l, &h)) continue;
            if (!bvh_) nextStamp();
        }
        const auto own = [&](uint32_t tri) DS_HOT_INLINE {
            if (!turned || world_->turnedSlot(world_->data()->triangles[tri].part) == int(pass) - 1) fn(tri);
        };
        if (bvh_) bvhBox(l, h, own);
        else gridBox(l.x, l.z, h.x, h.z, own);
    }
}

template <typename F>
void CollisionQuery::visitSweep(const Vec3& lo, const Vec3& hi, const Vec3& delta, float inflate, const float* limit,
                                F&& fn) const {
    const uint32_t turned = world_->turnedCount();
    for (uint32_t pass = 0; pass <= turned; pass++) {  // then each turned part, where it was loaded
        Vec3 l = lo, h = hi, way = delta;
        if (pass) {
            const auto& t = world_->turned(pass - 1);
            const Vec3 wide(inflate, inflate, inflate);
            Vec3 a = vmin(lo, lo + delta) - wide, b = vmax(hi, hi + delta) + wide;
            if (!t.loadedBox(&a, &b)) continue;
            // The moving box itself, whether or not it is at the part yet.
            CollisionWorld::Turned open = t;
            open.radius = open.high = 1e9f; open.low = -1e9f;
            open.loadedBox(&l, &h);
            way = t.loadedWay(delta);
            if (!bvh_) nextStamp();
        }
        const auto own = [&](uint32_t tri) DS_HOT_INLINE {
            if (!turned || world_->turnedSlot(world_->data()->triangles[tri].part) == int(pass) - 1) fn(tri);
        };
        if (bvh_) bvhSweep(l, h, way, inflate, limit, own);
        else if (inflate == 0.0f && l.x == h.x && l.y == h.y && l.z == h.z) gridRay(l, way, limit, own);
        else gridSweep(l, h, way, inflate, limit, own);
    }
}

// --- rays ---------------------------------------------------------------------------------------

namespace {

// Möller-Trumbore; t in [0, max_t] along unit `dir`.
inline bool rayTri(const Vec3& o, const Vec3& dir, float max_t, const TriVerts& v, bool backfaces, float* t) {
    Vec3 e1 = v.b - v.a, e2 = v.c - v.a;
    Vec3 p = cross(dir, e2);
    float det = dot(e1, p);
    if (det > -1e-12f && det < 1e-12f) return false;  // parallel (or degenerate)
    if (!backfaces && dot(dir, v.n) > 0) return false;
    float inv = 1.0f / det;
    Vec3 s = o - v.a;
    float u = dot(s, p) * inv;
    if (u < 0.0f || u > 1.0f) return false;
    Vec3 q = cross(s, e1);
    float w = dot(dir, q) * inv;
    if (w < 0.0f || u + w > 1.0f) return false;
    float tt = dot(e2, q) * inv;
    if (tt < 0.0f || tt > max_t) return false;
    *t = tt;
    return true;
}

}  // namespace

bool CollisionQuery::raycast(const Vec3& origin, const Vec3& dir, float max_distance, const CollisionFilter& filter,
                             CollisionHit* hit) const {
    if (!world_ || !isFinite(origin) || !isFinite(dir) || !isFinite(max_distance) || max_distance < 0) return false;
    float l = length(dir);
    if (!(l > 1e-12f)) return false;
    Vec3 u = dir * (1.0f / l);
    newStamp();
    const CollisionData& d = *world_->data();
    float best_t = max_distance;
    uint32_t best_tri = 0xFFFFFFFFu;
    TriVerts best_v{};
    float limit = 1.0f;  // best_t / max_distance: the BVH/grid skip what starts beyond it
    // Only the ray up to the best hit so far matters; + 0.1 mm so a triangle at exactly that
    // distance is not lost to rounding of `end` (ties go to the lower index in any visiting order).
    Vec3 lo, hi;
    auto reach = [&] {
        const Vec3 end = origin + u * best_t, eps(1e-4f, 1e-4f, 1e-4f);
        lo = vmin(origin, end) - eps;
        hi = vmax(origin, end) + eps;
    };
    reach();
    auto exact = [&](uint32_t tri, TriVerts& v) DS_COLD_CALL {
        finishTri(&v);
        stats_.exact++;
        float t;
        if (v.degenerate || !rayTri(origin, u, best_t, v, filter.backfaces, &t)) return;
        if (t < best_t || (t == best_t && tri < best_tri)) {
            best_t = t;
            best_tri = tri;
            best_v = v;
            limit = max_distance > 0 ? best_t / max_distance : 0.0f;
            reach();
        }
    };
    visitSweep(origin, origin, u * max_distance, 0.0f, &limit, [&](uint32_t tri) DS_HOT_INLINE {
        TriVerts v = loadTri(d, tri);
        if (!boxOverlap(v, lo, hi) || !accept(tri, filter)) return;
        exact(tri, v);
    });
    if (best_tri == 0xFFFFFFFFu) return false;
    if (hit) {
        hit->distance = best_t;
        hit->fraction = max_distance > 0 ? best_t / max_distance : 0.0f;
        hit->point = origin + u * best_t;
        hit->normal = dot(best_v.n, u) > 0 ? -best_v.n : best_v.n;
        hit->start_penetrating = false;
        hit->penetration = 0;
        surfaceOf(best_tri, &hit->surface);
    }
    return true;
}

// Any triangle that a ray from `from` along the unit vector u meets within `distance`; `to` is its end, `way` leads there.
bool CollisionQuery::anyHit(const Vec3& from, const Vec3& to, const Vec3& u, const Vec3& way, float distance,
                            const CollisionFilter& filter, uint32_t* by) const {
    const Vec3 eps(1e-4f, 1e-4f, 1e-4f);
    const Vec3 lo = vmin(from, to) - eps, hi = vmax(from, to) + eps;
    newStamp();
    const CollisionData& d = *world_->data();
    auto exact = [&](TriVerts& v) DS_COLD_CALL {
        finishTri(&v);
        stats_.exact++;
        float t;
        return !v.degenerate && rayTri(from, u, distance, v, filter.backfaces, &t);
    };
    auto stands = [&](uint32_t tri) DS_HOT_INLINE {
        if (!accept(tri, filter)) return false;
        TriVerts v = loadTri(d, tri);
        return boxOverlap(v, lo, hi) && exact(v);
    };
    if (by && *by < d.triangle_count && stands(*by)) return true;
    float limit = 1.0f;
    bool found = false;
    visitSweep(from, from, way, 0.0f, &limit, [&](uint32_t tri) DS_HOT_INLINE {
        if (found || !stands(tri)) return;
        found = true;
        limit = -1.0f;  // nothing starts before that: the broad phase is done
        if (by) *by = tri;
    });
    return found;
}

bool CollisionQuery::blocked(const Vec3& from, const Vec3& to, const CollisionFilter& filter, uint32_t* by) const {
    const Vec3 way = to - from;
    const float distance = length(way);
    if (!world_ || !isFinite(from) || !isFinite(to) || !(distance > 1e-6f)) return false;
    return anyHit(from, to, way * (1.0f / distance), way, distance, filter, by);
}

bool CollisionQuery::rayBlocked(const Vec3& origin, const Vec3& dir, float max_distance, const CollisionFilter& filter,
                                uint32_t* by) const {
    if (!world_ || !isFinite(origin) || !isFinite(dir) || !isFinite(max_distance) || max_distance < 0) return false;
    float l = length(dir);
    if (!(l > 1e-12f)) return false;
    const Vec3 u = dir * (1.0f / l), way = u * max_distance;
    return anyHit(origin, origin + way, u, way, max_distance, filter, by);
}

uint32_t CollisionQuery::raycastAll(const Vec3& origin, const Vec3& dir, float max_distance,
                                    const CollisionFilter& filter, CollisionHit* out, uint32_t max,
                                    uint32_t* total) const {
    if (total) *total = 0;
    if (!world_ || !isFinite(origin) || !isFinite(dir) || !isFinite(max_distance) || max_distance < 0) return 0;
    float l = length(dir);
    if (!(l > 1e-12f)) return 0;
    Vec3 u = dir * (1.0f / l);
    newStamp();
    const CollisionData& d = *world_->data();
    uint32_t n = 0, found = 0;
    auto less = [](const CollisionHit& x, const CollisionHit& y) {
        return x.distance < y.distance || (x.distance == y.distance && x.surface.triangle < y.surface.triangle);
    };
    const Vec3 ray_end = origin + u * max_distance;
    const Vec3 ray_lo = vmin(origin, ray_end), ray_hi = vmax(origin, ray_end);
    auto exact = [&](uint32_t tri, TriVerts& v) DS_COLD_CALL {
        finishTri(&v);
        stats_.exact++;
        float t;
        if (v.degenerate || !rayTri(origin, u, max_distance, v, filter.backfaces, &t)) return;
        CollisionHit h;
        h.distance = t;
        h.fraction = max_distance > 0 ? t / max_distance : 0.0f;
        h.point = origin + u * t;
        h.normal = dot(v.n, u) > 0 ? -v.n : v.n;
        surfaceOf(tri, &h.surface);
        found++;
        insertBounded(out, &n, max, h, less);
    };
    visitSweep(origin, origin, u * max_distance, 0.0f, nullptr, [&](uint32_t tri) DS_HOT_INLINE {
        if (!accept(tri, filter)) return;
        TriVerts v = loadTri(d, tri);
        if (!boxOverlap(v, ray_lo, ray_hi)) return;
        exact(tri, v);
    });
    if (total) *total = found;
    return n;
}

// --- ground -------------------------------------------------------------------------------------

bool CollisionQuery::groundQuery(const Vec3& position, float max_up, float max_down, float radius, GroundHit* out) const {
    CollisionFilter f;
    f.walkable_only = true;
    return groundQuery(position, max_up, max_down, radius, f, out);
}

bool CollisionQuery::groundQuery(const Vec3& position, float max_up, float max_down, float radius,
                                 const CollisionFilter& filter, GroundHit* out) const {
    if (!isFinite(max_up) || !isFinite(max_down) || !isFinite(radius) || max_up < 0 || max_down < 0 || radius < 0)
        return false;
    Vec3 top = position + Vec3(0, max_up, 0);
    CollisionHit h;
    bool ok;
    if (radius > 0) {
        // The sphere's lowest point starts at `top` and may travel down to position.y - max_down.
        // A sphere may touch a ledge above its lowest point. That contact must
        // not become ground above the caller's maximum step. Filter BEFORE nearest
        // contact selection, so a valid lower floor remains discoverable.
        struct GroundAdmission {const CollisionFilter* source;float low,high;} admission{&filter,position.y-max_down,top.y};
        auto ground_filter=filter;ground_filter.user=&admission;
        ground_filter.accept=[](uint32_t triangle,void* user){const auto& a=*static_cast<GroundAdmission*>(user);return !a.source->accept || a.source->accept(triangle,a.source->user);};
        ground_filter.accept_sweep_contact=[](const Vec3& point,const Vec3& normal,const Vec3& face,void* user){
            const auto& a=*static_cast<GroundAdmission*>(user);
            return point.y>=a.low && point.y<=a.high && (!a.source->accept_sweep_contact || a.source->accept_sweep_contact(point,normal,face,a.source->user));
        };
        ok = sweepSphere(top + Vec3(0, radius, 0), radius, Vec3(0, -(max_up + max_down), 0), ground_filter, &h);
    } else {
        ok = raycast(top, Vec3(0, -1, 0), max_up + max_down, filter, &h);
    }
    if (!ok) return false;
    if (out) {
        out->point = h.point;
        out->normal = h.normal;
        out->height = h.point.y;
        out->distance = position.y - h.point.y;
        float ny = h.normal.y < -1 ? -1 : (h.normal.y > 1 ? 1 : h.normal.y);
        out->slope_deg = std::acos(ny) * 57.29578f;
        out->surface = h.surface;
    }
    return true;
}

// --- overlaps -----------------------------------------------------------------------------------

uint32_t CollisionQuery::overlapSphere(const Vec3& center, float radius, const CollisionFilter& filter,
                                       OverlapContact* out, uint32_t max, uint32_t* total) const {
    return overlapCapsule(center, center, radius, filter, out, max, total);
}

uint32_t CollisionQuery::overlapCapsule(const Vec3& a, const Vec3& b, float radius, const CollisionFilter& filter,
                                        OverlapContact* out, uint32_t max, uint32_t* total) const {
    if (total) *total = 0;
    if (!world_ || !isFinite(a) || !isFinite(b) || !isFinite(radius) || !(radius > 0)) return 0;
    newStamp();
    const CollisionData& d = *world_->data();
    Vec3 lo = vmin(a, b), hi = vmax(a, b);
    uint32_t n = 0, found = 0;
    auto less = [](const OverlapContact& x, const OverlapContact& y) { return x.surface.triangle < y.surface.triangle; };
    const Vec3 rr(radius, radius, radius);
    auto exact = [&](uint32_t tri, TriVerts& v) DS_COLD_CALL {
        finishTri(&v);
        if (v.degenerate) return;
        // both ends at least `radius` on the same side of the plane: no closer to the triangle
        float pa = dot(a - v.a, v.n), pb = dot(b - v.a, v.n);
        if ((pa >= radius && pb >= radius) || (pa <= -radius && pb <= -radius)) return;
        stats_.exact++;
        Vec3 on_seg, on_tri;
        float d2 = geom::closestSegTri(a, b, v.a, v.b, v.c, &on_seg, &on_tri);
        if (d2 >= radius * radius) return;
        float dist = std::sqrt(d2);
        OverlapContact c;
        c.point = on_tri;
        if (dist > 1e-6f) {
            c.normal = (on_seg - on_tri) * (1.0f / dist);
        } else {  // segment touches the triangle: separate along the face normal, towards the shape's centre
            c.normal = dot((a + b) * 0.5f - v.a, v.n) >= 0 ? v.n : -v.n;
        }
        c.depth = radius - dist;
        if (dist <= 1e-6f) {  // push the whole segment out of the plane
            float sa = dot(a - v.a, c.normal), sb = dot(b - v.a, c.normal);
            float m = sa < sb ? sa : sb;
            c.depth = radius - (m < 0 ? m : 0);
        }
        surfaceOf(tri, &c.surface);
        found++;
        insertBounded(out, &n, max, c, less);
    };
    const Vec3 blo = lo - rr, bhi = hi + rr;
    visitBox(blo, bhi, [&](uint32_t tri) DS_HOT_INLINE {
        if (!accept(tri, filter)) return;
        TriVerts v = loadTri(d, tri);
        if (!boxOverlap(v, blo, bhi)) return;  // grid cells are 2D and coarse
        exact(tri, v);
    });
    if (total) *total = found;
    return n;
}

bool CollisionQuery::anyOverlapCapsule(const Vec3& a, const Vec3& b, float radius, const CollisionFilter& filter) const {
    uint32_t total = 0;
    overlapCapsule(a, b, radius, filter, nullptr, 0, &total);
    return total > 0;
}

uint32_t CollisionQuery::computePenetration(const Vec3& a, const Vec3& b, float radius, const CollisionFilter& filter,
                                            Vec3* offset, int iterations) const {
    Vec3 off(0, 0, 0);
    uint32_t first = 0;
    if (offset) *offset = off;
    if (!world_ || !isFinite(a) || !isFinite(b) || !isFinite(radius) || !(radius > 0)) return 0;
    const CollisionData& d = *world_->data();
    newStamp();
    const Vec3 rr(radius, radius, radius);
    for (int it = 0; it < iterations; it++) {
        Vec3 pa = a + off, pb = b + off;
        const Vec3 lo = vmin(pa, pb) - rr, hi = vmax(pa, pb) + rr;
        uint32_t contacts = 0;
        // Sequential resolution in triangle order (deterministic, the same for every broad phase);
        // each push uses the updated offset. Candidates are sorted in batches of kOrderCap.
        for (uint32_t from = 0, more = 1; more;) {
            if (it || from) nextStamp();
            uint32_t nc = 0, seen = 0;
            visitBox(lo, hi, [&](uint32_t tri) DS_HOT_INLINE {
                if (tri < from || !boxOverlap(loadTri(d, tri), lo, hi)) return;  // most end here, before the filter
                if (!accept(tri, filter)) return;
                seen++;
                insertBounded(order_, &nc, kOrderCap, tri, [](uint32_t x, uint32_t y) { return x < y; });
            });
            more = seen > nc;
            if (nc) from = order_[nc - 1] + 1;
            for (uint32_t k = 0; k < nc; k++) {
                uint32_t tri = order_[k];
                TriVerts v = loadTri(d, tri);
                finishTri(&v);
                if (v.degenerate) continue;
                Vec3 sa = a + off, sb = b + off, on_seg, on_tri;
                float ps = dot(sa - v.a, v.n), pe = dot(sb - v.a, v.n);
                if ((ps >= radius && pe >= radius) || (ps <= -radius && pe <= -radius)) continue;
                if (besideTri(sa, sb, v, radius + 1e-3f)) continue;  // a millimetre is far more than rounding
                stats_.exact++;
                float d2 = geom::closestSegTri(sa, sb, v.a, v.b, v.c, &on_seg, &on_tri);
                if (d2 >= radius * radius) continue;
                float dist = std::sqrt(d2);
                Vec3 nrm;
                float push;
                if (dist > 1e-6f) {
                    nrm = (on_seg - on_tri) * (1.0f / dist);
                    push = radius - dist;
                } else {
                    nrm = dot((sa + sb) * 0.5f - v.a, v.n) >= 0 ? v.n : -v.n;
                    float pa2 = dot(sa - v.a, nrm), pb2 = dot(sb - v.a, nrm);
                    float m = pa2 < pb2 ? pa2 : pb2;
                    push = radius - (m < 0 ? m : 0);
            }
            off += nrm * (push + kContactSkin);
            contacts++;
            }
        }
        if (it == 0) first = contacts;
        if (!contacts) break;
    }
    if (offset) *offset = off;
    return first;
}

// --- sweeps -------------------------------------------------------------------------------------

bool CollisionQuery::sweepSphere(const Vec3& center, float radius, const Vec3& delta, const CollisionFilter& filter,
                                 CollisionHit* hit) const {
    return sweepCapsule(center, center, radius, delta, filter, hit);
}

bool CollisionQuery::sweepCapsule(const Vec3& a, const Vec3& b, float radius, const Vec3& delta,
                                  const CollisionFilter& filter, CollisionHit* hit) const {
    if (!world_ || !isFinite(a) || !isFinite(b) || !isFinite(delta) || !isFinite(radius) || !(radius > 0)) return false;
    newStamp();
    const CollisionData& d = *world_->data();
    const float len = length(delta);
    const bool moving = len > 1e-9f;
    Vec3 lo = vmin(a, b), hi = vmax(a, b);
    const Vec3 rr(radius + kContactSkin, radius + kContactSkin, radius + kContactSkin);
    const Vec3 sweep_lo = vmin(lo, lo + delta) - rr, sweep_hi = vmax(hi, hi + delta) + rr;
    const Vec3 path_lo = vmin(lo, lo + delta), path_hi = vmax(hi, hi + delta);
    const float reach2 = rr.x * rr.x * 1.001f;  // rounding of the gap must not lose a contact
    geom::SweepContact best;
    uint32_t best_tri = 0xFFFFFFFFu;
    bool best_start = false;
    float best_pen = 0;
    float start_rank = 0;  // among start overlaps: deepest first
    float limit = 1.0f;    // the broad phase skips what can only be reached after the best hit so far
    auto consider = [&](float t, uint32_t tri, const Vec3& point, const Vec3& normal, const Vec3& face_normal, bool start, float pen) {
        if (filter.accept_sweep_contact && !filter.accept_sweep_contact(point, normal, face_normal, filter.user)) return;
        bool better;
        if (start != best_start && best_tri != 0xFFFFFFFFu) better = start;  // start overlaps (t = 0) win
        else if (start) better = best_tri == 0xFFFFFFFFu || pen > start_rank || (pen == start_rank && tri < best_tri);
        else better = best_tri == 0xFFFFFFFFu || t < best.t || (t == best.t && tri < best_tri);
        if (!better) return;
        best.t = t;
        best.point = point;
        best.normal = normal;
        best_tri = tri;
        best_start = start;
        best_pen = pen;
        start_rank = pen;
        limit = t;
    };
    auto exact = [&](uint32_t tri, TriVerts& v) DS_COLD_CALL {
        finishTri(&v);
        if (v.degenerate) return;
        float pa = dot(a - v.a, v.n), pb = dot(b - v.a, v.n), dn = dot(delta, v.n);
        float pmin = (pa < pb ? pa : pb) + (dn < 0 ? dn : 0), pmax = (pa > pb ? pa : pb) + (dn > 0 ? dn : 0);
        if (pmin > radius + kContactSkin || pmax < -radius - kContactSkin) return;
        if (!filter.backfaces && pa < 0 && pb < 0 && dn <= 0) return;  // behind and not coming forward
        stats_.exact++;
        // start: already touching? (not if both ends are farther than that from the plane, same side)
        const float lim = radius + kContactSkin;
        Vec3 on_seg, on_tri;
        float d2 = (pa >= lim && pb >= lim) || (pa <= -lim && pb <= -lim)
                       ? lim * lim
                       : geom::closestSegTri(a, b, v.a, v.b, v.c, &on_seg, &on_tri);
        if (d2 < lim * lim) {
            float dist = std::sqrt(d2);
            Vec3 nrm;
            if (dist > 1e-6f) {
                nrm = (on_seg - on_tri) * (1.0f / dist);
                // Face contact: use the exact face normal (the point difference carries float noise
                // of ~1e-6 relative to the coordinates, which would turn sliding into "moving in").
                float al = dot(nrm, v.n);
                if (al > 0.9999f) nrm = v.n;
                else if (al < -0.9999f) nrm = -v.n;
            } else {
                nrm = dot((a + b) * 0.5f - v.a, v.n) >= 0 ? v.n : -v.n;
            }
            // Blocks only motion into the surface; resting or leaving contact is ignored (convexity:
            // if the distance does not shrink at t = 0 it never does during a straight motion).
            bool deep = dist < radius - kContactSkin;
            if (moving ? dot(delta, nrm) < -1e-5f * len : deep)
                consider(0.0f, tri, on_tri, nrm, v.n, deep, deep ? radius - dist : 0.0f);
            return;
        }
        if (!moving || best_start) return;  // a start overlap beats any later contact
        // Bounded by the best time so far, kept inclusive (the next float up) so an equal time still
        // reaches `consider`, which orders ties by triangle index: the same result as an unbounded test.
        geom::SweepContact c;
        if (best_tri != 0xFFFFFFFFu) c.t = std::nextafter(best.t, 2.0f);
        const float bound = c.t;
        geom::sweepCapsuleTriangle(a, b, radius, delta, v.a, v.b, v.c, v.n, filter.backfaces, &c);
        if (c.t < bound && c.t <= 1.0f) consider(c.t, tri, c.point, c.normal, v.n, false, 0.0f);
    };
    visitSweep(lo, hi, delta, radius + kContactSkin, &limit, [&](uint32_t tri) DS_HOT_INLINE {
        if (!accept(tri, filter)) return;
        TriVerts v = loadTri(d, tri);
        // cheap reject: swept box (grid cells are 2D and coarse); the plane and exact tests follow
        if (!boxOverlap(v, sweep_lo, sweep_hi)) return;
        // A large body: the corners of that box are out of its reach (the triangle's box is farther than the radius).
        if (radius > kLargeSweep && boxGapSq(v, path_lo, path_hi) > reach2) return;
        exact(tri, v);
    });
    if (best_tri == 0xFFFFFFFFu) return false;
    if (hit) {
        hit->fraction = best.t;
        hit->distance = best.t * len;
        hit->point = best.point;
        hit->normal = best.normal;
        hit->start_penetrating = best_start;
        hit->penetration = best_pen;
        surfaceOf(best_tri, &hit->surface);
    }
    return true;
}

}  // namespace ds
