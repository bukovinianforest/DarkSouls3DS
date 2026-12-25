// Real Scene/DSM residency, fallback and reader-ownership regression; host GPU stand-in only.
#include "engine/scene/scene.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace ds;
static unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); } } while (0)

struct Backend : SceneBackend {
    std::map<void*, uint32_t> live;
    std::map<uint32_t, unsigned> refs;
    std::vector<void*> deferred;
    void* allocGeometry(uint32_t bytes) override {
        void* p = std::aligned_alloc(16, (bytes + 15u) & ~15u);
        CHECK(p); if (p) live[p] = bytes;
        return p;
    }
    void freeGeometry(void* p) override {
        CHECK(live.count(p));
        deferred.push_back(p);
    }
    void fence() {
        for (auto* p : deferred) { CHECK(live.erase(p) == 1); std::free(p); }
        deferred.clear();
    }
    bool acquireTexture(uint32_t t) override { ++refs[t]; return true; }
    void releaseTexture(uint32_t t) override {
        CHECK(refs.count(t) && refs[t]);
        if (refs.count(t) && --refs[t] == 0) refs.erase(t);
    }
};

struct Reader : BlobReader {
    FILE* file;
    const SceneData* scene = nullptr;
    uint32_t cell = 0;
    int lod = 0, left = 0;
    uint8_t* dst = nullptr;
    bool busy = false, check = true;
    unsigned jobs = 0;
    LoadError err = LoadError::None;
    explicit Reader(const char* path) : file(std::fopen(path, "rb")) { CHECK(file); }
    ~Reader() override { CHECK(!busy); if (file) std::fclose(file); }
    bool submit(const SceneData* s, uint32_t c, int l, uint8_t* d, bool crc) override {
        CHECK(!busy); if (busy) return false;
        scene = s; cell = c; lod = l; dst = d; check = crc; busy = true; left = 3; ++jobs;
        return true;
    }
    void finish() {
        const auto& c = scene->cells[cell];
        err = readAt(file, c.blob_offset[lod], dst, c.blob_size[lod]);
        if (err == LoadError::None) err = validateCellBlob(*scene, cell, lod, dst, c.blob_size[lod], check);
        left = 0;
    }
    int poll() override {
        CHECK(busy); if (!busy) return -1;
        if (left && --left) return 0;
        if (left == 0) finish();
        busy = false; return err == LoadError::None ? 1 : -1;
    }
    void wait() override { if (busy && left) finish(); }
    LoadError error() const override { return err; }
};

static uint32_t backgroundCell(const SceneData& s) {
    for (uint32_t i = 0; i < s.cell_count; ++i) {
        const auto& c = s.cells[i];
        if (!(c.flags & dsf::kCellAlwaysLoaded) || !c.chunk_count) continue;
        bool all = true;
        for (uint32_t j = c.first_chunk; j < c.first_chunk + c.chunk_count; ++j)
            all &= s.chunks[j].category == dsf::kCatBackground;
        if (all) return i;
    }
    CHECK(false); return 0;
}

static void checkDraw(const Scene& scene, uint32_t cell, int lod, FILE* capture = nullptr) {
    const auto& s = scene.data();
    DrawList list;
    CHECK(Scene::allocDrawList(&list, s.batch_count));
    // Background ignores frustum/distance. Exercise both distant and near camera/LOD thresholds.
    for (unsigned view = 0; view < 6; ++view) {
        VisParams vp;
        vp.eye = Vec3(float(view * 1000), 100, -1000);
        vp.draw_distance = 0;
        vp.lod1_distance = view & 1 ? 100 : 0;
        vp.use_draw_groups = false;
        vp.category_mask = 1u << dsf::kCatBackground;
        scene.buildDrawList(vp, &list);
        uint32_t batches = 0, triangles = 0;
        const auto& c = s.cells[cell];
        for (uint32_t j = c.first_chunk; j < c.first_chunk + c.chunk_count; ++j) {
            batches += lod ? s.chunks[j].lod1_batch_count : s.chunks[j].batch_count;
            triangles += lod ? s.chunks[j].lod1_triangle_count : s.chunks[j].triangle_count;
        }
        CHECK(list.count == batches && list.triangles == triangles);
        for (uint32_t k = 0; k < list.count; ++k) {
            const auto& item = list.items[k];
            CHECK(s.chunks[item.chunk].cell == cell && s.batches[item.batch].lod == lod);
            if (capture) std::fprintf(capture, "%u %u %u %llu\n", view, item.chunk, item.batch,
                                      static_cast<unsigned long long>(item.key));
        }
    }
    Scene::freeDrawList(&list);
}

