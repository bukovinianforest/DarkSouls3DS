#include "navmesh.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "../assets/scene_file.h"
#include "../collision/collision_geometry.h"
#include "../core/finite.h"

namespace ds {

namespace {

inline float cross2(float ax, float az, float bx, float bz) { return ax * bz - az * bx; }

uint32_t findRoot(uint32_t* parent, uint32_t x) {
    while (parent[x] != x) {
        parent[x] = parent[parent[x]];
        x = parent[x];
    }
    return x;
}

struct BoundaryEdge {
    uint32_t poly;
    uint8_t edge;
    uint16_t navmesh;
    Vec3 a, b;
};

struct Stitch {
    uint32_t from, to;
    uint8_t edge;
    Vec3 a, b;
    uint32_t record;  // NavStitch index
};

}  // namespace

Vec3 NavMesh::vert(int poly, int k) const {
    return vec3(data_->nav_vertices + 3 * data_->nav_triangles[poly].v[k]);
}

bool NavMesh::init(const CollisionData* data, const NavBuildConfig& cfg) {
    revision_++;
    shutdown();
    if (!data || !data->nav_triangles || !data->nav_vertices || data->nav_triangle_count == 0 ||
        data->nav_triangle_count > 0x7FFF || !(cfg.grid_cell > 0.1f))
        return false;
    const uint32_t n = data->nav_triangle_count;
    for (uint32_t i = 0; i < n; i++) {  // validate before trusting indices
        const dsf::NavTriangle& t = data->nav_triangles[i];
        for (int k = 0; k < 3; k++) {
            if (t.v[k] >= data->nav_vertex_count) return false;
            if (t.adjacent[k] < -1 || t.adjacent[k] >= int32_t(n)) return false;
        }
    }
    for (uint32_t i = 0; i < data->nav_vertex_count * 3; i++)
        if (!isFinite(data->nav_vertices[i])) return false;
    data_ = data;
    poly_count_ = n;
    flags_ = static_cast<uint16_t*>(malloc(sizeof(uint16_t) * n));
    centroids_ = static_cast<Vec3*>(malloc(sizeof(Vec3) * n));
    components_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * n));
    stamps_ = static_cast<uint32_t*>(calloc(n, sizeof(uint32_t)));
    link_first_ = static_cast<uint32_t*>(calloc(n + 1, sizeof(uint32_t)));
    // boundary edges for stitching
    uint32_t nb = 0;
    for (uint32_t i = 0; i < n; i++)
        for (int k = 0; k < 3; k++) nb += data->nav_triangles[i].adjacent[k] < 0 ? 1 : 0;
    BoundaryEdge* edges = static_cast<BoundaryEdge*>(malloc(sizeof(BoundaryEdge) * (nb ? nb : 1)));
    uint32_t max_stitch = nb * 4 + 1;
    Stitch* stitches = static_cast<Stitch*>(malloc(sizeof(Stitch) * max_stitch));
    if (!flags_ || !centroids_ || !components_ || !stamps_ || !link_first_ || !edges || !stitches) {
        free(edges);
        free(stitches);
        shutdown();
        return false;
    }
    nb = 0;
    float mn_x = 1e30f, mn_z = 1e30f, mx_x = -1e30f, mx_z = -1e30f;
    for (uint32_t i = 0; i < n; i++) {
        const dsf::NavTriangle& t = data->nav_triangles[i];
        flags_[i] = t.flags;
        Vec3 a = vert(int(i), 0), b = vert(int(i), 1), c = vert(int(i), 2);
        centroids_[i] = (a + b + c) * (1.0f / 3.0f);
        const Vec3* v3[3] = {&a, &b, &c};
        for (int k = 0; k < 3; k++) {
            mn_x = std::fmin(mn_x, v3[k]->x);
            mx_x = std::fmax(mx_x, v3[k]->x);
            mn_z = std::fmin(mn_z, v3[k]->z);
            mx_z = std::fmax(mx_z, v3[k]->z);
            if (t.adjacent[k] < 0) edges[nb++] = BoundaryEdge{i, uint8_t(k), t.navmesh, *v3[k], *v3[(k + 1) % 3]};
        }
    }
    // Stitch boundary edges of different parts that lie on each other (midpoint grid, 3x3 neighbourhood).
    const float sc = 4.0f;
    uint32_t snx = uint32_t((mx_x - mn_x) / sc) + 1, snz = uint32_t((mx_z - mn_z) / sc) + 1;
    uint32_t* sfirst = static_cast<uint32_t*>(calloc(size_t(snx) * snz + 1, sizeof(uint32_t)));
    uint32_t* sidx = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (nb ? nb : 1)));
    uint32_t nst = 0;
    if (sfirst && sidx && cfg.stitch_distance > 0) {
        auto cellOf = [&](const BoundaryEdge& e, uint32_t* cx, uint32_t* cz) {
            Vec3 m = (e.a + e.b) * 0.5f;
            *cx = uint32_t((m.x - mn_x) / sc);
            *cz = uint32_t((m.z - mn_z) / sc);
            if (*cx >= snx) *cx = snx - 1;
            if (*cz >= snz) *cz = snz - 1;
        };
        for (uint32_t i = 0; i < nb; i++) {
            uint32_t cx, cz;
            cellOf(edges[i], &cx, &cz);
            sfirst[cz * snx + cx + 1]++;
        }
        for (uint32_t c = 0; c < snx * snz; c++) sfirst[c + 1] += sfirst[c];
        uint32_t* fill = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (size_t(snx) * snz + 1)));
        if (fill) {
            memcpy(fill, sfirst, sizeof(uint32_t) * (size_t(snx) * snz + 1));
            for (uint32_t i = 0; i < nb; i++) {
                uint32_t cx, cz;
                cellOf(edges[i], &cx, &cz);
                sidx[fill[cz * snx + cx]++] = i;
            }
            free(fill);
            for (uint32_t i = 0; i < nb && nst + 2 <= max_stitch; i++) {
                const BoundaryEdge& ea = edges[i];
                uint32_t cx, cz;
                cellOf(ea, &cx, &cz);
                Vec3 da = ea.b - ea.a;
                float la = length(da);
                if (la < 1e-4f) continue;
                Vec3 ua = da * (1.0f / la);
                for (int dz = -1; dz <= 1; dz++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int x = int(cx) + dx, z = int(cz) + dz;
                        if (x < 0 || z < 0 || x >= int(snx) || z >= int(snz)) continue;
                        uint32_t c = uint32_t(z) * snx + uint32_t(x);
                        for (uint32_t k = sfirst[c]; k < sfirst[c + 1]; k++) {
                            uint32_t j = sidx[k];
                            if (j <= i || edges[j].navmesh == ea.navmesh || nst + 2 > max_stitch) continue;
                            const BoundaryEdge& eb = edges[j];
                            Vec3 db = eb.b - eb.a;
                            float lb = length(db);
                            if (lb < 1e-4f || std::fabs(dot(ua, db * (1.0f / lb))) < 0.95f) continue;
                            float s0 = dot(eb.a - ea.a, ua), s1 = dot(eb.b - ea.a, ua);
                            float lo = std::fmax(0.0f, std::fmin(s0, s1)), hi = std::fmin(la, std::fmax(s0, s1));
                            if (hi - lo < cfg.stitch_min_overlap) continue;
                            Vec3 pa = ea.a + ua * lo, pb = ea.a + ua * hi, qa, qb, tmp;
                            float d0 = geom::closestSegSeg(pa, pa, eb.a, eb.b, &tmp, &qa);
                            float d1 = geom::closestSegSeg(pb, pb, eb.a, eb.b, &tmp, &qb);
                            float lim = cfg.stitch_distance * cfg.stitch_distance;
                            if (d0 > lim || d1 > lim) continue;
                            uint32_t rec = nst / 2;
                            stitches[nst++] = Stitch{ea.poly, eb.poly, ea.edge, pa, pb, rec};
                            stitches[nst++] = Stitch{eb.poly, ea.poly, eb.edge, qa, qb, rec};
                        }
                    }
            }
        }
    }
    free(sfirst);
    free(sidx);
    free(edges);
    // links: NVM adjacency (edge k = v[k] -> v[k+1]) + stitched, CSR by source polygon
    for (uint32_t i = 0; i < n; i++)
        for (int k = 0; k < 3; k++) {
            int adj = data->nav_triangles[i].adjacent[k];
            if (adj >= 0 && uint32_t(adj) != i) link_first_[i + 1]++;
        }
    for (uint32_t s = 0; s < nst; s++) link_first_[stitches[s].from + 1]++;
    for (uint32_t i = 0; i < n; i++) link_first_[i + 1] += link_first_[i];
    link_count_ = link_first_[n];
    links_ = static_cast<NavLink*>(malloc(sizeof(NavLink) * (link_count_ ? link_count_ : 1)));
    uint32_t* fill = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * n));
    uint32_t* parent = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * n));
    if (!links_ || !fill || !parent) {
        free(stitches);
        free(fill);
        free(parent);
        shutdown();
        return false;
    }
    memcpy(fill, link_first_, sizeof(uint32_t) * n);
    for (uint32_t i = 0; i < n; i++)
        for (int k = 0; k < 3; k++) {
            int adj = data->nav_triangles[i].adjacent[k];
            if (adj < 0 || uint32_t(adj) == i) continue;
            NavLink& l = links_[fill[i]++];
            l = NavLink();
            l.to = adj;
            l.a = vert(int(i), k);
            l.b = vert(int(i), (k + 1) % 3);
            l.edge = uint8_t(k);
        }
    for (uint32_t s = 0; s < nst; s++) {
        NavLink& l = links_[fill[stitches[s].from]++];
        l = NavLink();
        l.to = int32_t(stitches[s].to);
        l.a = stitches[s].a;
        l.b = stitches[s].b;
        l.edge = stitches[s].edge;
        l.stitched = true;
        l.stitch = int16_t(stitches[s].record);
    }
    stitched_ = nst / 2;
    stitches_ = static_cast<NavStitch*>(malloc(sizeof(NavStitch) * (stitched_ ? stitched_ : 1)));
    if (!stitches_) {
        free(stitches);
        free(fill);
        free(parent);
        shutdown();
        return false;
    }
    for (uint32_t r = 0; r < stitched_; r++) {  // records + geometric checks (both directions)
        const Stitch& sa = stitches[2 * r];
        const Stitch& sb = stitches[2 * r + 1];
        NavStitch& st = stitches_[r];
        st = NavStitch();
        st.poly_a = int32_t(sa.from);
        st.poly_b = int32_t(sa.to);
        st.navmesh_a = data->nav_triangles[sa.from].navmesh;
        st.navmesh_b = data->nav_triangles[sa.to].navmesh;
        st.a0 = sa.a;
        st.a1 = sa.b;
        st.b0 = sb.a;
        st.b1 = sb.b;
        st.overlap = length(sa.b - sa.a);
        st.gap = std::fmax(length(sb.a - sa.a), length(sb.b - sa.b));
        st.height_step = std::fmax(std::fabs(sb.a.y - sa.a.y), std::fabs(sb.b.y - sa.b.y));
        // sides: the two centroids on opposite sides of the edge line (XZ)
        Vec3 e = sa.b - sa.a, ca = centroids_[sa.from] - sa.a, cb = centroids_[sa.to] - sa.a;
        float side_a = e.x * ca.z - e.z * ca.x, side_b = e.x * cb.z - e.z * cb.x;
        st.opposite_sides = side_a * side_b < 0;
        st.compatible = st.opposite_sides && st.gap <= cfg.stitch_distance + 1e-4f && st.height_step <= 0.3f &&
                        st.overlap >= cfg.stitch_min_overlap - 1e-4f;
        st.enabled = true;
        st.reason = "border edges of two parts coincide (within stitch_distance, overlap >= stitch_min_overlap)";
    }
    free(stitches);
    free(fill);
    free(parent);
    computeComponents();
    class_ = static_cast<uint8_t*>(malloc(n));
    if (!class_) {
        shutdown();
        return false;
    }
    classifyPolys();
    NavFilter def;
    for (uint32_t r = 0; r < stitched_; r++) {  // one-way check with the default filter
        stitches_[r].a_to_b = canMove(stitches_[r].poly_a, stitches_[r].poly_b, def);
        stitches_[r].b_to_a = canMove(stitches_[r].poly_b, stitches_[r].poly_a, def);
    }
    // polygon lookup grid
    cell_ = cfg.grid_cell;
    grid_x_ = mn_x;
    grid_z_ = mn_z;
    grid_nx_ = uint32_t((mx_x - mn_x) / cell_) + 1;
    grid_nz_ = uint32_t((mx_z - mn_z) / cell_) + 1;
    grid_first_ = static_cast<uint32_t*>(calloc(size_t(grid_nx_) * grid_nz_ + 1, sizeof(uint32_t)));
    if (!grid_first_) {
        shutdown();
        return false;
    }
    auto range = [&](uint32_t i, uint32_t* x0, uint32_t* z0, uint32_t* x1, uint32_t* z1) {
        Vec3 a = vert(int(i), 0), b = vert(int(i), 1), c = vert(int(i), 2);
        float lx = std::fmin(a.x, std::fmin(b.x, c.x)), hx = std::fmax(a.x, std::fmax(b.x, c.x));
        float lz = std::fmin(a.z, std::fmin(b.z, c.z)), hz = std::fmax(a.z, std::fmax(b.z, c.z));
        *x0 = uint32_t((lx - grid_x_) / cell_);
        *x1 = uint32_t((hx - grid_x_) / cell_);
        *z0 = uint32_t((lz - grid_z_) / cell_);
        *z1 = uint32_t((hz - grid_z_) / cell_);
        if (*x1 >= grid_nx_) *x1 = grid_nx_ - 1;
        if (*z1 >= grid_nz_) *z1 = grid_nz_ - 1;
    };
    uint32_t refs = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t x0, z0, x1, z1;
        range(i, &x0, &z0, &x1, &z1);
        for (uint32_t z = z0; z <= z1; z++)
            for (uint32_t x = x0; x <= x1; x++) grid_first_[z * grid_nx_ + x + 1]++, refs++;
    }
    for (uint32_t c = 0; c < grid_nx_ * grid_nz_; c++) grid_first_[c + 1] += grid_first_[c];
    grid_polys_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (refs ? refs : 1)));
    uint32_t* gfill = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (size_t(grid_nx_) * grid_nz_ + 1)));
    if (!grid_polys_ || !gfill) {
        free(gfill);
        shutdown();
        return false;
    }
    memcpy(gfill, grid_first_, sizeof(uint32_t) * (size_t(grid_nx_) * grid_nz_ + 1));
    for (uint32_t i = 0; i < n; i++) {
        uint32_t x0, z0, x1, z1;
        range(i, &x0, &z0, &x1, &z1);
        for (uint32_t z = z0; z <= z1; z++)
            for (uint32_t x = x0; x <= x1; x++) grid_polys_[gfill[z * grid_nx_ + x]++] = i;
    }
    free(gfill);
    return true;
}

