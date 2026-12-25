// Public geometric queries against the static map collision (original HKX triangles indexed by the
// uniform XZ grid of collision.dsc). No character controller: no gravity, steps or movement states,
// only exact, deterministic answers that a gameplay module can build on.
//
// One CollisionQuery holds the per-query scratch (triangle de-duplication stamps), so use one per
// thread; any number can share the same CollisionWorld. Queries never allocate.
//
// Conventions: runtime space (metres, Y up). Normals are unit length and point from the surface
// towards the query shape. Results are deterministic: ties are broken by triangle index.
#pragma once

#include <cstdint>

#include "../math3d.h"

namespace dsf {
struct BvhNode;
}

namespace ds {

class CollisionWorld;
class CollisionWindow;
struct CollisionBvh;

// Broad phase (which triangles reach the exact tests). Results are identical for all of them.
enum class CollisionBroadPhase : uint8_t {
    Auto,      // the BVH if one is given, else the grid of collision.dsc
    FileGrid,  // the uniform XZ grid stored in collision.dsc (4 m on converted maps)
    Grid,      // a uniform XZ grid of `grid_cell` built at init from the triangles
    Bvh,       // the bounding volume hierarchy of collision.bvh (3D, no de-duplication needed)
};
const char* collisionBroadPhaseString(CollisionBroadPhase b);

struct CollisionQueryConfig {
    CollisionBroadPhase broad_phase = CollisionBroadPhase::Auto;
    const CollisionBvh* bvh = nullptr;  // loaded collision.bvh; must outlive the query
    float grid_cell = 2.0f;             // for Grid
};

struct CollisionFilter {
    bool walkable_only = false;      // only triangles flagged walkable (normal.y >= cos 50 deg)
    bool non_walkable_only = false;  // only walls, ceilings, steep slopes
    bool backfaces = true;           // rays and sweeps also hit triangles from behind
    int32_t ignore_part = -1;        // collision part index to skip, -1 = none
    uint32_t skip_part_flags = 0;    // triangles of parts carrying any of these dsf::kCollPart* flags are skipped
    bool include_zone_only = false;  // parts flagged kCollPartZoneOnly (GroupSwitch planes) are skipped unless set
    const uint32_t* material_mask = nullptr;  // optional 256-bit set: hit only materials whose bit is set
    bool (*accept)(uint32_t triangle, void* user) = nullptr;  // optional final say per triangle
    void* user = nullptr;
    // Optional sweep-only contact admission, before earliest/deepest contact selection. A caller
    // that ignores grazing contacts must filter here: ignoring only the winning hit can hide a
    // second, blocking surface. Ray, overlap and ground queries are unchanged.
    bool (*accept_sweep_contact)(const Vec3& point, const Vec3& normal,
                                 const Vec3& face_normal, void* user) = nullptr;
};

// Identifies the surface that was hit.
struct SurfaceId {
    uint32_t triangle = 0;
    uint16_t part = 0;      // index of the original MSB collision part
    uint8_t material = 0;   // original HKX material (surface / footstep type)
    uint8_t flags = 0;      // bit 0: walkable
};

struct CollisionHit {
    Vec3 point;                       // contact point on the surface
    Vec3 normal;                      // surface normal at the contact, towards the query shape
    float distance = 0;               // along the ray / sweep direction, metres
    float fraction = 0;               // distance / requested length (0..1)
    SurfaceId surface;
    bool start_penetrating = false;   // sweep: the shape already overlapped this surface at the start
    float penetration = 0;            // overlap depth at the start (start_penetrating only)
};

struct OverlapContact {
    Vec3 point;          // closest point on the triangle
    Vec3 normal;         // direction that separates the shape from the triangle
    float depth = 0;     // how far the shape must move along `normal` to stop touching
    SurfaceId surface;
};

struct GroundHit {
    Vec3 point;           // contact point on the ground
    Vec3 normal;
    float height = 0;     // ground height (point.y for rays; height of the contact for spheres)
    float distance = 0;   // vertical distance from the query position down to the ground (< 0: above it)
    float slope_deg = 0;  // angle between normal and +Y
    SurfaceId surface;
};

struct CollisionQueryStats {
    uint32_t cells = 0;       // grid cells (grid) or BVH nodes (BVH) visited by the last query
    uint32_t triangles = 0;   // candidate triangles (after de-duplication)
    uint32_t exact = 0;       // triangles that reached the exact test
};

class CollisionQuery {
public:
    CollisionQuery() = default;
    ~CollisionQuery() { shutdown(); }
    CollisionQuery(const CollisionQuery&) = delete;
    CollisionQuery& operator=(const CollisionQuery&) = delete;

