#include "nav_query.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../core/finite.h"

namespace ds {

namespace {

constexpr float kHeuristicScale = 0.999f;  // keeps the Euclidean heuristic strictly admissible
constexpr uint32_t kNone = 0xFFFFFFFFu;

inline float cross2(const Vec3& a, const Vec3& b, const Vec3& c) {
    return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);  // > 0: c is counter-clockwise of a -> b
}
inline bool sameXZ(const Vec3& a, const Vec3& b) {
    float dx = a.x - b.x, dz = a.z - b.z;
    return dx * dx + dz * dz < 1e-10f;
}

}  // namespace

const char* navStatusString(NavStatus s) {
    switch (s) {
        case NavStatus::Success: return "success";
        case NavStatus::InProgress: return "in progress";
        case NavStatus::Unreachable: return "unreachable";
        case NavStatus::BudgetExceeded: return "budget exceeded";
        case NavStatus::InvalidStart: return "invalid start";
        case NavStatus::InvalidGoal: return "invalid goal";
        case NavStatus::InvalidMesh: return "invalid mesh";
    }
    return "?";
}

struct NavQuery::Node {
    int32_t poly;
    uint32_t parent;
    float g, f, h;
    Vec3 pos;         // where the path enters the polygon (portal midpoint; start point for the start)
    uint32_t heap;    // index in the open heap, kNone if not in it
    bool closed;
};

bool NavQuery::init(const NavMesh* mesh, uint32_t max_nodes) {
    shutdown();
    if (!mesh || !mesh->valid() || max_nodes < 2) return false;
    uint32_t n = mesh->polyCount();
    nodes_ = static_cast<Node*>(malloc(sizeof(Node) * max_nodes));
    heap_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * max_nodes));
    poly_node_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * n));
    poly_stamp_ = static_cast<uint32_t*>(calloc(n, sizeof(uint32_t)));
    portals_ = static_cast<Vec3*>(malloc(sizeof(Vec3) * 2 * (NavPath::kMaxPolys + 1)));
    pinned_ = static_cast<uint8_t*>(malloc(NavPath::kMaxPolys + 1));
    point_src_ = static_cast<uint16_t*>(malloc(sizeof(uint16_t) * NavPath::kMaxPoints));
    verified_ = static_cast<VerifiedSeg*>(malloc(sizeof(VerifiedSeg) * NavPath::kMaxPoints));
    if (!nodes_ || !heap_ || !poly_node_ || !poly_stamp_ || !portals_ || !pinned_ || !point_src_ || !verified_ ||
        !setPathCache(4)) {
        shutdown();
        return false;
    }
    mesh_ = mesh;
    max_nodes_ = max_nodes;
    state_ = NavStatus::InvalidMesh;
    return true;
}

bool NavQuery::setPathCache(uint32_t entries) {
    free(cache_keys_);
    free(cache_paths_);
    cache_keys_ = nullptr;
    cache_paths_ = nullptr;
    cache_n_ = cache_next_ = 0;
    if (entries > 16) entries = 16;
    if (!entries) return true;
    cache_keys_ = static_cast<CacheKey*>(malloc(sizeof(CacheKey) * entries));
    cache_paths_ = static_cast<NavPath*>(malloc(sizeof(NavPath) * entries));
    if (!cache_keys_ || !cache_paths_) {
        free(cache_keys_);
        free(cache_paths_);
        cache_keys_ = nullptr;
        cache_paths_ = nullptr;
        return false;
    }
    for (uint32_t i = 0; i < entries; i++) {
        new (&cache_keys_[i]) CacheKey();
        new (&cache_paths_[i]) NavPath();
    }
    cache_n_ = entries;
    return true;
}