static void testPromotion(const char* path, bool async, FILE* capture) {
    Backend backend;
    Reader reader(path);
    Scene scene;
    CHECK(scene.open(path, &backend, async ? &reader : nullptr) == LoadError::None);
    if (!scene.isOpen()) return;
    const auto bg = backgroundCell(scene.data());
    const auto& cell = scene.data().cells[bg];
    CHECK(cell.blob_size[0] > cell.blob_size[1] && cell.blob_size[1] > 0);
    StreamConfig cfg;
    cfg.load_radius = cfg.lod0_radius = cfg.unload_margin = 0;
    // Coarse copies of the cells every view needs (kCellRequiredCoverage) are resident besides the background.
    const uint32_t required = scene.requiredCoverageBytes();
    cfg.geometry_budget = cell.blob_size[1] + required; // Full detail cannot fit: coarse must stay available.
    StreamStats stats;
    const Vec3 eye(10000, 10000, 10000);
    scene.preload(eye, cfg, &stats);
    CHECK(!scene.blobLoaded(bg, 0) && scene.blobLoaded(bg, 1));
    CHECK(scene.geometryBytes() == cell.blob_size[1] + required);
    checkDraw(scene, bg, 1);
    const auto refs = backend.refs;
    cfg.geometry_budget = cell.blob_size[0] + cell.blob_size[1] + required;
    cfg.bytes_per_frame = 64;
    cfg.max_async_starts = 1;
    scene.updateStreaming(eye, cfg, &stats);
    CHECK(stats.loading && !scene.blobLoaded(bg, 0) && scene.blobLoaded(bg, 1));
    checkDraw(scene, bg, 1);
    scene.preload(eye, cfg, &stats);
    CHECK(scene.blobLoaded(bg, 0));
    // A final update performs the usual deferred unload if preload ended on the commit frame.
    scene.updateStreaming(eye, cfg, &stats);
    CHECK(!scene.blobLoaded(bg, 1));
    CHECK(scene.geometryBytes() == cell.blob_size[0] + required);
    CHECK(backend.refs == refs); // Promotion must not release/reacquire cell textures.
    checkDraw(scene, bg, 0, capture);
    for (unsigned i = 0; i < 8; ++i) {
        backend.fence(); scene.updateStreaming(eye, cfg, &stats);
        CHECK(scene.blobLoaded(bg, 0) && !scene.blobLoaded(bg, 1));
    }
    scene.unloadAll(); backend.fence();
    CHECK(backend.live.empty() && backend.refs.empty());
    // Closing with full detail still in flight must wait for reader ownership.
    scene.updateStreaming(eye, cfg, &stats);
    CHECK(stats.loading);
    scene.close(); backend.fence();
    CHECK(backend.live.empty() && backend.refs.empty() && !reader.busy);
}

static std::string variant(const char* path, bool corrupt, bool mixed, const std::string& prefix) {
    SceneData s;
    const auto loaded=loadScene(path, &s);CHECK(loaded == LoadError::None);
    if(loaded!=LoadError::None)return {};
    const auto bg = backgroundCell(s);
    FILE* in = std::fopen(path, "rb"); CHECK(in);
    if(!in){freeScene(&s);return {};}
    std::vector<uint8_t> bytes(s.file_size);
    CHECK(std::fread(bytes.data(), 1, bytes.size(), in) == bytes.size()); std::fclose(in);
    if (corrupt) bytes[s.cells[bg].blob_offset[0]] ^= 0x80; // Valid metadata, bad full-detail CRC.
    if (mixed) {
        const size_t off = reinterpret_cast<const uint8_t*>(s.chunks + s.cells[bg].first_chunk) - s.meta;
        dsf::Chunk ch; std::memcpy(&ch, bytes.data() + off, sizeof(ch));
        ch.category = dsf::kCatMapPiece;
        std::memcpy(bytes.data() + off, &ch, sizeof(ch));
        dsf::FileHeader h; std::memcpy(&h, bytes.data(), sizeof(h));
        h.meta_crc32 = crc32(bytes.data() + sizeof(h), h.meta_end - sizeof(h));
        std::memcpy(bytes.data(), &h, sizeof(h));
    }
    freeScene(&s);
    const std::string dest = prefix + (corrupt ? "-crc.dsm" : "-mixed.dsm");
    FILE* out = std::fopen(dest.c_str(), "wb"); CHECK(out);
    if(!out)return {};
    CHECK(std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size()); std::fclose(out);
    return dest;
}

