// Focused regressions of the coverage reads queued on the reader (Scene::queueCoverage,
// BlobReader::enqueue) on a real map: the largest free block observed before each allocation, the
// shared per-update job limit, texture references held from the queue to the commit, read and CRC
// failures, unloads and cancellations with queued reads, repeated batches and no double free.
// The reader is a deterministic stand-in with the batch protocol of ThreadedBlobReader: jobs
// finish only in complete(), called between updates as the worker runs while the main thread
// waits for the frame. The camera orbits the player as in the Azahar turn of the Burg session.
// Coverage preemption is off except in the parking cases (7): a batch with queued reads is never
// parked, only a read held with nothing queued behind it.
//
//   queued_coverage_tests <map dir>      (Undead Burg: m10_01_00_00)
#include "engine/scene/scene.h"
#include "engine/assets/scene_file.h"
#include "engine/core/crc32.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
using namespace ds;
static unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); } } while (0)

namespace {
std::string map_dir;

struct Reader;
const Reader* g_reader = nullptr;

// Batch protocol of ThreadedBlobReader: submit()/submitFile() need a closed batch, enqueue() an open
// one; each job is reported once. Every protocol breach is a check failure.
struct Reader : BlobReader {
    // state: 0 idle, 1 busy, 2 finished, 3 stopped (requestStop); offset: bytes a resumed job starts at
    struct Job { uint32_t cell = 0; int lod = 0; uint8_t* dst = nullptr; int state = 0; LoadError err{}; uint32_t offset = 0; };
    FILE* file = nullptr;
    const SceneData* scene = nullptr;
    bool check = true, file_job = false, batch = false;
    Job head;
    Job queue[4];
    uint32_t queue_count = 0;
    int fail_cell = -1, corrupt_cell = -1;  // injected read failure / CRC mismatch for this cell's blob
    bool allow_stop = false, stop = false;  // preemption on (parking cases); an unanswered requestStop
    uint32_t stops = 0, resumes = 0, stopped_at = 0;
    Job stopped;  // the last job reported stopped: resume() must continue it
    // counters
    uint32_t submits = 0, enqueues = 0, file_jobs = 0, reports = 0, update_reports = 0, update_enqueues = 0;
    uint32_t max_update_reports = 0, batches_with_queue = 0, queued_waiting_updates = 0;
    std::vector<uint32_t> update_queued_cells;
    uint32_t update_head_cell = ~0u, update_head_size = 0;
    explicit Reader(const char* path) : file(std::fopen(path, "rb")) { CHECK(file); }
    ~Reader() override { if (file) std::fclose(file); }
    bool closed() const {
        if (head.state) return false;
        for (uint32_t i = 0; i < queue_count; ++i) if (queue[i].state) return false;
        return true;
    }
    bool owns(const void* p) const {
        if (head.state && !file_job && p == head.dst) return true;
        for (uint32_t i = 0; i < queue_count; ++i) if (queue[i].state && p == queue[i].dst) return true;
        return false;
    }
    void beginUpdate() {
        update_reports = update_enqueues = 0;
        update_queued_cells.clear();
        update_head_cell = ~0u;
        update_head_size = 0;
    }
    void endUpdate() {
        max_update_reports = std::max(max_update_reports, update_reports);
        if (update_enqueues) ++batches_with_queue;
        for (uint32_t i = 0; i < queue_count; ++i) if (queue[i].state == 2) { ++queued_waiting_updates; break; }
    }
    bool submit(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check_crc) override {
        CHECK(closed());
        if (!closed()) return false;
        scene = s; check = check_crc; file_job = false; batch = true; queue_count = 0; stop = false;
        head = Job{c, l, d, 1, LoadError::None};
        ++submits;
        update_head_cell = c;
        update_head_size = s->cells[c].blob_size[l];
        return true;
    }
    bool submitFile(const TextureRead& read) override {
        if (!closed() || !read.path || !read.buffer) return false;  // the real reader refuses an open batch
        file_job = true; batch = false; queue_count = 0; stop = false;
        head = Job{0, 0, read.buffer, 1, LoadError::None};
        ++file_jobs;
        return true;
    }
    uint32_t fileBytes() const override { return 64; }
    bool enqueue(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check_crc) override {
        CHECK(s == scene && check_crc == check);
        if (!batch || queue_count == 4 || closed()) return false;
        queue[queue_count++] = Job{c, l, d, 1, LoadError::None};
        ++enqueues;
        ++update_enqueues;
        update_queued_cells.push_back(c);
        return true;
    }
    // While a blob job is in flight (BlobReader); this worker runs only between updates, so it sees
    // the request before the first part, as the real one does then, and stops at the job's offset.
    void requestStop() override {
        CHECK(allow_stop && head.state == 1 && !file_job);
        stop = true;
        ++stops;
    }
    uint32_t stoppedAt() const override { return stopped_at; }
    bool resume(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check_crc, uint32_t offset) override {
        CHECK(closed());
        if (!closed()) return false;
        CHECK(s == scene && c == stopped.cell && l == stopped.lod && d == stopped.dst && offset == stopped_at);  // the stopped job
        check = check_crc; file_job = false; batch = false; queue_count = 0; stop = false;  // no batch: nothing queues behind
        head = Job{c, l, d, 1, LoadError::None, offset};
        ++resumes;
        return true;
    }
    LoadError read(Job& j) {  // the bytes from j.offset; the checks cover the whole blob
        const auto& c = scene->cells[j.cell];
        const uint32_t size = c.blob_size[j.lod];
        if (int(j.cell) == fail_cell) return LoadError::ReadFailed;
        LoadError e = readAt(file, c.blob_offset[j.lod] + j.offset, j.dst + j.offset, size - j.offset);
        if (e != LoadError::None) return e;
        if (int(j.cell) == corrupt_cell) j.dst[size / 2] ^= 0x5a;
        if (check && crc32(j.dst, size) != c.blob_crc32[j.lod]) return LoadError::CrcMismatch;
        return validateCellBlob(*scene, j.cell, j.lod, j.dst, size, false);
    }
    // The worker's pass: the head job, then the queued jobs in order.
    void complete() {
        if (head.state == 1 && stop && !file_job) {
            head.state = 3;
            stopped_at = head.offset;
            stop = false;
        } else if (head.state == 1) {
            head.err = file_job ? LoadError::None : read(head);
            head.state = 2;
        }
        for (uint32_t i = 0; i < queue_count; ++i)
            if (queue[i].state == 1) {
                queue[i].err = read(queue[i]);
                queue[i].state = 2;
            }
    }
    int poll() override {
        CHECK(head.state != 0);  // a poll without a job
        if (head.state == 1) return 0;
        if (head.state == 3) {
            stopped = head;
            head.state = 0;
            return 2;
        }
        head.state = 0;
        if (!file_job) { ++reports; ++update_reports; }
        return head.err == LoadError::None ? 1 : -1;
    }
    int pollQueued(uint32_t i) override {
        CHECK(i < queue_count && queue[i].state != 0);  // in order, each job once
        if (i >= queue_count || queue[i].state == 0) return -1;
        if (queue[i].state == 1) return 0;
        queue[i].state = 0;
        ++reports;
        ++update_reports;
        return queue[i].err == LoadError::None ? 1 : -1;
    }
    LoadError queuedError(uint32_t i) const override { return i < queue_count ? queue[i].err : LoadError::BadReference; }
    void wait() override { complete(); }
    LoadError error() const override { return head.err; }
};

// Geometry: live allocations by pointer; a free of an unknown pointer (double free) or of a buffer
// the reader owns is a check failure. Capacity: unlimited, unless armed for one update with a
// region from which that update's allocations are carved (the largest free block shrinks with
// each of them, as on the linear heap). Textures: resident or not, with references; pressure()
// evicts every resident texture without references except the ones a background read has just
// prepared (the most recently used in the real cache). An acquire of a texture that is not
// resident is a synchronous load. A refused texture (import refused for memory) is ready and pending,
// as in TextureCache: retryRefused() imports one referenced refused texture per frame when a block
// fits it, and the last release of one still refused resets it (the next acquire starts afresh).
// outside: references of other users (a resident model), part of the exact reference count.
// fail_alloc_cell: the next allocation requested for this cell fails; when it is the first read
// queued behind a blob job, held_* track that job, whose texture hold then has nothing queued
// behind it (Scene::queueCoverage) until its commit or free.
struct Backend : SceneBackend {
    std::map<void*, uint32_t> live;
    uint64_t live_bytes = 0;
    uint32_t alloc_failures = 0, failed_events = 0, frees = 0;
    bool armed = false;
    uint32_t region = 0, carved = 0;
    std::vector<uint8_t> resident, prepared, refused;
    std::vector<uint32_t> refs, outside;
    uint32_t sync_loads = 0, evictions = 0, holds = 0, background = 0, refused_holds = 0, recovered = 0;
    bool retry_fits = true;
    int fail_alloc_cell = -1, request_cell = -1, held_cell = -1, held_lod = 0;
    const void* held_dst = nullptr;
    uint8_t file_buffer[64] = {};
    void textures(uint32_t n) {
        resident.assign(n, 1); prepared.assign(n, 0); refused.assign(n, 0); refs.assign(n, 0); outside.assign(n, 0);
    }
    void arm(uint32_t bytes) { armed = true; region = bytes; carved = 0; }
    void disarm() { armed = false; }
    uint32_t geometryCapacity() const override { return armed ? region - carved : 1u << 30; }
    void* allocGeometry(uint32_t bytes) override {
        if (fail_alloc_cell >= 0 && request_cell == fail_alloc_cell) {
            fail_alloc_cell = -1;
            ++alloc_failures;
            const Reader* r = g_reader;
            if (r && r->batch && !r->queue_count && r->head.state == 1 && int(r->head.cell) != request_cell) {
                held_cell = int(r->head.cell);
                held_lod = r->head.lod;
                held_dst = r->head.dst;
            }
            return nullptr;
        }
        if (armed && bytes > region - carved) { ++alloc_failures; return nullptr; }
        if (armed) carved += bytes;
        void* p = std::aligned_alloc(16, (bytes + 15u) & ~15u);
        CHECK(p);
        if (p) { live[p] = bytes; live_bytes += bytes; }
        return p;
    }
    void freeGeometry(void* p) override {
        CHECK(live.count(p));            // no double free, no foreign pointer
        CHECK(!g_reader || !static_cast<const Reader*>(g_reader)->owns(p));  // not while the reader owns it
        auto it = live.find(p);
        if (it == live.end()) return;
        if (p == held_dst) { held_cell = -1; held_dst = nullptr; }  // the held read's buffer: dropped or cancelled
        live_bytes -= it->second;
        live.erase(it);
        ++frees;
        std::free(p);
    }
    void geometryEvent(ResourceOp op, uint32_t cell, int, void*, uint32_t) override {
        failed_events += op == ResourceOp::Failed;
        if (op == ResourceOp::Request) request_cell = int(cell);
    }
    bool acquireTexture(uint32_t t) override {
        ++refs[t];
        prepared[t] = 0;
        if (refused[t]) return false;  // retried later while referenced
        if (!resident[t]) { ++sync_loads; resident[t] = 1; }
        return true;
    }
    void releaseTexture(uint32_t t) override {
        CHECK(refs[t] > 0);
        if (refs[t]) --refs[t];
        if (!refs[t] && refused[t]) refused[t] = 0;  // not resident: the next acquire loads it
    }
    void retryRefused() {  // the renderer, once per frame
        for (size_t t = 0; t < refused.size(); ++t) {
            if (!refused[t] || !refs[t] || !retry_fits) continue;
            refused[t] = 0;
            resident[t] = 1;
            ++recovered;
            return;
        }
    }
    bool textureReady(uint32_t t) const override { return resident[t] || refused[t]; }
    bool texturePending(uint32_t t) const override { return refused[t]; }
    // No `override`: the same file builds against trees without holdTexture (no holds there).
    virtual bool holdTexture(uint32_t t) {
        if (!textureReady(t)) return false;
        ++refs[t];
        ++holds;
        refused_holds += refused[t];  // an import retry started before any commit needs it
        return true;
    }
    // One texture read at a time, its buffer owned until finishTextureRead, as in TextureCache.
    // in_update: inside updateStreaming; imports there and at the frame boundary are counted apart.
    bool reading = false, in_update = false;
    uint32_t update_imports = 0, boundary_imports = 0, discarded = 0;
    bool beginTextureRead(uint32_t t, TextureRead* read) override {
        if (resident[t] || refused[t]) return false;
        CHECK(!reading);
        reading = true;
        *read = TextureRead();
        read->path = "texture";
        read->buffer = file_buffer;
        read->capacity = sizeof(file_buffer);
        return true;
    }
    void finishTextureRead(uint32_t t, bool ok, uint32_t, bool) override {
        CHECK(reading);
        reading = false;
        if (!ok) ++discarded;
        else ++(in_update ? update_imports : boundary_imports);
        if (ok && !resident[t]) { resident[t] = 1; prepared[t] = 1; ++background; }
    }
    void pressure() {
        for (size_t t = 0; t < resident.size(); ++t)
            if (resident[t] && !refs[t] && !prepared[t]) { resident[t] = 0; ++evictions; }
    }
    uint32_t referenced() const { uint32_t n = 0; for (auto r : refs) n += r != 0; return n; }
};

Vec3 normalize3(const Vec3& v) { const float l = std::sqrt(dot(v, v)); return Vec3(v.x / l, v.y / l, v.z / l); }

// The Azahar turn: the camera orbits the player at (-47.31, -33.59, 10.45), 3.18 m away and
// 1.88 m above, from yaw 2.121 rad, 0.06 rad per update.
struct Run {
    Backend backend;
    Reader reader;
    Scene scene;
    StreamConfig cfg;
    VisParams vp;
    StreamStats st;
    uint32_t update = 0, hold_view = ~0u;  // hold_view: the camera stops turning after this update
    bool pressure = false, ok = true;
    bool boundary = false;  // the frame loop's finishTextureImport() after every update
    explicit Run(int max_async_starts = 4) : reader((map_dir + "/scene.dsm").c_str()) {
        g_reader = &reader;
        ok = scene.open((map_dir + "/scene.dsm").c_str(), &backend, &reader) == LoadError::None;
        CHECK(ok);
        if (!ok) return;
        backend.textures(scene.data().texture_count);
        cfg.load_radius = 80.0f;
        cfg.lod0_radius = scene.data().info->lod1_distance + 16.0f;
        cfg.geometry_budget = 64u << 20;
        cfg.bytes_per_frame = 128u << 10;
        cfg.max_async_starts = max_async_starts;
        cfg.check_crc = true;
        cfg.background_textures = true;
        cfg.preempt_for_coverage = false;
        cfg.visibility = &vp;
    }
    ~Run() { if (ok) finish(); g_reader = nullptr; }
    Vec3 orbit(float yaw) const {
        const float d = 3.178f;
        return Vec3(-47.3116f + d * std::sin(yaw), -33.5909f + 1.88f, 10.4492f + d * std::cos(yaw));
    }
    Vec3 eye(uint32_t u) const { return orbit(2.121f + 0.06f * float(std::min(u, hold_view))); }
    void step(bool complete = true, const Vec3* at = nullptr, const Vec3* look = nullptr) {
        const Vec3 e = at ? *at : eye(update), target = look ? *look : Vec3(-47.3116f, -33.5909f, 10.4492f);
        const Vec3 f = normalize3(target - e), r = normalize3(cross(f, Vec3(0, 1, 0))), up = cross(r, f);
        vp = VisParams();
        vp.eye = e;
        vp.draw_distance = 80.0f;
        vp.lod1_distance = scene.data().info->lod1_distance;
        vp.use_draw_groups = false;
        vp.frustum.buildBasis(e, f, r, up, 55.0f * float(M_PI) / 180.0f, 400.0f / 240.0f, 0.3f, 80.0f);
        reader.beginUpdate();
        st = StreamStats();
        backend.in_update = true;
        scene.updateStreaming(e, cfg, &st);
        backend.in_update = false;
        reader.endUpdate();
        CHECK(reader.update_reports <= uint32_t(std::max(1, cfg.max_async_starts)));
        CHECK(scene.geometryBytes() == backend.live_bytes);  // in-flight and resident buffers, no leak
        // Texture references: one per resident cell using the texture, plus (on a tree that holds)
        // one per unreported queued read and one for the unreported read they follow. Exact after
        // every update: no hold leaked, none released early.
        std::vector<uint32_t> expected(backend.outside);
        const auto& d = scene.data();
        auto add = [&](uint32_t c) {
            for (uint32_t k = 0; k < d.cells[c].texref_count; ++k) ++expected[d.texrefs[d.cells[c].first_texref + k]];
        };
        for (uint32_t c = 0; c < d.cell_count; ++c)
            if (scene.blobLoaded(c, 0) || scene.blobLoaded(c, 1)) add(c);
        if (backend.holds) {
            for (uint32_t i = 0; i < reader.queue_count; ++i) if (reader.queue[i].state) add(reader.queue[i].cell);
            if (reader.queue_count && reader.head.state && !reader.file_job) add(reader.head.cell);
            // A read held with nothing queued behind it, pending or parked: until its commit or free.
            if (backend.held_cell >= 0 && scene.blobLoaded(uint32_t(backend.held_cell), backend.held_lod)) {
                backend.held_cell = -1;  // committed: the commit's own references now
                backend.held_dst = nullptr;
            }
            if (backend.held_cell >= 0) add(uint32_t(backend.held_cell));
        }
        CHECK(backend.refs == expected);
        CHECK(!scene.textureImportReady() || cfg.defer_texture_imports);
        if (boundary && scene.textureImportReady()) {
            CHECK(scene.finishTextureImport());
            CHECK(!scene.textureImportReady());
        }
        if (pressure) backend.pressure();
        if (complete) reader.complete();
        ++update;
    }
    void finish() {
        scene.unloadAll();
        CHECK(reader.closed());
        CHECK(backend.live.empty() && backend.live_bytes == 0 && scene.geometryBytes() == 0);
        CHECK(backend.refs == backend.outside);  // every hold and acquire released
        CHECK(!backend.reading);                 // every texture read buffer handed back
    }
};

struct Batch { uint32_t update = ~0u, head_cell = 0, head_size = 0; std::vector<uint32_t> cells, sizes; };

// The first update whose read starts a batch with at least `queued` queued reads; parkable_head:
// a read of a cell that coverage may park (neither always loaded nor required coverage).
Batch findBatch(uint32_t queued, uint32_t limit = 600, bool parkable_head = false) {
    Run run;
    Batch b;
    while (run.update < limit) {
        run.step();
        const uint32_t pinned = dsf::kCellAlwaysLoaded | dsf::kCellRequiredCoverage;
        if (run.reader.update_enqueues >= queued &&
            (!parkable_head || !(run.scene.data().cells[run.reader.update_head_cell].flags & pinned))) {
            b.update = run.update - 1;
            b.head_cell = run.reader.update_head_cell;
            b.head_size = run.reader.update_head_size;
            for (uint32_t c : run.reader.update_queued_cells) {
                b.cells.push_back(c);
                b.sizes.push_back(run.scene.data().cells[c].blob_size[1]);
            }
            break;
        }
    }
    return b;
}

void report(const char* name, const std::string& json) { std::printf("{\"case\":\"%s\",%s}\n", name, json.c_str()); }
std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
    char buf[512];
    va_list a;
    va_start(a, f);
    std::vsnprintf(buf, sizeof(buf), f, a);
    va_end(a);
    return buf;
}

