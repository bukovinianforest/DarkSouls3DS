// DebrisCache (src/runtime/breakable_debris_cache.cpp) against the host port stand-in: selection, eviction,
// the 256 KiB budget, pinning by active piles, block-header rejection and the 2 s allocation retry.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "breakable_debris_port_host.h"
#include "runtime/breakable_debris_cache.h"

namespace ds::app {
static char g_log[4096];
void logf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    size_t n = strlen(g_log);
    vsnprintf(g_log + n, sizeof(g_log) - n, fmt, ap);
    va_end(ap);
    strncat(g_log, "\n", sizeof(g_log) - strlen(g_log) - 1);
}
}  // namespace ds::app

using namespace ds;
using namespace ds::runtime;

static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_failed; } } while (0)

static uint32_t align16(uint32_t v) { return (v + 15u) & ~15u; }

struct Fixture {
    struct Spec { uint32_t dsa; std::vector<uint32_t> tex; float x; int32_t lie_texture = -1; };
    std::vector<uint8_t> pack;
    std::vector<dsf::DebrisModel> models;
    std::vector<dsf::BreakableRecord> records;
    std::vector<dsf::DebrisPiece> pieces;
    std::vector<uint8_t> bits;
    BreakableTable table{};
    BreakableSystem sys;
    DebrisPool pool;
    DebrisCache cache;

    explicit Fixture(const std::vector<Spec>& specs, uint32_t extra_pack_bytes = 0) {
        for (uint32_t m = 0; m < specs.size(); ++m) {
            const Spec& s = specs[m];
            std::vector<uint8_t> blk(align16(4 + 4 * uint32_t(s.tex.size())), 0);
            std::memcpy(blk.data(), &s.dsa, 4);
            for (uint32_t i = 0; i < s.tex.size(); ++i) std::memcpy(blk.data() + 4 + 4 * i, &s.tex[i], 4);
            blk.resize(blk.size() + align16(s.dsa), 0xD5);
            for (uint32_t t : s.tex) blk.resize(blk.size() + align16(t), 0x7E);
            if (m == 0) blk.resize(blk.size() + extra_pack_bytes);
            dsf::DebrisModel dm{};
            dm.model = uint16_t(1000 + m);
            dm.piece_count = 1;
            dm.first_piece = 0;
            dm.pack_offset = uint32_t(pack.size());
            dm.pack_bytes = uint32_t(blk.size());
            dm.texture_count = uint32_t(s.tex.size());
            models.push_back(dm);
            pack.insert(pack.end(), blk.begin(), blk.end());
            dsf::BreakableRecord r{};
            r.entity_id = int32_t(m);
            r.model = dm.model;
            r.debris_model = uint16_t(m);
            r.hp = 1;
            r.position[0] = s.x;
            r.rotation[3] = 1;
            r.box_half[0] = r.box_half[1] = r.box_half[2] = 0.5f;
            records.push_back(r);
        }
        dsf::DebrisPiece pc{};
        pc.radius = 0.2f;
        pieces.push_back(pc);
        table.record_count = uint32_t(records.size());
        table.records = records.data();
        table.model_count = uint32_t(models.size());
        table.models = models.data();
        table.piece_count = 1;
        table.pieces = pieces.data();
        bits.assign((records.size() + 7) / 8, 0);
        debris_host::reset();
        debris_host::pack = pack.data();
        debris_host::pack_size = uint32_t(pack.size());
        ds::app::g_log[0] = 0;
        DebrisCache::setBlockAllocatorForTest(nullptr);
        CHECK(sys.init(&table, bits.data()));
        CHECK(pool.init());
        CHECK(cache.start("debris.pack", &table));
    }
    ~Fixture() { cache.stop(nullptr); DebrisCache::setBlockAllocatorForTest(nullptr); }
    bool release = true;  // run releasePending after every update (what the runtime does once per frame)
    void tick(float x = 0, float dt = 1.0f) {
        cache.update(Vec3(x, 0, 0), sys, pool, nullptr, dt);
        if (release) cache.releasePending(nullptr);
    }
    void pin(uint16_t model) {
        const float rot[4] = {0, 0, 0, 1};
        CHECK(pool.spawn(0, model, pieces.data(), 1, Vec3(0, 0, 0), rot, Vec3(1, 0, 0)) >= 0);
    }
};

