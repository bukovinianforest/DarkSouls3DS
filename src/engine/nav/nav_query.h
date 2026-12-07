// A* path search on a NavMesh with a fixed node pool (no allocation per query), an iteration budget,
// a sliced mode for spreading one search and its waypoint generation over several frames, funnel
// string-pulling into waypoints and a small cache of recent results. One NavQuery per user/thread;
// many can share a NavMesh.
#pragma once

#include <cstdint>

#include "navmesh.h"

namespace ds {

enum class NavStatus : uint8_t {
    Success,         // complete path to the goal
    InProgress,      // sliced search not finished yet
    Unreachable,     // goal not reachable with this filter; path (if any) leads to the closest point found
    BudgetExceeded,  // iteration or node budget used up; path leads towards the best node so far
    InvalidStart,    // start point has no usable polygon
    InvalidGoal,
    InvalidMesh,     // query not initialised / mesh missing
};

const char* navStatusString(NavStatus s);

// How the path gets from waypoint i to waypoint i + 1 (see NavTransition for the rules).
struct NavSegment {
    NavTransition type = NavTransition::Walk;
    int32_t from_poly = -1;  // polygon at waypoint i
    int32_t to_poly = -1;    // polygon at waypoint i + 1
};

struct NavPath {
    static constexpr uint32_t kMaxPolys = 512;
    static constexpr uint32_t kMaxPoints = 128;
    NavStatus status = NavStatus::InvalidMesh;
    bool partial = false;     // ends short of the goal
    bool truncated = false;   // corridor or waypoints did not fit
    float length = 0;         // sum of waypoint segment lengths (3D)
    uint32_t iterations = 0;  // A* node expansions used
    uint32_t nodes = 0;       // polygons the search touched (node pool entries)
    uint32_t poly_count = 0;
    int32_t polys[kMaxPolys];  // corridor from the start polygon to the last polygon
    uint32_t point_count = 0;
    Vec3 points[kMaxPoints];   // waypoints: start, corners, end (on the surface)
    NavSegment segments[kMaxPoints];  // segments[i]: points[i] -> points[i + 1] (point_count - 1 used)
};

class NavQuery {
public:
    NavQuery() = default;
    ~NavQuery() { shutdown(); }
    NavQuery(const NavQuery&) = delete;
    NavQuery& operator=(const NavQuery&) = delete;

    bool init(const NavMesh* mesh, uint32_t max_nodes = 2048);
    void shutdown();

    // Blocking search with at most `max_iterations` node expansions. A repeat of one of the last
    // pathCacheSize() calls (same start, goal, filter and budget, NavMesh::revision unchanged) copies
    // the stored result instead of searching; the copy reports the original search's iterations.
    NavStatus findPath(const NavPoint& start, const NavPoint& goal, const NavFilter& f, NavPath* path,
                       uint32_t max_iterations = 4096);

    // Sliced search: begin, then step with a per-frame budget until it is no longer InProgress, then
    // finish (which also works early: it returns the best partial path found so far). The filter is
    // copied; NavMesh flags must not change between begin and finish. finish* belongs to beginPath:
    // after findPath use the path it returned.
    NavStatus beginPath(const NavPoint& start, const NavPoint& goal, const NavFilter& f);
    NavStatus stepPath(uint32_t max_iterations, uint32_t* done = nullptr);
    NavStatus finishPath(NavPath* path);
    // Waypoint generation with a per-frame budget: the same result as finishPath, but each call does
    // at most `max_raycasts` surface raycasts (at least one; they are most of the cost) and returns
    // InProgress until the path is complete. Call again with the same `path` and leave it untouched
    // in between (path->status reads InProgress meanwhile). The corridor, funnel passes and segment
    // metadata are not counted (linear in the corridor, at most NavPath::kMaxPolys). beginPath,
    // stepPath and findPath abandon an unfinished one; afterwards `used` = raycasts done in this call.
    NavStatus finishPathSliced(NavPath* path, uint32_t max_raycasts, uint32_t* used = nullptr);