// 1a. The head's allocation leaves the largest block short for the first queued read.
void capacityAfterHead(const Batch& b) {
    Run run;
    while (run.update < b.update) run.step();
    const uint32_t region = b.head_size + b.sizes[0] - 16;  // fits each alone, not both
    run.backend.arm(region);
    run.hold_view = b.update;
    const uint32_t failures0 = run.backend.alloc_failures, events0 = run.backend.failed_events;
    run.step(false);
    run.backend.disarm();
    const bool head = run.reader.update_head_cell == b.head_cell;
    const bool first = std::find(run.reader.update_queued_cells.begin(), run.reader.update_queued_cells.end(), b.cells[0]) !=
                       run.reader.update_queued_cells.end();
    CHECK(head);                                              // the scan's choice is unchanged
    CHECK(!first);                                            // not queued without a block for it
    CHECK(run.backend.alloc_failures == failures0);           // and not even attempted
    CHECK(run.backend.failed_events == events0);
    const uint32_t queued = run.reader.update_enqueues;
    run.reader.complete();
    for (int k = 0; k < 40 && !run.scene.blobLoaded(b.cells[0], 1); ++k) run.step();
    CHECK(run.scene.blobLoaded(b.cells[0], 1));               // read later, once memory allows
    report("capacity_after_head", fmt("\"update\":%u,\"head\":%u,\"head_bytes\":%u,\"first\":%u,\"first_bytes\":%u,"
           "\"region\":%u,\"alloc_failures\":%u,\"queued\":%u", b.update, b.head_cell, b.head_size, b.cells[0], b.sizes[0],
           region, run.backend.alloc_failures - failures0, queued));
}

