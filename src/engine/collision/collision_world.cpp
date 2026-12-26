#include "collision_world.h"
#include "../core/finite.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace ds {

bool CollisionWorld::init(const CollisionData* data) {
    shutdown();
    if (!data || !data->info) return false;
    stamps_ = static_cast<uint32_t*>(calloc(data->triangle_count ? data->triangle_count : 1, sizeof(uint32_t)));
    removed_ = static_cast<uint8_t*>(calloc(data->part_count ? data->part_count : 1, 1));
    if (!stamps_ || !removed_) {
        free(stamps_);
        free(removed_);
        stamps_ = nullptr;
        removed_ = nullptr;
        return false;
    }
    data_ = data;
    stamp_ = 0;
    return true;
}

bool CollisionWorld::useBvh(const CollisionBvh* bvh) {
    if (!data_ || !bvh || !bvh->nodes || bvh->triangle_count != data_->triangle_count) return false;
    bvh_ = bvh;
    free(stamps_);  // a triangle sits in one leaf only
    stamps_ = nullptr;
    return true;
}

void CollisionWorld::shutdown() {
    for (uint32_t i = 0; i < vertical_count_; ++i) setVerticalOffset(vertical_parts_[i], 0);
    for (uint32_t i = 0; i < kMaxVerticalParts; ++i) { vertical_parts_[i] = UINT32_MAX; vertical_offsets_[i] = 0; }
    vertical_count_ = 0;
    if (disabled_ && data_) {
        for (uint32_t p = 0; p < data_->part_count; p++)
            if (disabled_[p]) setPartEnabled(p, true);  // leave the data as it was loaded
    }
    if (prepared_ && data_)
        for (uint32_t p = 0; p < data_->part_count; ++p) free(prepared_[p]);
    free(prepared_);
    prepared_ = nullptr;
    free(disabled_);
    free(range_first_);
    free(range_last_);
    free(owner_);
    disabled_ = nullptr;
    range_first_ = range_last_ = nullptr;
    owner_ = nullptr;
    free(stamps_);
    stamps_ = nullptr;
    free(removed_);
    removed_ = nullptr;
    bvh_ = nullptr;
    data_ = nullptr;
}

uint32_t CollisionWorld::partFlags(uint32_t part) const {
    return data_ && data_->parts && part < data_->part_count ? data_->parts[part].flags : 0;
}

bool CollisionWorld::partEnabled(uint32_t part) const {
    return data_ && part < data_->part_count && !(disabled_ && disabled_[part]) && !partRemoved(part);
}

// Vertex index range of `part` and whether the part owns every vertex in it (ranges and owners for
// all parts in one pass over the triangles, on first use).
bool CollisionWorld::partVertexRange(uint32_t part, uint32_t* first, uint32_t* last) {
    constexpr uint16_t kUnowned = 0xFFFF, kShared = 0xFFFE;
    const CollisionData& d = *data_;
    if (!range_first_) {
        if (d.part_count >= kShared) return false;
        range_first_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * d.part_count));
        range_last_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * d.part_count));
        owner_ = static_cast<uint16_t*>(malloc(sizeof(uint16_t) * (d.vertex_count ? d.vertex_count : 1)));
        if (!range_first_ || !range_last_ || !owner_) {
            free(range_first_);
            free(range_last_);
            free(owner_);
            range_first_ = range_last_ = nullptr;
            owner_ = nullptr;
            return false;
        }
        for (uint32_t p = 0; p < d.part_count; p++) {
            range_first_[p] = 0xFFFFFFFFu;
            range_last_[p] = 0;
        }
        for (uint32_t v = 0; v < d.vertex_count; v++) owner_[v] = kUnowned;
        for (uint32_t t = 0; t < d.triangle_count; t++) {
            const dsf::CollTriangle& tr = d.triangles[t];
            if (tr.part >= d.part_count) continue;
            for (int k = 0; k < 3; k++) {
                const uint32_t v = tr.v[k];
                if (v < range_first_[tr.part]) range_first_[tr.part] = v;
                if (v > range_last_[tr.part]) range_last_[tr.part] = v;
                owner_[v] = owner_[v] == kUnowned || owner_[v] == tr.part ? uint16_t(tr.part) : kShared;
            }
        }
    }
    if (part >= d.part_count || range_first_[part] == 0xFFFFFFFFu) return false;
    for (uint32_t v = range_first_[part]; v <= range_last_[part]; v++)
        if (owner_[v] != part && owner_[v] != kUnowned) return false;
    *first = range_first_[part];
    *last = range_last_[part];
    return true;
}