void NavMesh::shutdown() {
    free(flags_);
    free(centroids_);
    free(components_);
    free(link_first_);
    free(links_);
    free(grid_first_);
    free(grid_polys_);
    free(stamps_);
    free(stitches_);
    free(class_);
    stitches_ = nullptr;
    class_ = nullptr;
    flags_ = nullptr;
    centroids_ = nullptr;
    components_ = nullptr;
    link_first_ = nullptr;
    links_ = nullptr;
    grid_first_ = nullptr;
    grid_polys_ = nullptr;
    stamps_ = nullptr;
    data_ = nullptr;
    poly_count_ = link_count_ = stitched_ = component_count_ = 0;
    grid_nx_ = grid_nz_ = 0;
    stamp_ = 0;
}

const char* navTransitionString(NavTransition t) {
    switch (t) {
        case NavTransition::Walk: return "walk";
        case NavTransition::Drop: return "drop";
        case NavTransition::Ladder: return "ladder";
        case NavTransition::Unknown: return "unknown";
    }
    return "?";
}

// Connected components over all usable links (flags ignored: topology; disabled stitches cut).
void NavMesh::computeComponents() {
    uint32_t n = poly_count_;
    uint32_t* parent = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * n));
    if (!parent) return;
    for (uint32_t i = 0; i < n; i++) parent[i] = i;
    for (uint32_t i = 0; i < n; i++)
        for (uint32_t k = link_first_[i]; k < link_first_[i + 1]; k++) {
            const NavLink& l = links_[k];
            if (l.stitched && stitches_ && !stitches_[l.stitch].enabled) continue;
            uint32_t a = findRoot(parent, i), b = findRoot(parent, uint32_t(l.to));
            if (a != b) parent[a < b ? b : a] = a < b ? a : b;
        }
    component_count_ = 0;
    for (uint32_t i = 0; i < n; i++)
        if (findRoot(parent, i) == i) components_[i] = component_count_++;
    for (uint32_t i = 0; i < n; i++) components_[i] = components_[findRoot(parent, i)];
    free(parent);
}

