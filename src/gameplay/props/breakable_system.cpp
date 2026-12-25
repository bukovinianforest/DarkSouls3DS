#include "breakable_system.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "engine/core/finite.h"

namespace ds {

namespace {
constexpr uint32_t kMaxCells = 16384;     // grid cap; the cell size doubles until it fits
constexpr uint32_t kMaxSweepSteps = 64;
constexpr float kNpcMinSpeed = 0.1f;      // m/s
constexpr float kNpcInflate = 0.05f;      // m

size_t alignUp(size_t v) { return (v + 15u) & ~size_t(15); }
float clampWorld(float v) { return std::max(-1.0e6f, std::min(1.0e6f, v)); }
}  // namespace

// Object box in world space: centre, three orthonormal axes (object-local x, y, z), half extents and the
// XZ bounds used by the grid.
struct BreakableSystem::Prop {
    Vec3 centre;
    Vec3 axis[3];
    Vec3 half;
    float min_x, max_x, min_z, max_z;
    bool valid;
};

namespace {
Vec3 toLocal(const Vec3 axis[3], const Vec3& v) { return {dot(axis[0], v), dot(axis[1], v), dot(axis[2], v)}; }

// Segment p0-p1 (box-local) against the box [-h, h]: slab test. Used with h inflated by the capsule
// radius, i.e. the capsule is tested as segment vs. the Minkowski box. Slightly conservative at the box
// corners (a rounded corner is treated as square), never misses a touching capsule.
bool segmentHitsBox(Vec3 p0, Vec3 p1, const Vec3& h) {
    const float o[3] = {p0.x, p0.y, p0.z};
    const float d[3] = {p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
    const float hh[3] = {h.x, h.y, h.z};
    float t0 = 0.0f, t1 = 1.0f;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-9f) {
            if (o[i] < -hh[i] || o[i] > hh[i]) return false;
            continue;
        }
        float ta = (-hh[i] - o[i]) / d[i], tb = (hh[i] - o[i]) / d[i];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    return true;
}
}  // namespace

bool BreakableSystem::init(const BreakableTable* table, uint8_t* broken_bits, float grid_cell) {
    shutdown();
    if (!table || (table->record_count && (!table->records || !broken_bits))) return false;
    count_ = table->record_count;
    table_ = table;
    bits_ = broken_bits;
    cell_ = ds::isFinite(grid_cell) && grid_cell >= 0.5f ? grid_cell : 4.0f;
    inv_cell_ = 1.0f / cell_;
    event_count_ = 0;
    cur_stamp_ = 0;
    if (count_ == 0) return true;

    // Boxes are built on the stack first (no allocation) to size the one block (valid props, parts, grid
    // cells, cell/prop pairs: counting pass), then rebuilt into it and bucketed.
    float lo_x = 1e30f, lo_z = 1e30f, hi_x = -1e30f, hi_z = -1e30f;
    uint32_t valid = 0, parts = 0;
    auto build = [&](uint32_t i, Prop* p) {
        const dsf::BreakableRecord& r = table->records[i];
        bool ok = ds::isFinite(r.position[0]) && ds::isFinite(r.position[1]) && ds::isFinite(r.position[2]);
        for (int k = 0; k < 4; ++k) ok = ok && ds::isFinite(r.rotation[k]);
        for (int k = 0; k < 3; ++k)
            ok = ok && ds::isFinite(r.box_center[k]) && ds::isFinite(r.box_half[k]) && r.box_half[k] >= 0.0f;
        p->valid = false;
        if (!ok) return;
        float x = r.rotation[0], y = r.rotation[1], z = r.rotation[2], w = r.rotation[3];
        const float n = std::sqrt(x * x + y * y + z * z + w * w);
        if (!(n > 1e-6f)) { x = y = z = 0.0f; w = 1.0f; } else { x /= n; y /= n; z /= n; w /= n; }
        p->axis[0] = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)};
        p->axis[1] = {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)};
        p->axis[2] = {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)};
        p->half = {r.box_half[0], r.box_half[1], r.box_half[2]};
        const Vec3 c = p->axis[0] * r.box_center[0] + p->axis[1] * r.box_center[1] + p->axis[2] * r.box_center[2];
        p->centre = Vec3(r.position[0], r.position[1], r.position[2]) + c;
        const float ex = std::fabs(p->axis[0].x) * p->half.x + std::fabs(p->axis[1].x) * p->half.y + std::fabs(p->axis[2].x) * p->half.z;
        const float ez = std::fabs(p->axis[0].z) * p->half.x + std::fabs(p->axis[1].z) * p->half.y + std::fabs(p->axis[2].z) * p->half.z;
        p->min_x = clampWorld(p->centre.x - ex); p->max_x = clampWorld(p->centre.x + ex);
        p->min_z = clampWorld(p->centre.z - ez); p->max_z = clampWorld(p->centre.z + ez);
        p->valid = true;
    };
    for (uint32_t i = 0; i < count_; ++i) {
        Prop p;
        build(i, &p);
        if (!p.valid) continue;
        ++valid;
        if (table->records[i].coll_part != dsf::kNoCollPart) ++parts;
        lo_x = std::min(lo_x, p.min_x); hi_x = std::max(hi_x, p.max_x);
        lo_z = std::min(lo_z, p.min_z); hi_z = std::max(hi_z, p.max_z);
    }
    if (valid == 0) { lo_x = lo_z = 0; hi_x = hi_z = 0; }
    min_x_ = lo_x; min_z_ = lo_z;
    for (;;) {
        nx_ = int((hi_x - lo_x) * inv_cell_) + 1;
        nz_ = int((hi_z - lo_z) * inv_cell_) + 1;
        if (uint64_t(nx_) * uint64_t(nz_) <= kMaxCells) break;
        cell_ *= 2.0f;
        inv_cell_ = 1.0f / cell_;
    }
    const uint32_t cells = uint32_t(nx_) * uint32_t(nz_);

    auto cellRange = [&](const Prop& p, int* x0, int* x1, int* z0, int* z1) {
        *x0 = std::max(0, int(std::floor((p.min_x - min_x_) * inv_cell_)));
        *x1 = std::min(nx_ - 1, int(std::floor((p.max_x - min_x_) * inv_cell_)));
        *z0 = std::max(0, int(std::floor((p.min_z - min_z_) * inv_cell_)));
        *z1 = std::min(nz_ - 1, int(std::floor((p.max_z - min_z_) * inv_cell_)));
    };
    // Counting pass: how many (cell, prop) pairs.
    uint64_t pairs = 0;
    for (uint32_t i = 0; i < count_; ++i) {
        Prop p;
        build(i, &p);
        if (!p.valid) continue;
        int x0, x1, z0, z1;
        cellRange(p, &x0, &x1, &z0, &z1);
        pairs += uint64_t(x1 - x0 + 1) * uint64_t(z1 - z0 + 1);
    }

    const size_t o_props = 0;
    const size_t o_hp = alignUp(o_props + sizeof(Prop) * count_);
    const size_t o_stamp = alignUp(o_hp + sizeof(int16_t) * count_);
    const size_t o_parts = alignUp(o_stamp + sizeof(uint32_t) * count_);
    const size_t o_first = alignUp(o_parts + sizeof(PartEntry) * parts);
    const size_t o_items = alignUp(o_first + sizeof(uint32_t) * (size_t(cells) + 1));
    const size_t total = alignUp(o_items + sizeof(uint32_t) * size_t(pairs)) + 16;
    block_ = std::malloc(total);
    if (!block_) { table_ = nullptr; bits_ = nullptr; count_ = 0; return false; }
    std::memset(block_, 0, total);
    uint8_t* base = static_cast<uint8_t*>(block_);
    props_ = reinterpret_cast<Prop*>(base + o_props);
    hp_ = reinterpret_cast<int16_t*>(base + o_hp);
    stamp_ = reinterpret_cast<uint32_t*>(base + o_stamp);
    parts_ = reinterpret_cast<PartEntry*>(base + o_parts);
    cell_first_ = reinterpret_cast<uint32_t*>(base + o_first);
    cell_items_ = reinterpret_cast<uint32_t*>(base + o_items);

    part_count_ = 0;
    for (uint32_t i = 0; i < count_; ++i) {
        build(i, &props_[i]);
        hp_[i] = table->records[i].hp;
        if (!props_[i].valid) continue;
        if (table->records[i].coll_part != dsf::kNoCollPart) parts_[part_count_++] = {table->records[i].coll_part, i};
        int x0, x1, z0, z1;
        cellRange(props_[i], &x0, &x1, &z0, &z1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) ++cell_first_[z * nx_ + x];
    }
    // Sorted reverse map; ties keep the lowest record index.
    std::sort(parts_, parts_ + part_count_, [](const PartEntry& a, const PartEntry& b) {
        return a.part != b.part ? a.part < b.part : a.index < b.index; });
    // Counts -> cell end offsets; filling backwards (decrement) leaves the start offsets, items of a
    // cell in ascending record order when the records are visited in descending order.
    uint32_t run = 0;
    for (uint32_t c = 0; c < cells; ++c) { run += cell_first_[c]; cell_first_[c] = run; }
    cell_first_[cells] = run;
    for (uint32_t i = count_; i-- > 0;) {
        if (!props_[i].valid) continue;
        int x0, x1, z0, z1;
        cellRange(props_[i], &x0, &x1, &z0, &z1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) cell_items_[--cell_first_[z * nx_ + x]] = i;
    }
    return true;
}

