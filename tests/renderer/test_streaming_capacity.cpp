// Real-map capacity replay for optional detail under a full linear heap.
// The backend is the libctru-like first-fit model (linear_pool_model.h) over a host buffer.
// Geometry frees are retired and released only after a GPU completion delay, and a request
// above the largest block waits once for pending releases, as Renderer::geometryPendingRelease
// does. A static view must converge: optional detail that the heap cannot hold may not evict
// and reload worse detail in a loop, and visible coarse coverage must stay resident.
//
//   streaming_capacity_tests <map dir> [--explore | --walk | --walk-all | --walk-check | --report
//                            | --trace CELL SIDE | --timeline CELL SIDE | --walk-trace FROM TO FIRST END]
//                            [--pool BYTES] [--defer UPDATES] [--budget BYTES] [--async] [--pin BYTES] [--no-preempt] [--queue] [--cancel-queued]
//                            [--no-release-blocks] [--runtime-view] [--radius METRES] [--stride N] [--no-background]
// --explore prints one JSON line per probe view; --walk one line per walked route; --walk-check
// checks scenario 9 on every --walk-all route of any map (e.g. Burg with its budget); --report
// runs the checked scenarios without asserting; --trace prints the resource events of 40
// settled updates of one probe. These modes also build against the scene without the
// capacity backoff, for comparison. --runtime-view walks between eyes on the navmesh and culls by
// the display groups of the collision part below the eye, as the runtime view does (walk modes).
// Without a mode the fixed scenarios are checked.
#include "engine/scene/scene.h"
#include "engine/assets/scene_file.h"
#include "engine/core/crc32.h"
#include "engine/collision/collision_world.h"
#include "visuals/visual_zone.h"
#include "linear_pool_model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
using namespace ds;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"stream capacity line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
namespace {
bool report_only = false;  // --report: run the checked scenarios, print, assert nothing
uint32_t geometry_budget = 20u << 20;  // --budget: a map whose budget the runtime derives from linear free
float load_radius = 80.0f;               // --radius: AppConfig::draw_distance
bool load_background = true;             // --no-background: fog wall (StreamConfig::load_background)
uint32_t probe_stride = 0;               // --stride N: --explore every Nth cell (one side), not only large ones
#define EXPECT(x) do{if(!report_only)CHECK(x);}while(0)
constexpr uint32_t kBase = 0x14000000u;
constexpr uint32_t kAsylumPool = 19500000u;  // Asylum steady state: just under what its cells want, so that one request stays held

bool async_reads = false;   // --async: whole-blob jobs on a reader, as the console's ThreadedBlobReader
uint32_t pin_bytes = 0;     // --pin: a non-geometry owner allocated right after preload (Burg fog, union F)
bool preempt = true;        // --no-preempt: StreamConfig::preempt_for_coverage off (the C behaviour)
bool release_blocks = true; // --no-release-blocks: the backend reports no release blocks (geometryReleaseBlocks)
bool runtime_view = false;  // --runtime-view: walk eyes on the navmesh, display-group culling (runtime_view.cpp)
bool queue_reads = false;   // --queue: the reader takes queued jobs (BlobReader::enqueue), textures report ready
bool cancel_queued = false; // --cancel-queued: once per walk, unloadAll() while queued reads are in flight
uint32_t queue_cancels = 0;

// Background reads as on the console's ThreadedBlobReader: one job at a time, read in parts of
// `rate` bytes, one part per update (the update after the submit at the earliest), then the CRC
// and range checks of the whole blob. requestStop() ends the job at the next part boundary. The
// buffer belongs to the reader until poll() has reported the job; the backend checks that the
// scene frees no buffer the reader owns. With --queue, jobs queued behind a submit() job follow it
// in the same update while the update's `rate` bytes last, then in the next updates.
struct ModelReader : BlobReader {
    FILE* file = nullptr;
    const SceneData* scene = nullptr;
    uint32_t cell = 0, done = 0, size = 0, rate = 128u << 10, bytes = 0, stops = 0, resumes = 0;
    int lod = 0, state = 0;  // 0 idle, 1 busy, 2 done, 3 stopped
    uint8_t* dst = nullptr;
    bool check = false, stop = false;
    LoadError err = LoadError::None;
    struct Stopped { uint32_t cell = ~0u, done = 0; int lod = 0; uint8_t* dst = nullptr; } stopped;  // the last stop
    struct Queued { uint32_t cell = 0, done = 0, size = 0; int lod = 0, state = 0; uint8_t* dst = nullptr; LoadError err{}; };
    Queued queue[4];
    uint32_t queue_count = 0, queued_jobs = 0;
    bool batch = false;
    bool closed() const {
        if (state) return false;
        for (uint32_t i = 0; i < queue_count; ++i) if (queue[i].state) return false;
        return true;
    }
    bool submit(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check_crc) override {
        if (!start(s, c, l, d, check_crc, 0)) return false;
        batch = true;
        return true;
    }
    bool enqueue(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check_crc) override {
        CHECK(s == scene && check_crc == check);
        if (!queue_reads || !batch || queue_count == 4 || closed()) return false;
        queue[queue_count++] = {c, 0, s->cells[c].blob_size[l], l, 1, d, LoadError::None};
        ++queued_jobs;
        return true;
    }
    int pollQueued(uint32_t i) override {
        CHECK(i < queue_count); if (i >= queue_count) return -1;
        if (queue[i].state == 1) return 0;
        const int r = queue[i].state == 2 && queue[i].err == LoadError::None ? 1 : -1;
        queue[i].state = 0;
        return r;
    }
    LoadError queuedError(uint32_t i) const override { return i < queue_count ? queue[i].err : LoadError::BadReference; }
    bool resume(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check_crc, uint32_t offset) override {
        // the stopped job, same buffer: other jobs may have run since
        CHECK(offset == stopped.done && d == stopped.dst && c == stopped.cell && l == stopped.lod);
        ++resumes;
        return start(s, c, l, d, check_crc, offset);
    }
    bool start(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check_crc, uint32_t offset) {
        if (!closed()) return false;
        batch = false;
        queue_count = 0;
        scene = s; cell = c; lod = l; dst = d; check = check_crc; done = offset; stop = false;
        size = s->cells[c].blob_size[l];
        err = LoadError::None;
        state = 1;
        return true;
    }
    void requestStop() override { stop = state == 1; }
    uint32_t stoppedAt() const override { return done; }
    int poll() override {
        if (state == 1) return 0;
        const int r = state == 3 ? 2 : state == 2 ? (err == LoadError::None ? 1 : -1) : -1;
        state = 0;
        return r;
    }
    bool busy() const {
        if (state == 1) return true;
        for (uint32_t i = 0; i < queue_count; ++i) if (queue[i].state == 1) return true;
        return false;
    }
    void wait() override { while (busy()) tick(); }
    LoadError error() const override { return err; }
    bool owns(const void* p) const {  // busy, or finished and not yet polled
        if (state != 0 && p == dst) return true;
        for (uint32_t i = 0; i < queue_count; ++i) if (queue[i].state != 0 && p == queue[i].dst) return true;
        return false;
    }
    // Reads up to `*left` bytes of a job; true when the job has ended (checked).
    bool part(uint32_t c_index, int l, uint8_t* d, uint32_t* at, uint32_t n_size, LoadError* e, uint32_t* left) {
        const auto& c = scene->cells[c_index];
        const uint32_t n = std::min(*left, n_size - *at);
        *e = readAt(file, c.blob_offset[l] + *at, d + *at, n);
        *at += n;
        bytes += n;
        *left -= n;
        if (*e == LoadError::None && *at < n_size) return false;
        if (*e == LoadError::None && check && crc32(d, n_size) != c.blob_crc32[l]) *e = LoadError::CrcMismatch;
        if (*e == LoadError::None) *e = validateCellBlob(*scene, c_index, l, d, n_size, false);
        return true;
    }
    void tick() {
        uint32_t left = rate;
        if (state == 1) {
            if (stop && done < size) {
                state = 3;
                ++stops;
                stopped = {cell, done, lod, dst};
                return;
            }
            if (!part(cell, lod, dst, &done, size, &err, &left)) return;
            state = 2;
        }
        for (uint32_t i = 0; i < queue_count && left; ++i) {
            auto& q = queue[i];
            if (q.state != 1) continue;
            if (!part(q.cell, q.lod, q.dst, &q.done, q.size, &q.err, &left)) return;
            q.state = 2;
        }
    }
};
const ModelReader* active_reader = nullptr;

struct PoolBackend : SceneBackend {
    PoolBackend(uint32_t bytes, uint32_t defer) : pool(bytes, kBase), memory(bytes), defer_frames(defer) {}
    test::LinearPoolModel pool;
    std::vector<uint8_t> memory;
    struct Retired { uint32_t address, frame; };
    std::vector<Retired> retired;
    std::map<uint32_t, uint32_t> live_size;  // address -> bytes, for the retirement backlog
    uint64_t backlog = 0, backlog_max = 0;    // retired geometry not yet released by the GPU model
    std::map<uint64_t, uint32_t> last_wait;  // (cell, lod) -> update of its last wait or pressure
    uint32_t defer_frames = 2;               // a retired block is released after this many updates
    uint32_t frame = 0;
    bool trace = false;
    uint32_t allocations = 0, frees = 0, refusals = 0, skips = 0, pressure = 0, waits = 0;
    uint64_t allocated_bytes = 0;
    uint32_t pressure_cell = ~0u, pressure_size = 0;
    int pressure_lod = -1;
    uint32_t address(void* p) const { return kBase + uint32_t(static_cast<uint8_t*>(p) - memory.data()); }
    void* at(uint32_t a) { return memory.data() + (a - kBase); }
    void* allocGeometry(uint32_t n) override {
        const uint32_t a = pool.allocate(n, 16);
        if (!a) { ++refusals; return nullptr; }
        ++allocations;
        allocated_bytes += n;
        live_size[a] = n;
        return at(a);
    }
    void freeGeometry(void* p) override {
        CHECK(!active_reader || !active_reader->owns(p));  // never under an active read
        retired.push_back({address(p), frame});
        ++frees;
        backlog_max = std::max(backlog_max, backlog += live_size[address(p)]);
    }
    void released(uint32_t a) {
        CHECK(pool.release(a));
        backlog -= live_size[a];
        live_size.erase(a);
    }
    // End of update `frame`: blocks retired defer_frames - 1 updates ago are released.
    void finishFrame() {
        size_t kept = 0;
        for (const auto& r : retired) {
            if (r.frame + defer_frames <= frame + 1) released(r.address);
            else retired[kept++] = r;
        }
        retired.resize(kept);
    }
    void drain() { for (const auto& r : retired) released(r.address); retired.clear(); }
    uint32_t geometryCapacity() const override { return pool.largest(16); }
    bool geometryReleaseBlocks(void* const* blobs, uint32_t count, uint32_t* blocks) const override {
        if (!release_blocks) return false;
        for (uint32_t k = 0; k < count; ++k)
            blocks[k] = blobs[k] ? pool.releaseBlock(kBase + uint32_t(static_cast<uint8_t*>(blobs[k]) - memory.data())) : 0;
        return true;
    }
    bool geometryPendingRelease(uint32_t cell, int lod, uint32_t size) const override {
        if (retired.empty() || size <= pool.largest(16)) return false;
        const auto it = last_wait.find(uint64_t(cell) * 2 + uint32_t(lod));
        return it == last_wait.end() || it->second + 1 < frame;  // waits once per pressure episode
    }
    void geometryEvent(ResourceOp op, uint32_t cell, int lod, void*, uint32_t size) override {
        if (op == ResourceOp::CapacitySkipped) ++skips;
        if (op == ResourceOp::Deferred) ++waits;
        if (op == ResourceOp::CapacityPressure) {
            ++pressure;
            pressure_cell = cell; pressure_lod = lod; pressure_size = size;
        }
        if (op == ResourceOp::Deferred || op == ResourceOp::CapacityPressure)
            last_wait[uint64_t(cell) * 2 + uint32_t(lod)] = frame;
        if (trace && op != ResourceOp::Ready)
            std::printf("  frame %u op %d cell %u lod %d size %u largest %u free %u\n", frame, int(op), cell, lod, size,
                        pool.largest(16), pool.freeBytes());
    }
    // Texture import room (observation only, every acquire still succeeds): importing a world
    // texture into VRAM takes a transient linear block of its texel size (DS_LINEAR_OBSERVER runs:
    // C3D_TexInitWithParams, freed in the same phase). The first acquire of each texture counts
    // as its import, later ones as cache hits (the Asylum's world textures stay in VRAM). A short
    // import is one where the largest free block, after the cell's geometry, was smaller.
    const SceneData* scene_data = nullptr;
    std::vector<uint8_t> texture_imported, texture_required;
    uint32_t texture_imports = 0, texture_short = 0, texture_short_required = 0, texture_short_bytes = 0;
    void observeTextures(const SceneData& d) {
        scene_data = &d;
        texture_imported.assign(d.texture_count, 0);
        texture_required.assign(d.texture_count, 0);
        for (uint32_t i = 0; i < d.cell_count; ++i)
            if (d.cells[i].flags & dsf::kCellRequiredCoverage)
                for (uint32_t k = 0; k < d.cells[i].texref_count; ++k) texture_required[d.texrefs[d.cells[i].first_texref + k]] = 1;
    }
    bool acquireTexture(uint32_t index) override {
        if (!scene_data || index >= texture_imported.size() || texture_imported[index]) return true;
        texture_imported[index] = 1;
        ++texture_imports;
        const uint32_t need = scene_data->textures[index].gpu_bytes;
        if (pool.largest(16) < need) {
            ++texture_short;
            texture_short_required += texture_required[index];
            texture_short_bytes = std::max(texture_short_bytes, need);
        }
        return true;
    }
    void releaseTexture(uint32_t) override {}
    bool textureReady(uint32_t index) const override {
        return queue_reads && (!scene_data || index >= texture_imported.size() || texture_imported[index]);
    }
    bool holdTexture(uint32_t index) override { return textureReady(index); }  // textures stay imported here
};

struct Probe { uint32_t cell; int side; };
struct Scenario {
    uint32_t pool = kAsylumPool, defer = 2, frames = 900, settle = 300, trace_frames = 0;
    uint32_t external = 0, release_external_at = ~0u;  // a non-geometry block allocated first, freed later
    uint32_t hole = 0;                                  // fragment the pool: holes of this size between pins
    uint32_t unload_at = ~0u;                           // unloadAll + preload again at this update
    bool timeline = false;                              // print geometry/free/largest/allocated per update
};
struct Result {
    uint32_t cell = 0; int side = 0; uint32_t detail = 0;
    uint32_t steady_allocations = 0, steady_frees = 0, steady_refusals = 0, steady_pressure = 0, steady_skips = 0;
    uint32_t steady_waits = 0, residency_changes = 0, holes = 0, visible = 0, lod0_resident = 0;
    uint32_t final_free = 0, final_largest = 0, geometry = 0, pressure_cell = ~0u, pressure_size = 0;
    int pressure_lod = -1;
    uint64_t steady_bytes = 0;
    uint32_t texture_imports = 0, texture_short = 0, texture_short_required = 0;
    bool coverage = false, pressure_resident = false;
    // fragmentation: an update where total free covered the held request but the largest block did not
    bool total_sufficient_largest_short = false;
    std::vector<uint32_t> changes_at;  // updates (after settle) where resident geometry changed
};

Vec3 center(const dsf::Cell& c) {
    return Vec3((c.aabb_min[0] + c.aabb_max[0]) * .5f, (c.aabb_min[1] + c.aabb_max[1]) * .5f,
                (c.aabb_min[2] + c.aabb_max[2]) * .5f);
}
VisParams lookAt(const Scene& s, const Vec3& eye, const Vec3& target) {
    const Vec3 f = normalize(target - eye), r = normalize(cross(f, Vec3(0, 1, 0))), u = cross(r, f);
    VisParams vp;
    vp.eye = eye;
    vp.draw_distance = 80.0f;
    vp.lod1_distance = s.data().info->lod1_distance;
    vp.use_draw_groups = false;
    vp.frustum.buildBasis(eye, f, r, u, 55.0f * float(M_PI) / 180.0f, 400.0f / 240.0f, 0.3f, 80.0f);
    return vp;
}
// Eye 12 m from the cell centre on one of four sides, 1.6 m above its lower bound, looking at it.
VisParams probeView(const Scene& s, uint32_t cell, int side, Vec3* eye) {
    const auto& c = s.data().cells[cell];
    const Vec3 t = center(c);
    const float dx[4] = {12, -12, 0, 0}, dz[4] = {0, 0, 12, -12};
    *eye = Vec3(t.x + dx[side], c.aabb_min[1] + 1.6f, t.z + dz[side]);
    return lookAt(s, *eye, t);
}
// A probe eye 1.6 m above a cell's lower bound can lie far below the walkable floor (Burg: up to
// 114 m). The navmesh vertex nearest to it (horizontal distance, a quarter of the height difference
// to the cell centre as a tie-break), 1.6 m up, as the runtime's player eye.
Vec3 groundEye(const CollisionData& coll, const Scene& s, uint32_t cell, const Vec3& eye) {
    const auto& c = s.data().cells[cell];
    const float cy = 0.5f * (c.aabb_min[1] + c.aabb_max[1]);
    float best = 1e30f;
    Vec3 out = eye;
    for (uint32_t v = 0; v < coll.nav_vertex_count; ++v) {
        const float* p = coll.nav_vertices + v * 3;
        const float dx = p[0] - eye.x, dz = p[2] - eye.z, d = dx * dx + dz * dz + 0.25f * std::fabs(p[1] - cy);
        if (d < best) { best = d; out = Vec3(p[0], p[1] + 1.6f, p[2]); }
    }
    return out;
}
// The runtime stream configuration (runtime_preload.cpp) with the default app config.
StreamConfig runtimeConfig(const Scene& s, const VisParams* vp) {
    StreamConfig cfg;
    cfg.load_radius = load_radius;
    cfg.load_background = load_background;
    cfg.lod0_radius = s.data().info->lod1_distance + 16.0f;
    cfg.geometry_budget = geometry_budget;
    cfg.bytes_per_frame = 128u << 10;
    cfg.check_crc = false;
    cfg.visibility = vp;
    cfg.preempt_for_coverage = preempt;
    return cfg;
}
void preload(Scene& s, PoolBackend& b, const Vec3& eye, const StreamConfig& cfg, StreamStats* st) {
    StreamConfig pre = cfg;
    pre.lod0_radius = std::min(cfg.lod0_radius, 16.0f);
    s.preload(eye, pre, st);
    b.finishFrame();
}

Result run(const char* map, const Scenario& sc, Probe probe) {
    const std::string path = std::string(map) + "/scene.dsm";
    PoolBackend b(sc.pool, sc.defer);
    Result r;
    r.cell = probe.cell; r.side = probe.side;
    uint32_t external = 0;
    std::vector<uint32_t> pins;
    if (sc.external) CHECK((external = b.pool.allocate(sc.external, 16)) != 0);
    if (sc.hole) {  // holes of sc.hole bytes separated by 16-byte pins; the pins stay allocated
        std::vector<uint32_t> fill;
        for (;;) {
            const uint32_t f = b.pool.allocate(sc.hole, 16);
            if (!f) break;
            fill.push_back(f);
            const uint32_t pin = b.pool.allocate(16, 16);
            if (!pin) break;
            pins.push_back(pin);
        }
        for (uint32_t f : fill) CHECK(b.pool.release(f));
    }
    {
        Scene s;
        CHECK(s.open(path.c_str(), &b) == LoadError::None);
        b.observeTextures(s.data());
        r.detail = s.data().cells[probe.cell].blob_size[0];
        Vec3 eye;
        const VisParams vp = probeView(s, probe.cell, probe.side, &eye);
        const StreamConfig cfg = runtimeConfig(s, &vp);
        StreamStats st;
        preload(s, b, eye, cfg, &st);
        uint32_t last_bytes = s.geometryBytes(), a0 = 0, f0 = 0, r0 = 0, p0 = 0, k0 = 0, w0 = 0;
        uint64_t bytes0 = 0;
        for (uint32_t frame = 0; frame < sc.frames; ++frame) {
            b.frame = frame;
            if (frame == sc.settle) {
                a0 = b.allocations; f0 = b.frees; r0 = b.refusals; p0 = b.pressure; k0 = b.skips; w0 = b.waits;
                bytes0 = b.allocated_bytes;
            }
            if (frame == sc.release_external_at && external) { CHECK(b.pool.release(external)); external = 0; }
            if (frame == sc.unload_at) {
                s.unloadAll();
                b.drain();
                preload(s, b, eye, cfg, &st);
            }
            b.trace = frame >= sc.settle && frame < sc.settle + sc.trace_frames;
            st = StreamStats();
            s.updateStreaming(eye, cfg, &st);
            b.finishFrame();
            if (sc.timeline)
                std::printf("T %u %u %u %u %llu\n", frame, s.geometryBytes(), b.pool.freeBytes(), b.pool.largest(16),
                            (unsigned long long)b.allocated_bytes);
            if (frame >= sc.settle && s.geometryBytes() != last_bytes) {
                ++r.residency_changes;
                if (r.changes_at.size() < 64) r.changes_at.push_back(frame);
            }
            last_bytes = s.geometryBytes();
            if (sc.hole && b.pressure_cell != ~0u && !s.blobLoaded(b.pressure_cell, b.pressure_lod) &&
                b.pool.freeBytes() >= b.pressure_size && b.pool.largest(16) < b.pressure_size)
                r.total_sufficient_largest_short = true;
        }
        r.steady_allocations = b.allocations - a0; r.steady_frees = b.frees - f0; r.steady_refusals = b.refusals - r0;
        r.steady_pressure = b.pressure - p0; r.steady_skips = b.skips - k0; r.steady_waits = b.waits - w0;
        r.steady_bytes = b.allocated_bytes - bytes0;
        r.visible = st.visible_cells;
        r.holes = st.visible_cells - st.resident_visible_cells;
        for (uint32_t i = 0; i < s.data().cell_count; ++i) r.lod0_resident += s.blobLoaded(i, 0);
        r.coverage = s.requiredCoverageReady();
        r.geometry = s.geometryBytes();
        r.final_free = b.pool.freeBytes();
        r.final_largest = b.pool.largest(16);
        r.pressure_cell = b.pressure_cell; r.pressure_lod = b.pressure_lod; r.pressure_size = b.pressure_size;
        r.pressure_resident = b.pressure_cell != ~0u && s.blobLoaded(b.pressure_cell, b.pressure_lod);
        r.texture_imports = b.texture_imports; r.texture_short = b.texture_short;
        r.texture_short_required = b.texture_short_required;
    }
    b.drain();
    if (external) CHECK(b.pool.release(external));
    for (uint32_t pin : pins) CHECK(b.pool.release(pin));
    CHECK(b.pool.liveCount() == 0);  // Scene released every blob it allocated
    return r;
}
void print(const Result& r) {
    std::printf("{\"cell\":%u,\"side\":%d,\"detail_bytes\":%u,\"steady_allocations\":%u,\"steady_frees\":%u,"
                "\"steady_refusals\":%u,\"steady_pressure\":%u,\"steady_skips\":%u,\"steady_waits\":%u,"
                "\"steady_bytes\":%llu,\"residency_changes\":%u,\"visible\":%u,\"holes\":%u,\"lod0_resident\":%u,"
                "\"coverage\":%d,\"geometry\":%u,\"free\":%u,\"largest\":%u,\"pressure_cell\":%d,\"pressure_lod\":%d,"
                "\"pressure_size\":%u,\"pressure_resident\":%d,\"texture_imports\":%u,\"texture_short\":%u,"
                "\"texture_short_required\":%u}\n",
                r.cell, r.side, r.detail, r.steady_allocations, r.steady_frees, r.steady_refusals, r.steady_pressure,
                r.steady_skips, r.steady_waits, (unsigned long long)r.steady_bytes, r.residency_changes, r.visible,
                r.holes, r.lod0_resident, int(r.coverage), r.geometry, r.final_free, r.final_largest,
                int(r.pressure_cell), r.pressure_lod, r.pressure_size, int(r.pressure_resident), r.texture_imports,
                r.texture_short, r.texture_short_required);
    std::fflush(stdout);
}

// Updates with a visible cell without any resident LOD, by what the scene was doing at the end
// of the update: reading a blob of no visible cell (the hole waits behind an optional read),
// reading a visible cell's blob, or no read (memory: budget, largest block, GPU release).
struct WalkHoles {
    uint32_t updates = 0, runs = 0, longest = 0, optional_read = 0, visible_read = 0, waiting = 0;
    uint32_t longest_waiting = 0;  // longest run of consecutive hole updates without a read
    bool coverage = false;         // required coverage resident at the end
    // The same hole updates by StreamStats::read_role / the memory counters of the update:
    // the hole's own read (I/O), the slot busy with another blob, or no read and why.
    uint32_t own_read = 0, own_texture = 0, busy_coverage = 0, busy_detail = 0, busy_optional = 0;
    uint32_t wait_release = 0, wait_block = 0, wait_budget = 0, wait_other = 0;
    uint32_t longest_busy = 0;     // longest run of hole updates while the slot read another cell's detail/optional blob
    uint32_t longest_own = 0;      // longest run of hole updates while the hole's own blob was read
    uint32_t missing_max = 0;      // most visible cells without any LOD in one update
    uint64_t missing_sum = 0;      // visible cells without any LOD, summed over the updates
    uint64_t backlog_max = 0, read_bytes = 0;
    uint32_t preemptions = 0, parked_updates = 0;
    bool queue_cancelled = false;
    uint32_t ready_idle = 0;       // updates ending without a read although a hole could start (StreamStats::hole_ready_idle)
    // StreamStats::coverage_floor_bytes: the largest over the walk and over hole updates, the hole
    // updates whose floor alone exceeds the budget, and the most geometry held above the floor in
    // a hole update that waited for memory (budget or largest block)
    uint64_t floor_max = 0, floor_hole_max = 0, excess_wait_max = 0;
    uint32_t floor_over_budget = 0;
    // the last update of the longest run of hole updates without a read: its residency by role,
    // the pool and the retired blocks the GPU model still holds
    Scene::Residency worst{};
    uint32_t worst_frame = 0, worst_free = 0, worst_largest = 0, worst_missing = 0;
    uint64_t worst_floor = 0, worst_geometry = 0, worst_backlog = 0;
};

// A walk at 4.5 m/s (30 updates/s) between two probe eyes and back, looking along the route.
// Prints streamed bytes, residency changes and the share of detail inside the detail radius.
WalkHoles walk(const char* map, uint32_t pool, uint32_t from, uint32_t to, uint32_t trace_from = ~0u,
               uint32_t trace_to = 0, uint32_t defer = 2, bool quiet = false) {
    const std::string path = std::string(map) + "/scene.dsm";
    WalkHoles wh;
    PoolBackend b(pool, defer);
    ModelReader reader;
    if (async_reads) CHECK((reader.file = std::fopen(path.c_str(), "rb")) != nullptr);
    active_reader = async_reads ? &reader : nullptr;
    uint32_t pin = 0;
    {
        Scene s;
        CHECK(s.open(path.c_str(), &b, async_reads ? &reader : nullptr) == LoadError::None);
        b.observeTextures(s.data());
        Vec3 a, z;
        probeView(s, from, 0, &a);
        probeView(s, to, 1, &z);
        CollisionData coll{};
        CollisionWorld world;
        if (runtime_view) {
            CHECK(loadCollision((std::string(map) + "/collision.dsc").c_str(), &coll) == LoadError::None);
            CHECK(world.init(&coll) && coll.nav_vertex_count);
            a = groundEye(coll, s, from, a);
            z = groundEye(coll, s, to, z);
        }
        // runtime_view.cpp keeps the last part with display groups below the eye. Until one is
        // found the view is not culled by groups (the runtime culls everything with groups).
        int part = -1;
        auto viewGroups = [&](VisParams* v, const Vec3& eye) {
            if (!runtime_view) return;
            const int p = visuals::visualPartBelow(world, eye);
            if (p >= 0) part = p;
            v->use_draw_groups = part >= 0;
            if (part >= 0) std::memcpy(v->draw_groups, coll.parts[part].display_groups, sizeof(v->draw_groups));
        };
        const float length = std::sqrt(dot(z - a, z - a));
        const uint32_t legs = std::max(1u, uint32_t(length / 0.15f));
        VisParams vp = lookAt(s, a, z);
        viewGroups(&vp, a);
        StreamConfig cfg = runtimeConfig(s, &vp);
        StreamStats st;
        preload(s, b, a, cfg, &st);
        if (pin_bytes) CHECK((pin = b.pool.allocate(pin_bytes, 16)) != 0);
        uint32_t last_bytes = s.geometryBytes(), changes = 0, near_loaded = 0, near_total = 0, holes = 0;
        uint32_t run = 0, run_waiting = 0, run_busy = 0, run_own = 0;
        std::string hole_frames;  // update:missing cells, for updates with a visible cell without any LOD
        for (uint32_t frame = 0; frame < 300 + 2 * legs + 300; ++frame) {
            b.frame = frame;
            float t = 0;
            if (frame >= 300 && frame < 300 + legs) t = float(frame - 300) / float(legs);
            else if (frame >= 300 + legs && frame < 300 + 2 * legs) t = 1.0f - float(frame - 300 - legs) / float(legs);
            const Vec3 eye = a + (z - a) * t;
            const bool back = frame >= 300 + legs;
            b.trace = frame >= trace_from && frame < trace_to;
            vp = lookAt(s, eye, back ? a : z);
            viewGroups(&vp, eye);
            cfg.visibility = &vp;
            st = StreamStats();
            s.updateStreaming(eye, cfg, &st);
            if (cancel_queued && async_reads && !wh.queue_cancelled && reader.queue_count && !reader.closed()) {
                // Every buffer comes back through the reader before the scene frees it (freeGeometry checks it).
                s.unloadAll();
                CHECK(reader.closed() && s.geometryBytes() == 0);
                wh.queue_cancelled = true;
                ++queue_cancels;
            }
            b.finishFrame();
            if (async_reads) reader.tick();
            if (s.geometryBytes() != last_bytes) ++changes;
            last_bytes = s.geometryBytes();
            const uint32_t missing = st.visible_cells - st.resident_visible_cells;
            holes += missing != 0;
            wh.preemptions += st.preemptions;
            wh.parked_updates += st.read_parked;
            wh.ready_idle += st.hole_ready_idle;
            wh.floor_max = std::max(wh.floor_max, st.coverage_floor_bytes);
            if (missing) {
                wh.floor_hole_max = std::max(wh.floor_hole_max, st.coverage_floor_bytes);
                wh.floor_over_budget += st.coverage_floor_bytes > geometry_budget;
                if (!st.loading && (st.capacity_shortfalls || st.visible_budget_blocks || st.budget_skips) &&
                    st.geometry_bytes > st.coverage_floor_bytes)
                    wh.excess_wait_max = std::max<uint64_t>(wh.excess_wait_max, st.geometry_bytes - st.coverage_floor_bytes);
                if (!st.loading && run_waiting + 1 > wh.longest_waiting) {
                    s.residency(&wh.worst);
                    wh.worst_frame = frame; wh.worst_free = b.pool.freeBytes(); wh.worst_largest = b.pool.largest(16);
                    wh.worst_missing = missing; wh.worst_floor = st.coverage_floor_bytes;
                    wh.worst_geometry = st.geometry_bytes; wh.worst_backlog = b.backlog;
                }
                wh.runs += !run;
                wh.longest = std::max(wh.longest, ++run);
                wh.missing_max = std::max(wh.missing_max, missing);
                wh.missing_sum += missing;
                if (st.loading && !st.visible_read_pending) ++wh.optional_read;
                else if (st.loading) ++wh.visible_read;
                else ++wh.waiting;
                run_waiting = st.loading ? 0 : run_waiting + 1;
                wh.longest_waiting = std::max(wh.longest_waiting, run_waiting);
                const bool busy = st.read_role == kReadVisibleDetail || st.read_role == kReadOptional;
                run_busy = busy ? run_busy + 1 : 0;
                run_own = st.read_role == kReadMissingCell ? run_own + 1 : 0;
                wh.longest_busy = std::max(wh.longest_busy, run_busy);
                wh.longest_own = std::max(wh.longest_own, run_own);
                if (st.read_role == kReadMissingCell) ++(st.read_texture ? wh.own_texture : wh.own_read);
                else if (st.read_role == kReadCoverage) ++wh.busy_coverage;
                else if (st.read_role == kReadVisibleDetail) ++wh.busy_detail;
                else if (st.read_role == kReadOptional) ++wh.busy_optional;
                else if (st.release_waits) ++wh.wait_release;
                else if (st.capacity_shortfalls) ++wh.wait_block;
                else if (st.visible_budget_blocks || st.budget_skips) ++wh.wait_budget;
                else ++wh.wait_other;
            } else {
                run = run_waiting = run_busy = run_own = 0;
            }
            if (missing && hole_frames.size() < 600)
                hole_frames += (hole_frames.empty() ? "" : ",") + std::to_string(frame) + ":" + std::to_string(missing);
            if (frame % 15 == 0)  // detail share of the cells inside the detail radius
                for (uint32_t i = 0; i < s.data().cell_count; ++i) {
                    const auto& c = s.data().cells[i];
                    if (!c.blob_size[0]) continue;
                    const float dx = std::max({c.aabb_min[0] - eye.x, 0.0f, eye.x - c.aabb_max[0]});
                    const float dz = std::max({c.aabb_min[2] - eye.z, 0.0f, eye.z - c.aabb_max[2]});
                    if (dx * dx + dz * dz > cfg.lod0_radius * cfg.lod0_radius) continue;
                    ++near_total;
                    near_loaded += s.blobLoaded(i, 0);
                }
        }
        wh.updates = holes;
        wh.coverage = s.requiredCoverageReady();
        wh.backlog_max = b.backlog_max;
        wh.read_bytes = b.allocated_bytes;
        if (!quiet)
            std::printf("{\"from\":%u,\"to\":%u,\"defer\":%u,\"metres\":%.1f,\"updates\":%u,\"allocations\":%u,\"frees\":%u,"
                        "\"streamed_bytes\":%llu,\"residency_changes\":%u,\"near_detail_loaded\":%u,\"near_detail_total\":%u,"
                        "\"coverage_hole_updates\":%u,\"pressure\":%u,\"skips\":%u,\"coverage\":%d,"
                        "\"texture_imports\":%u,\"texture_short\":%u,\"texture_short_required\":%u,"
                        "\"texture_short_max_bytes\":%u,\"hole_runs\":%u,\"longest_hole_run\":%u,"
                        "\"hole_optional_read\":%u,\"hole_visible_read\":%u,\"hole_waiting\":%u,"
                        "\"longest_waiting_run\":%u,\"async\":%d,\"pin\":%u,\"own_read\":%u,\"own_texture\":%u,"
                        "\"busy_coverage\":%u,\"busy_detail\":%u,\"busy_optional\":%u,\"wait_release\":%u,"
                        "\"wait_block\":%u,\"wait_budget\":%u,\"wait_other\":%u,\"longest_busy_run\":%u,"
                        "\"longest_own_read_run\":%u,\"missing_max\":%u,\"backlog_max\":%llu,\"preempt\":%d,"
                        "\"preemptions\":%u,\"parked_updates\":%u,\"reader_stops\":%u,\"reader_resumes\":%u,"
                        "\"floor_max\":%llu,\"floor_hole_max\":%llu,\"floor_over_budget\":%u,\"excess_wait_max\":%llu,"
                        "\"hole_ready_idle\":%u,\"missing_cell_updates\":%llu,\"budget\":%u,\"queued_jobs\":%u,\"worst_wait\":{\"frame\":%u,\"missing\":%u,\"floor\":%llu,\"geometry\":%llu,"
                        "\"free\":%u,\"largest\":%u,\"backlog\":%llu,\"fixed\":%llu,\"visible_sole_coarse\":%llu,"
                        "\"visible_sole_detail\":%llu,\"sole_detail_over_coarse\":%llu,\"visible_pair_coarse\":%llu,"
                        "\"visible_pair_detail\":%llu,\"offview_recent\":%llu,\"offview_cold\":%llu,\"in_flight\":%llu},"
                        "\"holes_at\":\"%s\"}\n",
                        from, to, defer, length, 600 + 2 * legs, b.allocations, b.frees, (unsigned long long)b.allocated_bytes,
                        changes, near_loaded, near_total, holes, b.pressure, b.skips, int(s.requiredCoverageReady()),
                        b.texture_imports, b.texture_short, b.texture_short_required, b.texture_short_bytes,
                        wh.runs, wh.longest, wh.optional_read, wh.visible_read, wh.waiting, wh.longest_waiting,
                        int(async_reads), pin_bytes, wh.own_read, wh.own_texture, wh.busy_coverage, wh.busy_detail,
                        wh.busy_optional, wh.wait_release, wh.wait_block, wh.wait_budget, wh.wait_other,
                        wh.longest_busy, wh.longest_own, wh.missing_max, (unsigned long long)wh.backlog_max,
                        int(preempt), wh.preemptions, wh.parked_updates, reader.stops, reader.resumes,
                        (unsigned long long)wh.floor_max, (unsigned long long)wh.floor_hole_max, wh.floor_over_budget,
                        (unsigned long long)wh.excess_wait_max, wh.ready_idle,
                        (unsigned long long)wh.missing_sum, geometry_budget, reader.queued_jobs, wh.worst_frame, wh.worst_missing,
                        (unsigned long long)wh.worst_floor, (unsigned long long)wh.worst_geometry, wh.worst_free,
                        wh.worst_largest, (unsigned long long)wh.worst_backlog, (unsigned long long)wh.worst.fixed,
                        (unsigned long long)wh.worst.visible_sole_coarse, (unsigned long long)wh.worst.visible_sole_detail,
                        (unsigned long long)wh.worst.sole_detail_over_coarse, (unsigned long long)wh.worst.visible_pair_coarse,
                        (unsigned long long)wh.worst.visible_pair_detail, (unsigned long long)wh.worst.offview_recent,
                        (unsigned long long)wh.worst.offview_cold, (unsigned long long)wh.worst.in_flight, hole_frames.c_str());
        std::fflush(stdout);
        world.shutdown();
        freeCollision(&coll);
    }
    b.drain();
    if (pin) CHECK(b.pool.release(pin));
    if (reader.file) std::fclose(reader.file);
    active_reader = nullptr;
    CHECK(b.pool.liveCount() == 0);
    return wh;
}
}  // namespace