    // Cache of recent findPath results: 0 disables, at most 16 (each entry holds a NavPath, ~5 KiB).
    // init() sets 4. False if out of memory (the cache is then off).
    bool setPathCache(uint32_t entries);
    uint32_t pathCacheSize() const { return cache_n_; }
    uint32_t pathCacheHits() const { return cache_hits_; }

    // True if every corridor polygon is still usable, consecutive ones are still linked and, with
    // `check_segments`, every waypoint segment can be walked straight on the surface.
    bool pathValid(const NavPath& path, const NavFilter& f, bool check_segments = true) const;

    uint32_t maxNodes() const { return max_nodes_; }

private:
    struct Node;
    uint32_t nodeFor(int poly, bool* fresh);
    void heapPush(uint32_t node);
    uint32_t heapPop();
    void heapUpdate(uint32_t node);
    bool heapLess(uint32_t a, uint32_t b) const;
    void buildBegin(uint32_t end_node, bool reached, NavPath* path);   // corridor and portals
    bool buildRun(NavPath* path, uint32_t max_raycasts, uint32_t* used);  // true once complete
    void funnelPass(NavPath* path);
    uint32_t funnel(const Vec3* pl, const Vec3* pr, const uint8_t* pinned, uint32_t np, Vec3* pts, uint16_t* src,
                    uint32_t max_pts, bool* truncated) const;

    const NavMesh* mesh_ = nullptr;
    uint32_t max_nodes_ = 0;
    Node* nodes_ = nullptr;
    uint32_t node_count_ = 0;
    uint32_t* heap_ = nullptr;
    uint32_t heap_count_ = 0;
    uint32_t* poly_node_ = nullptr;   // node index per polygon, valid when poly_stamp_ matches
    uint32_t* poly_stamp_ = nullptr;
    uint32_t stamp_ = 0;
    Vec3* portals_ = nullptr;         // 2 x (kMaxPolys + 1) portal vertices for the funnel
    uint8_t* pinned_ = nullptr;       // kMaxPolys + 1: portal reduced to its midpoint
    uint16_t* point_src_ = nullptr;   // kMaxPoints: portal index each waypoint came from
    // Verification raycast that reached waypoint k (shortcut reuses it): from waypoint `from` (0xFFFF:
    // none) on polygon from_poly, ending on to_poly.
    struct VerifiedSeg {
        int32_t from_poly, to_poly;
        uint16_t from;
    };
    VerifiedSeg* verified_ = nullptr;  // kMaxPoints
    // waypoint generation state (finishPath / finishPathSliced)
    enum class BuildPhase : uint8_t { Idle, Funnel, Verify, ShortcutStart, Shortcut, Finish };
    struct Build {
        BuildPhase phase = BuildPhase::Idle;
        NavPath* path = nullptr;
        NavStatus status = NavStatus::InvalidMesh;
        uint32_t keep = 0, np = 0, pc = 0, pass = 0;
        uint32_t k = 0;              // verify: next waypoint to check
        uint32_t i = 0, j = 0, out = 0, best = 0;  // shortcut
        uint32_t cur_idx = 0;        // waypoint index `cur` stands on
        int32_t best_poly = -1;
        bool started = false, have_best = false;
        NavPoint cur;
    };
    Build build_;
    // findPath cache
    struct CacheKey {
        Vec3 start, goal;
        int32_t start_poly = -1, goal_poly = -1;
        NavFilter filter;
        uint32_t max_iterations = 0, revision = 0;
        bool used = false;
    };
    CacheKey* cache_keys_ = nullptr;
    NavPath* cache_paths_ = nullptr;
    uint32_t cache_n_ = 0, cache_next_ = 0, cache_hits_ = 0;
    // sliced state
    NavStatus state_ = NavStatus::InvalidMesh;
    NavFilter filter_;
    NavPoint start_, goal_;
    uint32_t best_node_ = 0;
    float best_h_ = 0;
    uint32_t iterations_ = 0;
    bool out_of_nodes_ = false;
};

}  // namespace ds
