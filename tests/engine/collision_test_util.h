// Synthetic collision worlds built in memory (no game data) and a brute-force reference that tests
// every triangle without the grid. Shared by the collision tests, the benchmark and the example.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <numeric>
#include <vector>

#include "engine/assets/scene_file.h"
#include "engine/collision/collision_geometry.h"
#include "engine/collision/collision_query.h"

namespace coltest {

using ds::Vec3;

struct TestWorld {
    std::vector<float> verts;
    std::vector<dsf::CollTriangle> tris;
    std::vector<uint32_t> offsets, indices;
    std::vector<float> nav_verts;
    std::vector<dsf::NavTriangle> nav_tris;
    dsf::CollisionInfo info{};
    dsf::FileHeader file_header{};  // what a collision.dsc would start with (parseCollisionBvh binds to it)
    std::vector<dsf::CollPart> parts;   // one per part index used by a triangle (built by finish)
    std::vector<uint32_t> part_flags;   // set before finish: flags of part i (dsf::kCollPart*)
    ds::CollisionData data;

    uint32_t vertex(const Vec3& p) {
        verts.push_back(p.x);
        verts.push_back(p.y);
        verts.push_back(p.z);
        return uint32_t(verts.size() / 3 - 1);
    }
    void tri(const Vec3& a, const Vec3& b, const Vec3& c, uint16_t part = 0, uint8_t material = 0) {
        dsf::CollTriangle t{};
        t.v[0] = vertex(a);
        t.v[1] = vertex(b);
        t.v[2] = vertex(c);
        t.part = part;
        t.material = material;
        Vec3 n = ds::normalize(ds::cross(b - a, c - a));
        t.flags = std::fabs(n.y) >= 0.6427876f ? 1 : 0;  // walkable either way up (converter uses n.y >= cos 50)
        if (n.y < 0) t.flags = 0;
        tris.push_back(t);
    }
    // Quad a-b-c-d (counter-clockwise seen from the side the normal points to).
    void quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, uint16_t part = 0, uint8_t material = 0) {
        tri(a, b, c, part, material);
        tri(a, c, d, part, material);
    }
    // Axis-aligned closed box (outward normals).
    void box(const Vec3& lo, const Vec3& hi, uint16_t part = 0) {
        Vec3 p[8] = {{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z},
                     {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}};
        quad(p[4], p[7], p[6], p[5], part);  // top (+y)
        quad(p[0], p[1], p[2], p[3], part);  // bottom (-y)
        quad(p[0], p[4], p[5], p[1], part);  // -z
        quad(p[3], p[2], p[6], p[7], part);  // +z
        quad(p[0], p[3], p[7], p[4], part);  // -x
        quad(p[1], p[5], p[6], p[2], part);  // +x
    }