// Vertex range of a part that owns it exclusively, without allocating when the ownership table
// has not been built (one pass over the triangles instead).
bool CollisionWorld::removalRange(uint32_t part, uint32_t* first, uint32_t* last) {
    if (range_first_) return partVertexRange(part, first, last);
    const CollisionData& d = *data_;
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
    for (uint32_t t = 0; t < d.triangle_count; t++) {
        if (d.triangles[t].part != part) continue;
        for (int k = 0; k < 3; k++) {
            const uint32_t v = d.triangles[t].v[k];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
    }
    if (lo == 0xFFFFFFFFu) return false;
    for (uint32_t t = 0; t < d.triangle_count; t++) {
        if (d.triangles[t].part == part) continue;
        for (int k = 0; k < 3; k++) {
            const uint32_t v = d.triangles[t].v[k];
            if (v >= lo && v <= hi) return false;
        }
    }
    *first = lo;
    *last = hi;
    return true;
}

bool CollisionWorld::preparePartRemoval(uint32_t part) {
    uint32_t first, last;
    return data_ && part < data_->part_count && (partRemoved(part) || partVertexRange(part, &first, &last));
}

bool CollisionWorld::removePart(uint32_t part) {
    if (!data_ || part >= data_->part_count || verticalSlot(part) >= 0) return false;
    if (removed_[part]) return true;
    uint32_t first, last;
    if (!removalRange(part, &first, &last)) return false;
    const bool moved = disabled_ && disabled_[part];  // setPartEnabled(false) already moved the vertices
    if (disabled_) {
        free(disabled_[part]);
        disabled_[part] = nullptr;
    }
    if (prepared_) {
        free(prepared_[part]);
        prepared_[part] = nullptr;
    }
    if (!moved) {
        float* v = const_cast<float*>(data_->vertices);
        for (size_t i = 3 * size_t(first) + 1; i < 3 * size_t(last) + 3; i += 3) v[i] -= 100000.0f;
    }
    removed_[part] = 1;
    return true;
}

bool CollisionWorld::preparePartDisable(uint32_t part) {
    if (!data_ || part >= data_->part_count) return false;
    if (!partEnabled(part) || (prepared_ && prepared_[part])) return true;
    uint32_t first, last;
    if (!partVertexRange(part, &first, &last)) return false;
    if (!disabled_) disabled_ = static_cast<float**>(calloc(data_->part_count, sizeof(float*)));
    if (!prepared_) prepared_ = static_cast<float**>(calloc(data_->part_count, sizeof(float*)));
    if (!disabled_ || !prepared_) return false;
    prepared_[part] = static_cast<float*>(malloc(sizeof(float) * 3 * size_t(last - first + 1)));
    return prepared_[part] != nullptr;
}

bool CollisionWorld::coversVerticalTravel(const CollisionBvh& bvh,uint32_t part,float low,float high) const {
    if (!data_ || part>=data_->part_count || !bvh.header || !bvh.nodes || !bvh.triangles ||
        bvh.triangle_count!=data_->triangle_count || !ds::isFinite(low) || !ds::isFinite(high) || low>high) return false;
    bool found=false;
    for (uint32_t i=0;i<bvh.node_count;++i) {
        const auto& node=bvh.nodes[i];
        if (!(node.data&dsf::kBvhLeafBit)) continue;
        const uint32_t first=node.data&0xffffff, count=(node.data>>24)&0x7f;
        for (uint32_t j=first;j<first+count;++j) {
            const auto& tri=data_->triangles[bvh.triangles[j]];
            if (tri.part!=part) continue;
            found=true;
            const float floor=bvh.header->origin[1]+node.mn[1]*bvh.header->step[1];
            const float ceiling=bvh.header->origin[1]+node.mx[1]*bvh.header->step[1];
            for (uint32_t v : tri.v) {
                const float y=data_->vertices[3*v+1];
                if (y+low<floor || y+high>ceiling) return false;
            }
        }
    }
    return found;
}

int CollisionWorld::verticalSlot(uint32_t part) const {
    for (uint32_t i = 0; i < vertical_count_; ++i)
        if (vertical_parts_[i] == part) return int(i);
    return -1;
}

bool CollisionWorld::bindVerticalPart(uint32_t part) {
    if (verticalSlot(part) >= 0) return true;
    if (vertical_count_ >= kMaxVerticalParts) return false;
    if (!(partFlags(part) & dsf::kCollPartDoor) || !setPartEnabled(part, true) || !preparePartDisable(part))
        return false;
    const uint32_t lo = range_first_[part], hi = range_last_[part];
    std::memcpy(prepared_[part], data_->vertices + size_t(lo)*3, sizeof(float)*3*(hi-lo+1));
    vertical_parts_[vertical_count_] = part;
    vertical_offsets_[vertical_count_] = 0;
    ++vertical_count_;
    return true;
}

float CollisionWorld::verticalOffset(uint32_t part) const {
    const int slot = verticalSlot(part);
    return slot < 0 ? 0.f : vertical_offsets_[slot];
}

bool CollisionWorld::setVerticalOffset(uint32_t part, float y) {
    const int slot = verticalSlot(part);
    if (slot < 0 || !ds::isFinite(y)) return false;
    const int turned = turnedSlot(part);
    if (y == vertical_offsets_[slot] && turned < 0) return true;
    const uint32_t lo = range_first_[part], hi = range_last_[part];
    auto* v = const_cast<float*>(data_->vertices);
    for (uint32_t i = lo; i <= hi; ++i) {
        if (owner_[i] != part) continue;
        const float* from = prepared_[part] + size_t(i-lo)*3;
        if (turned >= 0) { v[size_t(i)*3] = from[0]; v[size_t(i)*3+2] = from[2]; }
        v[size_t(i)*3+1] = from[1] + y;
    }
    if (turned >= 0) turned_[turned] = turned_[--turned_count_];
    vertical_offsets_[slot] = y;
    return true;
}

bool CollisionWorld::setPartTurn(uint32_t part, float x, float z, float sine, float cosine, float y) {
    const int slot = verticalSlot(part);
    if (slot < 0 || !ds::isFinite(x + z + sine + cosine + y)) return false;
    int turned = turnedSlot(part);
    if (turned < 0) {
        if (turned_count_ >= kMaxTurned) return false;
        turned = int(turned_count_++);
    }
    Turned& t = turned_[turned];
    t.part = part; t.x = x; t.z = z; t.sine = sine; t.cosine = cosine; t.y = y;
    float far2 = 0, low = 1e9f, high = -1e9f;
    const uint32_t lo = range_first_[part], hi = range_last_[part];
    auto* v = const_cast<float*>(data_->vertices);
    for (uint32_t i = lo; i <= hi; ++i) {
        if (owner_[i] != part) continue;
        const float* from = prepared_[part] + size_t(i-lo)*3;
        const float dx = from[0] - x, dz = from[2] - z, up = from[1] + y;
        v[size_t(i)*3] = x + cosine * dx + sine * dz;
        v[size_t(i)*3+1] = up;
        v[size_t(i)*3+2] = z - sine * dx + cosine * dz;
        far2 = std::fmax(far2, dx * dx + dz * dz);
        low = std::fmin(low, up); high = std::fmax(high, up);
    }
    t.radius = std::sqrt(far2) + .01f; t.low = low - .01f; t.high = high + .01f;
    vertical_offsets_[slot] = y;
    return true;
}

bool CollisionWorld::Turned::loadedBox(Vec3* lo, Vec3* hi) const {
    if (hi->x < x - radius || lo->x > x + radius || hi->z < z - radius || lo->z > z + radius || hi->y < low || lo->y > high)
        return false;
    const Vec3 middle = (*lo + *hi) * .5f - Vec3(x, y, z), half = (*hi - *lo) * .5f;
    const Vec3 at = loadedWay(middle) + Vec3(x, 0, z);
    const float s = std::fabs(sine), c = std::fabs(cosine);
    constexpr float kRounding = .002f;
    const Vec3 reach(c * half.x + s * half.z + kRounding, half.y + kRounding, s * half.x + c * half.z + kRounding);
    *lo = at - reach; *hi = at + reach;
    return true;
}

bool CollisionWorld::setPartEnabled(uint32_t part, bool enabled) {
    if (!enabled && verticalSlot(part) >= 0) return false;
    if (!data_ || part >= data_->part_count) return false;
    if (partRemoved(part)) return !enabled;  // gone for good
    if (enabled == partEnabled(part)) return true;
    uint32_t first, last;
    if (!partVertexRange(part, &first, &last)) return false;
    // The loaded collision buffer is the engine's own (malloc'd by the loader, or the caller's
    // arrays in tests): vertices of a part it owns exclusively may be moved.
    float* v = const_cast<float*>(data_->vertices) + 3 * size_t(first);
    const size_t n = 3 * size_t(last - first + 1);
    if (!enabled) {
        if (!disabled_) {
            disabled_ = static_cast<float**>(calloc(data_->part_count, sizeof(float*)));
            if (!disabled_) return false;
        }
        float* keep = prepared_ ? prepared_[part] : nullptr;
        if (!keep) keep = static_cast<float*>(malloc(sizeof(float) * n));
        if (!keep) return false;
        if (prepared_) prepared_[part] = nullptr;
        memcpy(keep, v, sizeof(float) * n);
        for (size_t i = 1; i < n; i += 3) v[i] -= 100000.0f;
        disabled_[part] = keep;
    } else {
        memcpy(v, disabled_[part], sizeof(float) * n);
        // Keep the backup for the next disable when the part has a reservation slot (the reservation
        // table exists and the slot is free): a part prepared at load never allocates again. The
        // buffer is released by removePart or shutdown. Otherwise free it as before.
        if (prepared_ && !prepared_[part]) prepared_[part] = disabled_[part];
        else free(disabled_[part]);
        disabled_[part] = nullptr;
    }
    return true;
}

bool CollisionWorld::cellRange(float min_x, float min_z, float max_x, float max_z, int* x0, int* z0, int* x1,
                               int* z1) const {
    const auto& in = *data_->info;
    float inv = 1.0f / in.grid_cell;
    int nx = int(in.grid_nx), nz = int(in.grid_nz);
    int a = int(std::floor((min_x - in.grid_origin[0]) * inv));
    int b = int(std::floor((min_z - in.grid_origin[1]) * inv));
    int c = int(std::floor((max_x - in.grid_origin[0]) * inv));
    int d = int(std::floor((max_z - in.grid_origin[1]) * inv));
    if (c < 0 || d < 0 || a >= nx || b >= nz) return false;
    *x0 = a < 0 ? 0 : a;
    *z0 = b < 0 ? 0 : b;
    *x1 = c >= nx ? nx - 1 : c;
    *z1 = d >= nz ? nz - 1 : d;
    return true;
}

bool CollisionWorld::testTriangle(uint32_t tri, const Vec3& o, const Vec3& d, float max_t, RayHit* best) const {
    const auto& t = data_->triangles[tri];
    Vec3 a = vertex(t.v[0]), b = vertex(t.v[1]), c = vertex(t.v[2]);
    Vec3 e1 = b - a, e2 = c - a;
    Vec3 p = cross(d, e2);
    float det = dot(e1, p);
    if (std::fabs(det) < 1e-9f) return false;
    float inv = 1.0f / det;
    Vec3 s = o - a;
    float u = dot(s, p) * inv;
    if (u < 0.0f || u > 1.0f) return false;
    Vec3 q = cross(s, e1);
    float v = dot(d, q) * inv;
    if (v < 0.0f || u + v > 1.0f) return false;
    float dist = dot(e2, q) * inv;
    if (dist < 0.0f || dist > max_t || dist > best->t) return false;
    if (dist == best->t && (!bvh_ || tri >= best->triangle)) return false;
    Vec3 n = normalize(cross(e1, e2));
    if (dot(n, d) > 0) n = -n;
    best->t = dist;
    best->point = o + d * dist;
    best->normal = n;
    best->triangle = tri;
    best->part = t.part;
    best->material = t.material;
    return true;
}

namespace {
constexpr float kNodeSlack = 1e-3f;  // metres: the bounds are conservative, their decoding rounds

// The leaves of the nodes `enter` lets in; it is asked again when a node's turn comes.
template <typename Enter, typename Leaf>
void walkBvh(const CollisionBvh& bvh, Enter&& enter, Leaf&& leaf) {
    uint32_t stack[64], sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const uint32_t at = stack[--sp];
        const dsf::BvhNode& n = bvh.nodes[at];
        const float* origin = bvh.header->origin;
        const float* step = bvh.header->step;
        float lo[3], hi[3];
        for (int k = 0; k < 3; k++) {
            lo[k] = origin[k] + float(n.mn[k]) * step[k] - kNodeSlack;
            hi[k] = origin[k] + float(n.mx[k]) * step[k] + kNodeSlack;
        }
        if (!enter(lo, hi)) continue;
        if (n.data & dsf::kBvhLeafBit) {
            const uint32_t first = n.data & 0xFFFFFF, end = first + ((n.data >> 24) & 0x7F);
            for (uint32_t i = first; i < end; i++) leaf(bvh.triangles[i]);
        } else if (sp + 2 <= 64) {
            stack[sp++] = n.data;
            stack[sp++] = at + 1;
        }
    }
}
}  // namespace

