// Scene: two-tier cell streaming (full-detail blob near the camera, far-LOD blob within the draw
// distance) and visibility (original draw groups + frustum + distance + LOD selection).
// GPU work goes through SceneBackend so this file builds and is tested on the host.
#pragma once

#include <cstdint>
#include <cstdio>

#include "../assets/breakable_format.h"
#include "../assets/scene_file.h"
#include "../math3d.h"
#include "../renderer/resource_trace.h"
#include "cluster_table.h"

namespace ds {

// One texture file for the background reader. Everything it points to stays valid until
// SceneBackend::finishTextureRead.
struct TextureRead {
    const char* path = nullptr;      // tried first
    const char* fallback = nullptr;  // tried when `path` cannot be opened; may be null
    uint8_t* buffer = nullptr;
    uint32_t capacity = 0;
};

// Owner of GPU-visible memory and textures. The scene owns blob memory between allocGeometry and
// freeGeometry; textures are reference counted per cell (acquired when the first blob of a cell is
// loaded, released when its last blob is unloaded).
class SceneBackend {
public:
    virtual ~SceneBackend() = default;
    virtual void* allocGeometry(uint32_t size) = 0;     // 16-byte aligned, GPU readable
    // Optional physical readiness, before requesting a buffer. A backend may
    // wait for its already retired GPU owner; no allocation/eviction occurs.
    virtual bool geometryPendingRelease(uint32_t, int, uint32_t) const { return false; }
    // Complete physical observation only; UNKNOWN preserves the allocator path.
    virtual uint32_t geometryCapacity() const { return ~uint32_t(0); }
    // Optional, same observation: for each of `count` blobs from allocGeometry, the largest
    // request the free block holding its storage would take once released, nothing else
    // changing. False (nothing written): unknown.
    virtual bool geometryReleaseBlocks(void* const* blobs, uint32_t count, uint32_t* blocks) const {
        (void)blobs; (void)count; (void)blocks;
        return false;
    }
    virtual void freeGeometry(void* p) = 0;
    virtual void geometryWritten(void* p, uint32_t size) { (void)p; (void)size; }  // e.g. flush CPU cache
    // Optional bounded diagnostics; ownership and allocation decisions remain in Scene.
    virtual void geometryEvent(ResourceOp, uint32_t, int, void*, uint32_t) {}
    virtual bool acquireTexture(uint32_t index) = 0;    // false: load failed, fallback in use
    virtual void releaseTexture(uint32_t index) = 0;
    // Optional: after a false acquireTexture, the import was refused for memory and the backend
    // retries it while the texture is referenced. Not a failure, but not ready either.
    virtual bool texturePending(uint32_t index) const { (void)index; return false; }
    // Optional: acquireTexture(index) would not load anything now (resident, failed or pending).
    // False when unknown; the scene then reads no blob ahead of its own poll for such a cell.
    virtual bool textureReady(uint32_t index) const { (void)index; return false; }
    // Optional: one reference to a ready texture (textureReady) that loads nothing and evicts
    // nothing; releaseTexture drops it. The scene holds the textures of the reads it queues on the
    // reader this way, so that the commit after the read finds them resident. False: not ready, or
    // unsupported (the scene then queues no read).
    virtual bool holdTexture(uint32_t index) { (void)index; return false; }
    // Optional background texture reads (StreamConfig::background_textures). True: `read` describes
    // the file of a texture that is not resident. False: nothing to read, acquireTexture handles it.
    virtual bool beginTextureRead(uint32_t index, TextureRead* read) { (void)index; (void)read; return false; }
    // Called once after every true beginTextureRead. With ok == false the buffer is only discarded
    // and acquireTexture later loads the texture the normal way, reporting any real failure.
    virtual void finishTextureRead(uint32_t index, bool ok, uint32_t bytes, bool used_fallback) {
        (void)index; (void)ok; (void)bytes; (void)used_fallback;
    }
};

// Optional background reader. Ownership rule: between submit() and a poll() that returns non-zero,
// the destination buffer belongs to the reader's thread; the scene neither reads nor frees it.
// The reader reads the whole blob, then (in its thread) checks the CRC and the index ranges.
class BlobReader {
public:
    virtual ~BlobReader() = default;
    // Returns false if a job is still in flight.
    virtual bool submit(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc) = 0;
    // 0 = in flight, 1 = finished OK, -1 = failed (error()), 2 = stopped after requestStop().
    virtual int poll() = 0;
    // Blocks (yielding the CPU to the reader) until the current job has finished; poll() then reports it.
    virtual void wait() = 0;
    virtual LoadError error() const = 0;
    // Reads one whole file, with the same poll()/wait() protocol and buffer ownership as submit().
    // False: not supported, or a job is still in flight.
    virtual bool submitFile(const TextureRead& read) { (void)read; return false; }
    virtual uint32_t fileBytes() const { return 0; }          // valid after poll() reported the file job
    virtual bool fileUsedFallback() const { return false; }   // same
    // Optional preemption of a blob job between the parts it reads (the default reader runs every
    // job to the end, which the scene accepts). Caller: the scene's thread only.
    // requestStop(): while a submit()/resume() job is in flight. The job stops at its next part
    // boundary, or finishes if it sees the request too late. The buffer still belongs to the
    // reader until poll() reports the job: 2 = stopped, with stoppedAt() bytes of the blob in the
    // buffer (unchecked: no CRC or range check ran). submit(), resume() and submitFile() clear an
    // unanswered request; there is no other cancel, and wait() waits for a stop like for an end.
    virtual void requestStop() {}
    virtual uint32_t stoppedAt() const { return 0; }  // valid after poll() returned 2
    // Continues a stopped job of the same blob into the same buffer, whose first `offset` bytes are
    // the stopped job's; the scene did not touch them. Same protocol as submit(); on completion
    // the CRC and range checks cover the whole blob. False: unsupported, or a job is in flight.
    virtual bool resume(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc,
                        uint32_t offset) {
        (void)scene; (void)cell; (void)lod; (void)dst; (void)check_crc; (void)offset;
        return false;
    }
    // Optional queue behind a submit() job, so that one wait of the scene thread can serve several
    // small blobs: enqueue() adds job number queuedCount() (from 0) to the open batch, which the
    // reader starts without waiting for a poll(). A batch opens with submit() and stays open until
    // poll() and pollQueued() have reported all of its jobs; submit(), resume() and submitFile()
    // need it closed. Each queued buffer belongs to the reader until pollQueued(index) has reported
    // it (0 = in flight, 1 = finished OK, -1 = failed with queuedError(index)); queued jobs are
    // never stopped. wait() waits for every job of the batch. False: unsupported, the queue is
    // full, or no batch is open.
    virtual bool enqueue(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc) {
        (void)scene; (void)cell; (void)lod; (void)dst; (void)check_crc;
        return false;
    }
    virtual int pollQueued(uint32_t index) { (void)index; return -1; }
    virtual LoadError queuedError(uint32_t index) const { (void)index; return LoadError::BadReference; }
};

struct VisParams;
struct StreamConfig {
    float load_radius = 80.0f;          // far-LOD blobs: cells whose XZ bounds are closer than this
    float lod0_radius = 40.0f;          // full-detail blobs
    float unload_margin = 12.0f;        // hysteresis
    uint32_t bytes_per_frame = 128u << 10;  // synchronous mode: SD read budget per frame (blob read in slices)
    int max_async_starts = 4;               // async mode: blobs completed/started per frame (commit cost only)
    uint32_t geometry_budget = 20u << 20;
    bool check_crc = true;
    // Optional current view. Null preserves distance-only client behaviour.
    const VisParams* visibility = nullptr;
    // Optional bounded lookahead view; lower priority than every current-view request.
    const VisParams* prefetch_visibility = nullptr;
    // With a reader: fetch a new cell's texture files in the background and show the cell once they
    // are ready, so the frame never waits for the SD card. preload() always loads them directly.
    bool background_textures = false;
    // With background_textures: a texture file the reader has finished waits for
    // finishTextureImport(), which the frame loop calls where the frame waits for the GPU anyway
    // (before Renderer::beginFrame). The import copies into GPU memory and so first waits for the
    // GPU's previous frame; inside updateStreaming that wait would hold up all CPU work after it.
    // While a hole (a visible cell without any resident LOD) could start its coarse read now,
    // imports still run at once, so the commit and that read stay in the same update. An update that still finds an
    // import waiting (no such call since) imports it itself.
    bool defer_texture_imports = false;
    // A visible cell without any resident LOD, whose coarse blob fits now, may preempt the read of
    // a blob that covers no hole (visible detail, radius or lookahead): that read is parked with
    // its progress and memory and resumes when no such cell is left to start.
    bool preempt_for_coverage = true;
    // false: always-loaded cells that hold only far background (sky, distant scenery) stay on the SD
    // card, for a fog wall that replaces them with the clear colour (RenderSettings::fog_wall).
    bool load_background = true;
};

struct StreamStats {
    uint32_t loaded_blobs[2] = {0, 0};
    uint32_t geometry_bytes = 0;
    uint32_t loads_this_frame = 0;      // blobs completed this frame
    uint32_t unloads_this_frame = 0;
    uint32_t bytes_read = 0;            // this frame
    bool loading = false;               // a blob is partially read
    uint32_t failed_blobs = 0;
    uint32_t budget_skips = 0;
    uint32_t visible_cells = 0, resident_visible_cells = 0;
    uint64_t visible_coverage_bytes = 0;
    // visible_coverage_bytes plus the coarse blobs of required-coverage cells outside the view: the
    // least geometry the current view and the adjacency contract can be drawn from (diagnostic)
    uint64_t coverage_floor_bytes = 0;
    uint32_t visible_budget_blocks = 0;
    bool visible_read_pending = false;
    // Diagnostics for a visible cell without any resident LOD (no policy reads them):
    uint8_t read_role = 0;              // StreamReadRole of the blob in flight at the end of the update
    bool read_texture = false;          // the job in flight is a texture file of that blob's cell
    uint32_t release_waits = 0;         // requests deferred to a pending GPU release, this frame
    uint32_t capacity_shortfalls = 0;   // requests above the largest block or refused by the allocator, this frame
    uint32_t preemptions = 0;           // reads parked for a visible cell's coverage, this frame
    bool read_parked = false;           // a parked read waits at the end of the update
    // No read in flight at the end of the update although such a cell (of the first few) could
    // have started its coarse blob: within the budget and the largest block, no GPU release to wait for
    bool hole_ready_idle = false;
    float load_ms = 0;                  // time spent loading this frame
};

// What the single read slot is doing, relative to the current view (StreamStats::read_role).
enum StreamReadRole : uint8_t {
    kReadIdle = 0,
    kReadMissingCell,    // a visible cell that has no resident LOD: the hole's own read
    kReadCoverage,       // coarse coverage of another visible cell
    kReadVisibleDetail,  // full detail of a visible cell that already has coverage
    kReadOptional,       // radius, lookahead or always-loaded blob of a cell outside the view
};

struct VisParams {
    Frustum frustum;
    Vec3 eye;
    float draw_distance = 80.0f;
    float lod1_distance = 24.0f;
    bool use_draw_groups = true;
    uint32_t draw_groups[4] = {~0u, ~0u, ~0u, ~0u};
    uint32_t category_mask = 0xF;       // bit per dsf::ChunkCategory
    bool chunk_major = false;           // sort opaque draws by chunk first (fewer matrix uploads, more texture binds)
    bool front_to_back = false;         // optional opaque chunk depth order; transparency remains back-to-front
};

struct DrawItem {
    uint64_t key;                       // pass | material type | blend | material | chunk (sorted ascending)
    uint32_t chunk : 20;
    uint32_t first : 12;                // of a batch in runs (cluster_table.h): the first run drawn
    uint32_t batch : 20;
    uint32_t runs : 12;                 // and how many; 0 = the whole batch
};
static_assert(sizeof(DrawItem) == 16, "DrawItem size");

struct DrawList {
    uint32_t display_groups[4]{}; // the view that selected these items, for source contexts
    bool use_draw_groups=true;
    DrawItem* items = nullptr;
    uint32_t count = 0;
    uint32_t capacity = 0;
    uint32_t visible_chunks = 0;
    uint32_t lod1_chunks = 0;
    uint32_t culled_frustum = 0;
    uint32_t culled_groups = 0;
    uint32_t culled_distance = 0;
    uint32_t not_loaded = 0;
    uint32_t triangles = 0;
    uint32_t run_triangles = 0;          // triangles per run of DrawItem::first and runs
    uint32_t detail_fallback_chunks = 0; // requested LOD0, only LOD1 resident
    float nearest_detail_fallback = -1.0f;
    bool from_update = false;            // the streaming update had already picked the chunks in view: culled_* stay 0
};

class Scene {
public:
    Scene() = default;
    ~Scene() { close(); }
    Scene(const Scene&) = delete;  // owns the metadata buffer and blob tables
    Scene& operator=(const Scene&) = delete;