    // Builds the XZ grid exactly like the converter (every triangle in every cell its XZ bounds touch).
    void finish(float cell = 4.0f) {
        float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
        for (size_t i = 0; i < verts.size(); i += 3)
            for (int k = 0; k < 3; k++) {
                mn[k] = std::fmin(mn[k], verts[i + k]);
                mx[k] = std::fmax(mx[k], verts[i + k]);
            }
        info = dsf::CollisionInfo{};
        memcpy(info.bounds_min, mn, sizeof(mn));
        memcpy(info.bounds_max, mx, sizeof(mx));
        info.grid_origin[0] = std::floor(mn[0] / cell) * cell;
        info.grid_origin[1] = std::floor(mn[2] / cell) * cell;
        info.grid_cell = cell;
        info.grid_nx = uint32_t(std::floor((mx[0] - info.grid_origin[0]) / cell)) + 1;
        info.grid_nz = uint32_t(std::floor((mx[2] - info.grid_origin[1]) / cell)) + 1;
        std::vector<std::vector<uint32_t>> cells(info.grid_nx * info.grid_nz);
        for (uint32_t t = 0; t < tris.size(); t++) {
            float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
            for (int k = 0; k < 3; k++) {
                const float* v = &verts[3 * tris[t].v[k]];
                x0 = std::fmin(x0, v[0]);
                x1 = std::fmax(x1, v[0]);
                z0 = std::fmin(z0, v[2]);
                z1 = std::fmax(z1, v[2]);
            }
            int gx0 = int(std::floor((x0 - info.grid_origin[0]) / cell)), gx1 = int(std::floor((x1 - info.grid_origin[0]) / cell));
            int gz0 = int(std::floor((z0 - info.grid_origin[1]) / cell)), gz1 = int(std::floor((z1 - info.grid_origin[1]) / cell));
            for (int z = gz0; z <= gz1; z++)
                for (int x = gx0; x <= gx1; x++)
                    if (x >= 0 && z >= 0 && x < int(info.grid_nx) && z < int(info.grid_nz))
                        cells[size_t(z) * info.grid_nx + size_t(x)].push_back(t);
        }
        offsets.assign(1, 0);
        indices.clear();
        for (auto& c : cells) {
            indices.insert(indices.end(), c.begin(), c.end());
            offsets.push_back(uint32_t(indices.size()));
        }
        file_header = dsf::FileHeader{};
        file_header.magic = dsf::kCollisionMagic;
        file_header.version = dsf::kCollisionVersion;
        file_header.header_size = sizeof(dsf::FileHeader);
        file_header.meta_crc32 = ds::crc32(verts.data(), uint32_t(verts.size() * 4)) ^
                                 ds::crc32(tris.data(), uint32_t(tris.size() * sizeof(dsf::CollTriangle)));
        uint32_t part_count = 0;
        for (const auto& t : tris) part_count = std::max(part_count, uint32_t(t.part) + 1);
        parts.assign(part_count, dsf::CollPart{});
        for (uint32_t i = 0; i < part_count; i++) {
            snprintf(parts[i].name, sizeof(parts[i].name), "part%u", i);
            parts[i].env_index = -1;
            parts[i].flags = i < part_flags.size() ? part_flags[i] : 0;
            for (int k = 0; k < 3; k++) {
                parts[i].aabb_min[k] = 1e30f;
                parts[i].aabb_max[k] = -1e30f;
            }
        }
        for (const auto& t : tris)  // like the converter: bounds of the part's vertices
            for (int j = 0; j < 3; j++)
                for (int k = 0; k < 3; k++) {
                    float x = verts[3 * size_t(t.v[j]) + size_t(k)];
                    parts[t.part].aabb_min[k] = std::fmin(parts[t.part].aabb_min[k], x);
                    parts[t.part].aabb_max[k] = std::fmax(parts[t.part].aabb_max[k], x);
                }
        data = ds::CollisionData();
        data.data = reinterpret_cast<uint8_t*>(&file_header);
        data.parts = parts.empty() ? nullptr : parts.data();
        data.part_count = part_count;
        data.size = sizeof(file_header);
        data.info = &info;
        data.vertices = verts.data();
        data.vertex_count = uint32_t(verts.size() / 3);
        data.triangles = tris.data();
        data.triangle_count = uint32_t(tris.size());
        data.grid_offsets = offsets.data();
        data.grid_indices = indices.data();
        data.grid_index_count = uint32_t(indices.size());
        data.nav_vertices = nav_verts.empty() ? nullptr : nav_verts.data();
        data.nav_vertex_count = uint32_t(nav_verts.size() / 3);
        data.nav_triangles = nav_tris.empty() ? nullptr : nav_tris.data();
        data.nav_triangle_count = uint32_t(nav_tris.size());
    }
};

