// WeaponPackResidency (src/runtime/weapon_pack_residency.cpp) over synthetic DSA files written to a
// temporary directory: a base character (the player's c0000 stand-in) and per-group packs that share
// its skeleton. Keys go through a counting allocator; malloc is wrapped (-Wl,--wrap=malloc) so a
// test can make the composite view's one allocation fail.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

#include "../engine/anim_test_util.h"
#include "engine/core/crc32.h"
#include "runtime/weapon_pack_residency.h"

namespace ds::app {
static std::string g_log;
void logf(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_log += line;
    g_log += '\n';
}
}  // namespace ds::app

static int g_malloc_fail_after = -1;  // the n-th malloc from now returns null (-1: never)
static bool g_malloc_fail_all = false;
static int g_malloc_refused = 0;  // mallocs refused by g_malloc_fail_all
extern "C" void* __real_malloc(size_t);
extern "C" void* __wrap_malloc(size_t n) {
    if (g_malloc_fail_all) {
        g_malloc_refused++;
        return nullptr;
    }
    if (g_malloc_fail_after >= 0 && g_malloc_fail_after-- == 0) return nullptr;
    return __real_malloc(n);
}

using namespace ds;
using namespace ds::runtime;
using animtest::SyntheticCharacter;

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                    \
    do {                                                            \
        ++g_checks;                                                 \
        if (!(c)) {                                                 \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
            ++g_failed;                                             \
        }                                                           \
    } while (0)

// ---- counting key allocator -------------------------------------------------------------------
struct KeyCounter {
    uint64_t live_bytes = 0, live_blocks = 0, allocations = 0, allocated_bytes = 0;
    int fail_after = -1;  // the n-th allocation from now fails (-1: never)
    uint64_t limit = UINT64_MAX;  // an allocation that would take live_bytes past this fails
    uint64_t refused = 0;         // allocations refused by limit
    uint32_t room = UINT32_MAX;   // what free_bytes reports
    uint64_t room_queries = 0;    // free_bytes calls
};
static KeyCounter g_keys;
static uint64_t g_scratch_live = 0, g_scratch_allocations = 0;
static bool g_scratch_fail = false;  // every scratch block is refused
struct BlockHeader {
    uint64_t bytes;
    uint64_t pad;
};
static void* countingKeys(size_t bytes, void* context) {
    auto& k = *static_cast<KeyCounter*>(context);
    if (k.fail_after >= 0 && k.fail_after-- == 0) return nullptr;
    if (k.live_bytes + bytes > k.limit) {
        k.refused++;
        return nullptr;
    }
    auto* h = static_cast<BlockHeader*>(std::malloc(bytes + sizeof(BlockHeader)));
    if (!h) return nullptr;
    h->bytes = bytes;
    k.live_bytes += bytes;
    k.live_blocks++;
    k.allocations++;
    k.allocated_bytes += bytes;
    return h + 1;
}
static void releaseCountingKeys(void* p) {
    if (!p) return;
    auto* h = static_cast<BlockHeader*>(p) - 1;
    g_keys.live_bytes -= h->bytes;
    g_keys.live_blocks--;
    std::free(h);
}
static void* countingScratch(size_t bytes) {
    if (g_scratch_fail) return nullptr;
    auto* h = static_cast<BlockHeader*>(std::malloc(bytes + sizeof(BlockHeader)));
    if (!h) return nullptr;
    h->bytes = bytes;
    g_scratch_live += bytes;
    g_scratch_allocations++;
    return h + 1;
}
static void releaseCountingScratch(void* p) {
    if (!p) return;
    auto* h = static_cast<BlockHeader*>(p) - 1;
    g_scratch_live -= h->bytes;
    std::free(h);
}
static uint32_t countingRoom(void* context) {
    auto& k = *static_cast<KeyCounter*>(context);
    k.room_queries++;
    return k.room;
}
static WeaponPackAllocator countingAllocator() {
    WeaponPackAllocator a;
    a.free_bytes = countingRoom;
    a.allocate_keys = countingKeys;
    a.release_keys = releaseCountingKeys;
    a.context = &g_keys;
    a.allocate_scratch = countingScratch;
    a.release_scratch = releaseCountingScratch;
    return a;
}

// ---- synthetic DSA files ----------------------------------------------------------------------
static std::string g_dir;

// The INFO..INST sections parseCharacter requires (no mesh, no textures) plus the clips of `s`.
static std::vector<uint8_t> dsaBytes(const SyntheticCharacter& s) {
    struct Sec {
        uint32_t type;
        const void* data;
        uint32_t size, count;
    };
    const Sec secs[] = {
        {dsf::kSecCharInfo, &s.info, uint32_t(sizeof(s.info)), 1},
        {dsf::kSecCharBones, s.bones.data(), uint32_t(s.bones.size() * sizeof(dsf::CharBone)), uint32_t(s.bones.size())},
        {dsf::kSecCharTextures, nullptr, 0, 0},
        {dsf::kSecCharMaterials, nullptr, 0, 0},
        {dsf::kSecCharBatches, nullptr, 0, 0},
        {dsf::kSecCharVertexData, nullptr, 0, 0},
        {dsf::kSecCharAnims, s.anims.data(), uint32_t(s.anims.size() * sizeof(dsf::CharAnim)), uint32_t(s.anims.size())},
        {dsf::kSecCharKeys, s.keys.data(), uint32_t(s.keys.size() * sizeof(dsf::AnimKey)), uint32_t(s.keys.size())},
        {dsf::kSecCharEvents, s.events.data(), uint32_t(s.events.size() * sizeof(dsf::TaeEvent)), uint32_t(s.events.size())},
        {dsf::kSecCharInstances, nullptr, 0, 0},
    };
    const uint32_t n = uint32_t(sizeof(secs) / sizeof(secs[0]));
    std::vector<uint8_t> out(sizeof(dsf::FileHeader) + n * sizeof(dsf::SectionEntry), 0);
    std::vector<dsf::SectionEntry> table(n);
    for (uint32_t i = 0; i < n; i++) {
        while (out.size() % 4) out.push_back(0);
        table[i] = {secs[i].type, uint32_t(out.size()), secs[i].size, secs[i].count};
        const auto* p = static_cast<const uint8_t*>(secs[i].data);
        if (secs[i].size) out.insert(out.end(), p, p + secs[i].size);
    }
    while (out.size() % 4) out.push_back(0);
    dsf::FileHeader h{};
    h.magic = dsf::kCharMagic;
    h.version = dsf::kCharVersion;
    h.header_size = sizeof(h);
    h.file_size = uint32_t(out.size());
    h.section_count = n;
    h.section_table_offset = sizeof(h);
    h.meta_end = uint32_t(out.size());
    std::memcpy(out.data() + sizeof(h), table.data(), n * sizeof(dsf::SectionEntry));
    h.meta_crc32 = crc32(out.data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
    std::memcpy(out.data(), &h, sizeof(h));
    return out;
}
static void writeFile(const std::string& path, const std::vector<uint8_t>& bytes) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::printf("cannot write %s\n", path.c_str());
        std::exit(2);
    }
    std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
}
static std::string packPath(uint8_t group) {
    char name[32];
    std::snprintf(name, sizeof(name), "/wp_a%02u.dsa", unsigned(group));
    return g_dir + name;
}
// A pack of `group`: clips group*10000 + 0/1/2 (several distinct key blocks, for stepped reads).
static SyntheticCharacter* packCharacter(uint8_t group) {
    auto* s = new SyntheticCharacter;
    s->anims.clear();
    s->keys.clear();
    s->events.clear();
    const uint32_t id = uint32_t(group) * 10000u;
    s->addClip(id, 12, false, {SyntheticCharacter::ev(1, 0.1f, 0.2f)}, 0.01f * float(group));
    s->addClip(id + 1, 9, false, {SyntheticCharacter::ev(2, 0.05f, 0.15f)}, 0.02f * float(group));
    s->addClip(id + 2, 20, true, {}, 0.03f * float(group));
    return s;
}
static void writePack(uint8_t group) {
    SyntheticCharacter* s = packCharacter(group);
    writeFile(packPath(group), dsaBytes(*s));
    delete s;
}
static void removePack(uint8_t group) { std::remove(packPath(group).c_str()); }