// Transition classes (see NavTransition). Ladder: steep polygons reachable from a Ladder-flagged
// polygon through steep polygons only.
void NavMesh::classifyPolys() {
    uint32_t n = poly_count_;
    for (uint32_t i = 0; i < n; i++) {
        bool st = steep(int(i));
        class_[i] = uint8_t(!st ? NavTransition::Walk
                            : (flags_[i] & kNavFlagWall) ? NavTransition::Drop : NavTransition::Unknown);
    }
    uint32_t* queue = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * n));
    if (!queue) return;
    uint32_t head = 0, tail = 0;
    for (uint32_t i = 0; i < n; i++)
        if (flags_[i] & kNavFlagLadder) queue[tail++] = i;
    uint8_t* seen = static_cast<uint8_t*>(calloc(n, 1));
    if (!seen) {
        free(queue);
        return;
    }
    for (uint32_t i = 0; i < tail; i++) seen[queue[i]] = 1;
    while (head < tail) {
        uint32_t p = queue[head++];
        for (uint32_t k = link_first_[p]; k < link_first_[p + 1]; k++) {
            uint32_t q = uint32_t(links_[k].to);
            if (seen[q] || !steep(int(q))) continue;
            seen[q] = 1;
            class_[q] = uint8_t(NavTransition::Ladder);
            queue[tail++] = q;
        }
    }
    free(seen);
    free(queue);
}

