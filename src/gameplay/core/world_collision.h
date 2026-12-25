#pragma once

#include <cstdint>
#include "engine/math3d.h"

namespace ds {
class CollisionWorld;
class CollisionQuery;
class CollisionWindow;
}

namespace ds::gameplay {

struct SurfaceHit {
    float distance = 0;
    Vec3 point, normal;
    int part = -1;
};

// Gameplay's entire static collision contract. No GPU or asset ownership crosses this boundary.
class WorldCollision {
public:
    virtual ~WorldCollision() = default;
    virtual bool valid() const = 0;
    virtual bool raycast(const Vec3& origin, const Vec3& direction, float distance, SurfaceHit* hit) const = 0;
    virtual int resolveCapsule(Vec3* feet, float radius, float height) const = 0;
    // raycast() for those who only want to know whether anything stands in the way. `by`: the caller's memory of what
    // did the last time (any value at first); it may be asked first.
    virtual bool blocked(const Vec3& origin, const Vec3& direction, float distance, uint32_t* by) const {
        (void)by;
        SurfaceHit hit;
        return raycast(origin, direction, distance, &hit);
    }
    bool ground(const Vec3& origin, float distance, SurfaceHit* hit) const {
        return raycast(origin, Vec3(0, -1, 0), distance, hit);
    }
    // Highest walkable support under a sphere footprint. Implementations may use an exact sphere
    // sweep or a bounded set of vertical probes; default keeps third-party test adapters compatible.
    virtual bool groundSupport(const Vec3& origin, float distance, float radius, SurfaceHit* hit) const {
        (void)radius;
        return ground(origin, distance, hit);
    }
    // The caller's next questions lie between lo and hi: an implementation may get ready for them. No answer depends on it.
    virtual void prepare(const Vec3& lo, const Vec3& hi) const { (void)lo; (void)hi; }
};

// Adapter over the engine's original HKX triangles and spatial grid. It owns only query stamps.
class StaticWorldCollision final : public WorldCollision {
public:
    ~StaticWorldCollision() override;
    StaticWorldCollision() = default;
    StaticWorldCollision(const StaticWorldCollision&) = delete;
    StaticWorldCollision& operator=(const StaticWorldCollision&) = delete;
    bool bind(const CollisionWorld* world, const CollisionQuery* filtered_query = nullptr);
    // Optional source layer filter. The public query supplies filtered rays in legacy mode;
    // capsule resolution retains the legacy grid loop. No additional query allocation.
    bool setTriangleFilter(bool (*accept)(uint32_t, void*), void* user);
    bool valid() const override;
    bool raycast(const Vec3& origin, const Vec3& direction, float distance, SurfaceHit* hit) const override;
    int resolveCapsule(Vec3* feet, float radius, float height) const override;
    bool groundSupport(const Vec3& origin, float distance, float radius, SurfaceHit* hit) const override;
    void setRubbleFootprintSupport(bool enabled) { rubble_support_ = enabled; }
    void setClock(uint64_t (*clock)()) { clock_ = clock; }
    void resetTiming() { query_ticks_ = 0; }
    uint64_t queryTicks() const { return query_ticks_; }

private:
    const CollisionWorld* world_ = nullptr;
    const CollisionQuery* filtered_query_ = nullptr;
    bool (*accept_)(uint32_t, void*) = nullptr;
    void* filter_user_ = nullptr;
    uint32_t* stamps_ = nullptr;
    mutable uint32_t stamp_ = 0;
    uint64_t (*clock_)() = nullptr;
    mutable uint64_t query_ticks_ = 0;
    bool rubble_support_ = false;
    bool has_zone_only_ = false;  // some part is kCollPartZoneOnly: rays go through filtered_query_, capsules skip it
};

// Adapter over the engine's public Collision API (ds::CollisionQuery: exact queries through its broad
// phase, the BVH when collision.bvh is loaded, object collision and switched-off doors included).
// Same contract as StaticWorldCollision; resolveCapsule pushes out of every overlapped triangle in
// up to 4 passes (CollisionQuery::computePenetration) and returns the contacts of the first pass.
// The query must outlive the adapter and is used from one thread.
class EngineWorldCollision final : public WorldCollision {
public:
    bool bind(const CollisionQuery* query);
    bool setTriangleFilter(bool (*accept)(uint32_t, void*), void* user);
    bool valid() const override;
    bool raycast(const Vec3& origin, const Vec3& direction, float distance, SurfaceHit* hit) const override;
    bool blocked(const Vec3& origin, const Vec3& direction, float distance, uint32_t* by) const override;
    int resolveCapsule(Vec3* feet, float radius, float height) const override;
    bool groundSupport(const Vec3& origin, float distance, float radius, SurfaceHit* hit) const override;
    void setRubbleFootprintSupport(bool enabled) { rubble_support_ = enabled; }
    // The window prepare() moves, with that margin (CollisionWindow::keep); the caller gives it to the query as well.
    void setWindow(CollisionWindow* window, float margin) { window_ = window; window_margin_ = margin; }
    void prepare(const Vec3& lo, const Vec3& hi) const override;
    // Triangles of parts with any of these dsf::kCollPart* flags are invisible to this adapter
    // (the follow camera passes kCollPartNoCamera). Default 0: every part.
    void setSkipPartFlags(uint32_t flags) { skip_part_flags_ = flags; }
    void setClock(uint64_t (*clock)()) { clock_ = clock; }
    void resetTiming() { query_ticks_ = 0; }
    uint64_t queryTicks() const { return query_ticks_; }

private:
    const CollisionQuery* query_ = nullptr;
    CollisionWindow* window_ = nullptr;
    float window_margin_ = 0;
    uint32_t skip_part_flags_ = 0;
    bool (*accept_)(uint32_t, void*) = nullptr;
    void* filter_user_ = nullptr;
    uint64_t (*clock_)() = nullptr;
    mutable uint64_t query_ticks_ = 0;
    bool rubble_support_ = false;
};

}  // namespace ds::gameplay