    LoadError open(const char* scene_path, SceneBackend* backend, BlobReader* reader = nullptr);
    void close();
    bool isOpen() const { return file_ != nullptr; }

    // Unloads blobs outside their radius, then continues/starts reading the nearest wanted blob,
    // reading at most cfg.bytes_per_frame from the SD card per call.
    void updateStreaming(const Vec3& eye, const StreamConfig& cfg, StreamStats* stats, uint64_t (*ticks)() = nullptr,
                         double ticks_per_ms = 1.0);
    // StreamConfig::defer_texture_imports: a finished texture read waits for finishTextureImport().
    bool textureImportReady() const { return pending_.import_ready; }
    // Imports that texture (SceneBackend::finishTextureRead, an indivisible GPU copy) and starts the
    // cell's next texture read, if any; its blob commits in a later update. Adds its time to
    // stats->load_ms. False: nothing was waiting.
    bool finishTextureImport(StreamStats* stats = nullptr, uint64_t (*ticks)() = nullptr, double ticks_per_ms = 1.0);
    // Same, without the per-frame read budget (initial load).
    void preload(const Vec3& eye, const StreamConfig& cfg, StreamStats* stats);
    void unloadAll();

    // Right after an update of the same view (StreamConfig::visibility) it takes over the chunks the update found in view.
    void buildDrawList(const VisParams& p, DrawList* out) const;
    // Reads clusters.dct (cluster_table.h) of the open scene: buildDrawList then leaves out the runs of triangles outside
    // the view. nullptr when loaded, else why whole batches stay. close() frees it.
    const char* loadClusters(const char* path);
    uint32_t clusterBytes() const { return cluster_bytes_; }
    // -1 active-map context; -2 excluded; >=0 independent adjacent context.
    int chunkContext(uint32_t chunk,const uint32_t groups[4],bool use_groups=true) const;
    // Takes a part of the map out of view and out of streaming, or puts it back: a map script swaps its map
    // pieces. The index is the PART row; unknown indices change nothing. open() shows every part.
    static constexpr uint32_t kMaxHideableParts = 2048;
    void setPartHidden(uint32_t part, bool hidden) {
        if (part >= data_.part_count || part >= kMaxHideableParts) return;
        const uint32_t bit = 1u << (part & 31);
        seen_valid_ = false;
        hidden_parts_[part >> 5] = hidden ? hidden_parts_[part >> 5] | bit : hidden_parts_[part >> 5] & ~bit;
    }
    bool partHidden(uint32_t part) const {
        return part < kMaxHideableParts && (hidden_parts_[part >> 5] >> (part & 31) & 1u);
    }
    bool requiredCoverageReady() const;
    uint32_t requiredCoverageBytes() const;
    // Diagnostic: resident and in-flight geometry by role, relative to the view of the last
    // streaming update (bytes). Fixed: always-loaded and required-coverage cells. A visible
    // cell's sole copy is its coverage; with both LODs resident, the detail blob is the one
    // coverage may reclaim. Off-view cells were last visible fewer (recent) or at least 30
    // (cold) view-driven updates ago.
    struct Residency {
        uint64_t fixed = 0, visible_sole_coarse = 0, visible_sole_detail = 0, visible_pair_coarse = 0,
                 visible_pair_detail = 0, offview_recent = 0, offview_cold = 0, in_flight = 0;
        uint64_t sole_detail_over_coarse = 0;  // visible sole detail blobs minus their coarse sizes
    };
    void residency(Residency* out) const;
    // Diagnostic: texture references of resident required-coverage cells whose import the backend
    // still has pending (drawn with the fallback until it imports).
    uint32_t requiredTexturesPending() const;