    bool init(const CollisionWorld* world);  // the world (and its data) must outlive this object
    // False if the requested broad phase is unavailable (e.g. Bvh without a BVH); lastError() says why.
    bool init(const CollisionWorld* world, const CollisionQueryConfig& cfg);
    void shutdown();
    bool valid() const { return world_ != nullptr; }
    const CollisionWorld* world() const { return world_; }
    CollisionBroadPhase broadPhase() const { return broad_; }
    uint32_t indexBytes() const;     // memory of the broad phase used (file sections or built arrays)
    uint32_t ownedBytes() const;     // memory this object allocated (stamps, built grid, scratch)
    const char* lastError() const { return error_; }
    // A window over the tree (collision_window.h): from now on a question that stays inside its box, whoever asks it,
    // walks the few nodes there, with the same result. The caller keeps and moves it; null: none. The grids use none.
    static constexpr uint32_t kWindows = 2;
    void setWindow(uint32_t slot, const CollisionWindow* window) {
        if (slot < kWindows) windows_[slot] = window;
    }

    // Nearest hit of origin + dir * t, 0 <= t <= max_distance. `dir` need not be normalised.
    bool raycast(const Vec3& origin, const Vec3& dir, float max_distance, const CollisionFilter& filter,
                 CollisionHit* hit) const;
    // Does any triangle stand between the two points? Stops at the first one it finds, so it costs less than
    // raycast(). `by` (optional): that triangle; given back with the next question, it is asked first.
    bool blocked(const Vec3& from, const Vec3& to, const CollisionFilter& filter, uint32_t* by = nullptr) const;
    // The answer of raycast() without the hit: what blocked() saves, for a caller that has the ray.
    bool rayBlocked(const Vec3& origin, const Vec3& dir, float max_distance, const CollisionFilter& filter,
                    uint32_t* by = nullptr) const;
    // Every hit along the ray (one per triangle), sorted by distance then triangle; returns the count
    // written (at most `max`). `total` (optional) receives the number of hits found.
    uint32_t raycastAll(const Vec3& origin, const Vec3& dir, float max_distance, const CollisionFilter& filter,
                        CollisionHit* out, uint32_t max, uint32_t* total = nullptr) const;

    // Ground below `position`: probes from position.y + max_up down to position.y - max_down.
    // radius > 0 probes with a sphere of that radius (bridges cracks and gaps narrower than it).
    // Default filter: walkable triangles only.
    bool groundQuery(const Vec3& position, float max_up, float max_down, float radius, GroundHit* out) const;
    bool groundQuery(const Vec3& position, float max_up, float max_down, float radius, const CollisionFilter& filter,
                     GroundHit* out) const;

    // Triangles closer than `radius` to the shape, sorted by triangle index. Returns the count
    // written; `total` (optional) receives the number found.
    uint32_t overlapSphere(const Vec3& center, float radius, const CollisionFilter& filter, OverlapContact* out,
                           uint32_t max, uint32_t* total = nullptr) const;
    // Capsule = segment a..b inflated by radius (a == b is a sphere).
    uint32_t overlapCapsule(const Vec3& a, const Vec3& b, float radius, const CollisionFilter& filter,
                            OverlapContact* out, uint32_t max, uint32_t* total = nullptr) const;
    bool anyOverlapCapsule(const Vec3& a, const Vec3& b, float radius, const CollisionFilter& filter) const;