NavTransition NavMesh::polyTransition(int poly) const {
    return (poly >= 0 && uint32_t(poly) < poly_count_ && class_) ? NavTransition(class_[poly]) : NavTransition::Walk;
}

bool NavMesh::stitch(uint32_t i, NavStitch* out) const {
    if (i >= stitched_) return false;
    *out = stitches_[i];
    return true;
}

bool NavMesh::setStitchEnabled(uint32_t i, bool enabled) {
    if (i >= stitched_) return false;
    if (stitches_[i].enabled != enabled) {
        stitches_[i].enabled = enabled;
        computeComponents();
        revision_++;
    }
    return true;
}

bool NavMesh::canTraverse(int from, const NavLink& l, const NavFilter& f) const {
    if (l.stitched && l.stitch >= 0 && uint32_t(l.stitch) < stitched_ && !stitches_[l.stitch].enabled) return false;
    return canMove(from, l.to, f);
}

bool NavMesh::polyInfo(int poly, NavPolyInfo* out) const {
    if (poly < 0 || uint32_t(poly) >= poly_count_) return false;
    for (int k = 0; k < 3; k++) out->v[k] = vert(poly, k);
    out->centroid = centroids_[poly];
    out->flags = flags_[poly];
    out->navmesh = data_->nav_triangles[poly].navmesh;
    out->component = components_[poly];
    out->link_count = link_first_[poly + 1] - link_first_[poly];
    return true;
}

uint16_t NavMesh::flags(int poly) const { return (poly >= 0 && uint32_t(poly) < poly_count_) ? flags_[poly] : 0; }

bool NavMesh::setFlags(int poly, uint16_t f) {
    if (poly < 0 || uint32_t(poly) >= poly_count_) return false;
    if (flags_[poly] != f) revision_++;
    flags_[poly] = f;
    return true;
}

uint32_t NavMesh::component(int poly) const {
    return (poly >= 0 && uint32_t(poly) < poly_count_) ? components_[poly] : 0xFFFFFFFFu;
}

uint32_t NavMesh::links(int poly, NavLink* out, uint32_t max) const {
    if (poly < 0 || uint32_t(poly) >= poly_count_) return 0;
    uint32_t n = 0;
    for (uint32_t k = link_first_[poly]; k < link_first_[poly + 1] && n < max; k++) out[n++] = links_[k];
    return n;
}