static bool hasClip(const CharacterData& c, uint32_t id) {
    for (uint32_t i = 0; i < c.anim_count; i++)
        if (c.anims[i].id == id) return true;
    return false;
}
static bool viewHasGroup(const WeaponPackResidency& w, uint8_t group) { return hasClip(w.view(), uint32_t(group) * 10000u); }

// The base (c0000 stand-in): SyntheticCharacter's clips 100/200/300, loaded contiguously.
struct Base {
    CharacterData data;
    Base() {
        SyntheticCharacter s;
        const std::string path = g_dir + "/base.dsa";
        writeFile(path, dsaBytes(s));
        if (loadCharacter(path.c_str(), &data) != LoadError::None) {
            std::printf("base load failed\n");
            std::exit(2);
        }
    }
    ~Base() { freeCharacter(&data); }
};

static void stream(WeaponPackResidency& w, uint8_t group, uint32_t budget = 64, int max_updates = 200) {
    for (int i = 0; i < max_updates && !w.loaded(group) && !w.failed(group); i++) w.update(budget);
}
static void configure(WeaponPackResidency& w) { w.configure(g_dir.c_str(), countingAllocator()); }

// ---- tests ------------------------------------------------------------------------------------
static void wantLoadsAndCommits() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        CHECK(w.view().anim_count == 0 && !w.ready(23));
        w.want(23, 0);
        CHECK(!w.ready(23) && !w.pack(23) && !w.failed(23));
        CHECK(g_keys.live_bytes == 0);  // want() does not allocate
        w.update(64);                   // the first update opens the file, the second reads the (small) core block
        CHECK(!w.loaded(23) && g_keys.live_blocks == 0 && g_scratch_live == 0);
        w.update(64);
        CHECK(!w.loaded(23) && g_keys.live_blocks == 0 && g_scratch_live > 0);
        stream(w, 23);
        CHECK(w.loaded(23) && !w.pack(23) && !w.ready(23));  // loaded, not yet in the view
        CHECK(g_keys.live_bytes > 0 && g_scratch_live == 0);
        CHECK(w.memory().packs == 1 && w.memory().key_bytes == g_keys.live_bytes && w.memory().core_bytes > 0);
        CHECK(w.commit(base.data));
        CHECK(w.ready(23));
        CHECK(w.view().anim_count == base.data.anim_count + 3);
        CHECK(hasClip(w.view(), 100) && viewHasGroup(w, 23) && hasClip(w.view(), 230002));
        CHECK(w.memory().view_bytes > 0);
        CHECK(ds::app::g_log.find("weapon pack: load group=23") != std::string::npos);
        CHECK(ds::app::g_log.find("result=ok") != std::string::npos);
        // A group with no request stays out.
        CHECK(!w.ready(28) && !w.pack(28) && !w.failed(28));
    }
    CHECK(g_keys.live_bytes == 0 && g_keys.live_blocks == 0 && g_scratch_live == 0);
    std::printf("wantLoadsAndCommits\n");
}

static void sameGroupBothHandsOnePack() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(23, 23);
        CHECK(w.loadNow(base.data));
        CHECK(w.ready(23) && w.memory().packs == 1);
        CHECK(w.view().anim_count == base.data.anim_count + 3);
        const uint64_t bytes = g_keys.live_bytes;
        // Same group moving between hands loads nothing.
        w.want(0, 23);
        w.update(1 << 20);
        CHECK(w.commit(base.data) && w.ready(23) && g_keys.live_bytes == bytes);
        // Group 0 is no pack.
        w.want(0, 0);
        CHECK(!w.ready(0) && !w.pack(0));
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("sameGroupBothHandsOnePack\n");
}