// 1b. The first queued allocation leaves the largest block short for the second.
void capacityBetweenQueued(const Batch& b) {
    Run run;
    while (run.update < b.update) run.step();
    const uint32_t region = b.head_size + b.sizes[0] + b.sizes[1] - 16;
    run.backend.arm(region);
    const uint32_t failures0 = run.backend.alloc_failures;
    run.step(false);
    run.backend.disarm();
    const auto& q = run.reader.update_queued_cells;
    CHECK(run.reader.update_head_cell == b.head_cell);
    CHECK(!q.empty() && q[0] == b.cells[0]);
    CHECK(std::find(q.begin(), q.end(), b.cells[1]) == q.end());
    CHECK(run.backend.alloc_failures == failures0);
    report("capacity_between_queued", fmt("\"update\":%u,\"region\":%u,\"head_bytes\":%u,\"first_bytes\":%u,\"second\":%u,"
           "\"second_bytes\":%u,\"queued\":%u,\"alloc_failures\":%u", b.update, region, b.head_size, b.sizes[0], b.cells[1],
           b.sizes[1], uint32_t(q.size()), run.backend.alloc_failures - failures0));
}

// 2. One update reports at most max_async_starts jobs, the pending read's and the queued reads'
// together; finished reads beyond it wait with the reader, the batch stays open, nothing is lost.
void commitLimit(int limit, uint32_t updates) {
    Run run(limit);
    uint32_t waited_unload = 0;
    while (run.update < updates) {
        run.step();
        // once: unload while finished reads wait beyond the limit
        if (!waited_unload && run.reader.batch && !run.reader.closed() && run.update > 1) {
            bool finished_waiting = false;
            for (uint32_t i = 0; i < run.reader.queue_count; ++i) finished_waiting |= run.reader.queue[i].state == 2;
            if (finished_waiting && run.update > 200) {
                run.finish();
                waited_unload = run.update;
            }
        }
    }
    CHECK(run.reader.max_update_reports <= uint32_t(std::max(1, limit)));
    if (limit < 4) CHECK(run.reader.queued_waiting_updates > 0);  // the limit was reached with reads queued
    report(limit == 4 ? "commit_limit_default" : "commit_limit", fmt("\"max_async_starts\":%d,\"updates\":%u,\"max_reports_per_update\":%u,"
           "\"batches_with_queue\":%u,\"queued_reads\":%u,\"updates_with_finished_reads_waiting\":%u,\"unload_while_waiting_at\":%u",
           limit, updates, run.reader.max_update_reports, run.reader.batches_with_queue, run.reader.enqueues,
           run.reader.queued_waiting_updates, waited_unload));
}

