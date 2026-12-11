// BreakableSystem: atkObj/defense rule, contacts, hp counter, event queue, oriented boxes, sweeps, grid,
// part map, and no allocation after init. Fixture tables are packed in memory like test_breakable_file.cpp.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <vector>

#include "engine/assets/breakable_file.h"
#include "engine/core/crc32.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "gameplay/props/breakable_system.h"
#include "gameplay/props/debris_pool.h"

using namespace ds;
static unsigned checks = 0, failures = 0, allocations = 0;
extern "C" void* __real_malloc(size_t);
extern "C" void* __wrap_malloc(size_t size) { ++allocations; return __real_malloc(size); }
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "%s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

struct Prop { int32_t id; float x, y, z; float half; uint8_t defense; uint8_t flags; int16_t hp; uint32_t part; float yaw; };

static dsf::BreakableRecord rec(const Prop& p) {
    dsf::BreakableRecord r{};
    r.entity_id = p.id; r.model = 1; r.debris_model = dsf::kNoDebrisModel; r.coll_part = p.part;
    r.hp = p.hp; r.defense = p.defense; r.flags = p.flags;
    r.position[0] = p.x; r.position[1] = p.y; r.position[2] = p.z;
    r.rotation[1] = std::sin(p.yaw * 0.5f); r.rotation[3] = std::cos(p.yaw * 0.5f);
    r.box_half[0] = r.box_half[1] = r.box_half[2] = p.half;
    return r;
}

struct Fixture {
    BreakableTable table;
    std::vector<uint8_t> bits;
    BreakableSystem sys;
    bool ok = false;
    explicit Fixture(const std::vector<Prop>& props, float cell = 4.0f, bool preset_first = false) {
        std::vector<dsf::BreakableRecord> rs;
        for (const Prop& p : props) rs.push_back(rec(p));
        dsf::BreakableHeader h{};
        h.magic = dsf::kBreakableMagic; h.version = dsf::kBreakableVersion; h.map = 1001;
        h.record_count = uint32_t(rs.size());
        std::vector<uint8_t> b(sizeof(h));
        const auto* c = reinterpret_cast<const uint8_t*>(rs.data());
        b.insert(b.end(), c, c + rs.size() * sizeof(dsf::BreakableRecord));
        h.table_hash = breakableTableHash(rs.data(), uint32_t(rs.size()));
        h.payload_crc32 = crc32(b.data() + sizeof(h), b.size() - sizeof(h));
        std::memcpy(b.data(), &h, sizeof(h));
        uint8_t* buf = static_cast<uint8_t*>(std::malloc(b.size()));
        std::memcpy(buf, b.data(), b.size());
        if (parseBreakables(buf, uint32_t(b.size()), &table) != LoadError::None) { std::free(buf); return; }
        bits.assign((rs.size() + 7) / 8 + 1, 0);
        if (preset_first) bits[0] |= 1;
        ok = sys.init(&table, bits.data(), cell);
    }
    ~Fixture() { sys.shutdown(); freeBreakables(&table); }
};

static const Prop kBarrel{1000, 0, 0.5f, 0, 0.5f, 0, 0, 1, dsf::kNoCollPart, 0};
static const Prop kTable{1001, 10, 0.5f, 0, 0.5f, 3, 0, 1, dsf::kNoCollPart, 0};
static const Prop kPillar{1002, 20, 1.0f, 0, 1.0f, 90, 0, 1, dsf::kNoCollPart, 0};
static const Prop kGuard{1003, 30, 0.5f, 0, 0.5f, 255, 0, 1, dsf::kNoCollPart, 0};