int main(int argc, char** argv) {
    CHECK(argc >= 2);
    const char* map = argv[1];
    bool explore = false, walks = false, walk_all = false, walk_check = false, timeline = false;
    uint32_t walk_trace[4] = {0, 0, 0, 0};
    int trace_cell = -1, trace_side = 0;
    Scenario base;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--explore")) explore = true;
        else if (!std::strcmp(argv[i], "--walk")) walks = true;
        else if (!std::strcmp(argv[i], "--walk-all")) walk_all = true;
        else if (!std::strcmp(argv[i], "--walk-check")) walk_check = true;
        else if (!std::strcmp(argv[i], "--report")) report_only = true;
        else if (!std::strcmp(argv[i], "--walk-trace") && i + 4 < argc)
            for (int k = 0; k < 4; ++k) walk_trace[k] = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--pool") && i + 1 < argc) base.pool = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--defer") && i + 1 < argc) base.defer = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--budget") && i + 1 < argc) geometry_budget = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--radius") && i + 1 < argc) load_radius = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--no-background")) load_background = false;
        else if (!std::strcmp(argv[i], "--stride") && i + 1 < argc) probe_stride = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--async")) async_reads = true;
        else if (!std::strcmp(argv[i], "--queue")) queue_reads = true;
        else if (!std::strcmp(argv[i], "--cancel-queued")) cancel_queued = true;
        else if (!std::strcmp(argv[i], "--no-preempt")) preempt = false;
        else if (!std::strcmp(argv[i], "--no-release-blocks")) release_blocks = false;
        else if (!std::strcmp(argv[i], "--runtime-view")) runtime_view = true;
        else if (!std::strcmp(argv[i], "--pin") && i + 1 < argc) pin_bytes = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--timeline") && i + 2 < argc) {
            timeline = true;
            trace_cell = std::atoi(argv[++i]);
            trace_side = std::atoi(argv[++i]);
        } else if (!std::strcmp(argv[i], "--trace") && i + 2 < argc) {
            trace_cell = std::atoi(argv[++i]);
            trace_side = std::atoi(argv[++i]);
        }
    }
    if (walk_trace[3]) {  // --walk-trace FROM TO FIRST_UPDATE END_UPDATE
        walk(map, base.pool, walk_trace[0], walk_trace[1], walk_trace[2], walk_trace[3], base.defer);
        return 0;
    }
    if (trace_cell >= 0 && timeline) {  // --timeline CELL SIDE: one line per update, 900 updates
        Scenario sc = base;
        sc.timeline = true;
        print(run(map, sc, {uint32_t(trace_cell), trace_side}));
        return 0;
    }
    if (trace_cell >= 0) {
        Scenario sc = base;
        sc.frames = 340; sc.trace_frames = 40;
        print(run(map, sc, {uint32_t(trace_cell), trace_side}));
        return 0;
    }
    // Every cell with a detail blob of at least 512 KiB, seen from four sides.
    std::vector<Probe> large;
    {
        PoolBackend b(1u << 20, 1);
        Scene s;
        CHECK(s.open((std::string(map) + "/scene.dsm").c_str(), &b) == LoadError::None);
        for (uint32_t i = 0; i < s.data().cell_count; ++i)
            if (probe_stride ? i % probe_stride == 0 : s.data().cells[i].blob_size[0] >= (512u << 10))
                for (int side = 0; side < (probe_stride ? 1 : 4); ++side) large.push_back({i, side});
    }
    if (explore) {
        for (const auto& p : large) print(run(map, base, p));
        return 0;
    }
    std::vector<uint32_t> large_cells;
    for (const auto& p : large)
        if (large_cells.empty() || large_cells.back() != p.cell) large_cells.push_back(p.cell);
    if (walk_all) {  // every pair of large-detail cells, both ways in one walk
        for (size_t i = 0; i < large_cells.size(); ++i)
            for (size_t j = i + 1; j < large_cells.size(); ++j)
                walk(map, base.pool, large_cells[i], large_cells[j], ~0u, 0, base.defer);
        return 0;
    }
    // A hole whose coarse blob can start never ends an update with the read slot idle: coverage
    // that waits for memory (budget, largest block, GPU release) lets other coverage start.
    // Synchronous slices and reader parts, GPU release after 1 and 2 updates.
    auto readyIdle = [&](const std::vector<std::array<uint32_t, 2>>& routes, bool print_routes) {
        uint32_t total = 0, worst = 0;
        const bool reads = async_reads;
        for (int mode = 0; mode < 2; ++mode) {
            async_reads = mode == 1;
            for (uint32_t defer = 1; defer <= 2; ++defer)
                for (const auto& w : routes) {
                    const WalkHoles h = walk(map, base.pool, w[0], w[1], ~0u, 0, defer, !print_routes);
                    total += h.ready_idle;
                    worst = std::max(worst, h.ready_idle);
                }
        }
        async_reads = reads;
        std::printf("holes ready behind an idle slot: %u updates over %zu routes x 4 (worst route %u)\n", total,
                    routes.size(), worst);
        return total;
    };
    if (walk_check) {  // --walk-check: every pair of large-detail cells
        std::vector<std::array<uint32_t, 2>> routes;
        for (size_t i = 0; i < large_cells.size(); ++i)
            for (size_t j = i + 1; j < large_cells.size(); ++j) routes.push_back({large_cells[i], large_cells[j]});
        CHECK(readyIdle(routes, false) == 0);
        std::puts("walk check: no hole that could start waits behind an idle read slot PASS");
        if (cancel_queued) std::printf("unloads with queued reads in flight: %u\n", queue_cancels);
        return 0;
    }
    if (walks) {
        // Routes between the large-detail cells of the Asylum probes (cells 1, 153, 161, 219).
        const uint32_t routes[][2] = {{153, 219}, {1, 161}, {153, 1}, {161, 219}};
        for (const auto& w : routes) walk(map, base.pool, w[0], w[1], ~0u, 0, base.defer);
        return 0;
    }

    // 1. Static views: no residency change after settling, coverage resident, no hole.
    uint32_t changing = 0, uncovered = 0;
    for (const auto& p : large) {
        const Result r = run(map, base, p);
        if (report_only || r.residency_changes || !r.coverage || r.holes) print(r);
        changing += r.residency_changes != 0;
        uncovered += !r.coverage || r.holes;
        EXPECT(r.residency_changes == 0 && r.steady_allocations == 0 && r.steady_refusals == 0);
        EXPECT(r.coverage && r.holes == 0);
    }
    std::printf("static views: %zu views, %u with residency changes after settling, %u with missing coverage\n",
                large.size(), changing, uncovered);

    // 2. A held request retries once per kCapacityBackoffUpdates (1800) updates of the same view,
    //    never per update: 3800 settled updates, two expiries.
    {
        Scenario sc = base;
        sc.frames = 300 + 3800;
        const Result r = run(map, sc, {153, 0});
        print(r);
        std::printf("expiry: residency changes at updates");
        for (uint32_t f : r.changes_at) std::printf(" %u", f);
        std::printf("\n");
        EXPECT(r.pressure_cell != ~0u && !r.pressure_resident && r.coverage && r.holes == 0);
        // Each expiry costs one bounded episode (two alternating victims here: about three
        // reloads), clustered after the expiry; nothing happens between the episodes.
        EXPECT(r.residency_changes <= 2 * 6 && r.steady_allocations <= 2 * 4);
        uint32_t episodes = 0, last = 0;
        for (uint32_t f : r.changes_at) {
            EXPECT(f >= 300 + 1400);  // nothing before the first expiry
            if (!episodes || f > last + 60) ++episodes;
            last = f;
        }
        EXPECT(episodes <= 2);
        std::printf("expiry: %u residency changes in %u settled updates, %u episodes\n", r.residency_changes,
                    sc.frames - sc.settle, episodes);
    }
    // 3. No stale latch: a non-geometry block larger than the held request is released after the
    //    hold is established; the request then loads and the view settles again.
    {
        const Result held = run(map, base, {153, 0});
        EXPECT(held.pressure_cell != ~0u && !held.pressure_resident);
        Scenario sc = base;
        sc.external = held.pressure_size + (64u << 10);
        sc.pool = base.pool + sc.external;
        sc.release_external_at = 600;
        sc.frames = 1200;
        sc.settle = 900;
        const Result r = run(map, sc, {153, 0});
        print(r);
        EXPECT(r.pressure_cell == held.pressure_cell && r.pressure_resident);
        EXPECT(r.residency_changes == 0 && r.coverage && r.holes == 0);
        std::printf("capacity growth: held cell %u lod %d (%u bytes) resident after the release: %d, "
                    "residency changes after: %u\n", r.pressure_cell, r.pressure_lod, r.pressure_size,
                    int(r.pressure_resident), r.residency_changes);
    }
    // 4. Total free is enough for the request but no single block is: a 22 MiB pool cut into
    //    896 KiB holes by 16-byte pins. The request stays held instead of cycling.
    {
        Scenario sc = base;
        sc.pool = 22u << 20;
        sc.hole = 896u << 10;
        sc.frames = 1200;
        const Result r = run(map, sc, {153, 0});
        print(r);
        EXPECT(r.total_sufficient_largest_short && r.pressure_cell != ~0u && !r.pressure_resident);
        EXPECT(r.residency_changes == 0 && r.steady_refusals == 0 && r.coverage && r.holes == 0);
        std::printf("fragmentation: request %u bytes, total free covered it while the largest block did not: %d, "
                    "residency changes after settling: %u\n", r.pressure_size, int(r.total_sufficient_largest_short),
                    r.residency_changes);
    }
    // 5. unloadAll (map teardown/transition) clears the backoff; streaming restarts and settles.
    {
        Scenario sc = base;
        sc.unload_at = 450;
        sc.frames = 1200;
        sc.settle = 750;
        const Result r = run(map, sc, {153, 0});
        print(r);
        EXPECT(r.residency_changes == 0 && r.coverage && r.holes == 0);
        std::printf("unloadAll: residency changes after the restart settled: %u\n", r.residency_changes);
    }
    // 6. Frees released at the end of the same update (no GPU delay) also settle.
    {
        Scenario sc = base;
        sc.defer = 1;
        for (const Probe p : {Probe{153, 0}, Probe{155, 2}, Probe{161, 2}}) {
            const Result r = run(map, sc, p);
            if (report_only) print(r);
            EXPECT(r.residency_changes == 0 && r.coverage && r.holes == 0);
        }
        std::puts("same-update release: checked");
    }
    // 7. Required coverage first: a newly visible coverage request above the largest block takes
    //    one victim at least as large as itself, so it waits for at most one pending release plus
    //    the GPU release of that victim, never for a run of smaller victims. 153 -> 162 is the
    //    route whose 20096-byte request (cell 12) waited 15 updates; the others had the longest
    //    such waits. Holes behind a blob read are not memory waits and are not bounded here.
    {
        const uint32_t routes[][2] = {{153, 162}, {156, 163}, {1, 219}, {153, 172}, {2, 172}};
        uint32_t worst[3] = {0, 0, 0};
        for (uint32_t defer = 1; defer <= 2; ++defer)
            for (const auto& w : routes) {
                const WalkHoles h = walk(map, base.pool, w[0], w[1], ~0u, 0, defer, !report_only);
                worst[defer] = std::max(worst[defer], h.longest_waiting);
                EXPECT(h.longest_waiting <= defer + 1 && h.coverage);
            }
        std::printf("coverage memory waits: longest %u updates (GPU release after 1 update), %u (after 2)\n",
                    worst[1], worst[2]);
    }
    // 8. Coverage is not queued behind a read that covers no hole: a visible cell without any LOD
    //    whose coarse blob fits now parks a visible-detail, radius or lookahead read at its next
    //    slice (reader: part) and the read resumes afterwards. On these routes the holes waited
    //    6-9 updates behind such reads (3 -> 216, 161 -> 216, 1 -> 4, 153 -> 162 at update 644).
    //    Synchronous slices yield in the same update; a reader stops after its current part, one
    //    update later. Holes during the hole's own read or a memory wait are not bounded here.
    {
        const uint32_t routes[][2] = {{153, 162}, {3, 216}, {161, 216}, {1, 4}};
        uint32_t busy[2] = {0, 0};  // longest run: synchronous, reader
        const bool reads = async_reads;
        for (int mode = 0; mode < 2; ++mode) {
            async_reads = mode == 1;
            for (uint32_t defer = 1; defer <= 2; ++defer)
                for (const auto& w : routes) {
                    const WalkHoles h = walk(map, base.pool, w[0], w[1], ~0u, 0, defer, !report_only);
                    busy[mode] = std::max(busy[mode], h.longest_busy);
                    EXPECT(h.longest_busy <= uint32_t(mode) && h.coverage);
                }
        }
        async_reads = reads;
        std::printf("coverage behind other reads: longest %u updates (synchronous slices), %u (reader parts)\n",
                    busy[0], busy[1]);
    }
    // 9. Coverage is not queued behind coverage that waits for memory (the routes of 7 and 8).
    EXPECT(readyIdle({{153, 162}, {156, 163}, {1, 219}, {153, 172}, {2, 172}, {3, 216}, {161, 216}, {1, 4}},
                     report_only) == 0);
    if (report_only) return 0;
    std::puts("streaming capacity: real-map static views settle under a first-fit linear heap with deferred "
              "frees; optional detail above the largest block is held after one futile attempt, retried after "
              "expiry, larger capacity or unloadAll; coverage stays resident; a coverage request waits for one "
              "release, not a run of victims, nor behind a read that covers no hole PASS");
    return 0;
}