static void loads_nearest_within_radius() {
    Fixture f({{2000, {300}, 5}, {2000, {300}, 10}, {2000, {300}, 20}, {2000, {300}, 3}});
    f.tick();  // requests the nearest (model 3 at 3 m)
    CHECK(debris_host::requests == 1 && debris_host::last_offset == f.models[3].pack_offset);
    CHECK(f.cache.loading() && !f.cache.resident(3));
    f.tick();  // finishes it and requests model 0 (5 m)
    CHECK(f.cache.resident(3) && debris_host::uploads == 1);
    CHECK(debris_host::last_offset == f.models[0].pack_offset);
    f.tick();
    CHECK(f.cache.resident(0));
    f.tick();
    CHECK(f.cache.resident(1));
    for (int i = 0; i < 4; ++i) f.tick();
    CHECK(!f.cache.resident(2));      // 20 m: outside kRadius
    CHECK(debris_host::requests == 3);
    f.tick(10);                       // player moved: 20 m prop is 10 m away
    f.tick(10);
    CHECK(f.cache.resident(2));
    CHECK(f.cache.residentBytes() == 4u * 2000u);
}

static void skips_broken_props() {
    Fixture f({{2000, {300}, 2}, {2000, {300}, 4}});
    CHECK(f.sys.overlapSphere(Vec3(2, 0, 0), 0.6f, 1, BreakSource::PlayerMelee) == 1);  // model 0's prop breaks
    f.tick();
    CHECK(debris_host::last_offset == f.models[1].pack_offset);
}

static void never_exceeds_budget() {
    std::vector<Fixture::Spec> specs;
    for (int i = 0; i < 6; ++i) specs.push_back({100000, {1000}, float(i)});
    Fixture f(specs);
    for (int i = 0; i < 60; ++i) {
        f.tick(float(i % 6));
        CHECK(f.cache.residentBytes() <= DebrisCache::kBudget);
        CHECK(f.cache.residentCount() <= 2);
    }
    CHECK(debris_host::uploads > 2 && debris_host::frees > 0);
    CHECK(debris_host::live == f.cache.residentCount());
}

static void break_before_resident_has_no_pieces() {
    Fixture f({{2000, {300}, 4}});
    CHECK(!f.cache.canSpawn(0));
    CHECK(std::strstr(ds::app::g_log, "debris resident=0"));
    for (uint32_t p = 0; p < DebrisPool::kPiles; ++p) CHECK(!f.pool.active(int(p)));
    f.tick();
    f.tick();
    ds::app::g_log[0] = 0;
    CHECK(f.cache.canSpawn(0));
    CHECK(!std::strstr(ds::app::g_log, "debris resident=0"));
}

static void pile_pins_model() {
    // two 120 KiB models fill the budget; the third needs one evicted.
    Fixture f({{120000, {1000}, 1}, {120000, {1000}, 2}, {120000, {1000}, 30}});
    f.tick(); f.tick();                      // model 0 resident, model 1 in flight
    CHECK(f.cache.resident(0));
    f.pin(0);                                // model 0 is the LRU, but drawn by a pile
    f.tick(26);                              // model 1 arrives; model 2 (30 m) needs room: only model 1 may go
    f.tick(26);
    CHECK(f.cache.resident(0));
    CHECK(f.cache.resident(2) && !f.cache.resident(1));
    CHECK(f.cache.residentBytes() <= DebrisCache::kBudget);
}

// The same three models as pile_pins_model, but the pile on model 0 is released (what the runtime does
// to a resting pile beyond kRadius): model 0 is unpinned again, so as the LRU it is the one evicted.
static void released_pile_unpins_model() {
    Fixture f({{120000, {1000}, 1}, {120000, {1000}, 2}, {120000, {1000}, 30}});
    f.tick(); f.tick();                      // model 0 resident, model 1 in flight
    CHECK(f.cache.resident(0));
    const float rot[4] = {0, 0, 0, 1};
    const int pile = f.pool.spawn(0, 0, f.pieces.data(), 1, Vec3(0, 0, 0), rot, Vec3(1, 0, 0));
    CHECK(pile >= 0 && f.pool.active(pile));
    CHECK(f.pool.release(pile) && !f.pool.active(pile));
    f.tick(26);                              // model 1 arrives; model 2 (30 m) needs room
    f.tick(26);
    CHECK(!f.cache.resident(0));             // the released pile no longer protects its model
    CHECK(f.cache.resident(1) && f.cache.resident(2));
    CHECK(f.cache.residentBytes() <= DebrisCache::kBudget);
}