static void breaks_when_atk_obj_exceeds_defense() {
    Fixture f({kBarrel, kTable, kTable, kPillar, kGuard});
    CHECK(f.ok);
    // records 1 and 2 are two table props at the same spot
    BreakableSystem& s = f.sys;
    CHECK(s.overlapSphere({0, 0.5f, 0}, .7f, 0, BreakSource::PlayerMelee) == 0);  // atk 0 never beats defense 0
    CHECK(s.overlapSphere({0, 0.5f, 0}, .7f, 1, BreakSource::PlayerRoll) == 1);
    CHECK(s.broken(0));
    CHECK(s.overlapSphere({10, 0.5f, 0}, .7f, 1, BreakSource::PlayerRoll) == 0);  // defense 3
    CHECK(s.overlapSphere({10, 0.5f, 0}, .7f, 3, BreakSource::PlayerRoll) == 0);  // equal does not break
    CHECK(s.overlapSphere({20, 1.f, 0}, 1.f, 20, BreakSource::PlayerMelee) == 0); // pillar defense 90
    CHECK(s.overlapSphere({20, 1.f, 0}, 1.f, 100, BreakSource::NpcAttack) == 1);
    CHECK(s.overlapSphere({30, 0.5f, 0}, 1.f, 254, BreakSource::PlayerMelee) == 0);
    CHECK(s.overlapSphere({10, 0.5f, 0}, .7f, 20, BreakSource::PlayerMelee) == 2);  // both table records
    BreakEvent ev[8];
    CHECK(s.takeEvents(ev, 8) == 4);
    CHECK(ev[0].index == 0 && ev[0].source == BreakSource::PlayerRoll && ev[0].atk_obj == 1);
    CHECK(s.takeEvents(ev, 8) == 0);
}

static void npc_contact_breaks_defense_zero_only() {
    Fixture f({kBarrel, kTable});
    BreakableSystem& s = f.sys;
    CHECK(s.npcContact({0, 0, 0}, .3f, 1.8f, {0, 0, 0}) == 0);        // standing still
    CHECK(s.npcContact({0, 0, 0}, .3f, 1.8f, {0, 0, 0.05f}) == 0);    // below 0.1 m/s
    CHECK(s.npcContact({10, 0, 0}, .3f, 1.8f, {1, 0, 0}) == 0);       // defense 3 only blocks
    CHECK(!s.broken(1));
    CHECK(s.npcContact({0.9f, 0, 0}, .3f, 1.8f, {1, 0, 0}) == 0);     // 0.4 m gap from the box side: outside even inflated
    CHECK(s.npcContact({0.78f, 0, 0}, .3f, 1.8f, {1, 0, 0}) == 1);    // 0.78-0.3-0.05 = 0.43 < 0.5 box half
    BreakEvent ev[2];
    CHECK(s.takeEvents(ev, 2) == 1 && ev[0].source == BreakSource::NpcContact && ev[0].direction.x > 0.99f);
}

static void player_contact_only_flagged_props() {
    Prop tub = kBarrel; tub.flags = dsf::kBrkPlayerCollide | dsf::kBrkChrHit;
    Prop plain = kBarrel; plain.id = 1001; plain.x = 5; plain.flags = dsf::kBrkChrHit;
    Fixture f({tub, plain});
    BreakableSystem& s = f.sys;
    CHECK(s.playerContact({5, 0, 0}, .3f, 1.8f) == 0);
    CHECK(!s.broken(1));
    CHECK(s.playerContact({0, 0, 0}, .3f, 1.8f) == 1);
    BreakEvent ev[2];
    CHECK(s.takeEvents(ev, 2) == 1 && ev[0].source == BreakSource::PlayerContact);
}

static void one_break_per_prop_per_frame() {
    Fixture f({kBarrel});
    BreakableSystem& s = f.sys;
    CHECK(s.overlapSphere({0, 0.5f, 0}, 1, 10, BreakSource::PlayerMelee) == 1);
    CHECK(s.overlapSphere({0, 0.5f, 0}, 1, 10, BreakSource::NpcAttack) == 0);
    CHECK(s.hitPart(dsf::kNoCollPart, {}, {}, 10, BreakSource::NpcProjectile) == 0);
    CHECK(s.pendingEvents() == 1);
    CHECK(f.bits[0] == 1);
}