static void testFallbackAndMixed(const char* path, const std::string& prefix) {
    for (bool corrupt : {true, false}) {
        const auto file = variant(path, corrupt, !corrupt, prefix);
        if(file.empty())continue;
        Backend backend;
        Reader reader(file.c_str());
        Scene scene;
        CHECK(scene.open(file.c_str(), &backend, &reader) == LoadError::None);
        // Variant mixed cell is deliberately no longer exclusively background.
        uint32_t bg = 0;
        for (; bg < scene.data().cell_count; ++bg)
            if (scene.data().cells[bg].flags & dsf::kCellAlwaysLoaded) break;
        CHECK(bg < scene.data().cell_count);
        StreamConfig cfg;
        cfg.load_radius = cfg.lod0_radius = cfg.unload_margin = 0;
        cfg.geometry_budget = 64u << 20;
        StreamStats stats;
        const Vec3 eye(10000, 10000, 10000);
        scene.preload(eye, cfg, &stats);
        CHECK(scene.blobLoaded(bg, 1));
        if (corrupt) {
            CHECK(!scene.blobLoaded(bg, 0) && stats.failed_blobs == 1);
            CHECK(scene.lastBlobError() == LoadError::CrcMismatch);
            checkDraw(scene, bg, 1);
        } else CHECK(scene.blobLoaded(bg, 0));
        const auto jobs = reader.jobs;
        for (unsigned i = 0; i < 8; ++i) { backend.fence(); scene.updateStreaming(eye, cfg, &stats); }
        CHECK(reader.jobs == jobs); // No full/far churn or repeated invalid blob requests.
        scene.close(); backend.fence();
        CHECK(backend.live.empty() && backend.refs.empty());
        CHECK(std::remove(file.c_str()) == 0);
    }
}

// Reader and backend that model background texture files: each file job takes a few polls.
struct TextureBackend : Backend {
    std::map<uint32_t, unsigned> reads, ready;
    std::vector<uint8_t> buffer = std::vector<uint8_t>(32);
    int open_read = -1;
    bool refuse = false;
    unsigned discarded = 0;
    bool acquireTexture(uint32_t t) override {
        CHECK(open_read < 0);  // never while its file is in flight
        return Backend::acquireTexture(t);
    }
    bool beginTextureRead(uint32_t t, TextureRead* read) override {
        CHECK(open_read < 0);
        if (refuse || ready.count(t) || refs.count(t)) return false;
        open_read = int(t); ++reads[t];
        read->path = "texture"; read->buffer = buffer.data(); read->capacity = uint32_t(buffer.size());
        return true;
    }
    void finishTextureRead(uint32_t t, bool ok, uint32_t bytes, bool) override {
        CHECK(open_read == int(t)); open_read = -1;
        if (ok) { CHECK(bytes == 7); ready[t] = 1; } else ++discarded;
    }
};

struct TextureReader : Reader {
    unsigned files = 0;
    int file_left = 0;
    bool file_busy = false, fail_files = false, refuse_files = false;
    using Reader::Reader;
    bool submitFile(const TextureRead& read) override {
        CHECK(!busy && !file_busy && read.path && read.buffer);
        if (refuse_files) return false;
        file_busy = true; file_left = 2; ++files;
        return true;
    }
    uint32_t fileBytes() const override { return 7; }
    int poll() override {
        if (!file_busy) return Reader::poll();
        if (--file_left > 0) return 0;
        file_busy = false;
        return fail_files ? -1 : 1;
    }
    void wait() override { if (file_busy) file_left = 1; else Reader::wait(); }
};

static uint32_t texturedCell(const SceneData& s) {
    for (uint32_t i = 0; i < s.cell_count; ++i)
        if (!(s.cells[i].flags & dsf::kCellAlwaysLoaded) && s.cells[i].texref_count >= 2 && s.cells[i].blob_size[1]) return i;
    return ~0u;
}