void BreakableSystem::shutdown() {
    std::free(block_);
    block_ = nullptr;
    props_ = nullptr; hp_ = nullptr; stamp_ = nullptr; parts_ = nullptr;
    cell_first_ = nullptr; cell_items_ = nullptr;
    table_ = nullptr; bits_ = nullptr;
    count_ = part_count_ = cur_stamp_ = event_count_ = 0;
    nx_ = nz_ = 0;
}

bool BreakableSystem::broken(uint32_t index) const {
    return bits_ && index < count_ && (bits_[index >> 3] >> (index & 7)) & 1u;
}

void BreakableSystem::restore(uint32_t index) {
    if (index >= count_ || !bits_) return;
    bits_[index >> 3] = uint8_t(bits_[index >> 3] & ~(1u << (index & 7)));
    hp_[index] = table_->records[index].hp;
}

void BreakableSystem::destroy(uint32_t index) {
    if (index >= count_ || !bits_) return;
    bits_[index >> 3] = uint8_t(bits_[index >> 3] | (1u << (index & 7)));
}

int BreakableSystem::partToBreakable(uint32_t coll_part) const {
    if (coll_part == dsf::kNoCollPart || part_count_ == 0) return -1;
    const PartEntry* e = std::lower_bound(parts_, parts_ + part_count_, coll_part,
                                          [](const PartEntry& a, uint32_t v) { return a.part < v; });
    return e != parts_ + part_count_ && e->part == coll_part ? int(e->index) : -1;
}