bool CollisionWorld::raycastBvh(const Vec3& o, const Vec3& d, float max_t, RayHit* hit,
                                bool (*skip)(const dsf::CollPart& part)) const {
    RayHit best;
    best.t = max_t;
    best.triangle = 0;
    bool found = false;
    tested_ = 0;
    const float from[3] = {o.x, o.y, o.z}, way[3] = {d.x, d.y, d.z};
    walkBvh(*bvh_,
            [&](const float* lo, const float* hi) {
                float t0 = 0, t1 = best.t;
                for (int k = 0; k < 3; k++) {
                    if (std::fabs(way[k]) < 1e-9f) {
                        if (from[k] < lo[k] || from[k] > hi[k]) return false;
                        continue;
                    }
                    const float inv = 1.0f / way[k];
                    float a = (lo[k] - from[k]) * inv, b = (hi[k] - from[k]) * inv;
                    if (a > b) { const float c = a; a = b; b = c; }
                    if (a > t0) t0 = a;
                    if (b < t1) t1 = b;
                }
                return t0 <= t1;
            },
            [&](uint32_t tri) {
                if (skip && skip(data_->parts[data_->triangles[tri].part])) return;
                tested_++;
                found |= testTriangle(tri, o, d, max_t, &best);
            });
    if (found && hit) *hit = best;
    return found;
}