// 3. Texture pressure after every update: a commit of a queued read, or of the read it follows,
// loads no texture synchronously.
void texturePressure(uint32_t updates) {
    Run run;
    run.pressure = true;
    while (run.update < updates) run.step();
    CHECK(run.reader.batches_with_queue > 0);
    CHECK(run.backend.sync_loads == 0);
    report("texture_pressure", fmt("\"updates\":%u,\"batches_with_queue\":%u,\"queued_reads\":%u,\"evictions\":%u,"
           "\"background_texture_reads\":%u,\"holds\":%u,\"sync_texture_loads\":%u", updates, run.reader.batches_with_queue,
           run.reader.enqueues, run.backend.evictions, run.backend.background, run.backend.holds, run.backend.sync_loads));
}

// 3c. Deferred texture imports (StreamConfig::defer_texture_imports) under the same pressure, for a
// turn and then a still camera. With the frame loop's finishTextureImport() only imports while a
// hole could start run inside updateStreaming; without it the next update imports, so reads
// progress either way. No synchronous load in any mode; the hole count
// (visible cells without any resident LOD, summed over updates) shows what the one-update delay of
// a texture-carrying commit costs.
void deferredImports(uint32_t updates) {
    struct Result { uint32_t background = 0, update_imports = 0, boundary_imports = 0, sync_loads = 0, holes = 0, loads = 0; };
    auto play = [&](bool defer, bool boundary) {
        Run run;
        run.pressure = true;
        run.cfg.defer_texture_imports = defer;
        run.boundary = boundary;
        run.hold_view = updates / 2;  // a turn, then a still camera
        Result r;
        while (run.update < updates) {
            run.step();
            r.holes += run.st.visible_cells - run.st.resident_visible_cells;
            r.loads += run.st.loads_this_frame;
        }
        r.background = run.backend.background;
        r.update_imports = run.backend.update_imports;
        r.boundary_imports = run.backend.boundary_imports;
        r.sync_loads = run.backend.sync_loads;
        return r;
    };
    const Result base = play(false, false), deferred = play(true, true), fallback = play(true, false);
    CHECK(base.background > 0 && base.boundary_imports == 0);
    CHECK(deferred.background > 0 && deferred.boundary_imports > 0 &&
          deferred.update_imports + deferred.boundary_imports == deferred.background);
    CHECK(fallback.background > 0 && fallback.boundary_imports == 0 && fallback.update_imports == fallback.background);
    CHECK(base.sync_loads == 0 && deferred.sync_loads == 0 && fallback.sync_loads == 0);
    auto json = [](const Result& r) {
        return fmt("{\"background\":%u,\"update_imports\":%u,\"boundary_imports\":%u,\"sync_loads\":%u,\"hole_cell_updates\":%u,\"loads\":%u}",
                   r.background, r.update_imports, r.boundary_imports, r.sync_loads, r.holes, r.loads);
    };
    report("deferred_imports", fmt("\"updates\":%u,\"base\":", updates) + json(base) + ",\"deferred\":" + json(deferred) +
           ",\"no_boundary\":" + json(fallback));
}

