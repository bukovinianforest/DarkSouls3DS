// Public navigation API over the original NVM navmeshes stored in collision.dsc (format unchanged).
// NavMesh: polygons (triangles), flags, links and spatial queries; NavQuery (nav_query.h): A* and
// path building. No AI: callers decide where to go, this only answers how.
//
// Built at init without changing the file: per-poly links from the NVM adjacency, plus "stitched"
// links between boundary edges of different navmesh parts that lie on top of each other (DS1 joins
// parts through MCG gates, which are not imported; on Undead Asylum the 20 parts share 23 such
// edge pairs, which join them into one component). Connected components are computed over all links.
#pragma once

#include <cstdint>

#include "../math3d.h"

namespace ds {

struct CollisionData;

// Original NVM triangle flags (soulstruct NavmeshFlag bit values).
enum : uint16_t {
    kNavFlagDisable = 0x0001,           // ignored by pathfinding in the original
    kNavFlagExit = 0x0002,              // gate to another navmesh part
    kNavFlagObstacle = 0x0004,          // breakable obstacle
    kNavFlagWall = 0x0008,              // may be dropped off from, not entered from FloorBeneathWall
    kNavFlagDegenerate = 0x0010,
    kNavFlagFloorBeneathWall = 0x0020,
    kNavFlagLandingPoint = 0x0040,
    kNavFlagEvent = 0x0080,
    kNavFlagEdge = 0x0100,
    kNavFlagLargeSpace = 0x0200,
    kNavFlagLadder = 0x0400,
    kNavFlagHole = 0x0800,
    kNavFlagDoor = 0x1000,
    kNavFlagClosedDoor = 0x2000,
    kNavFlagBlockExit = 0x4000,
    kNavFlagInsideWall = 0x8000,
};

// How a path moves through a polygon / between two waypoints. Derived from original NVM attributes
// and geometry, never from height differences alone:
//   Ladder  - steep (vertical or > ~56 deg) polygon connected through steep polygons to a polygon
//             flagged Ladder (NVM puts that flag on the ladder's bottom and top);
//   Drop    - polygon flagged Wall ("may be dropped off from"), moved through downwards;
//   Unknown - steep polygon without either confirmation (or a Wall polygon moved through upwards);
//   Walk    - everything else.
enum class NavTransition : uint8_t { Walk = 0, Drop = 1, Ladder = 2, Unknown = 3 };
const char* navTransitionString(NavTransition t);

struct NavFilter {
    uint16_t exclude = kNavFlagDisable | kNavFlagDegenerate | kNavFlagHole | kNavFlagClosedDoor;
    uint16_t require = 0;          // every flag here must be set on a polygon to use it
    bool one_way_walls = true;     // no move from a FloorBeneathWall polygon into a Wall polygon
    uint16_t costly = kNavFlagObstacle;  // polygons with any of these flags cost `costly_factor` x distance
    float costly_factor = 4.0f;
    bool allow_drop = true;        // Drop polygons usable
    bool allow_ladder = true;      // Ladder polygons usable
    bool allow_unknown = true;     // Unknown (unconfirmed steep) polygons usable
};

struct NavPoint {
    Vec3 pos;
    int32_t poly = -1;
};

struct NavLink {
    int32_t to = -1;
    Vec3 a, b;             // portal (shared part of the two edges)
    uint8_t edge = 0;      // edge of the source triangle the portal lies on (v[edge] -> v[edge + 1])
    bool stitched = false; // joins two navmesh parts (built at init)
    int16_t stitch = -1;   // index of the NavStitch record (stitched links only)
};

// One automatic join between two navmesh parts (both directions share the record).
struct NavStitch {
    int32_t poly_a = -1, poly_b = -1;
    uint16_t navmesh_a = 0, navmesh_b = 0;  // source NVM part indices
    Vec3 a0, a1;              // portal on poly A's border edge
    Vec3 b0, b1;              // the matching part of poly B's border edge
    float overlap = 0;        // shared length (m)
    float gap = 0;            // largest distance between the two edges over the overlap (m)
    float height_step = 0;    // largest vertical difference across the portal (m)
    bool opposite_sides = false;  // A and B lie on opposite sides of the edge (no overlap/fold)
    bool compatible = false;      // gap, height step, direction and sides all within limits
    bool a_to_b = false, b_to_a = false;  // traversable with the default filter (one-way check)
    bool enabled = true;
    const char* reason = "";      // why it was created
};

struct NavPolyInfo {
    Vec3 v[3];
    Vec3 centroid;
    uint16_t flags = 0;
    uint16_t navmesh = 0;   // index of the source NVM part
    uint32_t component = 0;
    uint32_t link_count = 0;
};

struct NavRaycastHit {
    float fraction = 1;     // along start -> end (XZ) where the walk stopped; 1 = reached
    Vec3 point;             // where it stopped (on the surface)
    Vec3 normal;            // XZ normal of the blocking edge (y = 0); zero if reached
    int32_t last_poly = -1;
    uint32_t polys_visited = 0;
    bool reached = false;
};

struct NavBuildConfig {
    float stitch_distance = 0.1f;     // max distance between boundary edges to join navmesh parts
    float stitch_min_overlap = 0.2f;  // min shared length of those edges
    float grid_cell = 4.0f;           // XZ cell of the polygon lookup grid
};

class NavMesh {
public:
    NavMesh() = default;
    ~NavMesh() { shutdown(); }
    NavMesh(const NavMesh&) = delete;
    NavMesh& operator=(const NavMesh&) = delete;