bool CollisionWorld::raycast(const Vec3& o, const Vec3& d, float max_t, RayHit* hit,
                             bool (*skip)(const dsf::CollPart& part)) const {
    if (!data_) return false;
    if (bvh_) return raycastBvh(o, d, max_t, hit, skip);
    const auto& in = *data_->info;
    RayHit best;
    best.t = max_t;
    bool found = false;
    tested_ = 0;
    if (++stamp_ == 0) {  // wrapped: clear stamps
        memset(stamps_, 0, data_->triangle_count * sizeof(uint32_t));
        stamp_ = 1;
    }
    // March through grid cells along the ray in XZ (2D DDA); every cell's triangles are tested.
    float cell = in.grid_cell;
    float fx = (o.x - in.grid_origin[0]) / cell, fz = (o.z - in.grid_origin[1]) / cell;
    int gx = int(std::floor(fx)), gz = int(std::floor(fz));
    int step_x = d.x > 0 ? 1 : -1, step_z = d.z > 0 ? 1 : -1;
    float dx = std::fabs(d.x) > 1e-9f ? cell / std::fabs(d.x) : 1e30f;
    float dz = std::fabs(d.z) > 1e-9f ? cell / std::fabs(d.z) : 1e30f;
    float next_x = std::fabs(d.x) > 1e-9f ? ((d.x > 0 ? (gx + 1 - fx) : (fx - gx)) * dx) : 1e30f;
    float next_z = std::fabs(d.z) > 1e-9f ? ((d.z > 0 ? (gz + 1 - fz) : (fz - gz)) * dz) : 1e30f;
    float t = 0;
    int nx = int(in.grid_nx), nz = int(in.grid_nz);
    for (int guard = 0; guard < nx + nz + 4; guard++) {
        if (gx >= 0 && gz >= 0 && gx < nx && gz < nz) {
            uint32_t c = uint32_t(gz) * in.grid_nx + uint32_t(gx);
            for (uint32_t k = data_->grid_offsets[c]; k < data_->grid_offsets[c + 1]; k++) {
                uint32_t tri = data_->grid_indices[k];
                if (stamps_[tri] == stamp_) continue;
                stamps_[tri] = stamp_;
                if (skip && skip(data_->parts[data_->triangles[tri].part])) continue;
                tested_++;
                found |= testTriangle(tri, o, d, max_t, &best);
            }
        }
        // Hits closer than the start of the next cell cannot be beaten by later cells.
        float t_next = next_x < next_z ? next_x : next_z;
        if ((found && best.t <= t_next) || t_next > max_t || t > max_t) break;
        if (next_x < next_z) {
            gx += step_x;
            t = next_x;
            next_x += dx;
        } else {
            gz += step_z;
            t = next_z;
            next_z += dz;
        }
        if ((step_x > 0 && gx >= nx) || (step_x < 0 && gx < 0)) {
            if (std::fabs(d.x) > 1e-9f) break;
        }
        if ((step_z > 0 && gz >= nz) || (step_z < 0 && gz < 0)) {
            if (std::fabs(d.z) > 1e-9f) break;
        }
    }
    if (found && hit) *hit = best;
    return found;
}