void NavQuery::shutdown() {
    free(nodes_);
    free(heap_);
    free(poly_node_);
    free(poly_stamp_);
    free(portals_);
    free(pinned_);
    free(point_src_);
    free(verified_);
    free(cache_keys_);
    free(cache_paths_);
    verified_ = nullptr;
    cache_keys_ = nullptr;
    cache_paths_ = nullptr;
    cache_n_ = cache_next_ = cache_hits_ = 0;
    build_ = Build();
    portals_ = nullptr;
    pinned_ = nullptr;
    point_src_ = nullptr;
    nodes_ = nullptr;
    heap_ = nullptr;
    poly_node_ = nullptr;
    poly_stamp_ = nullptr;
    mesh_ = nullptr;
    max_nodes_ = node_count_ = heap_count_ = stamp_ = 0;
    state_ = NavStatus::InvalidMesh;
}

uint32_t NavQuery::nodeFor(int poly, bool* fresh) {
    if (poly_stamp_[poly] == stamp_) {
        *fresh = false;
        return poly_node_[poly];
    }
    if (node_count_ >= max_nodes_) {
        out_of_nodes_ = true;
        return kNone;
    }
    uint32_t i = node_count_++;
    poly_stamp_[poly] = stamp_;
    poly_node_[poly] = i;
    Node& nd = nodes_[i];
    nd.poly = poly;
    nd.parent = kNone;
    nd.g = nd.f = nd.h = 0;
    nd.heap = kNone;
    nd.closed = false;
    *fresh = true;
    return i;
}

bool NavQuery::heapLess(uint32_t a, uint32_t b) const {
    const Node& x = nodes_[a];
    const Node& y = nodes_[b];
    return x.f < y.f || (x.f == y.f && x.poly < y.poly);  // deterministic ties
}

void NavQuery::heapUpdate(uint32_t node) {  // sift up after a decrease
    uint32_t i = nodes_[node].heap;
    while (i > 0) {
        uint32_t p = (i - 1) / 2;
        if (!heapLess(heap_[i], heap_[p])) break;
        uint32_t t = heap_[p];
        heap_[p] = heap_[i];
        heap_[i] = t;
        nodes_[heap_[p]].heap = p;
        nodes_[heap_[i]].heap = i;
        i = p;
    }
}

void NavQuery::heapPush(uint32_t node) {
    heap_[heap_count_] = node;
    nodes_[node].heap = heap_count_++;
    heapUpdate(node);
}

uint32_t NavQuery::heapPop() {
    uint32_t top = heap_[0];
    nodes_[top].heap = kNone;
    heap_count_--;
    if (heap_count_) {
        heap_[0] = heap_[heap_count_];
        nodes_[heap_[0]].heap = 0;
        uint32_t i = 0;
        for (;;) {
            uint32_t l = 2 * i + 1, r = l + 1, m = i;
            if (l < heap_count_ && heapLess(heap_[l], heap_[m])) m = l;
            if (r < heap_count_ && heapLess(heap_[r], heap_[m])) m = r;
            if (m == i) break;
            uint32_t t = heap_[m];
            heap_[m] = heap_[i];
            heap_[i] = t;
            nodes_[heap_[m]].heap = m;
            nodes_[heap_[i]].heap = i;
            i = m;
        }
    }
    return top;
}

NavStatus NavQuery::beginPath(const NavPoint& start, const NavPoint& goal, const NavFilter& f) {
    build_.phase = BuildPhase::Idle;
    if (!mesh_) return state_ = NavStatus::InvalidMesh;
    filter_ = f;
    start_ = start;
    goal_ = goal;
    node_count_ = heap_count_ = iterations_ = 0;
    out_of_nodes_ = false;
    if (++stamp_ == 0) {
        memset(poly_stamp_, 0, sizeof(uint32_t) * mesh_->polyCount());
        stamp_ = 1;
    }
    if (start.poly < 0 || uint32_t(start.poly) >= mesh_->polyCount() || !mesh_->passable(start.poly, f) || !isFinite(start.pos))
        return state_ = NavStatus::InvalidStart;
    if (goal.poly < 0 || uint32_t(goal.poly) >= mesh_->polyCount() || !mesh_->passable(goal.poly, f) || !isFinite(goal.pos))
        return state_ = NavStatus::InvalidGoal;
    bool fresh;
    uint32_t s = nodeFor(start.poly, &fresh);
    Node& sn = nodes_[s];
    sn.pos = start.pos;
    sn.h = length(goal.pos - start.pos) * kHeuristicScale;
    sn.f = sn.h;
    best_node_ = s;
    best_h_ = sn.h;
    if (start.poly == goal.poly) return state_ = NavStatus::Success;
    if (mesh_->component(start.poly) != mesh_->component(goal.poly)) return state_ = NavStatus::Unreachable;
    heapPush(s);
    return state_ = NavStatus::InProgress;
}