// 3d. A deferred import when the camera leaves or the scene unloads: the read buffer is handed back
// (discarded, or imported by the next update for a cell that stays wanted), nothing leaks, and the
// reader is never polled without a job.
void deferredImportCancelled(uint32_t limit) {
    for (int unload = 0; unload < 2; ++unload) {
        Run run;
        run.pressure = true;
        run.cfg.defer_texture_imports = true;
        while (run.update < limit && !run.scene.textureImportReady()) run.step();
        CHECK(run.scene.textureImportReady());
        if (!run.scene.textureImportReady()) return;
        const uint32_t discarded = run.backend.discarded, imports = run.backend.update_imports, ready_at = run.update;
        if (unload) {
            run.scene.unloadAll();
            CHECK(run.backend.discarded == discarded + 1);
        } else {
            const Vec3 far(1.0e4f, 0.0f, 1.0e4f), look(1.0e4f, 0.0f, 1.0e4f + 1.0f);
            run.step(true, &far, &look);
            CHECK(run.backend.discarded + run.backend.update_imports == discarded + imports + 1);
        }
        CHECK(!run.scene.textureImportReady());
        CHECK(!unload || !run.backend.reading);  // a cell that stays wanted may read its next texture
        report(unload ? "deferred_import_unload" : "deferred_import_leave",
               fmt("\"ready_at\":%u,\"discarded\":%u,\"imported_next_update\":%u", ready_at,
                   run.backend.discarded - discarded, run.backend.update_imports - imports));
    }
}