    // Moves the shape by `delta` and reports the first contact (exact time of impact).
    // A surface the shape already overlaps at the start is reported with start_penetrating, distance
    // 0 and normal = separation direction, but only if the motion goes into it; motion that leaves
    // or slides along such a surface is not blocked by it (resting contact, sliding along walls).
    bool sweepSphere(const Vec3& center, float radius, const Vec3& delta, const CollisionFilter& filter,
                     CollisionHit* hit) const;
    bool sweepCapsule(const Vec3& a, const Vec3& b, float radius, const Vec3& delta, const CollisionFilter& filter,
                      CollisionHit* hit) const;

    // Translation that separates the capsule from every overlapping triangle (iterative, up to
    // `iterations` passes). Returns the number of contacts found in the first pass; `offset` gets the
    // total push (zero if nothing overlaps). Does not move anything.
    uint32_t computePenetration(const Vec3& a, const Vec3& b, float radius, const CollisionFilter& filter,
                                Vec3* offset, int iterations = 4) const;

    const CollisionQueryStats& lastStats() const { return stats_; }

private:
    struct Grid {  // CSR grid over XZ
        float ox = 0, oz = 0, cell = 4;
        uint32_t nx = 0, nz = 0;
        const uint32_t* offsets = nullptr;
        const uint32_t* indices = nullptr;
        uint32_t refs = 0;
    };
    // Visitors: fn(tri) for every candidate. `limit` (optional, same unit as the motion parameter
    // t in [0, 1]) prunes work that can only start after it; callers lower it as they find hits.
    template <typename F>
    void visitBox(const Vec3& lo, const Vec3& hi, F&& fn) const;
    template <typename F>
    void visitSweep(const Vec3& lo, const Vec3& hi, const Vec3& delta, float inflate, const float* limit, F&& fn) const;
    template <typename F>
    void gridBox(float min_x, float min_z, float max_x, float max_z, F&& fn) const;
    template <typename F>
    void gridSweep(const Vec3& lo, const Vec3& hi, const Vec3& delta, float inflate, const float* limit, F&& fn) const;
    template <typename F>
    void gridRay(const Vec3& o, const Vec3& delta, const float* limit, F&& fn) const;
    template <typename F>
    void bvhBox(const Vec3& lo, const Vec3& hi, F&& fn) const;
    template <typename F>
    void bvhSweep(const Vec3& lo, const Vec3& hi, const Vec3& delta, float inflate, const float* limit, F&& fn) const;
    bool anyHit(const Vec3& from, const Vec3& to, const Vec3& u, const Vec3& way, float distance,
                const CollisionFilter& filter, uint32_t* by) const;
    void newStamp() const;   // next stamp + cleared stats (one per query)
    void nextStamp() const;  // next stamp only (another pass of the same query)
    bool accept(uint32_t tri, const CollisionFilter& f) const;
    void surfaceOf(uint32_t tri, SurfaceId* s) const;
    const dsf::BvhNode* nodesFor(const Vec3& lo, const Vec3& hi) const;  // the tree's, or a window's that covers lo..hi

    const CollisionWorld* world_ = nullptr;
    CollisionBroadPhase broad_ = CollisionBroadPhase::FileGrid;
    Grid grid_;
    uint32_t* owned_grid_ = nullptr;   // offsets + indices of a built grid
    const CollisionBvh* bvh_ = nullptr;
    const CollisionWindow* windows_[kWindows] = {};
    const char* error_ = "";
    mutable uint32_t* stamps_ = nullptr;
    mutable uint32_t stamp_ = 0;
    mutable uint32_t* order_ = nullptr;  // computePenetration: candidates in triangle order
    mutable CollisionQueryStats stats_;
};

}  // namespace ds