NavStatus NavQuery::stepPath(uint32_t max_iterations, uint32_t* done) {
    build_.phase = BuildPhase::Idle;
    uint32_t n = 0;
    while (state_ == NavStatus::InProgress && n < max_iterations) {
        if (!heap_count_) {
            state_ = out_of_nodes_ ? NavStatus::BudgetExceeded : NavStatus::Unreachable;
            break;
        }
        uint32_t cur = heapPop();
        nodes_[cur].closed = true;
        n++;
        iterations_++;
        if (nodes_[cur].poly == goal_.poly) {
            best_node_ = cur;
            state_ = NavStatus::Success;
            break;
        }
        const int cp = nodes_[cur].poly;
        for (uint32_t li = mesh_->linkBegin(cp); li < mesh_->linkEnd(cp); li++) {
            const NavLink& l = mesh_->link(li);
            if (!mesh_->canTraverse(cp, l, filter_)) continue;
            Vec3 entry = (l.a + l.b) * 0.5f;
            float step = length(entry - nodes_[cur].pos);
            if (mesh_->flags(l.to) & filter_.costly) step *= filter_.costly_factor;
            float g = nodes_[cur].g + step;
            const bool to_goal = l.to == goal_.poly;
            if (to_goal) g += length(goal_.pos - entry);
            bool fresh;
            uint32_t nb = nodeFor(l.to, &fresh);
            if (nb == kNone) continue;
            Node& nd = nodes_[nb];
            if (!fresh && g >= nd.g) continue;
            // Heuristic (a sqrt) only for accepted neighbours; rejected ones never used it.
            const float h = to_goal ? 0.0f : length(goal_.pos - entry) * kHeuristicScale;
            nd.parent = cur;
            nd.pos = entry;
            nd.g = g;
            nd.h = h;
            nd.f = g + h;
            if (nd.closed) {  // a cheaper way into a closed polygon (entry points differ): reopen
                nd.closed = false;
                heapPush(nb);
            } else if (nd.heap == kNone) {
                heapPush(nb);
            } else {
                heapUpdate(nb);
            }
            if (h < best_h_ || (h == best_h_ && nd.poly < nodes_[best_node_].poly)) {
                best_h_ = h;
                best_node_ = nb;
            }
        }
    }
    if (done) *done = n;
    return state_;
}

namespace {

bool sameFilter(const NavFilter& a, const NavFilter& b) {
    return a.exclude == b.exclude && a.require == b.require && a.one_way_walls == b.one_way_walls &&
           a.costly == b.costly && memcmp(&a.costly_factor, &b.costly_factor, sizeof(float)) == 0 &&
           a.allow_drop == b.allow_drop && a.allow_ladder == b.allow_ladder && a.allow_unknown == b.allow_unknown;
}

bool sameBits(const Vec3& a, const Vec3& b) { return memcmp(&a.x, &b.x, 4) == 0 && memcmp(&a.y, &b.y, 4) == 0 && memcmp(&a.z, &b.z, 4) == 0; }

// Header and the used parts of the arrays (what a fresh result defines).
void copyPath(NavPath* dst, const NavPath& src) {
    dst->status = src.status;
    dst->partial = src.partial;
    dst->truncated = src.truncated;
    dst->length = src.length;
    dst->iterations = src.iterations;
    dst->nodes = src.nodes;
    dst->poly_count = src.poly_count;
    dst->point_count = src.point_count;
    memcpy(dst->polys, src.polys, sizeof(int32_t) * src.poly_count);
    memcpy(dst->points, src.points, sizeof(Vec3) * src.point_count);
    memcpy(dst->segments, src.segments, sizeof(NavSegment) * src.point_count);
}

}  // namespace