static void oriented_box_overlap() {
    Prop box = kBarrel; box.x = 0; box.z = 0; box.half = 1.0f; box.yaw = 0.78539816f;  // 45 degrees about Y
    {
        Fixture f({box});
        // rotated square: its corner points along +X at 1.414 m. A sphere at 1.6 reaches the corner, 1.9 not.
        CHECK(f.sys.overlapSphere({1.6f, 0.5f, 0}, 0.3f, 5, BreakSource::PlayerMelee) == 1);
    }
    {
        Fixture f({box});
        CHECK(f.sys.overlapSphere({1.9f, 0.5f, 0}, 0.3f, 5, BreakSource::PlayerMelee) == 0);
        // beside the corner region, where an axis-aligned box of half 1 would have been hit at x = 1.2, z = 1.0
        CHECK(f.sys.overlapSphere({1.2f, 0.5f, 1.0f}, 0.1f, 5, BreakSource::PlayerMelee) == 0);
        CHECK(f.sys.overlapSphere({0.5f, 0.5f, 0.5f}, 0.1f, 5, BreakSource::PlayerMelee) == 1);
    }
}

static void hp_counter_and_preset_bit() {
    Prop sturdy = kBarrel; sturdy.hp = 3;
    Fixture f({sturdy, kTable}, 4.0f, false);
    for (int i = 0; i < 2; ++i) CHECK(f.sys.overlapSphere({0, 0.5f, 0}, 1, 5, BreakSource::PlayerMelee) == 0 && !f.sys.broken(0));
    CHECK(f.sys.overlapSphere({0, 0.5f, 0}, 1, 5, BreakSource::PlayerMelee) == 1 && f.sys.broken(0));
    Fixture g({kBarrel, kTable}, 4.0f, true);  // bit preset: already broken
    CHECK(g.sys.broken(0) && !g.sys.broken(1));
    CHECK(g.sys.overlapSphere({0, 0.5f, 0}, 1, 5, BreakSource::PlayerMelee) == 0);
    CHECK(g.sys.pendingEvents() == 0);
}

static void event_queue_full_refuses_break() {
    std::vector<Prop> props;
    for (int i = 0; i < 34; ++i) { Prop p = kBarrel; p.id = 2000 + i; p.x = float(i) * 2.0f; props.push_back(p); }
    Fixture f(props);
    BreakableSystem& s = f.sys;
    uint32_t n = 0;
    for (int i = 0; i < 33; ++i) n += s.overlapSphere({float(i) * 2.0f, 0.5f, 0}, .6f, 1, BreakSource::PlayerMelee);
    CHECK(n == 32 && s.pendingEvents() == 32);
    CHECK(!s.broken(32) && (f.bits[4] & 1) == 0);                 // refused: bit unset, not counted
    CHECK(s.overlapSphere({64, 0.5f, 0}, .6f, 1, BreakSource::PlayerMelee) == 0);
    BreakEvent ev[32];
    CHECK(s.takeEvents(ev, 32) == 32 && s.pendingEvents() == 0);
    CHECK(s.overlapSphere({64, 0.5f, 0}, .6f, 1, BreakSource::PlayerMelee) == 1 && s.broken(32));  // later hit breaks it
    CHECK(s.takeEvents(ev, 2) == 1);
}

static void part_map_and_hit_part() {
    Prop a = kBarrel; a.part = 7000;
    Prop b = kTable; b.part = 7001; b.defense = 0;
    Prop c = kPillar;  // no part
    Fixture f({a, b, c});
    BreakableSystem& s = f.sys;
    CHECK(s.partToBreakable(7000) == 0 && s.partToBreakable(7001) == 1);
    CHECK(s.partToBreakable(7002) == -1 && s.partToBreakable(dsf::kNoCollPart) == -1);
    CHECK(s.hitPart(7000, {1, 2, 3}, {0, 0, 1}, 0, BreakSource::PlayerProjectile) == 0);  // atk 0
    CHECK(s.hitPart(7000, {1, 2, 3}, {0, 0, 1}, 1, BreakSource::PlayerProjectile) == 1);
    CHECK(s.hitPart(7000, {1, 2, 3}, {0, 0, 1}, 1, BreakSource::PlayerProjectile) == 0);
    BreakEvent ev[1];
    CHECK(s.takeEvents(ev, 1) == 1 && ev[0].point.y == 2 && ev[0].source == BreakSource::PlayerProjectile);
}