    // Breakable props baked into the cell blobs (breakable_file.h). `runs` is the table's run array,
    // `cell_first`/`run_order` its buildCellRunIndex for this scene's cell count, `hidden_bits` one bit
    // per breakable (bit i of byte i / 8), owned and set by the caller. All pointers are borrowed
    // until close(); `run_count` is the length of `runs`. All-nullptr turns masking off (true). Every run is
    // validated once (O(runs), no allocation): its batch lies in one of its cell's LOD batch ranges,
    // first_index and index_count are multiples of 3 and fit the batch and the blob, and the index
    // slices match; on any failure masking stays off and false is returned. Call after open(). A blob that
    // becomes resident afterwards (any path, LOD0 or LOD1) gets the runs of hidden breakables
    // hidden before it is stored; resident blobs are changed by hideBreakable.
    bool setBreakableMask(const dsf::BreakableRun* runs, uint32_t run_count, const uint32_t* cell_first,
                          const uint32_t* run_order, const uint8_t* hidden_bits);
    // Hides the runs [first_run, first_run + run_count) of the run table in the resident blobs (every
    // index of a run becomes the run's first index value: degenerate triangles) and flushes the
    // written bytes with SceneBackend::geometryWritten. The caller has set the hidden bit already.
    // Main thread only. Writes nothing when the range exceeds the run table. Returns the number of runs written; runs of non-resident blobs are skipped
    // (commitBlob masks them on arrival).
    uint32_t hideBreakable(uint32_t breakable, uint32_t first_run, uint32_t run_count);