// collision.bvh for any collision data, built exactly like tools/asset_converter/dsconv/bvh.py
// (same splits, same float32 origin/step, same outward rounding, same container layout), so a real
// map's file can be compared byte for byte. `meta_crc` is the collision FileHeader's meta_crc32.
// `median`: the converter's split before 2026-12-10 (half the triangles each side), which bundles
// built earlier still carry.
inline std::vector<uint8_t> buildBvhFile(const ds::CollisionData& d, uint32_t meta_crc, uint32_t leaf_size = 4,
                                         bool median = false) {
    const uint32_t n = d.triangle_count;
    std::vector<double> tmn(3 * size_t(n)), tmx(3 * size_t(n)), cen(3 * size_t(n));
    double gmn[3] = {1e300, 1e300, 1e300}, gmx[3] = {-1e300, -1e300, -1e300};
    for (uint32_t t = 0; t < n; t++)
        for (int k = 0; k < 3; k++) {
            double lo = 1e300, hi = -1e300;
            for (int v = 0; v < 3; v++) {
                double x = d.vertices[3 * d.triangles[t].v[v] + k];
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
            tmn[3 * t + k] = lo;
            tmx[3 * t + k] = hi;
            cen[3 * t + k] = (lo + hi) * 0.5;
            gmn[k] = std::min(gmn[k], lo);
            gmx[k] = std::max(gmx[k], hi);
        }
    float origin[3], step[3];
    for (int k = 0; k < 3; k++) {
        origin[k] = float(gmn[k] - 0.01);
        double extent = std::max(gmx[k] - double(origin[k]) + 0.01, 1e-3);
        step[k] = float(extent / 65535.0);
    }
    struct Node {
        double mn[3], mx[3];
        uint32_t data;
    };
    std::vector<Node> nodes;
    std::vector<uint32_t> order(n);
    std::iota(order.begin(), order.end(), 0u);
    std::function<uint32_t(uint32_t, uint32_t)> build = [&](uint32_t lo, uint32_t hi) -> uint32_t {
        uint32_t node = uint32_t(nodes.size());
        Node nd{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}, 0};
        double cmn[3] = {1e300, 1e300, 1e300}, cmx[3] = {-1e300, -1e300, -1e300};
        for (uint32_t i = lo; i < hi; i++)
            for (int k = 0; k < 3; k++) {
                nd.mn[k] = std::min(nd.mn[k], tmn[3 * order[i] + k]);
                nd.mx[k] = std::max(nd.mx[k], tmx[3 * order[i] + k]);
                cmn[k] = std::min(cmn[k], cen[3 * order[i] + k]);
                cmx[k] = std::max(cmx[k], cen[3 * order[i] + k]);
            }
        nodes.push_back(nd);
        uint32_t count = hi - lo;
        if (count <= leaf_size) {
            nodes[node].data = dsf::kBvhLeafBit | (count << 24) | lo;
            return node;
        }
        int axis = 0;  // numpy argmax: the first of equal maxima
        for (int k = 1; k < 3; k++)
            if (cmx[k] - cmn[k] > cmx[axis] - cmn[axis]) axis = k;
        std::stable_sort(order.begin() + lo, order.begin() + hi,
                         [&](uint32_t x, uint32_t y) { return cen[3 * x + axis] < cen[3 * y + axis]; });
        uint32_t mid = median ? (lo + hi) / 2
                              : lo + ((count + leaf_size - 1) / leaf_size + 1) / 2 * leaf_size;  // leaf-aligned (bvh.py)
        build(lo, mid);
        uint32_t right = build(mid, hi);
        nodes[node].data = right;
        return node;
    };
    build(0, n);
    // container: header, 3 section entries, BVHH / BVHN / BVHT payloads (4-byte aligned)
    dsf::BvhHeader bh{};
    memcpy(bh.origin, origin, sizeof(origin));
    memcpy(bh.step, step, sizeof(step));
    bh.node_count = uint32_t(nodes.size());
    bh.triangle_count = n;
    bh.collision_meta_crc = meta_crc;
    bh.leaf_size = leaf_size;
    std::vector<dsf::BvhNode> qn(nodes.size());
    for (size_t i = 0; i < nodes.size(); i++) {
        for (int k = 0; k < 3; k++) {
            double a = std::floor((nodes[i].mn[k] - double(origin[k])) / double(step[k])) - 1;
            double b = std::ceil((nodes[i].mx[k] - double(origin[k])) / double(step[k])) + 1;
            qn[i].mn[k] = uint16_t(std::min(std::max(a, 0.0), 65535.0));
            qn[i].mx[k] = uint16_t(std::min(std::max(b, 0.0), 65535.0));
        }
        qn[i].data = nodes[i].data;
    }
    const uint32_t sizes[3] = {uint32_t(sizeof(bh)), uint32_t(qn.size() * sizeof(dsf::BvhNode)), n * 4u};
    const uint32_t counts[3] = {1, uint32_t(qn.size()), n};
    const uint32_t types[3] = {dsf::kSecBvhHeader, dsf::kSecBvhNodes, dsf::kSecBvhTriangles};
    const void* src[3] = {&bh, qn.data(), order.data()};
    uint32_t off = sizeof(dsf::FileHeader) + 3 * sizeof(dsf::SectionEntry), offs[3];
    for (int i = 0; i < 3; i++) {
        off = (off + 3) & ~3u;
        offs[i] = off;
        off += sizes[i];
    }
    uint32_t meta_end = (off + 3) & ~3u;
    std::vector<uint8_t> out(meta_end, 0);
    for (int i = 0; i < 3; i++) {
        dsf::SectionEntry e{types[i], offs[i], sizes[i], counts[i]};
        memcpy(&out[sizeof(dsf::FileHeader) + i * sizeof(e)], &e, sizeof(e));
        memcpy(&out[offs[i]], src[i], sizes[i]);
    }
    dsf::FileHeader fh{};
    fh.magic = dsf::kBvhMagic;
    fh.version = dsf::kBvhVersion;
    fh.header_size = sizeof(dsf::FileHeader);
    fh.file_size = meta_end;
    fh.section_count = 3;
    fh.section_table_offset = sizeof(dsf::FileHeader);
    fh.meta_end = meta_end;
    fh.meta_crc32 = ds::crc32(out.data() + sizeof(fh), meta_end - uint32_t(sizeof(fh)));
    memcpy(out.data(), &fh, sizeof(fh));
    return out;
}