NavStatus NavQuery::findPath(const NavPoint& start, const NavPoint& goal, const NavFilter& f, NavPath* path,
                             uint32_t max_iterations) {
    CacheKey key;
    const bool cache = cache_n_ && path && mesh_;
    if (cache) {
        key.start = start.pos;
        key.goal = goal.pos;
        key.start_poly = start.poly;
        key.goal_poly = goal.poly;
        key.filter = f;
        key.max_iterations = max_iterations;
        key.revision = mesh_->revision();
        key.used = true;
        for (uint32_t e = 0; e < cache_n_; e++) {
            const CacheKey& k = cache_keys_[e];
            if (k.used && k.start_poly == key.start_poly && k.goal_poly == key.goal_poly &&
                k.max_iterations == key.max_iterations && k.revision == key.revision && sameBits(k.start, key.start) &&
                sameBits(k.goal, key.goal) && sameFilter(k.filter, key.filter)) {
                copyPath(path, cache_paths_[e]);
                cache_hits_++;
                // no search ran: nothing for finishPath to rebuild
                build_.phase = BuildPhase::Idle;
                state_ = NavStatus::InvalidMesh;
                return path->status;
            }
        }
    }
    NavStatus s = beginPath(start, goal, f);
    if (s == NavStatus::InProgress) {
        stepPath(max_iterations);
        if (state_ == NavStatus::InProgress) state_ = NavStatus::BudgetExceeded;
    }
    s = finishPath(path);
    if (cache) {
        uint32_t e = cache_next_;
        cache_next_ = (cache_next_ + 1) % cache_n_;
        cache_keys_[e] = key;
        copyPath(&cache_paths_[e], *path);
    }
    return s;
}

NavStatus NavQuery::finishPath(NavPath* path) {
    build_.phase = BuildPhase::Idle;  // always a complete rebuild
    return finishPathSliced(path, 0xFFFFFFFFu);
}

NavStatus NavQuery::finishPathSliced(NavPath* path, uint32_t max_raycasts, uint32_t* used) {
    if (used) *used = 0;
    NavStatus s = state_ == NavStatus::InProgress ? NavStatus::BudgetExceeded : state_;
    if (!path) return s;
    if (build_.phase == BuildPhase::Idle || build_.path != path) {
        path->status = s;
        path->partial = false;
        path->truncated = false;
        path->length = 0;
        path->iterations = iterations_;
        path->nodes = node_count_;
        path->poly_count = path->point_count = 0;
        build_ = Build();
        if (!(s == NavStatus::Success || s == NavStatus::Unreachable || s == NavStatus::BudgetExceeded)) return s;
        build_.path = path;
        build_.status = s;
        buildBegin(best_node_, s == NavStatus::Success, path);
    }
    if (!buildRun(path, max_raycasts ? max_raycasts : 1, used)) {
        path->status = NavStatus::InProgress;
        return NavStatus::InProgress;
    }
    build_.phase = BuildPhase::Idle;
    path->status = build_.status;
    return build_.status;
}