bool NavMesh::passable(int poly, const NavFilter& f) const {
    if (poly < 0 || uint32_t(poly) >= poly_count_) return false;
    uint16_t fl = flags_[poly];
    if ((fl & f.exclude) || (fl & f.require) != f.require) return false;
    if (class_) {
        NavTransition t = NavTransition(class_[poly]);
        if ((t == NavTransition::Drop && !f.allow_drop) || (t == NavTransition::Ladder && !f.allow_ladder) ||
            (t == NavTransition::Unknown && !f.allow_unknown))
            return false;
    }
    return true;
}

bool NavMesh::canMove(int from, int to, const NavFilter& f) const {
    if (!passable(to, f)) return false;
    if (f.one_way_walls && (flags_[from] & kNavFlagFloorBeneathWall) && (flags_[to] & kNavFlagWall)) return false;
    return true;
}

bool NavMesh::pointInPolyXZ(int poly, const Vec3& p, float eps) const {
    Vec3 a = vert(poly, 0), b = vert(poly, 1), c = vert(poly, 2);
    float area = cross2(b.x - a.x, b.z - a.z, c.x - a.x, c.z - a.z);
    if (std::fabs(area) < 1e-10f) return false;
    float s = area > 0 ? 1.0f : -1.0f;
    float w0 = cross2(b.x - p.x, b.z - p.z, c.x - p.x, c.z - p.z) * s;
    float w1 = cross2(c.x - p.x, c.z - p.z, a.x - p.x, a.z - p.z) * s;
    float w2 = cross2(a.x - p.x, a.z - p.z, b.x - p.x, b.z - p.z) * s;
    float tol = -eps * std::fabs(area);
    return w0 >= tol && w1 >= tol && w2 >= tol;
}

float NavMesh::heightAt(int poly, float x, float z) const {
    Vec3 a = vert(poly, 0), b = vert(poly, 1), c = vert(poly, 2);
    float area = cross2(b.x - a.x, b.z - a.z, c.x - a.x, c.z - a.z);
    if (std::fabs(area) < 1e-10f) return centroids_[poly].y;
    float w0 = cross2(b.x - x, b.z - z, c.x - x, c.z - z) / area;
    float w1 = cross2(c.x - x, c.z - z, a.x - x, a.z - z) / area;
    return a.y * w0 + b.y * w1 + c.y * (1.0f - w0 - w1);
}

Vec3 NavMesh::closestPoint(int poly, const Vec3& p) const {
    return geom::closestPointOnTriangle(p, vert(poly, 0), vert(poly, 1), vert(poly, 2));
}

template <typename F>
void NavMesh::forEachInBox(float min_x, float min_z, float max_x, float max_z, F&& fn) const {
    float fx0 = std::floor((min_x - grid_x_) / cell_), fz0 = std::floor((min_z - grid_z_) / cell_);
    float fx1 = std::floor((max_x - grid_x_) / cell_), fz1 = std::floor((max_z - grid_z_) / cell_);
    if (!(fx1 >= 0 && fz1 >= 0 && fx0 < float(grid_nx_) && fz0 < float(grid_nz_))) return;
    uint32_t x0 = fx0 < 0 ? 0 : uint32_t(fx0), z0 = fz0 < 0 ? 0 : uint32_t(fz0);
    uint32_t x1 = fx1 >= float(grid_nx_) ? grid_nx_ - 1 : uint32_t(fx1);
    uint32_t z1 = fz1 >= float(grid_nz_) ? grid_nz_ - 1 : uint32_t(fz1);
    if (++stamp_ == 0) {
        memset(stamps_, 0, sizeof(uint32_t) * poly_count_);
        stamp_ = 1;
    }
    polys_tested_ = 0;
    for (uint32_t z = z0; z <= z1; z++)
        for (uint32_t x = x0; x <= x1; x++) {
            uint32_t c = z * grid_nx_ + x;
            for (uint32_t k = grid_first_[c]; k < grid_first_[c + 1]; k++) {
                uint32_t p = grid_polys_[k];
                if (stamps_[p] == stamp_) continue;
                stamps_[p] = stamp_;
                polys_tested_++;
                fn(p);
            }
        }
}

bool NavMesh::nearestPoly(const Vec3& p, float radius, const NavFilter& f, NavPoint* out) const {
    if (!valid() || !isFinite(p) || !isFinite(radius) || radius < 0) return false;
    int best = -1;
    float best_d2 = radius * radius;
    Vec3 best_pt;
    forEachInBox(p.x - radius, p.z - radius, p.x + radius, p.z + radius, [&](uint32_t poly) {
        if (!passable(int(poly), f)) return;
        Vec3 q = closestPoint(int(poly), p);
        Vec3 d = q - p;
        float d2 = dot(d, d);
        if (d2 < best_d2 || (d2 == best_d2 && (best < 0 || int(poly) < best))) {
            best = int(poly);
            best_d2 = d2;
            best_pt = q;
        }
    });
    if (best < 0) return false;
    if (out) {
        out->pos = best_pt;
        out->poly = best;
    }
    return true;
}

bool NavMesh::projectPoint(const Vec3& p, float max_up, float max_down, const NavFilter& f, NavPoint* out) const {
    if (!valid() || !isFinite(p) || !isFinite(max_up) || !isFinite(max_down) || max_up < 0 || max_down < 0) return false;
    int best = -1;
    float best_score = 1e30f, best_h = 0;
    forEachInBox(p.x, p.z, p.x, p.z, [&](uint32_t poly) {
        if (!passable(int(poly), f) || !pointInPolyXZ(int(poly), p)) return;
        float h = heightAt(int(poly), p.x, p.z);
        float dy = h - p.y;
        if (dy > max_up || -dy > max_down) return;
        float score = std::fabs(dy) + (dy > 0 ? 1e-4f : 0.0f);  // prefer the surface below on ties
        if (score < best_score || (score == best_score && int(poly) < best)) {
            best = int(poly);
            best_score = score;
            best_h = h;
        }
    });
    if (best < 0) return false;
    if (out) {
        out->pos = Vec3(p.x, best_h, p.z);
        out->poly = best;
    }
    return true;
}