    const SceneData& data() const { return data_; }
    const uint8_t* cellBlob(uint32_t cell, int lod) const { return blobs_ ? blobs_[cell * 2 + lod] : nullptr; }
    bool blobLoaded(uint32_t cell, int lod) const { return loaded_ && loaded_[cell * 2 + lod]; }
    LoadError lastBlobError() const { return last_blob_error_; }
    uint32_t geometryBytes() const { return geometry_bytes_; }

    static bool allocDrawList(DrawList* list, uint32_t capacity);
    static void freeDrawList(DrawList* list);

private:
    void addBatch(DrawList* out, uint64_t key, uint32_t chunk, uint32_t batch, ClusterView* view) const;
    // The batches of a chunk in view, from the LOD its distance and residency ask for. False: the list is full.
    bool addChunk(const VisParams& p, uint32_t chunk, float distance2, float lod2, DrawList* out) const;
    // chunkContext() != -2, without the call for what nearly every chunk is: no contexts, a part that is not hidden.
    bool chunkShown(uint32_t index, const uint32_t groups[4], bool use_groups) const {
        const auto& ch = data_.chunks[index];
        if (data_.chunk_contexts && data_.chunk_contexts[index]) return chunkContext(index, groups, use_groups) != -2;
        return !partHidden(ch.part) &&
               (!use_groups || ch.category == dsf::kCatBackground || ch.category == dsf::kCatMarker ||
                (ch.draw_groups[0] & groups[0]) | (ch.draw_groups[1] & groups[1]) |
                    (ch.draw_groups[2] & groups[2]) | (ch.draw_groups[3] & groups[3]));
    }
    bool beginLoad(uint32_t cell, int lod, const StreamConfig& cfg, StreamStats* stats,
                   uint32_t physical_capacity, bool* reclaim_required);
    uint32_t continueLoad(uint32_t budget, const StreamConfig& cfg, StreamStats* stats);  // returns bytes read
    void cancelLoad();
    void commitBlob(uint32_t cell, int lod, uint8_t* blob, StreamStats* stats);
    bool maskRun(uint8_t* blob, int lod, const dsf::BreakableRun& run);
    bool runBelongsToCell(const dsf::BreakableRun& run) const;
    void unloadBlob(uint32_t cell, int lod, StreamStats* stats);
    // Decisions compare these values with each other across passes. The console build uses
    // -ffast-math, so each is computed by one function that is never inlined: equal inputs
    // then give equal results wherever it is called.
    [[gnu::noinline]] float cellDistance(uint32_t cell, const Vec3& eye) const;    // XZ, to the cell bounds
    [[gnu::noinline]] float boundsDistance(uint32_t cell, const Vec3& eye) const;  // 3D, to the cell bounds
    // Admission key of a streamed blob from the cell's visibility bits and boundsDistance.
    [[gnu::noinline]] float admissionKey(int lod, uint8_t bits, float distance, const StreamConfig& cfg) const;
    float loadPriority(uint32_t cell, int lod, float distance, const StreamConfig& cfg) const {
        if(lod==1 && (data_.cells[cell].flags & dsf::kCellRequiredCoverage))return -7.0f;
        return (data_.cells[cell].flags & dsf::kCellAlwaysLoaded) ? -6.0f : admissionKey(lod, visible_[cell], distance, cfg);
    }
    bool lookaheadWanted(uint32_t cell, int lod, const StreamConfig& cfg) const {
        return cfg.prefetch_visibility && (visible_[cell] & (lod == 0 ? 8 : 4));
    }
    bool wanted(uint32_t cell, int lod, float dist, const StreamConfig& cfg, float margin) const;
    bool backgroundOnly(uint32_t cell) const;  // has chunks, all dsf::kCatBackground
    void indexBlocks();
    uint32_t blockOf(uint32_t cell) const;
    // `list`: also notes them, and the background's, for buildDrawList (seen_).
    [[gnu::noinline]] void markVisible(const VisParams& view, float far2, float detail2, uint8_t coarse, uint8_t detail,
                                       uint32_t first_chunk, uint32_t end_chunk, bool list);
#ifdef DS_SCENE_SELF_CHECK
    void selfCheckUpdate(const Vec3& eye, const StreamConfig& cfg);
    void selfCheckBlocked(uint32_t cell, int lod, float d, const Vec3& eye, const StreamConfig& cfg,
                          uint32_t physical_capacity);
    uint8_t* check_age_ = nullptr;      // the per-cell saturating age the stamps replace
    uint8_t* check_visible_ = nullptr;
#endif