// Funnel (simple stupid funnel algorithm) over portals pl/pr[0..np), XZ plane, corners keep their 3D
// position. Pinned portals act as single points. Writes points and the portal each came from.
uint32_t NavQuery::funnel(const Vec3* pl, const Vec3* pr, const uint8_t* pinned, uint32_t np, Vec3* pts,
                          uint16_t* src, uint32_t max_pts, bool* truncated) const {
    uint32_t pc = 0;
    auto L = [&](uint32_t i) { return pinned[i] ? (pl[i] + pr[i]) * 0.5f : pl[i]; };
    auto R = [&](uint32_t i) { return pinned[i] ? (pl[i] + pr[i]) * 0.5f : pr[i]; };
    auto emit = [&](const Vec3& p, uint32_t from) {
        if (pc && sameXZ(pts[pc - 1], p) && std::fabs(pts[pc - 1].y - p.y) < 1e-4f) return;
        if (pc < max_pts) {
            pts[pc] = p;
            src[pc] = uint16_t(from);
            pc++;
        } else {
            *truncated = true;
        }
    };
    emit(L(0), 0);
    Vec3 apex = L(0), left = L(0), right = R(0);
    uint32_t apex_i = 0, left_i = 0, right_i = 0;
    for (uint32_t i = 1; i < np; i++) {
        Vec3 l = L(i), r = R(i);
        if (sameXZ(apex, left) && sameXZ(apex, right) && i + 1 < np && !pinned[i]) {
            // Fresh funnel whose apex lies on this portal (a start on a shared edge, a corner shared by
            // several portals): the portal does not constrain the direction.
            float lx = l.x - r.x, lz = l.z - r.z, ll = std::sqrt(lx * lx + lz * lz);
            float off = ll > 1e-9f ? std::fabs(cross2(r, l, apex)) / ll : 0.0f;
            float u = ll > 1e-9f ? ((apex.x - r.x) * lx + (apex.z - r.z) * lz) / (ll * ll) : 0.0f;
            if (ll > 1e-6f && off < 1e-5f && u > -1e-5f && u < 1 + 1e-5f) continue;
        }
        if (cross2(apex, right, r) >= 0) {  // right edge moves inwards
            if (sameXZ(apex, right) || cross2(apex, left, r) < 0) {
                right = r;
                right_i = i;
            } else {  // crosses the left edge: left vertex is a corner
                emit(left, left_i);
                apex = left;
                apex_i = left_i;
                left = right = apex;
                left_i = right_i = apex_i;
                i = apex_i;
                continue;
            }
        }
        if (cross2(apex, left, l) <= 0) {  // left edge moves inwards
            if (sameXZ(apex, left) || cross2(apex, right, l) > 0) {
                left = l;
                left_i = i;
            } else {
                emit(right, right_i);
                apex = right;
                apex_i = right_i;
                left = right = apex;
                left_i = right_i = apex_i;
                i = apex_i;
                continue;
            }
        }
    }
    emit(L(np - 1), np - 1);
    // drop waypoints on the straight line between their neighbours (XZ, within 1 mm)
    uint32_t w = pc ? 1 : 0;
    for (uint32_t i = 1; i + 1 < pc; i++) {
        const Vec3& a = pts[w - 1];
        const Vec3& b = pts[i];
        const Vec3& c = pts[i + 1];
        float cx = c.x - a.x, cz = c.z - a.z, cl = std::sqrt(cx * cx + cz * cz);
        float off = cl > 1e-9f ? std::fabs(cross2(a, c, b)) / cl : 0.0f;
        float u = cl > 1e-9f ? ((b.x - a.x) * cx + (b.z - a.z) * cz) / (cl * cl) : 0.0f;
        if (cl > 1e-9f && off < 1e-3f && u > 0 && u < 1 && std::fabs(b.y - (a.y + (c.y - a.y) * u)) < 0.05f) continue;
        pts[w] = b;
        src[w] = src[i];
        w++;
    }
    if (pc > 1) {
        pts[w] = pts[pc - 1];
        src[w] = src[pc - 1];
        w++;
    }
    return pc ? w : 0;
}