static void switchReleasesOldAfterViewRebuild() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(23, 0);
        CHECK(w.loadNow(base.data) && w.ready(23));
        const uint64_t a23_bytes = g_keys.live_bytes;
        const CharacterData* old = w.pack(23);
        w.want(28, 0);
        // Not wanted any more: no attacks with it, but its clips stay in the view and its keys
        // stay allocated until a commit rebuilt the view without it.
        CHECK(!w.ready(23) && w.pack(23) == old && viewHasGroup(w, 23));
        CHECK(g_keys.live_bytes == a23_bytes);
        w.update(1 << 20);  // no new load while the old pack awaits its release
        CHECK(g_keys.live_bytes == a23_bytes && !w.loaded(28) && g_scratch_live == 0);
        CHECK(w.commit(base.data));
        CHECK(!viewHasGroup(w, 23) && !w.pack(23) && g_keys.live_bytes == 0);
        CHECK(w.view().anim_count == base.data.anim_count);
        CHECK(!w.ready(28));
        stream(w, 28);
        CHECK(w.loaded(28) && !w.pack(28) && !w.ready(28) && !viewHasGroup(w, 28));
        CHECK(w.commit(base.data) && w.ready(28) && viewHasGroup(w, 28) && !viewHasGroup(w, 23));
        CHECK(w.memory().packs == 1);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("switchReleasesOldAfterViewRebuild\n");
}

static void pinnedPackSurvivesUnwant() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(23, 0);
        CHECK(w.loadNow(base.data));
        w.pin(23);
        w.pin(23);  // pins count
        const CharacterData* lent = w.pack(23);
        w.want(28, 0);
        CHECK(w.ready(23) && w.pack(23) == lent);
        stream(w, 28);
        CHECK(w.commit(base.data));
        CHECK(w.ready(23) && w.ready(28) && viewHasGroup(w, 23) && viewHasGroup(w, 28) && w.pack(23) == lent);
        CHECK(w.memory().packs == 2);
        w.unpin(23);
        CHECK(w.commit(base.data) && w.ready(23) && w.pack(23) == lent);  // one pin left
        w.unpin(23);
        CHECK(!w.ready(23) && w.pack(23) && viewHasGroup(w, 23));  // released only by the commit
        CHECK(w.commit(base.data) && !w.pack(23) && !viewHasGroup(w, 23) && w.ready(28));
        CHECK(w.memory().packs == 1);
        w.unpin(23);  // more unpins than pins: ignored
        CHECK(w.ready(28));
        // A pin alone loads and keeps a pack nobody wields.
        w.pin(20);
        w.update(1 << 20);
        stream(w, 20, 1 << 20);
        CHECK(w.commit(base.data) && w.ready(20) && w.ready(28));
        w.unpin(20);
        CHECK(w.commit(base.data) && !w.pack(20));
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("pinnedPackSurvivesUnwant\n");
}

static void pinOverflowRefusedNotEvicted() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(20, 23);
        w.pin(28);
        CHECK(w.loadNow(base.data));
        CHECK(w.ready(20) && w.ready(23) && w.ready(28) && w.memory().packs == 3);
        w.pin(32);  // the cast clips of a spell
        CHECK(w.loadNow(base.data) && w.ready(32) && w.memory().packs == 4);
        w.pin(25);  // Solaire's
        w.pin(26);  // the rolls of a ring
        w.pin(27);  // the warp between bonfires
        w.pin(24);  // the player's reactions to heavy blows
        w.pin(250);  // the Prism Stone
        w.pin(251);  // the Binoculars
        w.pin(29);  // the clips of a death: the eleventh place
        w.pin(252);  // the guard with both hands: the twelfth and last
        CHECK(w.loadNow(base.data) && w.ready(25) && w.ready(26) && w.ready(27) && w.ready(24) && w.ready(29));
        CHECK(w.ready(250) && w.ready(251) && w.ready(252) && w.memory().packs == 12);
        w.pin(30);  // a thirteenth pack does not fit: refused, nothing evicted
        CHECK(ds::app::g_log.find("weapon pack: refused group=30") != std::string::npos);
        for (int i = 0; i < 20; i++) w.update(1 << 20);
        CHECK(w.commit(base.data));
        CHECK(!w.ready(30) && !w.pack(30) && !w.failed(30));
        CHECK(w.ready(20) && w.ready(23) && w.ready(28) && w.ready(32) && w.memory().packs == 12);
        // A wanted group refused the same way while twelve are pinned or wanted.
        w.want(20, 31);
        CHECK(!w.ready(23) && w.ready(20) && w.ready(28));
        CHECK(w.commit(base.data) && !w.pack(23));
        stream(w, 31, 1 << 20);
        CHECK(w.commit(base.data) && w.ready(31) && !w.pack(30));
        // Room appears: the refused pin is admitted and loads.
        w.unpin(28);
        CHECK(w.commit(base.data) && !w.pack(28));
        stream(w, 30, 1 << 20);
        CHECK(w.commit(base.data) && w.ready(30) && w.ready(20) && w.ready(31));
        w.unpin(30);
        w.unpin(32);
        w.unpin(25);
        w.unpin(26);
        w.unpin(27);
        w.unpin(24);
        w.unpin(29);
        w.unpin(250);
        w.unpin(251);
        w.unpin(252);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("pinOverflowRefusedNotEvicted\n");
}

static void abortMidStreamReleasesAll() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(23, 0);
        w.update(1);  // opened
        w.update(1);  // core block
        w.update(1);  // one clip
        CHECK(!w.loaded(23) && g_keys.live_blocks == 1 && g_scratch_live > 0);
        w.want(28, 0);  // dropped while streaming: aborted at once
        CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0 && !w.pack(23) && !w.failed(23));
        CHECK(ds::app::g_log.find("weapon pack: abort group=23") != std::string::npos);
        w.update(1);
        w.update(1);
        w.update(1);
        CHECK(g_keys.live_blocks == 1);
        w.releaseAll();  // map unload or death while streaming
        CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0 && w.view().anim_count == 0);
        CHECK(w.memory().packs == 0 && w.memory().view_bytes == 0 && !w.ready(28));
        // The next map loads the equipped packs.
        CHECK(w.loadNow(base.data) && w.ready(28) && !w.pack(23));
        // Death with packs resident and one streaming.
        w.want(28, 23);
        w.update(1);
        w.update(1);
        w.releaseAll();
        CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0 && w.view().anim_count == 0);
        CHECK(w.loadNow(base.data) && w.ready(28) && w.ready(23));
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("abortMidStreamReleasesAll\n");
}