bool CollisionWorld::raycastDown(const Vec3& origin, float max_t, RayHit* hit) const {
    return raycast(origin, Vec3(0, -1, 0), max_t, hit);
}

static Vec3 closestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    // Ericson, Real-Time Collision Detection 5.1.5
    Vec3 ab = b - a, ac = c - a, ap = p - a;
    float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    Vec3 bp = p - b;
    float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    Vec3 cp = p - c;
    float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    float denom = 1.0f / (va + vb + vc);
    float v = vb * denom, w = vc * denom;
    return a + ab * v + ac * w;
}

// Moves the sphere out of one triangle. False: they do not touch.
bool CollisionWorld::pushOut(uint32_t tri, float radius, Vec3* center, Vec3* best_ground) const {
    const auto& t = data_->triangles[tri];
    Vec3 a = vertex(t.v[0]), b = vertex(t.v[1]), cc = vertex(t.v[2]);
    Vec3 q = closestPointOnTriangle(*center, a, b, cc);
    Vec3 diff = *center - q;
    float d2 = dot(diff, diff);
    if (!isFinite(d2) || d2 >= radius * radius) return false;  // not a number: a triangle without an area
    float dist = std::sqrt(d2);
    Vec3 n = dist > 1e-6f ? diff * (1.0f / dist) : normalize(cross(b - a, cc - a));
    *center += n * (radius - dist);
    if (n.y > best_ground->y) *best_ground = n;
    return true;
}