static void sweep_does_not_tunnel() {
    Prop bar = kBarrel; bar.half = 0.2f;  // thin prop at x 0
    Fixture f({bar});
    // blade 0.1 radius moves 4 m through the prop in one frame: end poses straddle it
    CHECK(f.sys.sweepCapsule({-2, .5f, -.3f}, {-2, .5f, .3f}, {2, .5f, -.3f}, {2, .5f, .3f}, 0.1f, 5, BreakSource::PlayerMelee) == 1);
    Fixture g({bar});
    CHECK(g.sys.sweepCapsule({-2, .5f, 3}, {-2, .5f, 4}, {2, .5f, 3}, {2, .5f, 4}, 0.1f, 5, BreakSource::PlayerMelee) == 0);  // misses beside
    Fixture h({kTable});
    CHECK(h.sys.sweepCapsule({9, .5f, -.3f}, {9, .5f, .3f}, {11, .5f, -.3f}, {11, .5f, .3f}, 0.1f, 3, BreakSource::PlayerMelee) == 0);
    Prop sturdy = bar; sturdy.hp = 2;
    Fixture k({sturdy});
    // one hp per call even though many sweep steps touch the prop
    CHECK(k.sys.sweepCapsule({-2, .5f, -.3f}, {-2, .5f, .3f}, {2, .5f, -.3f}, {2, .5f, .3f}, 0.1f, 5, BreakSource::PlayerMelee) == 0 && !k.sys.broken(0));
    CHECK(k.sys.sweepCapsule({-2, .5f, -.3f}, {-2, .5f, .3f}, {2, .5f, -.3f}, {2, .5f, .3f}, 0.1f, 5, BreakSource::PlayerMelee) == 1);
}

static void large_prop_spans_cells_once() {
    Prop wall = kBarrel; wall.half = 6.0f; wall.hp = 2;  // 12 m box over several 4 m cells
    Fixture f({wall});
    CHECK(f.sys.overlapSphere({0, 0.5f, 0}, 20.0f, 1, BreakSource::Hazard) == 0 && !f.sys.broken(0));  // hp 2 -> 1
    CHECK(f.sys.overlapSphere({5, 0.5f, 5}, 1.0f, 1, BreakSource::Hazard) == 1);
    CHECK(f.sys.overlapSphere({500, 0, 500}, 1.0f, 1, BreakSource::Hazard) == 0);
}

static void no_allocation_after_init() {
    std::vector<Prop> props;
    for (int i = 0; i < 40; ++i) { Prop p = kPillar; p.id = 3000 + i; p.x = float(i) * 3.0f; p.part = 100 + i; props.push_back(p); }
    Fixture f(props);
    BreakableSystem& s = f.sys;
    const unsigned before = allocations;
    BreakEvent ev[32];
    for (int i = 0; i < 1000; ++i) {
        const float x = float(i % 120);
        s.overlapSphere({x, 1, 0}, 1.0f, 1, BreakSource::PlayerMelee);
        s.sweepCapsule({x, 1, -1}, {x, 1, 1}, {x + 3, 1, -1}, {x + 3, 1, 1}, .2f, 200, BreakSource::PlayerMelee);
        s.playerContact({x, 0, 0}, .3f, 1.8f);
        s.npcContact({x, 0, 0}, .3f, 1.8f, {1, 0, 0});
        s.hitPart(100 + uint32_t(i % 40), {}, {0, 0, 1}, 200, BreakSource::PlayerProjectile);
        s.takeEvents(ev, 32);
    }
    CHECK(allocations == before);
}