static void all_pinned_skips_request() {
    Fixture f({{120000, {1000}, 1}, {120000, {1000}, 2}, {120000, {1000}, 30}});
    f.tick(); f.tick(); f.tick();            // models 0 and 1 resident; model 2 is 30 m away
    CHECK(f.cache.resident(0) && f.cache.resident(1));
    f.pin(0);
    f.pin(1);
    const uint32_t before = debris_host::requests, frees = debris_host::frees;
    for (int i = 0; i < 5; ++i) f.tick(25);  // model 2 now within reach, but nothing can be evicted
    CHECK(debris_host::requests == before && debris_host::frees == frees);
    CHECK(f.cache.resident(0) && f.cache.resident(1) && !f.cache.resident(2));
}

static void bad_header_is_rejected_and_never_retried() {
    // texture 0 claims more bytes than the block holds
    Fixture f({{2000, {300}, 1}, {2000, {300}, 2}});
    uint32_t lie = f.models[0].pack_bytes;
    std::memcpy(f.pack.data() + f.models[0].pack_offset + 4, &lie, 4);
    for (int i = 0; i < 8; ++i) f.tick();
    CHECK(f.cache.bad(0) && !f.cache.resident(0));
    CHECK(f.cache.resident(1));
    CHECK(debris_host::requests == 2 && debris_host::uploads == 1);
    CHECK(std::strstr(ds::app::g_log, "debris block bad model=0"));
    // direct layout checks
    DebrisBlock b;
    std::vector<uint8_t> blk(64, 0);
    uint32_t v[3] = {16, 16, 16};
    std::memcpy(blk.data(), v, 12);
    CHECK(debrisBlockLayout(blk.data(), 64, 2, &b) && b.dsa_offset == 16 && b.texture_offset[0] == 32 && b.texture_offset[1] == 48);
    CHECK(!debrisBlockLayout(blk.data(), 63, 2, &b));          // last texture ends at 64
    v[0] = 0; std::memcpy(blk.data(), v, 12);
    CHECK(!debrisBlockLayout(blk.data(), 64, 2, &b));          // empty DSA
    v[0] = 16; v[1] = 0; std::memcpy(blk.data(), v, 12);
    CHECK(!debrisBlockLayout(blk.data(), 64, 2, &b));          // empty texture
    CHECK(!debrisBlockLayout(blk.data(), 64, 0, &b) && !debrisBlockLayout(blk.data(), 64, 9, &b));
    v[0] = 0xFFFFFFF0u; v[1] = 16; std::memcpy(blk.data(), v, 12);
    CHECK(!debrisBlockLayout(blk.data(), 64, 2, &b));          // 64-bit sum, no wrap
}

static unsigned g_allocs = 0;
static bool g_alloc_ok = false;
static void* testAlloc(size_t n) { ++g_allocs; return g_alloc_ok ? std::malloc(n) : nullptr; }

static void failed_allocation_retries_after_two_seconds() {
    Fixture f({{2000, {300}, 4}});
    g_allocs = 0;
    g_alloc_ok = false;
    DebrisCache::setBlockAllocatorForTest(testAlloc);
    f.tick(0, 1.0f);                            // now 1.0: allocation fails, retry at 3.0
    CHECK(g_allocs == 1 && !f.cache.loading() && debris_host::requests == 0);
    f.tick(0, 1.0f);                            // now 2.0: no attempt
    CHECK(g_allocs == 1);
    g_alloc_ok = true;
    f.tick(0, 1.0f);                            // now 3.0: attempt, succeeds
    CHECK(g_allocs == 2 && f.cache.loading() && debris_host::requests == 1);
    f.tick(0, 0.0f);
    CHECK(f.cache.resident(0));
    CHECK(!std::strstr(ds::app::g_log, "failed"));
}