// 3b. A hole whose texture import was refused for memory is not queued: a hold would make the cache
// retry the import on the main thread before the commit, also when the read is later cancelled.
void refusedTexture(const Batch& b) {
    Run run;
    const auto& d = run.scene.data();
    auto uses = [&](uint32_t c, uint32_t t) {
        for (uint32_t k = 0; k < d.cells[c].texref_count; ++k) if (d.texrefs[d.cells[c].first_texref + k] == t) return true;
        return false;
    };
    uint32_t marked = 0;
    for (uint32_t k = 0; k < d.cells[b.cells[0]].texref_count; ++k) {
        const uint32_t t = d.texrefs[d.cells[b.cells[0]].first_texref + k];
        if (!uses(b.head_cell, t)) { run.backend.refused[t] = 1; ++marked; }
    }
    CHECK(marked > 0);
    while (run.update <= b.update) run.step(run.update < b.update);
    const auto& q = run.reader.update_queued_cells;
    CHECK(run.reader.update_head_cell == b.head_cell);
    CHECK(std::find(q.begin(), q.end(), b.cells[0]) == q.end());
    const uint32_t queued = run.reader.update_enqueues, total = run.reader.enqueues;
    for (int k = 0; k < 160; ++k) run.step();
    CHECK(run.backend.refused_holds == 0);
    CHECK(run.reader.enqueues > total);  // later batches still queue
    report("refused_texture", fmt("\"update\":%u,\"cell\":%u,\"refused_textures\":%u,\"queued_in_batch\":%u,\"refused_holds\":%u,"
           "\"queued_reads\":%u", b.update, b.cells[0], marked, queued, run.backend.refused_holds, run.reader.enqueues));
}