// ---- DebrisPool ----
// A flat 40 m floor at y = 0 (two triangles), optionally a wall in the plane x = 3 (two more triangles),
// behind the real CollisionWorld / CollisionQuery.
struct Floor {
    float vertices[24] = {-20, 0, -20, -20, 0, 20, 20, 0, 20, 20, 0, -20,
                          3, 0, -20, 3, 0, 20, 3, 20, 20, 3, 20, -20};
    dsf::CollTriangle triangles[4] = {{{0, 1, 2}, 0, 0, 1}, {{0, 2, 3}, 0, 0, 1}, {{4, 5, 6}, 0, 0, 0}, {{4, 6, 7}, 0, 0, 0}};
    uint32_t indices[4] = {0, 1, 2, 3}, offsets[2] = {0, 2};
    dsf::CollisionInfo info{};
    dsf::CollPart part{};
    CollisionData data;
    CollisionWorld world;
    CollisionQuery query;
    bool ok = false;
    explicit Floor(bool wall = false) {
        offsets[1] = wall ? 4 : 2;
        info.grid_origin[0] = info.grid_origin[1] = -20; info.grid_cell = 40; info.grid_nx = info.grid_nz = 1;
        data.info = &info; data.parts = &part; data.part_count = 1; data.vertices = vertices; data.vertex_count = 8;
        data.triangles = triangles; data.triangle_count = wall ? 4 : 2; data.grid_indices = indices;
        data.grid_index_count = wall ? 4 : 2; data.grid_offsets = offsets;
        ok = world.init(&data) && query.init(&world);
    }
    ~Floor() { query.shutdown(); world.shutdown(); }
};

static std::vector<dsf::DebrisPiece> makePieces(uint32_t n, bool fixed_first = false) {
    std::vector<dsf::DebrisPiece> v(n);
    for (uint32_t i = 0; i < n; ++i) {
        v[i] = {};
        v[i].bone = uint16_t(i);
        v[i].centre[0] = float(i % 4) * 0.2f - 0.3f; v[i].centre[1] = 0.3f + float(i / 16) * 0.15f;
        v[i].centre[2] = float((i / 4) % 4) * 0.2f - 0.3f;
        v[i].radius = 0.1f; v[i].mass = 1;
    }
    if (fixed_first && n) v[0].fixed = 1;
    return v;
}
static const float kIdentity[4] = {0, 0, 0, 1};

// World position of the piece's bind centre through the skin matrix.
static Vec3 skinned(const Mat34& m, const dsf::DebrisPiece& p) {
    return {m.m[0][0] * p.centre[0] + m.m[0][1] * p.centre[1] + m.m[0][2] * p.centre[2] + m.m[0][3],
            m.m[1][0] * p.centre[0] + m.m[1][1] * p.centre[1] + m.m[1][2] * p.centre[2] + m.m[1][3],
            m.m[2][0] * p.centre[0] + m.m[2][1] * p.centre[1] + m.m[2][2] * p.centre[2] + m.m[2][3]};
}

static void debris_pieces_fall_and_sleep() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(48);
    const int s = pool.spawn(7, 3, pieces.data(), 48, {2, 1.0f, 2}, kIdentity, {1, 0, 0.3f});
    CHECK(s >= 0 && pool.active(s) && !pool.sleeping(s) && pool.pieces(s) == 48 && pool.model(s) == 3);
    for (int i = 0; i < 90; ++i) pool.update(fl.query, 1.0f / 30.0f);  // 3 s
    CHECK(pool.sleeping(s));
    std::vector<Mat34> m(48);
    pool.skin(s, m.data(), 48);
    unsigned resting = 0;
    for (uint32_t i = 0; i < 48; ++i) {
        const float y = skinned(m[i], pieces[i]).y;
        if (std::fabs(y - 0.1f) < 0.03f) ++resting;   // centre one radius above the floor
    }
    CHECK(resting == 48);
}

