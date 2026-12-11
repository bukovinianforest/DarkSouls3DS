// Scene::setBreakableMask / hideBreakable on the fixture scene: runs of hidden breakables become
// degenerate triangles in every resident blob and again whenever a blob is read from SD, in LOD0 and
// LOD1, through the synchronous (sliced) and the background-reader paths.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

#include "engine/assets/breakable_file.h"
#include "engine/scene/scene.h"

using namespace ds;
static unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); } } while (0)

struct Backend : SceneBackend {
    std::map<void*, uint32_t> live;
    std::map<uint32_t, unsigned> refs;
    std::vector<void*> deferred;
    struct Write { uint8_t* p; uint32_t size; };
    std::vector<Write> writes;
    void* allocGeometry(uint32_t bytes) override {
        void* p = std::aligned_alloc(16, (bytes + 15u) & ~15u);
        if (p) live[p] = bytes;
        return p;
    }
    void freeGeometry(void* p) override { deferred.push_back(p); }
    void geometryWritten(void* p, uint32_t size) override { writes.push_back({static_cast<uint8_t*>(p), size}); }
    void fence() {
        for (auto* p : deferred) { live.erase(p); std::free(p); }
        deferred.clear();
    }
    bool acquireTexture(uint32_t t) override { ++refs[t]; return true; }
    void releaseTexture(uint32_t t) override { if (refs.count(t) && --refs[t] == 0) refs.erase(t); }
};

// Finishes a job on the first poll: enough for the scene's asynchronous path.
struct Reader : BlobReader {
    FILE* file;
    const SceneData* scene = nullptr;
    uint32_t cell = 0;
    int lod = 0;
    uint8_t* dst = nullptr;
    bool busy = false, check = true;
    unsigned jobs = 0;
    LoadError err = LoadError::None;
    explicit Reader(const char* path) : file(std::fopen(path, "rb")) { CHECK(file); }
    ~Reader() override { if (file) std::fclose(file); }
    bool submit(const SceneData* s, uint32_t c, int l, uint8_t* d, bool crc) override {
        if (busy) return false;
        scene = s; cell = c; lod = l; dst = d; check = crc; busy = true; ++jobs;
        return true;
    }
    int poll() override {
        if (!busy) return -1;
        const auto& c = scene->cells[cell];
        err = readAt(file, c.blob_offset[lod], dst, c.blob_size[lod]);
        if (err == LoadError::None) err = validateCellBlob(*scene, cell, lod, dst, c.blob_size[lod], check);
        busy = false;
        return err == LoadError::None ? 1 : -1;
    }
    void wait() override {}
    LoadError error() const override { return err; }
};