    // What an update may retire for a better blob: at most one candidate per cell. Which one goes first matters only
    // when something is retired. Until then an update asks how much is worse than a priority, and the cells of a block
    // are equally far away: the bytes are summed per block and priority, and those few sums are ordered instead.
    struct ReclaimCandidate {
        uint32_t cell : 31, cold_cell : 1;
        float priority;
    };
    struct ReclaimGroup {
        float priority;
        uint32_t bytes, coverage_bytes; // for other detail, for missing coverage; once ordered, of all groups up to this
    };
    ReclaimCandidate* reclaim_ = nullptr; // one entry per cell, reused; no frame allocations
    ReclaimGroup* reclaim_groups_ = nullptr; // [0] is worse than anything and holds nothing; at most four per block
    uint32_t reclaim_count_ = 0, reclaim_group_count_ = 0;
    void addReclaimable(ReclaimGroup* g, uint32_t cell, bool cold) const {
        const bool detail = loaded_[cell * 2], coarse = loaded_[cell * 2 + 1];
        const uint32_t* size = data_.cells[cell].blob_size;
        if (cold) {
            g->coverage_bytes += (detail ? size[0] : 0) + (coarse ? size[1] : 0);
            if (detail && coarse) g->bytes += size[0];
        } else if (detail && coarse) {
            // Detail on screen is not reclaimed for other detail: with a tight cache,
            // near objects would keep swapping between their two LODs.
            if (!(visible_[cell] & 2)) g->bytes += size[0];
            g->coverage_bytes += size[0];
        }
    }
    void orderReclaimGroups();            // by priority, with running sums
    void sortReclaim();                   // the candidates, worst first
    void regroupReclaim();                // the sums anew from the sorted candidates, by what is resident now
    const ReclaimGroup& reclaimWorse(float key) const; // the sums of all that is worse than `key`; needs the order