static void start_and_stop_free_everything() {
    Fixture f({{2000, {300}, 1}, {2000, {300}, 2}});
    f.tick(); f.tick(); f.tick();
    CHECK(debris_host::live == 2);
    f.cache.stop(nullptr);
    CHECK(debris_host::live == 0 && f.cache.residentBytes() == 0 && !f.cache.resident(0));
    debris_host::refuse_open = true;
    CHECK(!f.cache.start("x", &f.table));
    debris_host::refuse_open = false;
}

static void evicted_model_is_freed_only_by_release_pending() {
    Fixture f({{120000, {1000}, 1}, {120000, {1000}, 2}, {120000, {1000}, 30}});
    f.release = false;
    f.tick(); f.tick(); f.tick(26);                 // 0 and 1 resident, 2 requested
    CHECK(f.cache.resident(0) && f.cache.resident(1) && debris_host::live == 2);
    f.tick(26);                                      // 2 arrives; the LRU (model 0) is evicted
    CHECK(f.cache.resident(2) && !f.cache.resident(0));
    CHECK(debris_host::frees == 0 && debris_host::live == 3);  // GPU copy still alive
    CHECK(f.cache.residentBytes() <= DebrisCache::kBudget);
    const uint32_t before = debris_host::requests;
    for (int i = 0; i < 4; ++i) f.tick(0);          // model 0 is in range again but still Pending
    CHECK(debris_host::requests == before && !f.cache.loading());
    f.cache.releasePending(nullptr);
    CHECK(debris_host::frees == 1 && debris_host::live == 2);
    f.tick(0);                                       // now it may be requested again
    CHECK(debris_host::requests == before + 1);
    f.cache.stop(nullptr);
    CHECK(debris_host::live == 0);
}

static void stop_frees_pending_models() {
    Fixture f({{120000, {1000}, 1}, {120000, {1000}, 2}, {120000, {1000}, 30}});
    f.release = false;
    f.tick(); f.tick(); f.tick(26); f.tick(26);
    CHECK(debris_host::live == 3);
    f.cache.stop(nullptr);
    CHECK(debris_host::live == 0);
}

static void real_gpu_size_over_estimate_is_remembered() {
    // pack_bytes is small but each model really takes 200000 bytes of GPU memory.
    Fixture f({{2000, {300}, 1}, {2000, {300}, 2}});
    debris_host::gpu_bytes_override = 200000;
    f.tick(); f.tick(); f.tick();
    CHECK(f.cache.residentBytes() <= DebrisCache::kBudget);
    CHECK(f.cache.residentCount() == 1 && f.cache.resident(0) && !f.cache.resident(1));  // the nearer one stays
    CHECK(debris_host::uploads == 2 && debris_host::frees == 1);
    for (int i = 0; i < 10; ++i) f.tick();
    CHECK(debris_host::uploads == 2);                 // its real size is known now: not read again for nothing
    for (int i = 0; i < 4; ++i) f.tick(16.5f);        // model 0 is out of reach: model 1 takes its place
    CHECK(f.cache.resident(1) && !f.cache.resident(0) && debris_host::uploads == 3);
}

static void more_props_than_the_budget_do_not_cycle() {
    // Six models of 100 KB around the player, two fit: the nearest two stay, however long the player stands there.
    std::vector<Fixture::Spec> specs;
    for (int i = 0; i < 6; ++i) specs.push_back({100000, {1000}, 1.0f + float(i)});
    Fixture f(specs);
    for (int i = 0; i < 100; ++i) f.tick();
    CHECK(f.cache.resident(0) && f.cache.resident(1) && f.cache.residentCount() == 2);
    CHECK(debris_host::uploads == 2 && debris_host::requests == 2 && debris_host::frees == 0);
    for (int i = 0; i < 100; ++i) f.tick(i & 1 ? 0.0f : 1.5f);  // small steps swap nothing
    CHECK(debris_host::uploads == 2);
    for (int i = 0; i < 100; ++i) f.tick(8);                      // two metres past the far end: the nearest two again
    CHECK(f.cache.resident(5) && f.cache.resident(4) && debris_host::uploads == 4);
}