    // `data` must outlive the NavMesh. False if there is no navmesh or it is malformed.
    bool init(const CollisionData* data, const NavBuildConfig& cfg = NavBuildConfig());
    void shutdown();
    bool valid() const { return poly_count_ != 0; }

    uint32_t polyCount() const { return poly_count_; }
    uint32_t componentCount() const { return component_count_; }
    uint32_t stitchedLinkCount() const { return stitched_; }
    // Automatic joins between navmesh parts: inspection and per-join switch (components follow).
    uint32_t stitchCount() const { return stitched_; }
    bool stitch(uint32_t i, NavStitch* out) const;
    bool setStitchEnabled(uint32_t i, bool enabled);
    // Transition class of moving through a polygon (see NavTransition).
    NavTransition polyTransition(int poly) const;
    // Polygons tested by the last nearestPoly/projectPoint (grid candidates).
    uint32_t lastPolysTested() const { return polys_tested_; }
    bool polyInfo(int poly, NavPolyInfo* out) const;
    uint16_t flags(int poly) const;
    bool setFlags(int poly, uint16_t flags);  // runtime override (e.g. a door that opened); topology unchanged
    // Changes whenever flags or stitches change (NavQuery's path cache keys on it).
    uint32_t revision() const { return revision_; }
    uint32_t component(int poly) const;
    uint32_t links(int poly, NavLink* out, uint32_t max) const;
    bool passable(int poly, const NavFilter& f) const;
    bool canMove(int from, int to, const NavFilter& f) const;  // passable target and allowed transition
    // canMove through a specific link (disabled stitches are not traversable).
    bool canTraverse(int from, const NavLink& l, const NavFilter& f) const;

    // Closest point on any usable polygon within `radius` (3D distance). Ties: lower polygon index.
    bool nearestPoly(const Vec3& p, float radius, const NavFilter& f, NavPoint* out) const;
    // Polygon straight below/above p (XZ containment) with its surface height in
    // [p.y - max_down, p.y + max_up]; the nearest height wins (below on ties).
    bool projectPoint(const Vec3& p, float max_up, float max_down, const NavFilter& f, NavPoint* out) const;
    // Walks the surface from `start` towards `end` (XZ) and stops at the first edge that has no usable
    // neighbour. `max_polys` bounds the work.
    bool raycast(const NavPoint& start, const Vec3& end, const NavFilter& f, NavRaycastHit* out,
                 uint32_t max_polys = 256) const;

    // Internal accessors for NavQuery.
    const Vec3& centroid(int poly) const { return centroids_[poly]; }
    uint32_t linkBegin(int poly) const { return link_first_[poly]; }
    uint32_t linkEnd(int poly) const { return link_first_[poly + 1]; }
    const NavLink& link(uint32_t i) const { return links_[i]; }
    bool pointInPolyXZ(int poly, const Vec3& p, float eps = 1e-4f) const;
    // Wall-flagged, vertical, or steeper than ~56 degrees: paths cross it via portal midpoints.
    bool steep(int poly) const;
    float heightAt(int poly, float x, float z) const;
    Vec3 closestPoint(int poly, const Vec3& p) const;

private:
    Vec3 vert(int poly, int k) const;
    int relocate(int from, const Vec3& at, const Vec3& probe, float ux, float uz, float slope, const NavFilter& f,
                 int* cands, int max_cands) const;
    void walk(int first, const Vec3& from, const Vec3& end, const NavFilter& f, uint32_t max_polys,
              NavRaycastHit* out) const;
    void computeComponents();
    void classifyPolys();
    float slopeAlong(int poly, float ux, float uz) const;
    bool onFan(int from, const Vec3& p, const NavFilter& f) const;
    template <typename F>
    void forEachInBox(float min_x, float min_z, float max_x, float max_z, F&& fn) const;

    const CollisionData* data_ = nullptr;
    uint32_t poly_count_ = 0;
    uint16_t* flags_ = nullptr;
    uint32_t revision_ = 1;
    Vec3* centroids_ = nullptr;
    uint32_t* components_ = nullptr;
    uint32_t* link_first_ = nullptr;  // poly_count + 1
    NavLink* links_ = nullptr;
    uint32_t link_count_ = 0, stitched_ = 0, component_count_ = 0;
    // polygon lookup grid (CSR)
    float grid_x_ = 0, grid_z_ = 0, cell_ = 4.0f;
    uint32_t grid_nx_ = 0, grid_nz_ = 0;
    uint32_t* grid_first_ = nullptr;
    uint32_t* grid_polys_ = nullptr;
    mutable uint32_t* stamps_ = nullptr;
    mutable uint32_t stamp_ = 0;
    mutable uint32_t polys_tested_ = 0;
    NavStitch* stitches_ = nullptr;
    uint8_t* class_ = nullptr;  // NavTransition per polygon
};

}  // namespace ds