static void debris_fixed_piece_stays() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(8, true);
    const int s = pool.spawn(9, 1, pieces.data(), 8, {0, 2.0f, 0}, kIdentity, {0, 0, 1});
    for (int i = 0; i < 90; ++i) pool.update(fl.query, 1.0f / 30.0f);
    Mat34 m[8]; pool.skin(s, m, 8);
    const Vec3 p = skinned(m[0], pieces[0]);
    CHECK(std::fabs(p.x - pieces[0].centre[0]) < 1e-5f && std::fabs(p.y - (2.0f + pieces[0].centre[1])) < 1e-5f &&
          std::fabs(p.z - pieces[0].centre[2]) < 1e-5f);
    CHECK(skinned(m[1], pieces[1]).y < 1.0f);   // a free piece did fall
}

static void debris_fifth_pile_evicts_oldest() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(4);
    int slot[5];
    for (int i = 0; i < 4; ++i) {
        slot[i] = pool.spawn(uint32_t(i), uint16_t(i), pieces.data(), 4, {float(i), 1, 0}, kIdentity, {1, 0, 0});
        CHECK(slot[i] >= 0 && pool.evictedThisUpdate() == -1);
    }
    pool.update(fl.query, 1.0f / 30.0f);
    slot[4] = pool.spawn(99, 50, pieces.data(), 4, {9, 1, 0}, kIdentity, {1, 0, 0});
    CHECK(slot[4] == slot[0] && pool.evictedThisUpdate() == slot[0] && pool.model(slot[4]) == 50);
    pool.update(fl.query, 1.0f / 30.0f);
    CHECK(pool.evictedThisUpdate() == -1);
    CHECK(pool.spawn(1, 1, pieces.data(), DebrisPool::kMaxPieces + 1, {0, 1, 0}, kIdentity, {1, 0, 0}) == -1);
    const float nan = std::nanf("");
    CHECK(pool.spawn(1, 1, pieces.data(), 4, {nan, 1, 0}, kIdentity, {1, 0, 0}) == -1);
}

// release() retires one pile: its slot is free for the next spawn (no eviction), the pile no longer reports
// a model, the other piles keep theirs, and nothing is allocated.
static void debris_release_frees_slot() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(4);
    int slot[4];
    for (int i = 0; i < 4; ++i) slot[i] = pool.spawn(uint32_t(i), uint16_t(10 + i), pieces.data(), 4, {float(i), 1, 0}, kIdentity, {1, 0, 0});
    for (int i = 0; i < 90; ++i) pool.update(fl.query, 1.0f / 30.0f);
    CHECK(pool.sleeping(slot[1]));
    const unsigned before = allocations;
    CHECK(pool.release(slot[1]));
    CHECK(!pool.active(slot[1]) && !pool.sleeping(slot[1]) && pool.model(slot[1]) == 0 && pool.pieces(slot[1]) == 0);
    CHECK(!pool.release(slot[1]) && !pool.release(-1) && !pool.release(int(DebrisPool::kPiles)));
    for (int i : {0, 2, 3}) CHECK(pool.active(slot[i]) && pool.model(slot[i]) == uint16_t(10 + i));
    pool.update(fl.query, 1.0f / 30.0f);   // a released slot is skipped by the step and the ray pass
    const int again = pool.spawn(7, 77, pieces.data(), 4, {5, 1, 0}, kIdentity, {1, 0, 0});
    CHECK(again == slot[1] && pool.evictedThisUpdate() == -1 && pool.model(again) == 77 && !pool.sleeping(again));
    for (int i : {0, 2, 3}) CHECK(pool.active(slot[i]) && pool.model(slot[i]) == uint16_t(10 + i));
    CHECK(allocations == before);
}

static void debris_deterministic() {
    Floor fl; CHECK(fl.ok);
    DebrisPool a, b; CHECK(a.init() && b.init());
    auto pieces = makePieces(60);
    const int sa = a.spawn(1234, 2, pieces.data(), 60, {1, 1.5f, -1}, kIdentity, {0.5f, 0.2f, 1});
    const int sb = b.spawn(1234, 2, pieces.data(), 60, {1, 1.5f, -1}, kIdentity, {0.5f, 0.2f, 1});
    for (int i = 0; i < 40; ++i) { a.update(fl.query, 1.0f / 30.0f); b.update(fl.query, 1.0f / 30.0f); }
    std::vector<Mat34> ma(60), mb(60);
    a.skin(sa, ma.data(), 60); b.skin(sb, mb.data(), 60);
    CHECK(std::memcmp(ma.data(), mb.data(), sizeof(Mat34) * 60) == 0);
}