    // Optional detail above the largest free block may retire worse detail, one victim per
    // update, in case the freed blocks coalesce. When no worse detail is left and the request
    // still exceeds the largest block, the episode was futile so far: the victims would reload
    // and be retired again. Such a request keeps its coarse copy until the largest block
    // exceeds the best one seen in the episode or more worse detail is reclaimable than the
    // episode retired; a load, kCapacityBackoffUpdates updates or unloadAll end the episode.
    // A request without an episode of its own is held the same way by a futile episode of a
    // request at least as good, from the same eye position, whose best block was smaller than
    // this request: its victims are a subset of that episode's. Coverage is never held.
    struct CapacityBackoff {
        Vec3 eye;                     // eye of the episode's last reclaim
        float key = 0.0f;             // admission key of the episode's request
        uint32_t cell = ~0u;
        uint32_t capacity = 0;        // largest block seen in the episode
        uint32_t update = 0;          // stream_updates_ of the last reclaim or of exhaustion
        uint64_t retired = 0;         // bytes the episode retired
        int8_t lod = 0;
        bool futile = false;
    };
    static constexpr uint32_t kCapacityBackoffs = 8;
    static constexpr uint32_t kCapacityBackoffUpdates = 1800;
    static constexpr float kCapacityBackoffEye2 = 0.25f;  // squared metres
    CapacityBackoff capacity_backoff_[kCapacityBackoffs];
    uint32_t stream_updates_ = 0;
    CapacityBackoff* findCapacityBackoff(uint32_t cell, int lod);
    bool capacityHeld(uint32_t cell, int lod, float key, uint32_t size, uint32_t capacity, uint64_t reclaimable,
                      const Vec3& eye);
    void noteCapacityReclaim(uint32_t cell, int lod, float key, const Vec3& eye, uint32_t capacity, uint64_t retired);
    void dropCapacityBackoff(uint32_t cell, int lod);