// True if `p` lies (within 2 cm) on `from` or on a polygon reached from it across edges that pass
// through p's XZ position (a waypoint on a ladder or drop polygon next to the floor polygon).
bool NavMesh::onFan(int from, const Vec3& p, const NavFilter& f) const {
    int queue[24];
    int head = 0, tail = 0;
    queue[tail++] = from;
    while (head < tail) {
        int q = queue[head++];
        Vec3 c = closestPoint(q, p);
        if (dot(c - p, c - p) < 4e-4f) return true;
        for (uint32_t k = link_first_[q]; k < link_first_[q + 1] && tail < 24; k++) {
            const NavLink& l = links_[k];
            if (!canTraverse(q, l, f)) continue;
            Vec3 a2(l.a.x, 0, l.a.z), b2(l.b.x, 0, l.b.z), p2(p.x, 0, p.z), on, tmp;
            if (geom::closestSegSeg(p2, p2, a2, b2, &tmp, &on) > 1e-6f) continue;
            bool seen = false;
            for (int i = 0; i < tail && !seen; i++) seen = queue[i] == l.to;
            if (!seen) queue[tail++] = l.to;
        }
    }
    return false;
}

bool NavMesh::steep(int poly) const {
    if (poly < 0 || uint32_t(poly) >= poly_count_) return false;
    if (flags_[poly] & kNavFlagWall) return true;
    Vec3 a = vert(poly, 0), b = vert(poly, 1), c = vert(poly, 2);
    float e1x = b.x - a.x, e1z = b.z - a.z, e1y = b.y - a.y, e2x = c.x - a.x, e2z = c.z - a.z, e2y = c.y - a.y;
    float det = e1x * e2z - e1z * e2x;
    float rise = std::fabs(e1y) + std::fabs(e2y);
    if (std::fabs(det) < 1e-6f) return rise > 0.05f;  // vertical (ladder sides)
    float gx = (e1y * e2z - e2y * e1z) / det, gz = (e2y * e1x - e1y * e2x) / det;
    return gx * gx + gz * gz > 1.5f * 1.5f;  // steeper than ~56 degrees
}

// Directional slope of a polygon's plane along the unit XZ direction (ux, uz): dHeight / dDistance.
float NavMesh::slopeAlong(int poly, float ux, float uz) const {
    Vec3 a = vert(poly, 0), b = vert(poly, 1), c = vert(poly, 2);
    float e1x = b.x - a.x, e1z = b.z - a.z, e1y = b.y - a.y, e2x = c.x - a.x, e2z = c.z - a.z, e2y = c.y - a.y;
    float det = e1x * e2z - e1z * e2x;
    if (std::fabs(det) < 1e-10f) return 0.0f;
    float gx = (e1y * e2z - e2y * e1z) / det, gz = (e2y * e1x - e1y * e2x) / det;  // y = gx * x + gz * z + c
    return gx * ux + gz * uz;
}

// Polygons around point `at` reachable from `from` by crossing only edges that pass through `at`
// in XZ (the fan around a vertex, both sides of an edge, ladder polygons standing on it): of those
// containing `probe` in XZ, the one whose surface best matches the segment there (height at the
// probe, then slope along the segment), since several levels can overlap in XZ.
int NavMesh::relocate(int from, const Vec3& at, const Vec3& probe, float ux, float uz, float slope,
                      const NavFilter& f, int* cands, int max_cands) const {
    int queue[24];
    float scores[24];
    int head = 0, tail = 0, nc = 0;
    queue[tail++] = from;
    while (head < tail) {
        int p = queue[head++];
        if (pointInPolyXZ(p, probe, 1e-5f)) {
            float score = std::fabs(heightAt(p, probe.x, probe.z) - probe.y) + 0.25f * std::fabs(slopeAlong(p, ux, uz) - slope);
            int i = -1;  // insertion by score, keep the best max_cands
            if (nc < max_cands) i = nc++;
            else if (score < scores[max_cands - 1]) i = max_cands - 1;
            if (i >= 0) {
                while (i > 0 && score < scores[i - 1]) {
                    scores[i] = scores[i - 1];
                    cands[i] = cands[i - 1];
                    i--;
                }
                scores[i] = score;
                cands[i] = p;
            }
        }
        for (uint32_t k = link_first_[p]; k < link_first_[p + 1] && tail < 24; k++) {
            const NavLink& l = links_[k];
            if (!canTraverse(p, l, f)) continue;
            Vec3 a2(l.a.x, 0, l.a.z), b2(l.b.x, 0, l.b.z), at2(at.x, 0, at.z), on, tmp;
            if (geom::closestSegSeg(at2, at2, a2, b2, &tmp, &on) > 1e-6f) continue;  // edge does not touch `at`
            bool seen = false;
            for (int i = 0; i < tail && !seen; i++) seen = queue[i] == l.to;
            if (!seen) queue[tail++] = l.to;
        }
    }
    return nc;
}

