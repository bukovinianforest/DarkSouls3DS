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
    // From now on raycast and resolveSphere search this tree of the same data in place of the file's XZ grid, which may
    // then be dropped (dropCollisionGrid). Among triangles hit at the same distance the lowest index wins. `bvh` must
    // outlive the world. False: it belongs to other data.
    bool useBvh(const CollisionBvh* bvh);
    void shutdown();
    bool valid() const { return data_ != nullptr; }

    // Nearest hit along origin + dir * t, 0 <= t <= max_t. `dir` must be normalised. Parts for which the
    // optional `skip` returns true are passed through.
    bool raycast(const Vec3& origin, const Vec3& dir, float max_t, RayHit* hit,
                 bool (*skip)(const dsf::CollPart& part) = nullptr) const;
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
    // Removes a part for good (a broken prop): its own vertices move 100 km below the map, with no
    // backup, so no later query can reach it and setPartEnabled(part, true) returns false. Never
    // allocates (one scan over the triangles if preparePartRemoval was not called). Refused (false)
    // if the part shares vertices with another part or is a bound vertical part. Removing a removed
    // part succeeds. The grid cells and BVH leaf bounds keep listing the part's triangles; their
    // exact tests see the moved vertices, so nothing is found. The loaded data stays modified after
    // shutdown(): reload the collision to get the part back. Not thread-safe against queries.
    bool removePart(uint32_t part);
    bool partRemoved(uint32_t part) const { return removed_ && data_ && part < data_->part_count && removed_[part]; }
    // Load-time check that removePart(part) will succeed; builds the vertex ownership table once
    // (may allocate/fail). Does not change query results.
    bool preparePartRemoval(uint32_t part);
    // Validate exclusive vertex ownership and reserve the next disable's backup at load time.
    // May allocate/fail. Does not change query results. A successful reservation is consumed
    // by setPartEnabled(false) and returned by setPartEnabled(true), so later switches of the part
    // never allocate (once any part is prepared, every re-enabled part keeps its backup this way).
    // removePart and shutdown release the buffers, before borrowed data dies.
    bool preparePartDisable(uint32_t part);
    // One vertically animated object. The caller provides a BVH covering its full travel.
    // The XZ grids stay valid. Vertices always move from their original positions.
    // Check the original part's vertices against the leaf bounds of a parsed collision BVH.
    // parseCollisionBvh already validates all ancestor bounds. Call before the part moves.
    bool coversVerticalTravel(const CollisionBvh& bvh,uint32_t part,float low,float high) const;
    // Up to kMaxVerticalParts parts move independently. bindVerticalPart: true if already bound; false if
    // all slots are taken or the part lacks kCollPartDoor. setVerticalOffset: false for an unbound part.
    static constexpr uint32_t kMaxVerticalParts = 32;
    bool bindVerticalPart(uint32_t part);
    bool setVerticalOffset(uint32_t part, float y);
    float verticalOffset(uint32_t part) const;  // 0 for an unbound part
    // A bound part that also turns, as one piece, about the upright axis through (x, z): every vertex goes from its
    // loaded place v to (x, z) + R * (v - (x, z)) with R = [cosine sine; -sine cosine], and up by y. The grids and the
    // BVH go on listing it where it was loaded, and CollisionQuery looks for it there; raycast, raycastDown and
    // resolveSphere of this class do not see it away from that place. Cost: one pass over its vertices. setVerticalOffset
    // turns it back. False: unbound, or kMaxTurned others are turned.
    static constexpr uint32_t kMaxTurned = 4;
    struct Turned {
        uint32_t part = 0;
        float x = 0, z = 0, sine = 0, cosine = 1, y = 0;
        float radius = 0, low = 0, high = 0;  // about the axis, and its heights now
        // The box of the loaded place that holds everything the part has in the box lo..hi now. False: nothing.
        bool loadedBox(Vec3* lo, Vec3* hi) const;
        Vec3 loadedWay(const Vec3& d) const { return Vec3(cosine * d.x - sine * d.z, d.y, sine * d.x + cosine * d.z); }
    };
    bool setPartTurn(uint32_t part, float x, float z, float sine, float cosine, float y);
    uint32_t turnedCount() const { return turned_count_; }
    const Turned& turned(uint32_t i) const { return turned_[i]; }
    int turnedSlot(uint32_t part) const {  // index of turned(), -1: it is not turned
        for (uint32_t i = 0; i < turned_count_; ++i)
            if (turned_[i].part == part) return int(i);
        return -1;
    }

private:
    bool cellRange(float min_x, float min_z, float max_x, float max_z, int* x0, int* z0, int* x1, int* z1) const;
    bool testTriangle(uint32_t tri, const Vec3& o, const Vec3& d, float max_t, RayHit* best) const;
    bool raycastBvh(const Vec3& o, const Vec3& d, float max_t, RayHit* hit, bool (*skip)(const dsf::CollPart& part)) const;
    bool pushOut(uint32_t tri, float radius, Vec3* center, Vec3* best_ground) const;
    Vec3 vertex(uint32_t i) const { return vec3(data_->vertices + 3 * i); }

    bool partVertexRange(uint32_t part, uint32_t* first, uint32_t* last);
    bool removalRange(uint32_t part, uint32_t* first, uint32_t* last);

    const CollisionData* data_ = nullptr;
    const CollisionBvh* bvh_ = nullptr;   // useBvh
    int verticalSlot(uint32_t part) const;  // -1 if the part is not bound
    uint32_t vertical_parts_[kMaxVerticalParts] = {};  // [0, vertical_count_)
    float vertical_offsets_[kMaxVerticalParts] = {};
    uint32_t vertical_count_ = 0;
    Turned turned_[kMaxTurned];
    uint32_t turned_count_ = 0;
    // Switched-off parts: original vertices of the part's range (nullptr while enabled).
    float** disabled_ = nullptr;
    float** prepared_ = nullptr;  // unused backups; never interpreted as disabled geometry
    uint32_t* range_first_ = nullptr;  // per part, vertex index range (computed on first use)
    uint32_t* range_last_ = nullptr;
    uint8_t* removed_ = nullptr;       // per part: removePart was applied (allocated by init)
    uint16_t* owner_ = nullptr;        // per vertex: the only part using it, or kUnowned / kShared
    // Per-query de-duplication: triangles listed in several grid cells are tested once.
    mutable uint32_t* stamps_ = nullptr;
    mutable uint32_t stamp_ = 0;
    mutable uint32_t tested_ = 0;
};

}  // namespace ds