// A parsed BVH for a test world (owns the file bytes).
struct TestBvh {
    std::vector<uint8_t> file;
    ds::CollisionBvh bvh;
    ds::LoadError error = ds::LoadError::None;
    explicit TestBvh(const TestWorld& w, uint32_t leaf_size = 4) {
        file = buildBvhFile(w.data, w.file_header.meta_crc32, leaf_size);
        error = ds::parseCollisionBvh(file.data(), uint32_t(file.size()), w.data, &bvh);
    }
};

// Brute force over all triangles: earliest capsule contact using the same exact primitive (checks
// the grid traversal), or -1. Start overlaps are reported as 0.
inline float bruteSweep(const ds::CollisionData& d, const Vec3& a, const Vec3& b, float r, const Vec3& delta,
                        uint32_t* tri_out) {
    float best = 2;
    uint32_t best_tri = 0xFFFFFFFFu;
    float len = ds::length(delta);
    for (uint32_t t = 0; t < d.triangle_count; t++) {
        Vec3 va = ds::vec3(d.vertices + 3 * d.triangles[t].v[0]);
        Vec3 vb = ds::vec3(d.vertices + 3 * d.triangles[t].v[1]);
        Vec3 vc = ds::vec3(d.vertices + 3 * d.triangles[t].v[2]);
        Vec3 n = ds::cross(vb - va, vc - va);
        float nl = ds::length(n);
        if (!(nl > 1e-12f)) continue;
        n = n * (1.0f / nl);
        Vec3 s, q;
        float d2 = ds::geom::closestSegTri(a, b, va, vb, vc, &s, &q);
        float lim = r + 1e-4f;
        if (d2 < lim * lim) {
            float dist = std::sqrt(d2);
            Vec3 nrm = dist > 1e-6f ? (s - q) * (1.0f / dist) : (ds::dot((a + b) * 0.5f - va, n) >= 0 ? n : -n);
            if (dist > 1e-6f && std::fabs(ds::dot(nrm, n)) > 0.9999f) nrm = ds::dot(nrm, n) > 0 ? n : -n;
            if (len > 1e-9f && ds::dot(delta, nrm) < -1e-5f * len && 0.0f < best) {
                best = 0;
                best_tri = t;
            }
            continue;
        }
        if (len <= 1e-9f) continue;
        ds::geom::SweepContact c;
        ds::geom::sweepCapsuleTriangle(a, b, r, delta, va, vb, vc, n, true, &c);
        if (c.t <= 1 && (c.t < best || (c.t == best && t < best_tri))) {
            best = c.t;
            best_tri = t;
        }
    }
    if (tri_out) *tri_out = best_tri;
    return best <= 1 ? best : -1.0f;
}

// Sampling reference for one triangle: first t where the capsule comes within r (fine steps then
// bisection on the exact distance). Independent of the analytic sweep code.
inline float sampledSweepTriangle(const Vec3& a, const Vec3& b, float r, const Vec3& delta, const Vec3& va,
                                  const Vec3& vb, const Vec3& vc, int steps = 4000) {
    auto dist = [&](float t) {
        Vec3 s, q;
        return std::sqrt(ds::geom::closestSegTri(a + delta * t, b + delta * t, va, vb, vc, &s, &q));
    };
    if (dist(0) <= r) return 0;
    float prev = 0;
    for (int i = 1; i <= steps; i++) {
        float t = float(i) / float(steps);
        if (dist(t) <= r) {
            float lo = prev, hi = t;
            for (int k = 0; k < 40; k++) {
                float m = (lo + hi) * 0.5f;
                (dist(m) <= r ? hi : lo) = m;
            }
            return hi;
        }
        prev = t;
    }
    return -1;
}

}  // namespace coltest