bool NavMesh::raycast(const NavPoint& start, const Vec3& end, const NavFilter& f, NavRaycastHit* out,
                      uint32_t max_polys) const {
    if (!valid() || start.poly < 0 || uint32_t(start.poly) >= poly_count_ || !isFinite(start.pos) || !isFinite(end) ||
        !passable(start.poly, f))
        return false;
    // A start on a vertex/edge shared by several polygons (always the case for waypoints, which sit
    // on portal vertices, and for overlapping levels): walk from each polygon the segment can begin
    // in and keep the walk that reaches the end, or else gets furthest.
    float dx = end.x - start.pos.x, dz = end.z - start.pos.z, len = std::sqrt(dx * dx + dz * dz);
    if (len < 1e-5f) {
        // Vertical segment (a ladder climb): valid if one polygon of the fan around this XZ point
        // carries both ends (within 2 cm), or if the ends are on the same level anyway.
        NavRaycastHit h;
        h.point = end;
        h.last_poly = start.poly;
        h.polys_visited = 1;
        h.reached = std::fabs(end.y - start.pos.y) <= 0.6f;
        int queue[24];
        int head = 0, tail = 0;
        queue[tail++] = start.poly;
        bool on_start = false;
        while (head < tail && !h.reached) {
            int p = queue[head++];
            Vec3 c0 = closestPoint(p, start.pos), c1 = closestPoint(p, end);
            on_start |= dot(c0 - start.pos, c0 - start.pos) < 4e-4f;
            if (on_start && dot(c1 - end, c1 - end) < 4e-4f) {  // stacked ladder polygons count together
                h.reached = true;
                h.last_poly = p;
            }
            for (uint32_t k = link_first_[p]; k < link_first_[p + 1] && tail < 24; k++) {
                const NavLink& l = links_[k];
                if (!canTraverse(p, l, f)) continue;
                Vec3 a2(l.a.x, 0, l.a.z), b2(l.b.x, 0, l.b.z), at2(start.pos.x, 0, start.pos.z), on, tmp;
                if (geom::closestSegSeg(at2, at2, a2, b2, &tmp, &on) > 1e-6f) continue;
                bool seen = false;
                for (int i = 0; i < tail && !seen; i++) seen = queue[i] == l.to;
                if (!seen) queue[tail++] = l.to;
            }
        }
        h.fraction = h.reached ? 1.0f : 0.0f;
        if (!h.reached) h.point = start.pos;
        if (out) *out = h;
        return true;
    }
    int cands[4];
    int nc = 0;
    if (len > 1e-9f) {
        float ux = dx / len, uz = dz / len, slope = (end.y - start.pos.y) / len;
        float pt = std::fmin(2e-3f / len, 0.5f);
        Vec3 probe(start.pos.x + dx * pt, start.pos.y + (end.y - start.pos.y) * pt, start.pos.z + dz * pt);
        nc = relocate(start.poly, start.pos, probe, ux, uz, slope, f, cands, 4);
    }
    if (nc == 0) {
        cands[0] = start.poly;
        nc = 1;
    }
    NavRaycastHit best;
    bool have = false;
    for (int i = 0; i < nc; i++) {
        NavRaycastHit h;
        walk(cands[i], start.pos, end, f, max_polys, &h);
        if (!have || (h.reached && !best.reached) || (h.reached == best.reached && h.fraction > best.fraction)) {
            best = h;
            have = true;
        }
        if (best.reached) break;
    }
    if (out) *out = best;
    return true;
}