static void debris_cost_bound() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(96);
    for (int i = 0; i < 4; ++i) pool.spawn(uint32_t(i + 1), 1, pieces.data(), 96, {float(i) * 3, 1, 0}, kIdentity, {1, 0, 0});
    {   // relative host timing of one full 4 x 96 update (the pool is rebuilt per sample so nothing sleeps)
        DebrisPool t; t.init();
        double best = 1e9;
        for (int r = 0; r < 20; ++r) {
            for (int i = 0; i < 4; ++i) t.spawn(uint32_t(i + 1), 1, pieces.data(), 96, {float(i) * 3, 1, 0}, kIdentity, {1, 0, 0});
            const auto a = std::chrono::steady_clock::now();
            t.update(fl.query, 1.0f / 30.0f);
            best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
        }
        std::printf("debris 4x96 one update: %.3f ms (host, ASan/UBSan -O1, relative only)\n", best);
    }
    const unsigned before = allocations;
    pool.update(fl.query, 1.0f / 30.0f);
    CHECK(pool.raysLastUpdate() > 0 && pool.raysLastUpdate() <= 384 + 96);   // the brief's bound
    CHECK(pool.raysLastUpdate() <= DebrisPool::kRayBudget);                  // the real one
    for (int i = 0; i < 300; ++i) pool.update(fl.query, 1.0f / 30.0f);
    CHECK(allocations == before);               // no allocation after init
    CHECK(pool.sleeping(0) && pool.sleeping(1) && pool.sleeping(2) && pool.sleeping(3));
    pool.update(fl.query, 1.0f / 30.0f);        // a sleeping pile does no work
    CHECK(pool.raysLastUpdate() == 0);
}

// 4 x 96 pieces high in the air (no contact), long frames: never above the budget, and every piece gets a
// ground ray within ceil(384 / 128) = 3 updates.
static void debris_ray_budget_and_fairness() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(96);
    for (int i = 0; i < 4; ++i) pool.spawn(uint32_t(i + 1), 1, pieces.data(), 96, {float(i) * 3, 40, 0}, kIdentity, {0, 0, 1});
    for (int u = 0; u < 3; ++u) {
        pool.update(fl.query, u == 0 ? 0.1f : 1.0f / 30.0f);   // the first is a 3-step long frame
        CHECK(pool.raysLastUpdate() <= DebrisPool::kRayBudget);
    }
    unsigned served = 0;
    for (int s = 0; s < 4; ++s)
        for (uint32_t i = 0; i < 96; ++i) served += pool.groundRaysCast(s, i) >= 1;
    CHECK(served == 384);
    for (int u = 0; u < 9; ++u) {
        pool.update(fl.query, 0.1f);
        CHECK(pool.raysLastUpdate() <= DebrisPool::kRayBudget);
    }
}

// Piece i of any pile casts its wall ray when (frame + i) % 4 == 0: exactly 2 per piece over 8 updates,
// with several piles awake (a per-pile step counter used to starve 3/4 of the pieces).
static void debris_wall_ray_cadence() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(30);
    int slot[3];
    for (int i = 0; i < 3; ++i) slot[i] = pool.spawn(uint32_t(i + 5), 1, pieces.data(), 30, {float(i) * 4 - 8, 8, 0}, kIdentity, {1, 0, 0});
    for (int u = 0; u < 8; ++u) pool.update(fl.query, 1.0f / 30.0f);
    bool all = true;
    for (int i = 0; i < 3; ++i)
        for (uint32_t k = 0; k < 30; ++k) all = all && pool.horizontalRaysCast(slot[i], k) == 2;
    CHECK(all);
}