void NavQuery::buildBegin(uint32_t end_node, bool reached, NavPath* path) {
    // corridor (keeps the start side if it does not fit)
    uint32_t count = 0;
    for (uint32_t i = end_node; i != kNone; i = nodes_[i].parent) count++;
    uint32_t keep = count < NavPath::kMaxPolys ? count : NavPath::kMaxPolys;
    path->truncated = count > NavPath::kMaxPolys;
    uint32_t idx = count;
    for (uint32_t i = end_node; i != kNone; i = nodes_[i].parent) {
        idx--;
        if (idx < keep) path->polys[idx] = nodes_[i].poly;
    }
    path->poly_count = keep;
    bool at_goal = reached && !path->truncated;
    path->partial = !at_goal;
    int last = path->polys[keep - 1];
    Vec3 end = at_goal ? goal_.pos : mesh_->closestPoint(last, goal_.pos);
    // portals: (start, start), shared edges oriented left/right, (end, end)
    Vec3* pl = portals_;  // heap buffers: keeps the 3DS stack small
    Vec3* pr = portals_ + NavPath::kMaxPolys + 1;
    uint32_t np = 0;
    pl[np] = pr[np] = start_.pos;
    pinned_[np] = 0;
    np++;
    for (uint32_t i = 0; i + 1 < keep; i++) {
        int a = path->polys[i], b = path->polys[i + 1];
        Vec3 l = mesh_->centroid(b), r = l;
        for (uint32_t li = mesh_->linkBegin(a); li < mesh_->linkEnd(a); li++) {
            const NavLink& lk = mesh_->link(li);
            if (lk.to != b) continue;
            const Vec3& c = mesh_->centroid(a);
            if (cross2(c, lk.a, lk.b) > 0) {  // b is counter-clockwise of a seen from the centroid: left
                r = lk.a;
                l = lk.b;
            } else {
                r = lk.b;
                l = lk.a;
            }
            break;
        }
        pl[np] = l;
        pr[np] = r;
        // Across steep polygons (drops, ladders) the corridor can fold over itself in XZ, where a 2D
        // funnel would cut through the air: pin the path to the portal midpoint there.
        pinned_[np] = (mesh_->steep(a) || mesh_->steep(b)) ? 2 : 0;  // 2: steep (kept), 1: repair
        np++;
    }
    pl[np] = pr[np] = end;
    pinned_[np] = 0;
    np++;
    build_.keep = keep;
    build_.np = np;
    build_.pass = 0;
    build_.phase = BuildPhase::Funnel;
}

// One funnel per stretch between pinned portals: every pinned point becomes a waypoint (a 2D funnel
// would drop pinned points that share XZ, e.g. the steps of a ladder climb).
void NavQuery::funnelPass(NavPath* path) {
    const Vec3* pl = portals_;
    const Vec3* pr = portals_ + NavPath::kMaxPolys + 1;
    const uint32_t np = build_.np;
    bool trunc = false;
    uint32_t pc = 0;
    uint32_t from = 0;
    for (uint32_t i = 1; i < np; i++) {
        if (!pinned_[i] && i != np - 1) continue;
        uint32_t n = funnel(pl + from, pr + from, pinned_ + from, i - from + 1, path->points + pc, point_src_ + pc,
                            NavPath::kMaxPoints - pc, &trunc);
        for (uint32_t k = 0; k < n; k++) point_src_[pc + k] = uint16_t(point_src_[pc + k] + from);
        if (pc && n) {  // the stretch starts where the previous one ended
            for (uint32_t k = 1; k < n; k++) {
                path->points[pc + k - 1] = path->points[pc + k];
                point_src_[pc + k - 1] = point_src_[pc + k];
            }
            n--;
        }
        pc += n;
        from = i;
        if (pc >= NavPath::kMaxPoints) break;
    }
    path->truncated |= trunc;
    build_.pc = pc;
}