static void failedLoadLeavesNothingAndRetries() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        // Missing file.
        removePack(23);
        w.want(23, 0);
        stream(w, 23);
        CHECK(w.failed(23) && !w.ready(23) && !w.pack(23));
        CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
        CHECK(ds::app::g_log.find("group=23") != std::string::npos &&
              ds::app::g_log.find("result=file not found") != std::string::npos);
        CHECK(w.commit(base.data) && !w.ready(23));
        // Asking again with the same request does not retry.
        w.want(23, 0);
        w.update(64);
        CHECK(w.failed(23));
        // Retry after the request went away and came back.
        writePack(23);
        w.want(0, 0);
        CHECK(!w.failed(23));
        w.want(23, 0);
        stream(w, 23);
        CHECK(w.commit(base.data) && w.ready(23) && !w.failed(23));

        // Bad CRC: one key byte changed (meta_crc32 covers the keys), found at the last read.
        {
            SyntheticCharacter* s = packCharacter(28);
            std::vector<uint8_t> bytes = dsaBytes(*s);
            delete s;
            dsf::FileHeader h;
            std::memcpy(&h, bytes.data(), sizeof(h));
            for (uint32_t i = 0; i < h.section_count; i++) {
                dsf::SectionEntry e;
                std::memcpy(&e, bytes.data() + sizeof(h) + i * sizeof(e), sizeof(e));
                if (e.type == dsf::kSecCharKeys) bytes[e.offset + e.size - 3] ^= 0x40;  // the last clip's last key
            }
            writeFile(packPath(28), bytes);
        }
        w.want(23, 28);
        stream(w, 28, 1);
        CHECK(w.failed(28) && !w.pack(28) && w.ready(23));
        CHECK(ds::app::g_log.find("load group=28 file=" + g_dir + "/wp_a28.dsa result=CRC mismatch") != std::string::npos);
        CHECK(w.memory().packs == 1 && g_scratch_live == 0);
        CHECK(w.commit(base.data) && !w.ready(28) && w.ready(23));
        writePack(28);
        w.want(23, 0);
        w.want(23, 28);
        stream(w, 28, 1);
        CHECK(w.commit(base.data) && w.ready(28));

        // Key allocator out of memory mid-stream (the second clip).
        writePack(20);
        w.want(20, 0);
        CHECK(w.commit(base.data));  // releases 23 and 28
        CHECK(g_keys.live_bytes == 0);
        g_keys.fail_after = 1;
        stream(w, 20, 1);
        g_keys.fail_after = -1;
        CHECK(w.failed(20) && !w.pack(20) && g_keys.live_bytes == 0 && g_scratch_live == 0);
        CHECK(ds::app::g_log.find("result=out of memory") != std::string::npos);
        w.want(0, 0);
        w.want(20, 0);
        stream(w, 20, 1);
        CHECK(w.commit(base.data) && w.ready(20));

        // A pack whose skeleton differs from the base: loads, then the commit refuses it.
        {
            SyntheticCharacter* s = packCharacter(30);
            s->bones[2].local_t[0] += 0.5f;
            writeFile(packPath(30), dsaBytes(*s));
            delete s;
        }
        const uint32_t view_clips = w.view().anim_count;
        w.want(20, 30);
        stream(w, 30, 1 << 20);
        CHECK(w.loaded(30) && !w.pack(30));
        CHECK(w.commit(base.data));  // the view goes on without the refused pack
        CHECK(w.failed(30) && !w.pack(30) && !w.ready(30) && w.ready(20) && w.view().anim_count == view_clips);
        CHECK(ds::app::g_log.find("group=30 refused by the view result=incompatible data") != std::string::npos);
        CHECK(w.memory().packs == 1);
        CHECK(w.commit(base.data) && w.ready(20));
        writePack(30);
        w.want(20, 0);
        w.want(20, 30);
        CHECK(w.loadNow(base.data) && w.ready(30));
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("failedLoadLeavesNothingAndRetries\n");
}

static void noAllocationInSteadyUpdate() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(23, 20);
        w.pin(23);
        CHECK(w.loadNow(base.data));
        const uint64_t allocations = g_keys.allocations, scratch = g_scratch_allocations;
        const dsf::CharAnim* anims = w.view().anims;
        const uint32_t view_bytes = w.memory().view_bytes;
        g_malloc_fail_after = 0;  // any malloc would fail (and be seen below)
        bool ok = true;
        for (int frame = 0; frame < 30; frame++) {
            w.update(96u << 10);
            w.want(23, 20);  // the same request every frame changes nothing
            ok = w.commit(base.data) && ok;
        }
        const bool no_malloc = g_malloc_fail_after == 0;
        g_malloc_fail_after = -1;
        CHECK(ok && no_malloc);
        CHECK(g_keys.allocations == allocations && g_scratch_allocations == scratch);
        CHECK(w.view().anims == anims && w.memory().view_bytes == view_bytes);
        w.unpin(23);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("noAllocationInSteadyUpdate\n");
}

static void commitFailureKeepsOldPacks() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(23, 28);
        CHECK(w.loadNow(base.data) && w.ready(23) && w.ready(28));
        const uint64_t bytes = g_keys.live_bytes;
        const CharacterData* old = w.pack(23);
        w.want(28, 0);
        g_malloc_fail_after = 0;  // the view's block cannot be allocated
        const bool committed = w.commit(base.data);
        g_malloc_fail_after = -1;
        CHECK(!committed);
        CHECK(w.pack(23) == old && viewHasGroup(w, 23) && viewHasGroup(w, 28) && g_keys.live_bytes == bytes);
        CHECK(!w.failed(23) && !w.failed(28) && w.ready(28));
        CHECK(ds::app::g_log.find("weapon pack: commit failed") != std::string::npos);
        // A map load while the dropped pack cannot be released loads nothing new.
        w.want(28, 20);
        const uint64_t allocations = g_keys.allocations;
        g_malloc_fail_all = true;
        const bool loaded = w.loadNow(base.data);
        g_malloc_fail_all = false;
        CHECK(!loaded && g_keys.allocations == allocations && !w.loaded(20));
        CHECK(w.pack(23) == old && viewHasGroup(w, 23) && g_keys.live_bytes == bytes);
        CHECK(ds::app::g_log.find("no pack loaded") != std::string::npos);
        w.want(28, 0);
        CHECK(w.commit(base.data));
        CHECK(!w.pack(23) && !viewHasGroup(w, 23) && w.ready(28) && g_keys.live_bytes < bytes);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("commitFailureKeepsOldPacks\n");
}

static size_t countOf(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) n++;
    return n;
}