static void streamOnly(Scene& scene, const Vec3& eye, const StreamConfig& cfg, StreamStats& stats, unsigned frames) {
    for (unsigned i = 0; i < frames; ++i) scene.updateStreaming(eye, cfg, &stats);
}

static void testBackgroundTextures(const char* path) {
    SceneData probe;
    if (loadScene(path, &probe) != LoadError::None) { CHECK(false); return; }
    const uint32_t target = texturedCell(probe);
    freeScene(&probe);
    if (target == ~0u) return;  // a scene whose cells have fewer than two textures has nothing to order
    enum Mode { Normal, FailedRead, RefusedRead, Unsupported, Cancelled, CloseWhileReading };
    for (Mode mode : {Normal, FailedRead, RefusedRead, Unsupported, Cancelled, CloseWhileReading}) {
        TextureBackend backend;
        TextureReader reader(path);
        reader.fail_files = mode == FailedRead;
        reader.refuse_files = mode == RefusedRead;
        backend.refuse = mode == Unsupported;
        Scene scene;
        CHECK(scene.open(path, &backend, &reader) == LoadError::None);
        if (!scene.isOpen()) continue;
        const auto& c = scene.data().cells[target];
        const Vec3 eye((c.aabb_min[0] + c.aabb_max[0]) / 2, (c.aabb_min[1] + c.aabb_max[1]) / 2,
                       (c.aabb_min[2] + c.aabb_max[2]) / 2);
        StreamConfig cfg;
        cfg.load_radius = cfg.lod0_radius = 1;
        cfg.unload_margin = 0;
        cfg.geometry_budget = 64u << 20;
        cfg.max_async_starts = 1;
        cfg.background_textures = true;
        StreamStats stats;
        if (mode == Cancelled || mode == CloseWhileReading)
            scene.preload(Vec3(1e6f, 1e6f, 1e6f), cfg, &stats);  // always-loaded cells: only the target stays wanted
        if (mode == CloseWhileReading) {
            for (unsigned i = 0; i < 400 && !reader.file_busy; ++i) scene.updateStreaming(eye, cfg, &stats);
            CHECK(reader.file_busy);
            const auto refs = backend.refs.size();
            scene.close(); backend.fence();
            CHECK(backend.open_read < 0 && backend.discarded == 1 && !reader.file_busy);
            CHECK(backend.live.empty() && backend.refs.empty()); (void)refs;
            continue;
        }
        if (mode == Cancelled) {
            for (unsigned i = 0; i < 400 && !reader.file_busy; ++i) scene.updateStreaming(eye, cfg, &stats);
            CHECK(reader.file_busy);
            const int cell_loaded_before = scene.blobLoaded(target, 0) + scene.blobLoaded(target, 1);
            const Vec3 far(1e6f, 1e6f, 1e6f);
            streamOnly(scene, far, cfg, stats, 8);
            CHECK(backend.open_read < 0 && backend.discarded >= 1);
            CHECK(scene.blobLoaded(target, 0) + scene.blobLoaded(target, 1) <= cell_loaded_before);
            scene.close(); backend.fence();
            CHECK(backend.live.empty() && backend.refs.empty());
            continue;
        }
        // The blob must not appear before the file of each of its textures was handled.
        bool saw_wait = false;
        for (unsigned i = 0; i < 4000 && !scene.blobLoaded(target, 1) && !scene.blobLoaded(target, 0); ++i) {
            scene.updateStreaming(eye, cfg, &stats);
            saw_wait |= reader.file_busy;
            if (reader.file_busy) CHECK(!backend.refs.count(uint32_t(backend.open_read)));
        }
        CHECK(scene.blobLoaded(target, 1) || scene.blobLoaded(target, 0));
        CHECK(backend.open_read < 0);
        if (mode == Normal) CHECK(saw_wait && reader.files >= 2);
        if (mode == FailedRead) CHECK(backend.ready.empty() && backend.discarded >= 2);
        if (mode == RefusedRead) CHECK(reader.files == 0 && backend.ready.empty() && backend.discarded >= 2);
        if (mode == Unsupported) CHECK(reader.files == 0 && !saw_wait);
        // Whatever happened to the file reads, the committed cell holds its textures.
        for (uint32_t k = 0; k < c.texref_count; ++k) CHECK(backend.refs.count(scene.data().texrefs[c.first_texref + k]));
        // A second blob of a cell that is already resident reads nothing new.
        if (mode == Normal) {
            for (auto& entry : backend.reads) CHECK(entry.second == 1);
            const auto files = reader.files;
            streamOnly(scene, eye, cfg, stats, 200);
            for (auto& entry : backend.reads) CHECK(entry.second == 1);
            CHECK(reader.files >= files);
        }
        scene.close(); backend.fence();
        CHECK(backend.live.empty() && backend.refs.empty());
    }
    // preload never defers a cell on a texture read.
    TextureBackend backend;
    TextureReader reader(path);
    Scene scene;
    CHECK(scene.open(path, &backend, &reader) == LoadError::None);
    if (scene.isOpen()) {
        StreamConfig cfg;
        cfg.geometry_budget = 64u << 20;
        cfg.background_textures = true;
        StreamStats stats;
        scene.preload(Vec3(0, 0, 0), cfg, &stats);
        CHECK(reader.files == 0);
        scene.close(); backend.fence();
        CHECK(backend.live.empty() && backend.refs.empty());
    }
}