uint32_t BreakableSystem::nextStamp() {
    if (++cur_stamp_ == 0) {  // wrapped: clear, no allocation
        std::memset(stamp_, 0, sizeof(uint32_t) * count_);
        cur_stamp_ = 1;
    }
    return cur_stamp_;
}

// One qualifying hit on prop `index`: costs one hp; at <= 0 the prop breaks (bit set, event queued).
// A full event queue refuses the break: nothing changes and a later hit breaks the prop.
bool BreakableSystem::beginHit(uint32_t index, uint8_t atk_obj, BreakSource source, const Vec3& point,
                               const Vec3& direction) {
    if (broken(index)) return false;
    const int hp = int(hp_[index]) - 1;
    if (hp > 0) { hp_[index] = int16_t(hp); return false; }
    if (event_count_ >= kEventCapacity) return false;
    hp_[index] = 0;
    bits_[index >> 3] = uint8_t(bits_[index >> 3] | (1u << (index & 7)));
    events_[event_count_++] = {index, source, atk_obj, point, direction};
    return true;
}

// Queries walk the grid cells under the query's XZ rectangle. A prop that registered a hit is stamped
// with the query's stamp, so a prop spanning several cells (or several sweep steps) costs one hp per call.
uint32_t BreakableSystem::overlapSphere(const Vec3& c, float radius, uint8_t atk_obj, BreakSource source) {
    if (!count_ || !ds::isFinite(c) || !ds::isFinite(radius) || radius < 0.0f) return 0;
    const uint32_t stamp = nextStamp();
    const int x0 = int(std::floor((clampWorld(c.x - radius) - min_x_) * inv_cell_));
    const int x1 = int(std::floor((clampWorld(c.x + radius) - min_x_) * inv_cell_));
    const int z0 = int(std::floor((clampWorld(c.z - radius) - min_z_) * inv_cell_));
    const int z1 = int(std::floor((clampWorld(c.z + radius) - min_z_) * inv_cell_));
    if (x1 < 0 || z1 < 0 || x0 >= nx_ || z0 >= nz_) return 0;
    uint32_t broke = 0;
    for (int z = std::max(z0, 0); z <= std::min(z1, nz_ - 1); ++z)
        for (int x = std::max(x0, 0); x <= std::min(x1, nx_ - 1); ++x) {
            const uint32_t cell = uint32_t(z * nx_ + x);
            for (uint32_t k = cell_first_[cell]; k < cell_first_[cell + 1]; ++k) {
                const uint32_t i = cell_items_[k];
                if (stamp_[i] == stamp || broken(i) || atk_obj <= table_->records[i].defense) continue;
                const Prop& p = props_[i];
                const Vec3 l = toLocal(p.axis, c - p.centre);
                const Vec3 q(std::max(-p.half.x, std::min(p.half.x, l.x)),
                             std::max(-p.half.y, std::min(p.half.y, l.y)),
                             std::max(-p.half.z, std::min(p.half.z, l.z)));
                const Vec3 d = l - q;
                if (dot(d, d) > radius * radius) continue;
                stamp_[i] = stamp;
                const Vec3 point = p.centre + p.axis[0] * q.x + p.axis[1] * q.y + p.axis[2] * q.z;
                Vec3 dir = p.centre - c;
                const float len = std::sqrt(dot(dir, dir));
                dir = len > 1e-6f ? dir * (1.0f / len) : Vec3(0, 0, 1);
                if (beginHit(i, atk_obj, source, point, dir)) ++broke;
            }
        }
    return broke;
}