    bool pollAsync(StreamStats* stats, bool hole_ready);  // true while a job is in flight; hole_ready: holeReady()
    bool readNextTexture();               // true: a texture file of the pending cell is being read
    bool parkable() const;                // the pending blob read may yield to a visible cell's coverage
    bool resumeParked(const StreamConfig& cfg);  // false: the parked read could not continue (freed)
    void dropParked();                    // frees a parked read nobody wants
    bool texturesReady(uint32_t cell) const;  // committing the cell would load no texture now
    bool holdTextures(uint32_t cell);     // holdTexture for each texture of the cell (all or none)
    void releaseTextures(uint32_t cell);  // drops the references of holdTextures
    bool queued(uint32_t cell) const;     // a queued coverage read of this cell is in flight
    // Queues coverage reads of other holes behind the pending coverage read, within `bytes`.
    void queueCoverage(const uint32_t* holes, int hole_count, uint32_t bytes, const Vec3& eye,
                       const StreamConfig& cfg);
    // Takes back finished queued reads in order and commits them. With `jobs`, each reported read
    // counts as one job of the update and none is taken once `*jobs` reaches `limit`: a finished
    // read then stays with the reader until a later update. True while a read is in flight or waits.
    bool pollQueued(StreamStats* stats, int* jobs = nullptr, int limit = 0);
    void cancelQueued();                  // waits for the queued reads, then frees them

