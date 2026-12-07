// Queries against the static map collision (original HKX triangles, uniform XZ grid).
#pragma once

#include <cstdint>

#include "../assets/scene_file.h"
#include "../math3d.h"

namespace ds {

struct RayHit {
    float t = 0;            // distance along the ray
    Vec3 point;
    Vec3 normal;            // unit, facing the ray origin
    uint32_t triangle = 0;
    uint16_t part = 0;
    uint8_t material = 0;
};

class CollisionWorld {
public:
    // No destructor on purpose: shutdown() restores switched-off parts into the borrowed data, so it
    // must run while that data is alive (MapSession teardown order). Copying would double-free.
    CollisionWorld() = default;
    CollisionWorld(const CollisionWorld&) = delete;
    CollisionWorld& operator=(const CollisionWorld&) = delete;

    bool init(const CollisionData* data);   // data must outlive the world
    void shutdown();
    bool valid() const { return data_ != nullptr; }

    // Nearest hit along origin + dir * t, 0 <= t <= max_t. `dir` must be normalised.
    bool raycast(const Vec3& origin, const Vec3& dir, float max_t, RayHit* hit) const;
    // Convenience: straight down from `origin`.
    bool raycastDown(const Vec3& origin, float max_t, RayHit* hit) const;
    // Pushes a sphere out of all triangles it penetrates. Returns the number of contacts resolved.
    // `ground_normal` receives the most upward-facing contact normal (y = -1 if none).
    int resolveSphere(Vec3* center, float radius, int iterations, Vec3* ground_normal) const;

    const CollisionData* data() const { return data_; }
    uint32_t lastTrianglesTested() const { return tested_; }

    // Parts: the MSB collision parts, then MSB objects (converter --object-collision; flags
    // dsf::kCollPartObject, doors and gates also dsf::kCollPartDoor).
    uint32_t partCount() const { return data_ ? data_->part_count : 0; }
    uint32_t partFlags(uint32_t part) const;
    // Switches a part off (or back on) for every query on this collision data: CollisionWorld,
    // CollisionQuery with any broad phase, and code that walks the triangles itself. The part's own
    // vertices are moved 100 km below the map and restored bit for bit, so the loaded data changes
    // in place; refused (false) if the part shares vertices with another part (object parts written
    // by the converter never do). Load collision.bvh before switching parts off (its validation
    // checks vertex positions). Not thread-safe against concurrent queries.
    bool setPartEnabled(uint32_t part, bool enabled);
    bool partEnabled(uint32_t part) const;
    // Validate exclusive vertex ownership and reserve the next disable's backup at load time.
    // May allocate/fail. Does not change query results. A successful reservation is consumed
    // by setPartEnabled(false); setPartEnabled(true) keeps its existing restore/free behavior.
    // The collision owner releases unused reservations at shutdown, before borrowed data dies.
    bool preparePartDisable(uint32_t part);
    // One vertically animated object. The caller provides a BVH covering its full travel.
    // The XZ grids stay valid. Vertices always move from their original positions.
    // Check the original part's vertices against the leaf bounds of a parsed collision BVH.
    // parseCollisionBvh already validates all ancestor bounds. Call before the part moves.
    bool coversVerticalTravel(const CollisionBvh& bvh,uint32_t part,float low,float high) const;
    bool bindVerticalPart(uint32_t part);
    bool setVerticalOffset(uint32_t part, float y);

private:
    bool cellRange(float min_x, float min_z, float max_x, float max_z, int* x0, int* z0, int* x1, int* z1) const;
    bool testTriangle(uint32_t tri, const Vec3& o, const Vec3& d, float max_t, RayHit* best) const;
    Vec3 vertex(uint32_t i) const { return vec3(data_->vertices + 3 * i); }

    bool partVertexRange(uint32_t part, uint32_t* first, uint32_t* last);

    const CollisionData* data_ = nullptr;
    uint32_t vertical_part_ = UINT32_MAX;
    float vertical_offset_ = 0;
    // Switched-off parts: original vertices of the part's range (nullptr while enabled).
    float** disabled_ = nullptr;
    float** prepared_ = nullptr;  // unused backups; never interpreted as disabled geometry
    uint32_t* range_first_ = nullptr;  // per part, vertex index range (computed on first use)
    uint32_t* range_last_ = nullptr;
    uint16_t* owner_ = nullptr;        // per vertex: the only part using it, or kUnowned / kShared
    // Per-query de-duplication: triangles listed in several grid cells are tested once.
    mutable uint32_t* stamps_ = nullptr;
    mutable uint32_t stamp_ = 0;
    mutable uint32_t tested_ = 0;
};

}  // namespace ds