// 3c. Refused, then ready: the refused textures of the first queued hole are referenced elsewhere
// (as by a resident model), so the cache retries them, one per frame. While any is refused the hole
// is not queued and nothing holds them; once all are imported it queues again, held, exactly as in
// a run without the refusal (control), and its commit loads nothing synchronously. Each round
// replays update b.update after unloadAll.
void refusedRecovered(const Batch& b) {
    Run run, control;
    const auto& d = run.scene.data();
    auto uses = [&](uint32_t c, uint32_t t) {
        for (uint32_t k = 0; k < d.cells[c].texref_count; ++k) if (d.texrefs[d.cells[c].first_texref + k] == t) return true;
        return false;
    };
    std::vector<uint32_t> marked;
    for (uint32_t k = 0; k < d.cells[b.cells[0]].texref_count; ++k) {
        const uint32_t t = d.texrefs[d.cells[b.cells[0]].first_texref + k];
        if (uses(b.head_cell, t) || std::find(marked.begin(), marked.end(), t) != marked.end()) continue;
        marked.push_back(t);
        run.backend.refused[t] = 1;
        for (Run* r : {&run, &control}) r->backend.outside[t] = r->backend.refs[t] = 1;
    }
    CHECK(!marked.empty());
    const Vec3 at = run.eye(b.update);
    auto queuedNow = [](const Run& r, uint32_t c) {
        const auto& q = r.reader.update_queued_cells;
        return std::find(q.begin(), q.end(), c) != q.end();
    };
    auto round = [&]() {  // update b.update, as first played
        for (Run* r : {&run, &control}) {
            if (r->update) r->finish();
            while (r->update < b.update) r->step();
            r->step(false, &at);
        }
    };
    auto stillRefused = [&]() { uint32_t n = 0; for (uint32_t t : marked) n += run.backend.refused[t]; return n; };
    round();
    CHECK(queuedNow(control, b.cells[0]));
    CHECK(!queuedNow(run, b.cells[0]));
    // No block for them yet: the retries change nothing.
    run.backend.retry_fits = false;
    for (int k = 0; k < 3; ++k) run.backend.retryRefused();
    CHECK(stillRefused() == marked.size() && run.backend.recovered == 0);
    run.backend.retry_fits = true;
    uint32_t partial_rounds = 0;
    while (stillRefused()) {
        const uint32_t before = stillRefused();
        const std::vector<uint32_t> refs = run.backend.refs;
        run.backend.retryRefused();
        CHECK(stillRefused() == before - 1);  // one import per frame
        CHECK(run.backend.refs == refs);      // and no reference taken
        round();
        const bool ready = !stillRefused();
        CHECK(queuedNow(run, b.cells[0]) == ready);  // queued only once every texture is ready
        partial_rounds += !ready;
    }
    CHECK(run.reader.update_queued_cells == control.reader.update_queued_cells);
    CHECK(run.reader.update_head_cell == control.reader.update_head_cell);
    for (uint32_t t : marked) CHECK(run.backend.refs[t] == control.backend.refs[t] && run.backend.refs[t] > 1);  // held
    CHECK(run.backend.refused_holds == 0);
    const uint32_t queued = uint32_t(run.reader.update_queued_cells.size()), control_queued = uint32_t(control.reader.update_queued_cells.size());
    const uint32_t loads0 = run.backend.sync_loads;
    run.reader.complete();
    for (int k = 0; k < 40; ++k) run.step();
    CHECK(run.scene.blobLoaded(b.cells[0], 1));
    CHECK(run.backend.sync_loads == loads0);
    report("refused_recovered", fmt("\"update\":%u,\"cell\":%u,\"refused_textures\":%u,\"rounds_partly_refused\":%u,"
           "\"recovered\":%u,\"queued_once_ready\":%u,\"control_queued\":%u,\"refused_holds\":%u,\"sync_texture_loads\":%u",
           b.update, b.cells[0], uint32_t(marked.size()), partial_rounds, run.backend.recovered, queued, control_queued,
           run.backend.refused_holds, run.backend.sync_loads));
    run.finish();
    for (uint32_t t : marked) run.backend.releaseTexture(t);  // the other user lets go
    run.backend.outside.assign(run.backend.outside.size(), 0);
    CHECK(run.backend.referenced() == 0);
}

// 4. A queued read that fails (read error or CRC) or the read it follows: freed once, its cell
// marked failed, its texture references released, the next batches unaffected.
void failure(const Batch& b, bool crc, bool head) {
    Run run;
    const uint32_t cell = head ? b.head_cell : b.cells[0];
    (crc ? run.reader.corrupt_cell : run.reader.fail_cell) = int(cell);
    while (run.update <= b.update) run.step(run.update < b.update);
    const uint32_t enqueues = run.reader.enqueues, failed0 = run.st.failed_blobs;
    CHECK(run.reader.update_enqueues > 0);
    run.reader.complete();
    run.pressure = true;
    for (int k = 0; k < 120; ++k) run.step();
    CHECK(run.st.failed_blobs == failed0 + 1);
    CHECK(!run.scene.blobLoaded(cell, 1));
    CHECK(run.reader.enqueues > enqueues);  // later batches still queue
    CHECK(run.backend.sync_loads == 0);
    report(crc ? (head ? "crc_failure_head" : "crc_failure_queued") : (head ? "read_failure_head" : "read_failure_queued"),
           fmt("\"cell\":%u,\"failed_blobs\":%u,\"later_queued_reads\":%u", cell, run.st.failed_blobs, run.reader.enqueues - enqueues));
}

// 5. unloadAll while the batch is in flight; a camera jump that leaves the queued cells unwanted.
void unloadInFlight(const Batch& b) {
    {
        Run run;
        while (run.update <= b.update) run.step(run.update < b.update);
        CHECK(run.reader.update_enqueues > 0 && !run.reader.closed());
        const uint32_t frees = run.backend.frees;
        run.finish();  // checks: closed batch, nothing live, no references
        report("unload_in_flight", fmt("\"update\":%u,\"queued\":%u,\"frees\":%u", b.update, run.reader.update_enqueues,
               run.backend.frees - frees));
        // the scene streams again after the unload
        for (int k = 0; k < 60; ++k) run.step();
        CHECK(run.backend.live_bytes > 0);
    }
    {
        Run run;
        while (run.update <= b.update) run.step(run.update < b.update);
        const Vec3 away(400.0f, 0.0f, 400.0f);
        std::vector<void*> buffers;
        for (uint32_t i = 0; i < run.reader.queue_count; ++i) buffers.push_back(run.reader.queue[i].dst);
        run.reader.complete();
        run.step(true, &away);  // the queued cells are no longer wanted: freed when polled
        for (uint32_t c : b.cells) CHECK(!run.scene.blobLoaded(c, 1));
        for (void* p : buffers) CHECK(!run.backend.live.count(p));
        report("cancel_unwanted", fmt("\"update\":%u,\"queued\":%u,\"freed_queued_buffers\":%u", b.update,
               uint32_t(b.cells.size()), uint32_t(buffers.size())));
    }
}