// A pack whose skeleton differs from the base's (wp_a32), and one whose clip 230000 has other keys
// than a23's (wp_a33).
static void writeBadPacks() {
    SyntheticCharacter* s = packCharacter(32);
    s->bones[2].local_t[0] += 0.5f;
    writeFile(packPath(32), dsaBytes(*s));
    delete s;
    s = packCharacter(33);
    s->anims[0].id = 230000;
    writeFile(packPath(33), dsaBytes(*s));
    delete s;
}

static void viewFailureBlamesOnlyCulprit() {
    Base base;
    writeBadPacks();
    {
        // Map load with two new packs, one bad: the good one joins the view, only the bad one fails.
        WeaponPackResidency w;
        configure(w);
        w.want(20, 32);
        CHECK(!w.loadNow(base.data));
        CHECK(w.ready(20) && viewHasGroup(w, 20) && !w.failed(20));
        CHECK(w.failed(32) && !w.ready(32) && !w.pack(32) && !w.loaded(32) && !viewHasGroup(w, 32));
        CHECK(w.memory().packs == 1);
        CHECK(countOf(ds::app::g_log, "group=32 refused by the view") == 1);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    {
        // The good one pinned (Solaire) and the bad one wanted, both new during play.
        WeaponPackResidency w;
        configure(w);
        CHECK(w.loadNow(base.data));  // the base alone
        w.pin(23);
        w.want(32, 0);
        stream(w, 23, 1 << 20);
        stream(w, 32, 1 << 20);
        CHECK(w.loaded(23) && w.loaded(32));
        CHECK(w.commit(base.data));
        CHECK(w.ready(23) && w.pack(23) && viewHasGroup(w, 23) && !w.failed(23));
        CHECK(w.failed(32) && !w.loaded(32) && !viewHasGroup(w, 32));
        // A clip a23 holds with other keys (a33): the later part is blamed, a23 stays.
        w.want(33, 0);
        CHECK(w.commit(base.data));  // drops a32's failed record; nothing to release
        stream(w, 33, 1 << 20);
        CHECK(w.commit(base.data));
        CHECK(w.ready(23) && w.failed(33) && !w.loaded(33) && w.memory().packs == 1);
        w.unpin(23);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    {
        // The bad pack pinned: kept loaded (never freed under a pin) but out of the view.
        WeaponPackResidency w;
        configure(w);
        w.pin(32);
        w.want(23, 0);
        CHECK(!w.loadNow(base.data));
        CHECK(w.ready(23) && viewHasGroup(w, 23) && !w.failed(23));
        CHECK(w.failed(32) && !w.ready(32) && !w.pack(32) && !w.loaded(32) && w.memory().packs == 2);
        CHECK(ds::app::g_log.find("group=32 refused by the view result=incompatible data (skeleton or clip mismatch); "
                                  "pinned, kept loaded out of the view") != std::string::npos);
        const uint64_t bytes = g_keys.live_bytes;
        for (int i = 0; i < 5; i++) {
            w.update(1 << 20);
            CHECK(w.commit(base.data));
        }
        CHECK(g_keys.live_bytes == bytes && w.failed(32));  // no reload, no rebuild
        w.unpin(32);  // withdrawn: freed at once (it was never in the view)
        CHECK(w.memory().packs == 1 && g_keys.live_bytes < bytes && !w.failed(32));
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    {
        // Two new packs disagreeing on a clip: the pinned one is tried first and kept.
        WeaponPackResidency w;
        configure(w);
        w.pin(33);
        w.want(23, 0);
        CHECK(!w.loadNow(base.data));
        CHECK(w.ready(33) && w.pack(33) && !w.failed(33));
        CHECK(w.failed(23) && !w.loaded(23) && w.memory().packs == 1);
        w.unpin(33);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    removePack(32);
    removePack(33);
    std::printf("viewFailureBlamesOnlyCulprit\n");
}

static void persistentCommitOomLogsOnce() {
    Base base;
    {
        WeaponPackResidency w;
        configure(w);
        w.want(23, 28);
        CHECK(w.loadNow(base.data));
        w.want(28, 0);
        const size_t before = countOf(ds::app::g_log, "weapon pack: commit failed");
        g_malloc_fail_all = true;
        g_malloc_refused = 0;
        int failures = 0;
        for (int frame = 0; frame < 100; frame++) failures += !w.commit(base.data);
        g_malloc_fail_all = false;
        CHECK(failures == 100);
        // Backed off: one build attempt (one malloc) per kCommitRetryWait + 1 commits, not one per frame.
        CHECK(g_malloc_refused >= 1 && g_malloc_refused <= 100 / int(WeaponPackResidency::kCommitRetryWait + 1) + 1);
        CHECK(countOf(ds::app::g_log, "weapon pack: commit failed") == before + 1);
        CHECK(w.pack(23) && viewHasGroup(w, 23) && !w.failed(23));
        // Memory back: the commit succeeds within the retry wait.
        int waited = 0;
        while (!w.commit(base.data) && waited < int(WeaponPackResidency::kCommitRetryWait) + 1) waited++;
        CHECK(waited <= int(WeaponPackResidency::kCommitRetryWait));
        CHECK(!w.loaded(23) && !viewHasGroup(w, 23) && w.ready(28));
        // A change of the packs retries at once.
        w.want(28, 20);
        stream(w, 20, 1 << 20);
        g_malloc_fail_all = true;
        CHECK(!w.commit(base.data));
        g_malloc_fail_all = false;
        w.want(28, 0);  // a20 no longer wanted (freed: it was never in the view)
        CHECK(w.commit(base.data) && !w.loaded(20) && w.ready(28));
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("persistentCommitOomLogsOnce\n");
}

// The shield pack (wp_a48) holds meshes only: no clip and an empty KEYS section. It streams, counts as a
// resident pack, joins the view without adding clips and is released like any other pack.
static void meshOnlyPackLoadsAndJoinsView() {
    Base base;
    {
        SyntheticCharacter* s = packCharacter(48);
        s->anims.clear();
        s->keys.clear();
        s->events.clear();
        writeFile(packPath(48), dsaBytes(*s));
        delete s;
        WeaponPackResidency w;
        configure(w);
        w.want(20, 48);
        stream(w, 20);
        stream(w, 48);
        CHECK(w.loaded(20) && w.loaded(48) && !w.failed(48));
        CHECK(w.commit(base.data));
        CHECK(w.ready(20) && w.ready(48) && w.pack(48) && w.pack(48)->anim_count == 0);
        CHECK(w.view().anim_count == base.data.anim_count + 3);
        CHECK(w.memory().packs == 2);
        w.want(20, 0);
        CHECK(w.commit(base.data));
        CHECK(!w.pack(48) && !w.loaded(48) && w.ready(20) && w.memory().packs == 1);
    }
    removePack(48);
    CHECK(g_keys.live_bytes == 0 && g_keys.live_blocks == 0 && g_scratch_live == 0);
    std::printf("meshOnlyPackLoadsAndJoinsView\n");
}

// ---- out-of-memory retry ----------------------------------------------------------------------
// The number after the last `key` in the log (UINT64_MAX when absent).
static uint64_t lastNumber(const std::string& text, const std::string& key) {
    const size_t at = text.rfind(key);
    return at == std::string::npos ? UINT64_MAX : std::strtoull(text.c_str() + at + key.size(), nullptr, 10);
}

// An out-of-memory load stays failed while free memory (free_bytes) is below what the failed load
// needed: at most one check per kOomRetryWait updates, no allocation, no log. Once free memory reaches
// the need it is retried, loads and joins the view.
static void oomRetriedOnceMemoryReturns() {
    using W = WeaponPackResidency;
    Base base;
    {
        W w;
        configure(w);
        CHECK(w.loadNow(base.data));  // the base alone
        g_keys.limit = 0;             // no key block fits
        g_keys.room = 0;
        const uint64_t scratch = g_scratch_allocations, refused = g_keys.refused;
        w.want(23, 0);
        stream(w, 23, 1);
        CHECK(w.failed(23) && w.outOfMemory(23) && !w.ready(23) && !w.pack(23) && !w.loaded(23));
        CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0 && g_keys.refused == refused + 1);
        CHECK(ds::app::g_log.find("load group=23 file=" + g_dir + "/wp_a23.dsa result=out of memory") != std::string::npos);
        const uint64_t need = lastNumber(ds::app::g_log, "weapon pack: oom group=23 need=");
        CHECK(need > 0 && need < UINT32_MAX);
        CHECK(g_scratch_allocations == scratch + 1);
        CHECK(!w.outOfMemory(28) && !w.outOfMemory(0));
        // Memory is back for the keys, but free memory as reported stays below the need: no retry.
        g_keys.limit = UINT64_MAX;
        g_keys.room = uint32_t(need - 1);
        const uint64_t queries = g_keys.room_queries;
        const size_t log_size = ds::app::g_log.size();
        const uint32_t updates = 10 * W::kOomRetryWait;
        g_malloc_fail_after = 0;  // any malloc would fail (and be seen below)
        bool committed = true;
        for (uint32_t i = 0; i < updates; i++) {
            w.update(1);
            committed = w.commit(base.data) && committed;
        }
        const bool no_malloc = g_malloc_fail_after == 0;
        g_malloc_fail_after = -1;
        CHECK(no_malloc && committed);
        CHECK(g_scratch_allocations == scratch + 1 && w.failed(23) && w.outOfMemory(23));
        CHECK(g_keys.room_queries > queries && g_keys.room_queries - queries <= updates / W::kOomRetryWait);
        CHECK(ds::app::g_log.size() == log_size);  // no log while waiting
        // Free memory reaches the need: retried within kOomRetryWait updates; the update after the start reads the core.
        g_keys.room = uint32_t(need);
        uint32_t waited = 0;
        while (g_scratch_allocations == scratch + 1 && waited <= W::kOomRetryWait + 1) {
            w.update(1);
            waited++;
        }
        CHECK(waited <= W::kOomRetryWait + 1);
        CHECK(ds::app::g_log.find("weapon pack: oom retry group=23 need=" + std::to_string(need) + " free=" +
                                  std::to_string(need) + " attempt=1 next_wait=" + std::to_string(2 * W::kOomRetryWait)) !=
              std::string::npos);
        CHECK(!w.failed(23) && w.outOfMemory(23));  // streaming again: still refused for memory until ready
        stream(w, 23, 1);
        CHECK(w.loaded(23) && !w.failed(23) && !w.outOfMemory(23));
        CHECK(w.commit(base.data) && w.ready(23) && viewHasGroup(w, 23));
        g_keys.room = UINT32_MAX;
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("oomRetriedOnceMemoryReturns\n");
}

// Every retry that fails out of memory again doubles the wait, up to kOomRetryMaxWait. Without a
// free_bytes query the wait alone decides. A request change (want, pin/unpin) resets the wait.
static void oomRetryWaitDoublesToCap() {
    using W = WeaponPackResidency;
    Base base;
    {
        W w;
        WeaponPackAllocator allocator = countingAllocator();
        allocator.free_bytes = nullptr;
        w.configure(g_dir.c_str(), allocator);
        CHECK(w.loadNow(base.data));
        g_keys.limit = 0;
        const size_t retries = countOf(ds::app::g_log, "weapon pack: oom retry group=23"),
                     loads = countOf(ds::app::g_log, "load group=23 file=");
        w.want(23, 0);
        // The update of each load's core read (its scratch block), the one after its start.
        std::vector<uint32_t> starts;
        uint64_t scratch = g_scratch_allocations;
        uint32_t total = 5;
        for (uint32_t i = 0; i < 7; i++) {
            const uint32_t wait = W::kOomRetryWait << i;
            total += (wait < W::kOomRetryMaxWait ? wait : W::kOomRetryMaxWait) + 2;
        }
        for (uint32_t i = 0; i < total; i++) {
            w.update(1);
            if (g_scratch_allocations != scratch) starts.push_back(i);
            scratch = g_scratch_allocations;
            CHECK(g_scratch_live == 0 || (starts.size() && starts.back() == i));  // a failed attempt holds nothing
        }
        CHECK(starts.size() == 8);
        // The core, the failing step on the next update, the wait, the next start.
        for (size_t i = 1; i < starts.size(); i++) {
            const uint32_t doubled = W::kOomRetryWait << (i - 1);
            const uint32_t wait = doubled < W::kOomRetryMaxWait ? doubled : W::kOomRetryMaxWait;
            CHECK(starts[i] - starts[i - 1] == wait + 2);
        }
        CHECK(w.failed(23) && w.outOfMemory(23) && g_keys.live_bytes == 0 && g_scratch_live == 0);
        CHECK(countOf(ds::app::g_log, "weapon pack: oom retry group=23") == retries + 7);
        CHECK(countOf(ds::app::g_log, "load group=23 file=") == loads + 8);
        CHECK(ds::app::g_log.find("oom retry group=23 need=") != std::string::npos &&
              ds::app::g_log.find(" free=unknown attempt=7 next_wait=" + std::to_string(W::kOomRetryMaxWait)) != std::string::npos);
        // Withdrawn and wanted again: loads at once, and its first wait is kOomRetryWait again.
        w.want(0, 0);
        CHECK(!w.failed(23) && !w.outOfMemory(23));
        w.want(23, 0);
        starts.clear();
        for (uint32_t i = 0; i < 2 * W::kOomRetryWait; i++) {
            w.update(1);
            if (g_scratch_allocations != scratch) starts.push_back(i);
            scratch = g_scratch_allocations;
        }
        CHECK(starts.size() == 2 && starts[0] == 1 && starts[1] == W::kOomRetryWait + 3);
        // The same for a pin.
        w.want(0, 0);
        w.pin(28);
        stream(w, 28, 1);
        CHECK(w.outOfMemory(28));
        w.unpin(28);
        CHECK(!w.failed(28) && !w.outOfMemory(28));
        g_keys.limit = UINT64_MAX;
        w.pin(28);
        stream(w, 28, 1);
        CHECK(w.loaded(28) && !w.outOfMemory(28));
        CHECK(w.commit(base.data) && w.ready(28));
        w.unpin(28);
        CHECK(w.commit(base.data) && !w.loaded(28));
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("oomRetryWaitDoublesToCap\n");
}

// A retry that fails earlier (its scratch block in begin: need 0) keeps the larger need of the
// earlier failure, so the memory check does not loosen.
static void oomNeedKeepsLargest() {
    using W = WeaponPackResidency;
    Base base;
    {
        W w;
        configure(w);
        CHECK(w.loadNow(base.data));
        g_keys.limit = 0;
        g_keys.room = 0;
        w.want(23, 0);
        stream(w, 23, 1);
        CHECK(w.outOfMemory(23));
        const uint64_t need = lastNumber(ds::app::g_log, "weapon pack: oom group=23 need=");
        CHECK(need > 0 && need < UINT32_MAX);
        // Room just enough: the retry starts and fails in begin (scratch refused).
        g_keys.room = uint32_t(need);
        g_scratch_fail = true;
        const size_t loads = countOf(ds::app::g_log, "load group=23 file=");
        for (uint32_t i = 0; i <= W::kOomRetryWait && countOf(ds::app::g_log, "load group=23 file=") == loads; i++) w.update(1);
        g_scratch_fail = false;
        CHECK(countOf(ds::app::g_log, "load group=23 file=") == loads + 1 && w.outOfMemory(23) && w.failed(23));
        CHECK(lastNumber(ds::app::g_log, "weapon pack: oom group=23 need=") == need);
        // Below that need the next check still refuses.
        g_keys.room = uint32_t(need - 1);
        g_keys.limit = UINT64_MAX;
        for (uint32_t i = 0; i < 4 * W::kOomRetryMaxWait; i++) w.update(1);
        CHECK(countOf(ds::app::g_log, "load group=23 file=") == loads + 1 && w.failed(23));
        g_keys.room = UINT32_MAX;
        w.want(0, 0);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("oomNeedKeepsLargest\n");
}

// A missing file or a bad CRC is never retried while it stays requested, whatever the memory.
static void nonOomFailuresNotRetried() {
    using W = WeaponPackResidency;
    Base base;
    {
        W w;
        configure(w);
        CHECK(w.loadNow(base.data));
        const uint64_t queries = g_keys.room_queries;
        removePack(34);
        w.want(34, 0);
        stream(w, 34);
        CHECK(w.failed(34) && !w.outOfMemory(34));
        for (uint32_t i = 0; i < 2 * W::kOomRetryMaxWait; i++) w.update(1);
        writePack(34);  // the file appears: still not retried while requested
        for (uint32_t i = 0; i < 2 * W::kOomRetryMaxWait; i++) w.update(1);
        CHECK(w.failed(34) && !w.loaded(34) && !w.outOfMemory(34));
        CHECK(countOf(ds::app::g_log, "load group=34 file=") == 1);
        // Bad CRC (the last clip's last key changed).
        {
            SyntheticCharacter* s = packCharacter(35);
            std::vector<uint8_t> bytes = dsaBytes(*s);
            delete s;
            dsf::FileHeader h;
            std::memcpy(&h, bytes.data(), sizeof(h));
            for (uint32_t i = 0; i < h.section_count; i++) {
                dsf::SectionEntry e;
                std::memcpy(&e, bytes.data() + sizeof(h) + i * sizeof(e), sizeof(e));
                if (e.type == dsf::kSecCharKeys) bytes[e.offset + e.size - 3] ^= 0x40;
            }
            writeFile(packPath(35), bytes);
        }
        w.want(34, 35);
        stream(w, 35, 1);
        CHECK(w.failed(35) && !w.outOfMemory(35) && w.failed(34));
        CHECK(ds::app::g_log.find("load group=35 file=" + g_dir + "/wp_a35.dsa result=CRC mismatch") != std::string::npos);
        writePack(35);
        for (uint32_t i = 0; i < 2 * W::kOomRetryMaxWait; i++) w.update(1);
        CHECK(w.failed(35) && !w.loaded(35) && countOf(ds::app::g_log, "load group=35 file=") == 1);
        CHECK(g_keys.room_queries == queries && g_keys.live_bytes == 0 && g_scratch_live == 0);
        // A withdrawn and renewed request retries them, as before.
        w.want(0, 0);
        w.want(34, 35);
        stream(w, 34, 1 << 20);
        stream(w, 35, 1 << 20);
        CHECK(w.commit(base.data) && w.ready(34) && w.ready(35));
    }
    removePack(34);
    removePack(35);
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("nonOomFailuresNotRetried\n");
}

// outOfMemoryNeed: the bytes the out-of-memory loads still need (Burg's geometry budget claims them, so
// the streamer frees that much linear memory for the retry). The recorded need from the failure until
// the retry loads; 0 once it has loaded or its request is withdrawn.
static void oomNeedReportedUntilLoaded() {
    using W = WeaponPackResidency;
    Base base;
    {
        W w;
        configure(w);
        CHECK(w.loadNow(base.data));
        CHECK(w.outOfMemoryNeed() == 0 && !w.busy());
        g_keys.limit = 0;
        g_keys.room = 0;
        w.want(23, 0);
        CHECK(w.busy());  // pending
        stream(w, 23, 1);
        CHECK(w.failed(23) && w.outOfMemory(23) && w.busy());  // waiting for its retry
        const uint64_t need = lastNumber(ds::app::g_log, "weapon pack: oom group=23 need=");
        const uint64_t claim =
            lastNumber(ds::app::g_log, "weapon pack: oom group=23 need=" + std::to_string(need) + " claim=");
        // Refused its first key block: the need covers that block and the scratch, the claim the whole
        // KEYS section besides.
        CHECK(need > 0 && claim > need && w.outOfMemoryNeed() == claim);
        // Withdrawn: nothing is needed; requested again: nothing until it fails again.
        w.want(0, 0);
        CHECK(w.commit(base.data));
        w.update(1);
        CHECK(w.outOfMemoryNeed() == 0 && !w.busy());
        w.want(23, 0);
        stream(w, 23, 1);
        CHECK(w.outOfMemory(23) && w.outOfMemoryNeed() == claim);
        // The retry starts: the whole claim until it allocates keys, then less by every key byte it holds
        // (those are counted where the blocks are), down to 0 once it has loaded.
        g_keys.limit = UINT64_MAX;
        g_keys.room = uint32_t(need);
        uint32_t waited = 0;
        while (w.failed(23) && waited <= 2 * W::kOomRetryWait) {
            w.update(1);
            waited++;
        }
        CHECK(!w.failed(23) && w.outOfMemory(23) && w.busy() && w.outOfMemoryNeed() == claim);
        uint32_t last = w.outOfMemoryNeed(), steps = 0;
        bool falling = true;
        while (!w.loaded(23) && steps < 200) {
            w.update(1);
            steps++;
            const uint32_t now = w.outOfMemoryNeed();
            falling = falling && now <= last;
            last = now;
        }
        CHECK(w.loaded(23) && falling && steps > 1 && w.outOfMemoryNeed() == 0 && !w.outOfMemory(23));
        // Loaded (its keys held, counted where they are) and joining the view: nothing changes any more.
        CHECK(!w.busy());
        CHECK(w.commit(base.data) && w.ready(23) && !w.busy());
        g_keys.room = UINT32_MAX;
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("oomNeedReportedUntilLoaded\n");
}

static void oomClaimScalesByLoadedCompaction() {
    using W = WeaponPackResidency;
    Base base;
    {
        W w;
        configure(w);
        CHECK(w.loadNow(base.data));
        w.want(28, 0);
        stream(w, 28, 1);
        CHECK(w.loaded(28) && w.commit(base.data) && w.ready(28));
        const std::string prefix = "load group=28 file=" + g_dir + "/wp_a28.dsa result=ok key_bytes=";
        const uint64_t keys28 = lastNumber(ds::app::g_log, prefix);
        const size_t at = ds::app::g_log.rfind(prefix);
        const uint64_t section28 = lastNumber(ds::app::g_log.substr(at), "key_section=");
        const uint64_t scratch28 = lastNumber(ds::app::g_log.substr(at), "scratch=");
        CHECK(keys28 > 0 && section28 > keys28 / 4 && scratch28 > 0);
        // a23 is refused its first key block: estimate from a28's compaction.
        g_keys.limit = 0;
        g_keys.room = 0;
        w.want(23, 0);
        CHECK(w.commit(base.data));
        stream(w, 23, 1);
        CHECK(w.failed(23) && w.outOfMemory(23) && !w.loaded(28));
        const size_t oom = ds::app::g_log.rfind("weapon pack: load group=23 ");
        const uint64_t section23 = lastNumber(ds::app::g_log.substr(oom), "key_section=");
        const uint64_t need = lastNumber(ds::app::g_log, "weapon pack: oom group=23 need=");
        const uint64_t per_4096 = keys28 * 4096 / section28;
        const uint64_t estimate = section23 * per_4096 * (8 + W::kClaimMarginEighths) / (4096 * 8) +
                                  lastNumber(ds::app::g_log.substr(oom), "scratch=");
        CHECK(section23 > 0 && w.outOfMemoryNeed() == (estimate > need ? estimate : need));
        g_keys.limit = UINT64_MAX;
        g_keys.room = UINT32_MAX;
        w.want(0, 0);
        CHECK(w.commit(base.data));
        CHECK(w.outOfMemoryNeed() == 0);
    }
    CHECK(g_keys.live_bytes == 0 && g_scratch_live == 0);
    std::printf("oomClaimScalesByLoadedCompaction\n");
}

int main() {
    char dir[] = "/tmp/weapon_pack_residency_XXXXXX";
    if (!mkdtemp(dir)) {
        std::printf("mkdtemp failed\n");
        return 2;
    }
    g_dir = dir;
    for (uint8_t g : {20, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 250, 251, 252}) writePack(g);
    wantLoadsAndCommits();
    sameGroupBothHandsOnePack();
    switchReleasesOldAfterViewRebuild();
    pinnedPackSurvivesUnwant();
    pinOverflowRefusedNotEvicted();
    abortMidStreamReleasesAll();
    failedLoadLeavesNothingAndRetries();
    noAllocationInSteadyUpdate();
    commitFailureKeepsOldPacks();
    viewFailureBlamesOnlyCulprit();
    persistentCommitOomLogsOnce();
    meshOnlyPackLoadsAndJoinsView();
    oomRetriedOnceMemoryReturns();
    oomRetryWaitDoublesToCap();
    nonOomFailuresNotRetried();
    oomNeedKeepsLargest();
    oomNeedReportedUntilLoaded();
    oomClaimScalesByLoadedCompaction();
    for (uint8_t g : {20, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 250, 251, 252}) removePack(g);
    std::remove((g_dir + "/base.dsa").c_str());
    rmdir(dir);
    if (std::getenv("WEAPON_PACK_LOG")) std::fputs(ds::app::g_log.c_str(), stdout);
    std::printf("weapon pack residency: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