    SceneData data_;
    SceneBackend* backend_ = nullptr;
    BlobReader* reader_ = nullptr;        // null: incremental synchronous reads on the calling thread
    FILE* file_ = nullptr;
    const dsf::BreakableRun* mask_runs_ = nullptr;  // borrowed, see setBreakableMask
    uint32_t mask_run_count_ = 0;
    const uint32_t* mask_cell_first_ = nullptr;
    const uint32_t* mask_run_order_ = nullptr;
    const uint8_t* mask_hidden_ = nullptr;
    uint8_t** blobs_ = nullptr;         // [cell * 2 + lod]; null for loaded empty blobs
    uint8_t* loaded_ = nullptr;         // [cell * 2 + lod]
    uint8_t* failed_ = nullptr;         // [cell * 2 + lod]
    uint8_t* cell_refs_ = nullptr;      // loaded blobs per cell (texture reference owner)
    uint8_t* visible_ = nullptr;        // current-view coarse/detail flags; one byte per cell
    uint32_t* last_visible_ = nullptr;  // visibility_tick_ of the last current/lookahead coarse visibility
    uint32_t visibility_tick_ = 255;    // view-driven updates so far; a never-seen cell is 255 updates old
    // Blocks: maximal runs of consecutive cells with identical bounds (an always-loaded cell is
    // its own block). Streaming radii and the first visibility reject are decided once per block,
    // so cells that are neither resident, nor in range, nor possibly visible are never visited.
    // Indexed by the first streaming update; scene bounds must not change after it.
    struct SweepEntry {                 // conservative whole-metre XZ bounds of one block
        int16_t min_x, max_x, min_z, max_z;
        uint16_t block;
    };
    uint32_t* block_first_ = nullptr;   // [block_count_ + 1] first cell of each block
    uint16_t* block_loaded_ = nullptr;  // [block * 2 + lod] resident blobs per block
    float* block_distance_ = nullptr;   // [block * 2] this update's cellDistance and boundsDistance; the latter -1 until used
    uint8_t* block_flags_ = nullptr;
    uint32_t* block_min_size_ = nullptr;  // [block * 2 + lod] smallest blob in the block
    uint32_t* block_sets_ = nullptr;    // kBlockSets rows of block_words_ words, one bit per block
    SweepEntry* sweep_ = nullptr;       // blocks outside the always-visited set, ascending min_x
    uint32_t block_count_ = 0, block_words_ = 0, sweep_count_ = 0;
    uint32_t max_detail_size_ = 0;      // largest LOD0 blob of the scene
    bool blocks_ready_ = false;
    bool chunks_regular_ = false;       // cell chunk ranges cover every chunk exactly once
    bool required_texture_failure_ = false;
    uint32_t hidden_parts_[kMaxHideableParts / 32] = {};
    // The chunks in the view of the last update, in the order of the cells, with their squared distances: the draw list of
    // the same view needs no second test of every resident chunk. Until a part is hidden or shown.
    struct SeenChunk { uint32_t chunk; float distance2; };
    static constexpr uint32_t kMaxSeen = 1536;
    SeenChunk* seen_ = nullptr;
    uint32_t seen_count_ = 0, seen_capacity_ = 0;
    bool seen_valid_ = false;
    VisParams seen_view_;
    void* cluster_data_ = nullptr;      // clusters.dct, read by clusters_
    uint32_t cluster_bytes_ = 0;
    ClusterTable clusters_;
    uint32_t failed_count_ = 0;         // set entries of failed_
    uint32_t geometry_bytes_ = 0;       // committed + in-flight blob memory
    uint32_t loaded_count_[2] = {0, 0};
    // In-flight load (owned by the scene until committed or cancelled; the GPU never sees it before commit).
    struct Pending {
        int cell = -1;
        int lod = 0;
        uint8_t* blob = nullptr;  // null: a LOD without a blob, reading its textures (beginLoad)
        uint32_t done = 0;
        uint32_t crc = 0;
        bool async = false;
        bool cancelled = false;   // async job no longer wanted: free when the reader returns it
        bool background_textures = false;
        uint32_t next_texref = 0; // of the cell's texture list
        int texture = -1;         // the reader's current job is this texture's file
        bool stop_requested = false;  // async: requestStop() sent for this job
        bool covered = false;     // parked: a hole's coverage read started meanwhile
        bool no_preempt = false;  // a preemption of this read started no coverage: not again
        bool textures_held = false;  // holdTextures(cell) while reads queued behind it can delay its poll
        // defer_texture_imports: texture's file is read and waits for its import (import_*: the
        // reader's report, import_update: the update that saw it); imported: the import ran and no
        // texture read follows, so the next poll commits without asking the reader.
        bool defer_imports = false;
        bool import_ready = false;
        bool import_fallback = false;
        bool imported = false;
        uint32_t import_bytes = 0;
        uint32_t import_update = 0;
    } pending_;
    // A blob read preempted at a part boundary for a visible cell's coverage (at most one). Owned by
    // the scene thread: no reader job refers to its buffer; geometry_bytes_ still counts it.
    Pending parked_;
    // Coverage reads queued on the reader behind an async coverage read (BlobReader::enqueue), so
    // that one wait of the scene thread reads several holes: coarse blobs of visible cells without
    // any LOD that fit the budget, the largest free block (observed before each allocation) and the
    // update's read bytes at once, with every texture ready and held (holdTextures) until the read
    // is committed or freed. Owned like pending_ until pollQueued() has taken them back, in queue
    // order; their commits share StreamConfig::max_async_starts with the pending read's.
    static constexpr uint32_t kQueuedReads = 3;
    struct Queued {
        int cell = -1;              // LOD 1 of this cell
        uint8_t* blob = nullptr;
        bool cancelled = false;     // no longer wanted: freed when the reader returns it
    } queued_[kQueuedReads];
    uint32_t queued_count_ = 0, queued_polled_ = 0;
    LoadError last_blob_error_ = LoadError::None;
};

}  // namespace ds