// Fog wall: an always-loaded background-only cell stays on the card, also after it was resident;
// a cell that also holds map pieces is still always loaded.
static void testWithoutBackground(const char* path, const std::string& prefix) {
    for (bool mixed : {false, true}) {
        const auto file = mixed ? variant(path, false, true, prefix + "-wall") : std::string(path);
        if (file.empty()) continue;
        Backend backend;
        Reader reader(file.c_str());
        Scene scene;
        CHECK(scene.open(file.c_str(), &backend, &reader) == LoadError::None);
        if (!scene.isOpen()) continue;
        uint32_t bg = 0;
        for (; bg < scene.data().cell_count; ++bg)
            if (scene.data().cells[bg].flags & dsf::kCellAlwaysLoaded) break;
        CHECK(bg < scene.data().cell_count);
        StreamConfig cfg;
        cfg.load_radius = cfg.lod0_radius = cfg.unload_margin = 0;
        cfg.geometry_budget = 64u << 20;
        cfg.load_background = false;
        StreamStats stats;
        const Vec3 eye(10000, 10000, 10000);
        scene.preload(eye, cfg, &stats);
        CHECK(mixed == (scene.blobLoaded(bg, 0) || scene.blobLoaded(bg, 1)));
        const uint32_t without = scene.geometryBytes();  // other fixed cells (required coverage) remain
        cfg.load_background = true;
        scene.preload(eye, cfg, &stats);
        for (unsigned i = 0; i < 4; ++i) { scene.updateStreaming(eye, cfg, &stats); backend.fence(); }
        CHECK(scene.blobLoaded(bg, 0) && (mixed || !scene.blobLoaded(bg, 1)));  // mixed keeps its coarse copy
        if (!mixed) CHECK(scene.geometryBytes() == without + scene.data().cells[bg].blob_size[0]);
        cfg.load_background = false;
        for (unsigned i = 0; i < 4; ++i) { scene.updateStreaming(eye, cfg, &stats); backend.fence(); }
        CHECK(mixed == scene.blobLoaded(bg, 0) && mixed == scene.blobLoaded(bg, 1));
        if (!mixed) CHECK(scene.geometryBytes() == without);
        scene.close(); backend.fence();
        CHECK(backend.live.empty() && backend.refs.empty() && !reader.busy);
    }
}

int main(int argc, char** argv) {
    if (argc != 4) { std::fprintf(stderr, "usage: %s fixture.dsm burg.dsm output-prefix\n", argv[0]); return 2; }
    const std::string prefix = argv[3];
    FILE* capture = std::fopen((prefix + "-full-draws.txt").c_str(), "w"); CHECK(capture);
    for (const char* path : {argv[1], argv[2]}) {
        testPromotion(path, false, capture);
        testPromotion(path, true, capture);
        testFallbackAndMixed(path, prefix);
        testBackgroundTextures(path);
        testWithoutBackground(path, prefix);
    }
    if (capture) std::fclose(capture);
    std::printf("background streaming: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