// Capsule (segment a-b, radius) against the props accepted by `gate(record)`.
template <class Gate>
uint32_t BreakableSystem::capsuleQuery(uint32_t stamp, const Vec3& a, const Vec3& b, float radius, uint8_t atk_obj,
                                       BreakSource source, const Vec3& direction, Gate gate) {
    const int x0 = int(std::floor((clampWorld(std::min(a.x, b.x) - radius) - min_x_) * inv_cell_));
    const int x1 = int(std::floor((clampWorld(std::max(a.x, b.x) + radius) - min_x_) * inv_cell_));
    const int z0 = int(std::floor((clampWorld(std::min(a.z, b.z) - radius) - min_z_) * inv_cell_));
    const int z1 = int(std::floor((clampWorld(std::max(a.z, b.z) + radius) - min_z_) * inv_cell_));
    if (x1 < 0 || z1 < 0 || x0 >= nx_ || z0 >= nz_) return 0;
    uint32_t broke = 0;
    for (int z = std::max(z0, 0); z <= std::min(z1, nz_ - 1); ++z)
        for (int x = std::max(x0, 0); x <= std::min(x1, nx_ - 1); ++x) {
            const uint32_t cell = uint32_t(z * nx_ + x);
            for (uint32_t k = cell_first_[cell]; k < cell_first_[cell + 1]; ++k) {
                const uint32_t i = cell_items_[k];
                if (stamp_[i] == stamp || broken(i) || !gate(table_->records[i])) continue;
                const Prop& p = props_[i];
                const Vec3 h(p.half.x + radius, p.half.y + radius, p.half.z + radius);
                if (!segmentHitsBox(toLocal(p.axis, a - p.centre), toLocal(p.axis, b - p.centre), h)) continue;
                stamp_[i] = stamp;
                if (beginHit(i, atk_obj, source, p.centre, direction)) ++broke;
            }
        }
    return broke;
}