// Funnel, then check every segment on the surface (height aware). A segment that leaves the corridor
// (multi-level folds the 2D funnel cannot see) pins the portal where it failed and the funnel runs
// again; with every portal pinned the path runs through portal midpoints and is valid by
// construction, so this terminates. Then shortcuts and segment metadata. Resumable: returns false
// when the raycast budget is used up, with the state in build_.
bool NavQuery::buildRun(NavPath* path, uint32_t max_raycasts, uint32_t* used) {
    Build& b = build_;
    uint32_t n = 0;
    auto out_of_budget = [&]() {
        if (n < max_raycasts) return false;
        if (used) *used = n;
        return true;
    };
    for (;;) {
        switch (b.phase) {
            case BuildPhase::Idle:
            case BuildPhase::Funnel:
                funnelPass(path);
                for (uint32_t k = 0; k < b.pc; k++) verified_[k].from = 0xFFFF;
                b.cur.pos = path->points[0];
                b.cur.poly = path->polys[0];
                b.cur_idx = 0;
                b.k = 1;
                b.phase = BuildPhase::Verify;
                break;
            case BuildPhase::Verify: {
                int pin = -1;
                while (b.k < b.pc) {
                    if (out_of_budget()) return false;
                    const uint32_t k = b.k;
                    NavRaycastHit h;
                    n++;
                    bool ok = mesh_->raycast(b.cur, path->points[k], filter_, &h, 1024) && (h.reached || h.fraction > 0.9999f);
                    if (ok) {
                        verified_[k].from = uint16_t(b.cur_idx);
                        verified_[k].from_poly = b.cur.poly;
                        verified_[k].to_poly = h.last_poly;
                        b.cur.pos = path->points[k];
                        b.cur.poly = h.last_poly;
                        b.cur_idx = k;
                        b.k++;
                        continue;
                    }
                    uint32_t pa = point_src_[k - 1], pb = point_src_[k];
                    if (pb <= pa + 1) break;  // nothing left to pin between these two
                    uint32_t choice = (pa + pb) / 2;
                    for (uint32_t c = pa; c < pb && c < b.keep; c++)  // portal leaving the polygon where it stopped
                        if (path->polys[c] == h.last_poly && c + 1 > pa && c + 1 < pb) {
                            choice = c + 1;
                            break;
                        }
                    while (choice < pb && pinned_[choice]) choice++;
                    if (choice >= pb) {
                        choice = pa + 1;
                        while (choice < pb && pinned_[choice]) choice++;
                    }
                    if (choice < pb) {
                        pin = int(choice);
                        break;
                    }
                    b.k++;  // every portal there is pinned already: go on from the same point
                }
                if (pin < 0) {
                    b.phase = BuildPhase::ShortcutStart;
                } else {
                    pinned_[pin] = 1;
                    b.phase = ++b.pass < 32 ? BuildPhase::Funnel : BuildPhase::ShortcutStart;
                }
                break;
            }
            case BuildPhase::ShortcutStart:
                // A* over portal midpoints can pick a corridor whose funnel path has extra corners;
                // skip waypoints the surface raycast can see past (up to 8 ahead, so the cost stays
                // bounded). Points pinned at steep polygons (top and bottom of drops, ladder steps)
                // are never skipped: the raycast only checks the end height, and callers need those.
                if (b.pc > 2) {
                    b.cur.pos = path->points[0];
                    b.cur.poly = path->polys[0];
                    b.cur_idx = 0;
                    b.out = 1;
                    b.i = 1;
                    b.started = false;
                    b.phase = BuildPhase::Shortcut;
                } else {
                    b.phase = BuildPhase::Finish;
                }
                break;
            case BuildPhase::Shortcut:
                while (b.i < b.pc) {
                    if (!b.started) {
                        b.best = b.i;
                        b.have_best = false;
                        uint32_t far = b.i + 8 < b.pc - 1 ? b.i + 8 : b.pc - 1;
                        for (uint32_t k = b.i; k < far; k++)
                            if (pinned_[point_src_[k]] == 2) {
                                far = k;
                                break;
                            }
                        b.j = far;
                        b.started = true;
                    }
                    while (!b.have_best && b.j > b.i) {
                        if (out_of_budget()) return false;
                        NavRaycastHit h;
                        n++;
                        if (mesh_->raycast(b.cur, path->points[b.j], filter_, &h, 1024) && (h.reached || h.fraction > 0.9999f)) {
                            b.best = b.j;
                            b.best_poly = h.last_poly;  // where the walk to `best` ends
                            b.have_best = true;
                            break;
                        }
                        b.j--;
                    }
                    int poly;
                    if (b.have_best) {
                        poly = b.best_poly;
                    } else {
                        // no skip: cur -> points[i], which the verification already walked if it
                        // started from the same waypoint on the same polygon
                        const VerifiedSeg& v = verified_[b.i];
                        if (v.from == b.cur_idx && v.from_poly == b.cur.poly) {
                            poly = v.to_poly;
                        } else {
                            if (out_of_budget()) return false;
                            NavRaycastHit h;
                            n++;
                            poly = b.cur.poly;
                            if (mesh_->raycast(b.cur, path->points[b.best], filter_, &h, 1024)) poly = h.last_poly;
                        }
                    }
                    point_src_[b.out] = point_src_[b.best];
                    path->points[b.out++] = path->points[b.best];
                    b.cur.pos = path->points[b.best];
                    b.cur.poly = poly;
                    b.cur_idx = b.best;
                    b.i = b.best + 1;
                    b.started = false;
                }
                b.pc = b.out;
                b.phase = BuildPhase::Finish;
                break;
            case BuildPhase::Finish: {
                const uint32_t pc = b.pc, np = b.np, keep = b.keep;
                path->point_count = pc;
                float len = 0;
                for (uint32_t i = 1; i < pc; i++) len += length(path->points[i] - path->points[i - 1]);
                path->length = len;
                // transition metadata per segment from the corridor polygons it crosses
                for (uint32_t k = 0; k + 1 < pc; k++) {
                    uint32_t sa = point_src_[k], sb = point_src_[k + 1];
                    uint32_t first = sa == 0 ? 0 : sa, last = sb >= np - 1 ? keep - 1 : sb - 1;
                    if (first >= keep) first = keep - 1;
                    if (last >= keep) last = keep - 1;
                    if (last < first) last = first;
                    bool ladder = false, wall = false, unknown = false;
                    for (uint32_t c = first; c <= last; c++) {
                        NavTransition t = mesh_->polyTransition(path->polys[c]);
                        ladder |= t == NavTransition::Ladder;
                        wall |= t == NavTransition::Drop;
                        unknown |= t == NavTransition::Unknown;
                    }
                    NavSegment& sg = path->segments[k];
                    sg.from_poly = path->polys[first];
                    sg.to_poly = path->polys[last];
                    if (ladder) sg.type = NavTransition::Ladder;
                    else if (wall) sg.type = path->points[k + 1].y < path->points[k].y - 0.05f ? NavTransition::Drop : NavTransition::Unknown;
                    else if (unknown) sg.type = NavTransition::Unknown;
                    else sg.type = NavTransition::Walk;
                }
                if (used) *used = n;
                return true;
            }
        }
    }
}

bool NavQuery::pathValid(const NavPath& path, const NavFilter& f, bool check_segments) const {
    if (!mesh_ || path.poly_count == 0) return false;
    for (uint32_t i = 0; i < path.poly_count; i++) {
        if (!mesh_->passable(path.polys[i], f)) return false;
        if (i == 0) continue;
        bool linked = false;
        int a = path.polys[i - 1], b = path.polys[i];
        for (uint32_t li = mesh_->linkBegin(a); li < mesh_->linkEnd(a) && !linked; li++)
            linked = mesh_->link(li).to == b && mesh_->canTraverse(a, mesh_->link(li), f);
        if (!linked) return false;
    }
    if (!check_segments || path.point_count < 2) return true;
    NavPoint cur;
    cur.pos = path.points[0];
    cur.poly = path.polys[0];
    for (uint32_t i = 1; i < path.point_count; i++) {
        NavRaycastHit h;
        if (!mesh_->raycast(cur, path.points[i], f, &h, 512)) return false;
        if (!h.reached && h.fraction < 0.999f) return false;
        cur.pos = path.points[i];
        cur.poly = h.last_poly;
    }
    return true;
}

}  // namespace ds