static void newcomer_too_large_for_pinned_neighbours_waits() {
    Fixture f({{2000, {300}, 1}, {2000, {300}, 2}});
    debris_host::gpu_bytes_override = 200000;
    f.tick(); f.tick();
    CHECK(f.cache.resident(0));
    f.pin(0);
    f.tick(); f.tick();
    CHECK(!f.cache.bad(1) && !f.cache.resident(1) && f.cache.resident(0));
    CHECK(f.cache.residentBytes() == 200000);
    const uint32_t before = debris_host::requests;
    for (int i = 0; i < 6; ++i) f.tick();
    CHECK(debris_host::requests == before && debris_host::live == 1);  // not read again, its GPU copy freed
}

static void failed_read_retries_once_after_two_seconds() {
    Fixture f({{2000, {300}, 1}});
    debris_host::fail_read = true;
    f.tick(0, 1.0f);                       // now 1: request, fails
    CHECK(debris_host::requests == 1);
    f.tick(0, 1.0f);                       // now 2: failure seen, retry at 4
    CHECK(!f.cache.bad(0) && std::strstr(ds::app::g_log, "(retry)"));
    f.tick(0, 1.0f);                       // now 3: waiting
    CHECK(debris_host::requests == 1);
    f.tick(0, 1.0f);                       // now 4: second request, fails
    CHECK(debris_host::requests == 2);
    f.tick(0, 1.0f);                       // second failure: Bad
    CHECK(f.cache.bad(0));
    for (int i = 0; i < 5; ++i) f.tick(0, 1.0f);
    CHECK(debris_host::requests == 2 && debris_host::uploads == 0);
    // a read that succeeds on the retry loads the model
    Fixture g({{2000, {300}, 1}});
    debris_host::fail_read = true;
    g.tick(0, 1.0f); g.tick(0, 1.0f);
    debris_host::fail_read = false;
    g.tick(0, 1.0f); g.tick(0, 1.0f); g.tick(0, 1.0f);
    CHECK(g.cache.resident(0) && !g.cache.bad(0));
}

static void failed_upload_is_bad_at_once() {
    Fixture f({{2000, {300}, 1}});
    debris_host::fail_upload = true;
    for (int i = 0; i < 6; ++i) f.tick();
    CHECK(f.cache.bad(0) && debris_host::requests == 1 && debris_host::uploads == 0);
    CHECK(std::strstr(ds::app::g_log, "debris upload failed model=0"));
}

static void refused_request_evicts_nothing_and_retries() {
    Fixture f({{120000, {1000}, 1}, {120000, {1000}, 2}, {120000, {1000}, 30}});
    f.tick(); f.tick(); f.tick();
    CHECK(f.cache.residentCount() == 2);
    debris_host::refuse_request = true;
    f.tick(26, 1.0f);                       // needs room, but the reader refuses
    CHECK(!f.cache.loading() && f.cache.residentCount() == 2 && debris_host::frees == 0);
    f.tick(26, 1.0f);                       // retry timer still running
    debris_host::refuse_request = false;
    f.tick(26, 1.0f);                       // 2 s passed
    CHECK(f.cache.loading());
    f.tick(26, 1.0f);
    CHECK(f.cache.resident(2) && f.cache.residentCount() == 2 && debris_host::frees == 1);
}

static void oversize_pack_is_bad_and_logged() {
    Fixture f({{2000, {300}, 1}}, 300000);
    f.tick();
    CHECK(f.cache.bad(0) && debris_host::requests == 0);
    CHECK(std::strstr(ds::app::g_log, "never fits"));
}

int main() {
    evicted_model_is_freed_only_by_release_pending();
    stop_frees_pending_models();
    real_gpu_size_over_estimate_is_remembered();
    more_props_than_the_budget_do_not_cycle();
    newcomer_too_large_for_pinned_neighbours_waits();
    failed_read_retries_once_after_two_seconds();
    failed_upload_is_bad_at_once();
    refused_request_evicts_nothing_and_retries();
    oversize_pack_is_bad_and_logged();
    loads_nearest_within_radius();
    skips_broken_props();
    never_exceeds_budget();
    break_before_resident_has_no_pieces();
    pile_pins_model();
    released_pile_unpins_model();
    all_pinned_skips_request();
    bad_header_is_rejected_and_never_retried();
    failed_allocation_retries_after_two_seconds();
    start_and_stop_free_everything();
    std::printf(g_failed ? "FAILED: %d\n" : "breakables_runtime_tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