static std::vector<uint8_t> readFile(const char* path) {
    std::vector<uint8_t> v;
    FILE* f = std::fopen(path, "rb");
    if (!f) return v;
    std::fseek(f, 0, SEEK_END);
    v.resize(size_t(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    if (std::fread(v.data(), 1, v.size(), f) != v.size()) v.clear();
    std::fclose(f);
    return v;
}

// Breakable 0: one run in a LOD0 batch and one in a LOD1 batch of the same cell. Breakable 1: the
// next triangles of the LOD0 batch (interleaved with 0's in the same batch). Breakable 2 has a run in
// LOD0 only (no LOD1 run: legal). Breakable 3 has no run at all.
struct Fixture {
    std::vector<uint8_t> file;
    SceneData s;
    uint32_t cell = 0, b0 = 0, b1 = 0;
    std::vector<dsf::BreakableRun> runs;
    std::vector<uint32_t> cell_first, run_order;
    uint8_t hidden[1] = {0};
    bool ok = false;

    bool init(const char* path) {
        file = readFile(path);
        if (loadScene(path, &s) != LoadError::None) return false;
        // A cell with a LOD0 batch of >= 18 and a LOD1 batch of >= 6 indices; its batch of LOD0 first.
        for (uint32_t c = 0; c < s.cell_count && !ok; c++) {
            if (s.cells[c].flags & dsf::kCellAlwaysLoaded) continue;  // those keep one LOD only
            int32_t l0 = -1, l1 = -1;
            for (uint32_t j = s.cells[c].first_chunk; j < s.cells[c].first_chunk + s.cells[c].chunk_count; j++) {
                const auto& ch = s.chunks[j];
                for (uint32_t k = 0; k < ch.batch_count; k++)
                    if (l0 < 0 && s.batches[ch.first_batch + k].index_count >= 18) l0 = int32_t(ch.first_batch + k);
                for (uint32_t k = 0; k < ch.lod1_batch_count; k++)
                    if (l1 < 0 && s.batches[ch.lod1_first_batch + k].index_count >= 6) l1 = int32_t(ch.lod1_first_batch + k);
            }
            if (l0 >= 0 && l1 >= 0 && s.cells[c].blob_size[0] && s.cells[c].blob_size[1]) {
                cell = c; b0 = uint32_t(l0); b1 = uint32_t(l1); ok = true;
            }
        }
        if (!ok) return false;
        runs = {{cell, b0, 0, 6, 0}, {cell, b1, 0, 6, 0},    // breakable 0: LOD0 + LOD1
                {cell, b0, 6, 6, 1},                          // breakable 1: interleaved in the LOD0 batch
                {cell, b0, 12, 6, 2}};                        // breakable 2: LOD0 only
        BreakableTable t;
        t.runs = runs.data();
        t.run_count = uint32_t(runs.size());
        cell_first.assign(s.cell_count + 1, 0);
        run_order.assign(runs.size(), 0);
        CHECK(buildCellRunIndex(t, s.cell_count, cell_first.data(), run_order.data()));
        return true;
    }
    ~Fixture() { freeScene(&s); }
    const uint16_t* fileIdx(uint32_t batch) const {
        const auto& c = s.cells[cell];
        return reinterpret_cast<const uint16_t*>(file.data() + c.blob_offset[s.batches[batch].lod] + s.batches[batch].index_offset);
    }
    void hide(uint32_t b) { hidden[b >> 3] |= uint8_t(1u << (b & 7)); }
    bool mask(Scene& sc) {
        return sc.setBreakableMask(runs.data(), uint32_t(runs.size()), cell_first.data(), run_order.data(), hidden);
    }
};

// Expected blob bytes: the file's, with the runs of hidden breakables flattened.
static std::vector<uint8_t> expected(const Fixture& f, int lod, const bool* hide /* per breakable */) {
    const auto& c = f.s.cells[f.cell];
    std::vector<uint8_t> e(f.file.begin() + c.blob_offset[lod], f.file.begin() + c.blob_offset[lod] + c.blob_size[lod]);
    for (const auto& r : f.runs) {
        if (!hide[r.breakable] || f.s.batches[r.batch].lod != lod) continue;
        uint16_t* idx = reinterpret_cast<uint16_t*>(e.data() + f.s.batches[r.batch].index_offset) + r.first_index;
        for (uint32_t i = 1; i < r.index_count; i++) idx[i] = idx[0];
    }
    return e;
}

static bool sameBytes(const Scene& sc, const Fixture& f, int lod, const std::vector<uint8_t>& e) {
    const uint8_t* b = sc.cellBlob(f.cell, lod);
    return b && std::memcmp(b, e.data(), e.size()) == 0;
}

static StreamConfig bigCfg() {
    StreamConfig cfg;
    cfg.load_radius = cfg.lod0_radius = 1e6f;
    cfg.unload_margin = 0;
    cfg.geometry_budget = 256u << 20;
    return cfg;
}

// Makes `lod` of the fixture cell resident: full detail inside lod0_radius, far LOD beyond it.
static void load(Scene& sc, const Fixture& f, int lod) {
    StreamStats st;
    StreamConfig cfg = bigCfg();
    if (lod) cfg.lod0_radius = 5.0f;
    const Vec3 eye(f.s.cells[f.cell].aabb_min[0] - (lod ? 20.0f : 0.0f), 0, f.s.cells[f.cell].aabb_min[2]);
    sc.preload(eye, cfg, &st);
    CHECK(sc.blobLoaded(f.cell, lod));
}

static void testResident(const char* path, bool async, int lod) {
    Fixture f;
    CHECK(f.init(path));
    if (!f.ok) return;
    CHECK(f.fileIdx(f.b0)[0] != f.fileIdx(f.b0)[1] || f.fileIdx(f.b0)[1] != f.fileIdx(f.b0)[2]);  // masking changes something
    Backend be;
    Reader reader(path);
    Scene sc;
    CHECK(sc.open(path, &be, async ? &reader : nullptr) == LoadError::None);
    CHECK(f.mask(sc));
    load(sc, f, lod);
    const bool none[4] = {false, false, false, false};
    CHECK(sameBytes(sc, f, lod, expected(f, lod, none)));  // nothing hidden yet

    // mask_resident_blob + mask_leaves_neighbour_runs: hide 0 only.
    f.hide(0);
    be.writes.clear();
    const uint32_t resident = 1u + (sc.blobLoaded(f.cell, 0) && sc.blobLoaded(f.cell, 1));  // LODs resident
    CHECK(sc.hideBreakable(0, 0, 2) == resident);                            // its runs in the resident LODs
    const bool h0[4] = {true, false, false, false};
    CHECK(sameBytes(sc, f, lod, expected(f, lod, h0)));
    const uint32_t bi = lod ? f.b1 : f.b0;
    const uint16_t* i0 = reinterpret_cast<const uint16_t*>(sc.cellBlob(f.cell, lod) + f.s.batches[bi].index_offset);
    for (int i = 1; i < 6; i++) CHECK(i0[i] == i0[0]);                       // run of 0 flattened
    if (!lod)
        for (int i = 6; i < 18; i++) CHECK(i0[i] == f.fileIdx(f.b0)[i]);     // 1 and 2 untouched
    uint32_t flushed = 0;
    for (const auto& w : be.writes) flushed += w.size;
    CHECK(be.writes.size() == resident && flushed == 12 * resident);                           // geometryWritten on the run bytes
    CHECK(sc.hideBreakable(0, 0, 2) == resident && sameBytes(sc, f, lod, expected(f, lod, h0)));  // idempotent

    // LOD0-only prop and a prop with no runs.
    f.hide(2);
    CHECK(sc.hideBreakable(2, 3, 1) == (lod ? 0u : 1u));  // LOD0-only prop
    f.hide(3);
    CHECK(sc.hideBreakable(3, 4, 0) == 0);
    const bool h02[4] = {true, false, true, false};
    CHECK(sameBytes(sc, f, lod, expected(f, lod, h02)));

    // mask_applies_on_reimport: unload, read again, masked before it is resident (both LODs).
    sc.unloadAll(); be.fence();
    CHECK(!sc.blobLoaded(f.cell, lod));
    CHECK(sc.hideBreakable(1, 2, 1) == 0);                                   // nothing resident: nothing written
    be.writes.clear();
    load(sc, f, lod);
    CHECK(sameBytes(sc, f, lod, expected(f, lod, h02)));
    CHECK(!be.writes.empty());
    f.hide(1);
    CHECK(sc.hideBreakable(1, 2, 1) == (lod ? 0u : 1u));
    const bool hall[4] = {true, true, true, true};
    CHECK(sameBytes(sc, f, lod, expected(f, lod, hall)));
    sc.unloadAll(); be.fence();
    load(sc, f, lod);                                                             // reimport after a second hide
    CHECK(sameBytes(sc, f, lod, expected(f, lod, hall)));
    if (async) CHECK(reader.jobs >= 6);

    // Masking off: the next read is byte-identical to the file.
    CHECK(sc.setBreakableMask(nullptr, 0, nullptr, nullptr, nullptr));
    sc.unloadAll(); be.fence();
    load(sc, f, lod);
    CHECK(sameBytes(sc, f, lod, expected(f, lod, none)));
    CHECK(sc.hideBreakable(0, 0, 2) == 0);
    sc.close(); be.fence();
    CHECK(be.live.empty());
}

static void testNoMask(const char* path, int lod) {
    Fixture f;
    CHECK(f.init(path));
    if (!f.ok) return;
    Backend be;
    Scene sc;
    CHECK(sc.open(path, &be, nullptr) == LoadError::None);
    CHECK(sc.setBreakableMask(nullptr, 0, nullptr, nullptr, nullptr));
    load(sc, f, lod);
    const bool none[4] = {false, false, false, false};
    CHECK(sameBytes(sc, f, lod, expected(f, lod, none)));
    sc.close(); be.fence();
}

// A run the scene must refuse: setBreakableMask returns false, masking stays off, no byte changes.
static void expectRejected(const char* path, const char* what, dsf::BreakableRun bad) {
    Fixture f;
    CHECK(f.init(path));
    if (!f.ok) return;
    f.runs.push_back(bad);
    f.runs.back().breakable = 3;
    BreakableTable t;
    t.runs = f.runs.data();
    t.run_count = uint32_t(f.runs.size());
    f.cell_first.assign(f.s.cell_count + 1, 0);
    f.run_order.assign(f.runs.size(), 0);
    if (bad.cell >= f.s.cell_count || !buildCellRunIndex(t, f.s.cell_count, f.cell_first.data(), f.run_order.data())) {
        std::fprintf(stderr, "negative case %s: run index not buildable\n", what);
        CHECK(false);
        return;
    }
    Backend be;
    Scene sc;
    CHECK(sc.open(path, &be, nullptr) == LoadError::None);
    for (uint32_t b = 0; b < 4; b++) f.hide(b);
    if (f.mask(sc)) std::fprintf(stderr, "negative case accepted: %s\n", what);
    CHECK(!f.mask(sc));
    load(sc, f, 0);
    const bool none[4] = {false, false, false, false};
    CHECK(sameBytes(sc, f, 0, expected(f, 0, none)));  // nothing was hidden
    CHECK(sc.hideBreakable(0, 0, 2) == 0);
    sc.close(); be.fence();
}

static void testRejectedRuns(const char* path) {
    Fixture f;
    CHECK(f.init(path));
    if (!f.ok) return;
    // A batch of another cell (with a valid cell of its own): find one.
    uint32_t other = f.s.batch_count;
    for (uint32_t c = 0; c < f.s.cell_count && other == f.s.batch_count; c++) {
        if (c == f.cell) continue;
        for (uint32_t j = f.s.cells[c].first_chunk; j < f.s.cells[c].first_chunk + f.s.cells[c].chunk_count; j++)
            if (f.s.chunks[j].batch_count) {  // LOD0 batch that still fits inside our cell's LOD0 blob
                const auto& b = f.s.batches[f.s.chunks[j].first_batch];
                if (b.index_count >= 6 && uint64_t(b.index_offset) + 12 <= f.s.cells[f.cell].blob_size[0]) {
                    other = f.s.chunks[j].first_batch;
                    break;
                }
            }
    }
    CHECK(other < f.s.batch_count);
    if (other < f.s.batch_count) expectRejected(path, "batch of another cell", {f.cell, other, 0, 6, 3});
    expectRejected(path, "first_index beyond the batch", {f.cell, f.b0, f.s.batches[f.b0].index_count, 6, 3});
    expectRejected(path, "run past the end of the batch", {f.cell, f.b0, f.s.batches[f.b0].index_count - 3, 6, 3});
    expectRejected(path, "misaligned index_count", {f.cell, f.b0, 0, 4, 3});
    expectRejected(path, "misaligned first_index", {f.cell, f.b0, 1, 6, 3});
    expectRejected(path, "batch out of range", {f.cell, f.s.batch_count, 0, 6, 3});

    // hideBreakable with a range past the table writes nothing.
    Backend be;
    Scene sc;
    CHECK(sc.open(path, &be, nullptr) == LoadError::None);
    CHECK(f.mask(sc));
    load(sc, f, 0);
    f.hide(0);
    be.writes.clear();
    CHECK(sc.hideBreakable(0, 0, uint32_t(f.runs.size()) + 1) == 0);
    CHECK(sc.hideBreakable(0, uint32_t(f.runs.size()), 1) == 0);
    CHECK(sc.hideBreakable(0, 3, 0xFFFFFFFFu) == 0);  // first_run + run_count overflows
    CHECK(be.writes.empty());
    const bool none[4] = {false, false, false, false};
    CHECK(sameBytes(sc, f, 0, expected(f, 0, none)));
    sc.close(); be.fence();
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: breakable_mask_tests <scene.dsm>\n"); return 2; }
    testRejectedRuns(argv[1]);
    testNoMask(argv[1], 0);
    testNoMask(argv[1], 1);
    for (int lod = 0; lod < 2; lod++) {
        testResident(argv[1], false, lod);  // synchronous sliced reads (continueLoad)
        testResident(argv[1], true, lod);   // background reader (pollAsync)
    }
    std::printf("breakable_mask_tests: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