static void debris_wall_bounces() {
    Floor fl(true); CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(12);
    for (auto& p : pieces) { p.centre[0] = 0; p.centre[2] = float(&p - pieces.data()) * 0.1f; p.centre[1] = 0.5f; }
    const int s = pool.spawn(11, 1, pieces.data(), 12, {1.5f, 1.5f, 0}, kIdentity, {1, 0, 0});
    float max_x = -1e9f;
    Mat34 m[12];
    for (int u = 0; u < 120; ++u) {
        pool.update(fl.query, 1.0f / 30.0f);
        pool.skin(s, m, 12);
        for (uint32_t i = 0; i < 12; ++i) max_x = std::max(max_x, skinned(m[i], pieces[i]).x);
    }
    CHECK(max_x < 3.0f);          // nothing passes the wall at x = 3 (centres stay about one radius short)
    CHECK(max_x > 2.0f);          // and they did travel towards it
}

static void debris_no_floor_pile_still_sleeps() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(40);
    const int s = pool.spawn(21, 1, pieces.data(), 40, {500, 1, 500}, kIdentity, {1, 0, 0});   // far off the floor
    unsigned updates = 0;
    while (!pool.sleeping(s) && updates < 400) { pool.update(fl.query, 1.0f / 30.0f); ++updates; }
    CHECK(pool.sleeping(s) && float(updates) * DebrisPool::kStep <= DebrisPool::kMaxAwakeSeconds + DebrisPool::kStep + 1e-3f);
    // The kill plane froze the pieces well before the time limit.
    CHECK(updates < 240);
    Mat34 m[40]; pool.skin(s, m, 40);
    CHECK(skinned(m[0], pieces[0]).y < 1.0f - DebrisPool::kKillDepth + 0.5f);
}

static void debris_skin_spawn_pose_for_bones_without_piece() {
    Floor fl; CHECK(fl.ok);
    DebrisPool pool; CHECK(pool.init());
    auto pieces = makePieces(2);
    pieces[1].bone = 5;     // bone 5 has a piece, bones 2..4 do not, bone 7 is out of range
    const float yaw[4] = {0, std::sin(0.4f), 0, std::cos(0.4f)};
    const int s = pool.spawn(3, 1, pieces.data(), 2, {4, 1, 2}, yaw, {1, 0, 0});
    Mat34 m[6];
    pool.skin(s, m, 6);
    CHECK(std::fabs(m[3].m[0][3] - 4) < 1e-6f && std::fabs(m[3].m[1][3] - 1) < 1e-6f && std::fabs(m[3].m[2][3] - 2) < 1e-6f);
    CHECK(std::fabs(m[3].m[0][0] - std::cos(0.8f)) < 1e-5f && std::fabs(m[3].m[0][2] - std::sin(0.8f)) < 1e-5f);
    Mat34 small[2];     // bone_count 2: the piece of bone 5 is skipped, no overrun
    pool.skin(s, small, 2);
    CHECK(std::fabs(small[1].m[0][3] - 4) < 1e-6f);
}

int main() {
    breaks_when_atk_obj_exceeds_defense();
    npc_contact_breaks_defense_zero_only();
    player_contact_only_flagged_props();
    one_break_per_prop_per_frame();
    oriented_box_overlap();
    hp_counter_and_preset_bit();
    event_queue_full_refuses_break();
    part_map_and_hit_part();
    sweep_does_not_tunnel();
    large_prop_spans_cells_once();
    no_allocation_after_init();
    debris_pieces_fall_and_sleep();
    debris_fixed_piece_stays();
    debris_fifth_pile_evicts_oldest();
    debris_release_frees_slot();
    debris_deterministic();
    debris_cost_bound();
    debris_ray_budget_and_fairness();
    debris_wall_ray_cadence();
    debris_wall_bounces();
    debris_no_floor_pile_still_sleeps();
    debris_skin_spawn_pose_for_bones_without_piece();
    std::printf("breakable tests: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