// Sweep: the weapon segment moves (a0,b0) -> (a1,b1). Conservative choice: sub-step the linear
// interpolation so that consecutive capsule positions are at most `radius` apart at the faster end
// (overlapping capsules leave no gap even at 1 m per frame), test every step against the props
// (capsule vs. the box inflated by radius) and stop at the first hit per prop (one hp per call, and
// the bitset/stamp keeps a prop from being hit twice). Capped at 64 steps.
uint32_t BreakableSystem::sweepCapsule(const Vec3& a0, const Vec3& b0, const Vec3& a1, const Vec3& b1,
                                       float radius, uint8_t atk_obj, BreakSource source) {
    if (!count_ || !ds::isFinite(a0) || !ds::isFinite(b0) || !ds::isFinite(a1) || !ds::isFinite(b1) ||
        !ds::isFinite(radius) || radius < 0.0f)
        return 0;
    const Vec3 da = a1 - a0, db = b1 - b0;
    const float travel = std::sqrt(std::max(dot(da, da), dot(db, db)));
    uint32_t steps = 1;
    if (travel > radius) steps = radius > 1e-4f ? uint32_t(std::min(float(kMaxSweepSteps), std::ceil(travel / radius))) : kMaxSweepSteps;
    const Vec3 motion = (da + db) * 0.5f;
    const float ml = std::sqrt(dot(motion, motion));
    const Vec3 dir = ml > 1e-6f ? motion * (1.0f / ml) : Vec3(0, 0, 1);
    const uint32_t stamp = nextStamp();
    uint32_t broke = 0;
    for (uint32_t s = 0; s <= steps; ++s) {
        const float t = float(s) / float(steps);
        broke += capsuleQuery(stamp, a0 + da * t, b0 + db * t, radius, atk_obj, source, dir,
                              [&](const dsf::BreakableRecord& r) { return atk_obj > r.defense; });
    }
    return broke;
}

uint32_t BreakableSystem::hitPart(uint32_t coll_part, const Vec3& point, const Vec3& direction,
                                  uint8_t atk_obj, BreakSource source) {
    const int i = partToBreakable(coll_part);
    if (i < 0 || !ds::isFinite(point) || !ds::isFinite(direction) || atk_obj <= table_->records[i].defense) return 0;
    return beginHit(uint32_t(i), atk_obj, source, point, direction) ? 1u : 0u;
}

// Upright capsule from `feet`: the segment runs between the two sphere centres.
static void uprightSegment(const Vec3& feet, float radius, float height, Vec3* a, Vec3* b) {
    const float lo = std::min(radius, height * 0.5f), hi = std::max(height - radius, height * 0.5f);
    *a = Vec3(feet.x, feet.y + lo, feet.z);
    *b = Vec3(feet.x, feet.y + hi, feet.z);
}

uint32_t BreakableSystem::playerContact(const Vec3& feet, float radius, float height) {
    if (!count_ || !ds::isFinite(feet) || !ds::isFinite(radius) || !ds::isFinite(height) || radius < 0.0f || height < 0.0f) return 0;
    Vec3 a, b;
    uprightSegment(feet, radius, height, &a, &b);
    return capsuleQuery(nextStamp(), a, b, radius, 0, BreakSource::PlayerContact, Vec3(0, 0, 1),
                        [](const dsf::BreakableRecord& r) { return (r.flags & dsf::kBrkPlayerCollide) != 0; });
}

uint32_t BreakableSystem::npcContact(const Vec3& feet, float radius, float height, const Vec3& velocity) {
    if (!count_ || !ds::isFinite(feet) || !ds::isFinite(radius) || !ds::isFinite(height) || !ds::isFinite(velocity) ||
        radius < 0.0f || height < 0.0f)
        return 0;
    const float speed = std::sqrt(dot(velocity, velocity));
    if (!(speed > kNpcMinSpeed)) return 0;
    Vec3 a, b;
    uprightSegment(feet, radius + kNpcInflate, height + kNpcInflate, &a, &b);
    return capsuleQuery(nextStamp(), a, b, radius + kNpcInflate, 0, BreakSource::NpcContact, velocity * (1.0f / speed),
                        [](const dsf::BreakableRecord& r) { return r.defense == 0; });
}

uint32_t BreakableSystem::takeEvents(BreakEvent* out, uint32_t capacity) {
    const uint32_t n = out ? std::min(capacity, event_count_) : 0;
    for (uint32_t i = 0; i < n; ++i) out[i] = events_[i];
    for (uint32_t i = n; i < event_count_; ++i) events_[i - n] = events_[i];
    event_count_ -= n;
    return n;
}

}  // namespace ds