void NavMesh::walk(int first, const Vec3& from, const Vec3& end, const NavFilter& f, uint32_t max_polys,
                   NavRaycastHit* out) const {
    NavPoint start;
    start.pos = from;
    start.poly = first;
    NavRaycastHit h;
    int cur = start.poly;
    const float sx = start.pos.x, sz = start.pos.z, dx = end.x - sx, dz = end.z - sz;
    const float len = std::sqrt(dx * dx + dz * dz);
    const float sy = start.pos.y, dy = end.y - start.pos.y;  // expected height along the segment
    const float ux = len > 1e-9f ? dx / len : 0.0f, uz = len > 1e-9f ? dz / len : 0.0f;
    const float slope = len > 1e-9f ? dy / len : 0.0f;
    const float kLevelTolerance = 0.6f;  // surface vs. segment height at the end
    const float kEdgeGrace = 0.01f;      // a segment may graze up to 1 cm outside a border edge
    float t_cur = 0;
    int stalls = 0;
    auto finish = [&](bool reached, float t, const Vec3& normal) {
        float px = sx + dx * t, pz = sz + dz * t;
        h.reached = reached;
        h.fraction = t;
        h.point = Vec3(px, heightAt(cur, px, pz), pz);
        h.normal = normal;
        h.last_poly = cur;
        *out = h;
    };
    auto relocateAt = [&](float t) {
        float px = sx + dx * t, pz = sz + dz * t;
        float probe_t = len > 1e-9f ? t + std::fmin(2e-3f / len, (1.0f - t) * 0.5f) : t;
        Vec3 at(px, sy + dy * t, pz);
        Vec3 probe(sx + dx * probe_t, sy + dy * probe_t, sz + dz * probe_t);
        int c[1];
        return relocate(cur, at, probe, ux, uz, slope, f, c, 1) ? c[0] : -1;
    };
    for (uint32_t step = 0; step < max_polys; step++) {
        h.polys_visited++;
        Vec3 v[3] = {vert(cur, 0), vert(cur, 1), vert(cur, 2)};
        float area = cross2(v[1].x - v[0].x, v[1].z - v[0].z, v[2].x - v[0].x, v[2].z - v[0].z);
        if (std::fabs(area) < 1e-6f) {
            // Vertical / degenerate in XZ (ladders, walls): no area to walk; continue into the
            // neighbour the segment enters at this point, or stop.
            int next = stalls < 4 ? relocateAt(t_cur) : -1;
            stalls++;
            if (next >= 0 && next != cur) {
                cur = next;
                continue;
            }
            finish(false, t_cur, Vec3(0, 0, 0));
            return;
        }
        float sgn = area > 0 ? 1.0f : -1.0f;
        // Cyrus-Beck over the three edges. A border edge (no usable link at the crossing) only stops
        // the walk once the segment is kEdgeGrace beyond it.
        float best_eff = 2.0f, best_t = 2.0f;
        int best_k = -1, best_next = -1;
        Vec3 best_n;
        for (int k = 0; k < 3; k++) {
            const Vec3& a = v[k];
            const Vec3& b = v[(k + 1) % 3];
            float ex = b.x - a.x, ez = b.z - a.z;
            float el = std::sqrt(ex * ex + ez * ez);
            float nx = ez * sgn, nz = -ex * sgn;  // outward normal (length el)
            float den = nx * dx + nz * dz;
            if (den <= 1e-12f || el < 1e-9f) continue;
            float t = (nx * (a.x - sx) + nz * (a.z - sz)) / den;
            if (t < t_cur) t = t_cur;
            if (t >= best_eff) continue;
            float px = sx + dx * t, pz = sz + dz * t;
            int next = -1;
            float next_score = 1e30f, want_y = sy + dy * t;
            for (uint32_t li = link_first_[cur]; li < link_first_[cur + 1]; li++) {
                const NavLink& l = links_[li];
                if (l.edge != k || !canTraverse(cur, l, f)) continue;
                float lx = l.b.x - l.a.x, lz = l.b.z - l.a.z, len2 = lx * lx + lz * lz;
                float u = len2 > 1e-12f ? ((px - l.a.x) * lx + (pz - l.a.z) * lz) / len2 : 0.0f;
                float tol = len2 > 1e-12f ? 1e-3f / std::sqrt(len2) : 0.0f;
                if (u < -tol || u > 1 + tol) continue;
                float score = std::fabs(heightAt(l.to, px, pz) - want_y);  // overlapping portals: keep the level
                if (score < next_score) {
                    next_score = score;
                    next = l.to;
                }
            }
            float eff = next >= 0 ? t : t + kEdgeGrace / (den / el);
            if (eff < best_eff) {
                best_eff = eff;
                best_t = t;
                best_k = k;
                best_next = next;
                best_n = Vec3(nx / el, 0, nz / el);
            }
        }
        if (best_k < 0 || best_eff >= 1.0f) {  // the end lies in this polygon (or within the grace)
            float hy = heightAt(cur, end.x, end.z);
            if (std::fabs(hy - end.y) <= kLevelTolerance || onFan(cur, end, f)) finish(true, 1.0f, Vec3(0, 0, 0));
            else finish(false, t_cur, Vec3(0, 0, 0));  // same XZ, other level
            return;
        }
        // No progress (leaving through a vertex): step around the point first.
        if (len > 1e-9f && (best_t - t_cur) * len < 1e-5f && stalls < 4) {
            stalls++;
            int next = relocateAt(best_t);
            if (next >= 0 && next != cur) {
                cur = next;
                t_cur = best_t;
                continue;
            }
        } else if ((best_t - t_cur) * len >= 1e-5f) {
            stalls = 0;
        }
        if (best_next < 0) {
            // Grazing a corner vertex of the walkable area on the wrong side by float noise: continue
            // around that vertex if the segment carries on into a polygon there.
            const Vec3& ea = v[best_k];
            const Vec3& eb = v[(best_k + 1) % 3];
            float px = sx + dx * best_t, pz = sz + dz * best_t;
            const Vec3* corner = nullptr;
            if ((px - ea.x) * (px - ea.x) + (pz - ea.z) * (pz - ea.z) < 1e-4f) corner = &ea;
            else if ((px - eb.x) * (px - eb.x) + (pz - eb.z) * (pz - eb.z) < 1e-4f) corner = &eb;
            if (corner && stalls < 4 && len > 1e-9f) {
                stalls++;
                float probe_t = best_t + std::fmin(2e-3f / len, (1.0f - best_t) * 0.5f);
                Vec3 probe(corner->x + dx * (probe_t - best_t), sy + dy * probe_t, corner->z + dz * (probe_t - best_t));
                int c[1];
                if (relocate(cur, *corner, probe, ux, uz, slope, f, c, 1) && c[0] != cur) {
                    cur = c[0];
                    t_cur = best_t;
                    continue;
                }
            }
            finish(false, best_t, best_n);
            return;
        }
        cur = best_next;
        t_cur = best_t;
    }
    finish(false, t_cur, Vec3(0, 0, 0));
}

}  // namespace ds