int CollisionWorld::resolveSphere(Vec3* center, float radius, int iterations, Vec3* ground_normal) const {
    if (!data_) return 0;
    int contacts = 0;
    Vec3 best_ground(0, -1, 0);
    for (int it = 0; it < iterations; it++) {
        bool moved = false;
        if (bvh_) {
            const Vec3 at = *center;  // the pushes of one pass stay within its reach of the first place
            const float c[3] = {at.x, at.y, at.z}, reach = radius * 2;
            walkBvh(*bvh_,
                    [&](const float* lo, const float* hi) {
                        for (int k = 0; k < 3; k++)
                            if (lo[k] > c[k] + reach || hi[k] < c[k] - reach) return false;
                        return true;
                    },
                    [&](uint32_t tri) {
                        if (pushOut(tri, radius, center, &best_ground)) { contacts++; moved = true; }
                    });
            if (!moved) break;
            continue;
        }
        int x0, z0, x1, z1;
        if (!cellRange(center->x - radius, center->z - radius, center->x + radius, center->z + radius, &x0, &z0, &x1, &z1))
            break;
        if (++stamp_ == 0) {
            memset(stamps_, 0, data_->triangle_count * sizeof(uint32_t));
            stamp_ = 1;
        }
        for (int gz = z0; gz <= z1; gz++) {
            for (int gx = x0; gx <= x1; gx++) {
                uint32_t c = uint32_t(gz) * data_->info->grid_nx + uint32_t(gx);
                for (uint32_t k = data_->grid_offsets[c]; k < data_->grid_offsets[c + 1]; k++) {
                    uint32_t tri = data_->grid_indices[k];
                    if (stamps_[tri] == stamp_) continue;
                    stamps_[tri] = stamp_;
                    if (pushOut(tri, radius, center, &best_ground)) { contacts++; moved = true; }
                }
            }
        }
        if (!moved) break;
    }
    if (ground_normal) *ground_normal = best_ground;
    return contacts;
}

}  // namespace ds