// 7. Parking a held read. The first read queued behind a coverage read fails to allocate, so the
// coverage read keeps its texture hold with nothing queued behind it, the only held read that can
// be parked. b's read is of a cell coverage may park; preemption is on from b.update, so the
// updates before it are the ones findBatch played. The camera then moves 24-56 m from that cell
// and looks away from it (the cell stays within the load radius, out of view), in the first of
// eight directions where other coverage can start: the read is stopped and parked with its hold,
// then either resumed (the hold ends with its commit) or dropped (camera jump: the hold ends with
// the free). The exact references are checked after every update.
void parkHeld(const Batch& b, bool drop) {
    for (int trial = 0; trial < 24; ++trial) {
        Run run;
        while (run.update < b.update) run.step();
        run.cfg.preempt_for_coverage = true;
        run.reader.allow_stop = true;
        run.backend.fail_alloc_cell = int(b.cells[0]);
        run.step(false);
        CHECK(run.reader.update_head_cell == b.head_cell && run.reader.update_enqueues == 0);
        CHECK(run.backend.held_cell == int(b.head_cell) && run.backend.fail_alloc_cell < 0);
        const auto& h = run.scene.data().cells[b.head_cell];
        const float a = float(M_PI) / 4.0f * float(trial % 8), r = 24.0f + 16.0f * float(trial / 8);
        const Vec3 dir(std::sin(a), 0.0f, std::cos(a));
        const Vec3 away((h.aabb_min[0] + h.aabb_max[0]) * 0.5f + dir.x * r, (h.aabb_min[1] + h.aabb_max[1]) * 0.5f + 1.5f,
                        (h.aabb_min[2] + h.aabb_max[2]) * 0.5f + dir.z * r);
        const Vec3 ahead(away.x + dir.x, away.y, away.z + dir.z);
        run.step(true, &away, &ahead);  // the stop request; the worker then stops the read
        if (!run.reader.stops) {
            run.finish();
            continue;
        }
        const uint32_t cell = b.head_cell;
        run.step(true, &away, &ahead);  // reported stopped: parked
        CHECK(run.st.preemptions == 1 && run.st.read_parked);
        const uint32_t parked_at = run.update - 1;
        CHECK(run.backend.held_cell == int(cell) && !run.scene.blobLoaded(cell, 1));
        uint32_t parked_updates = 1, frees = run.backend.frees;
        if (drop) {
            const Vec3 far(400.0f, 0.0f, 400.0f);
            run.step(true, &far);  // the parked cell is no longer wanted
            CHECK(run.backend.held_cell < 0 && run.backend.frees > frees);
            CHECK(run.reader.resumes == 0 && !run.scene.blobLoaded(cell, 1));
        } else {
            for (int k = 0; k < 200 && !run.scene.blobLoaded(cell, 1); ++k) {
                parked_updates += run.st.read_parked;
                run.step(true, &away, &ahead);
            }
            CHECK(run.reader.resumes >= 1 && run.scene.blobLoaded(cell, 1));
            CHECK(run.backend.held_cell < 0);
        }
        CHECK(run.backend.sync_loads == 0);
        report(drop ? "park_held_drop" : "park_held_resume", fmt("\"update\":%u,\"cell\":%u,\"trial\":%d,\"stops\":%u,"
               "\"resumes\":%u,\"parked_at\":%u,\"parked_updates\":%u,\"holds\":%u,\"updates\":%u", b.update, cell, trial,
               run.reader.stops, run.reader.resumes, parked_at, parked_updates, run.backend.holds, run.update));
        return;  // finish(): every reference released
    }
    CHECK(false);  // no view parked the read
}

// 6. Repeated batches over three turns, with every invariant checked after each update.
void repeatedBatches(uint32_t updates) {
    Run run;
    while (run.update < updates) run.step();
    CHECK(run.reader.batches_with_queue >= 3);
    report("repeated_batches", fmt("\"updates\":%u,\"submits\":%u,\"batches_with_queue\":%u,\"queued_reads\":%u,\"frees\":%u",
           updates, run.reader.submits, run.reader.batches_with_queue, run.reader.enqueues, run.backend.frees));
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: queued_coverage_tests <map dir>\n"); return 2; }
    map_dir = argv[1];
    const Batch one = findBatch(1), two = findBatch(2);
    report("first_batches", fmt("\"one_at\":%u,\"one_queued\":%u,\"two_at\":%u,\"two_queued\":%u", one.update,
           uint32_t(one.cells.size()), two.update, uint32_t(two.cells.size())));
    CHECK(one.update != ~0u && two.update != ~0u);
    if (one.update != ~0u) {
        capacityAfterHead(one);
        failure(one, false, false);
        failure(one, true, false);
        failure(one, false, true);
        failure(one, true, true);
        unloadInFlight(one);
    }
    if (two.update != ~0u) capacityBetweenQueued(two);
    commitLimit(1, 400);
    commitLimit(2, 400);
    commitLimit(4, 400);
    texturePressure(400);
    deferredImports(400);
    deferredImportCancelled(400);
    if (one.update != ~0u) {
        refusedTexture(one);
        refusedRecovered(one);
    }
    const Batch park = findBatch(1, 600, true);
    report("parkable_batch", fmt("\"update\":%u,\"head\":%u,\"queued\":%u", park.update, park.head_cell, uint32_t(park.cells.size())));
    CHECK(park.update != ~0u);
    if (park.update != ~0u) {
        parkHeld(park, false);
        parkHeld(park, true);
    }
    repeatedBatches(320);
    std::printf("%u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
