#include "scene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#ifdef DS_SCENE_SELF_CHECK
#include <cstdio>
#include <vector>
#endif

namespace ds {

namespace {

enum : uint8_t {             // block_flags_
    kBlockAlways = 1,        // one always-loaded cell
    kBlockChunksEscape = 2,  // a chunk's bounds leave the cell bounds, so no block-level visibility reject
    kBlockChunkRun = 4,      // the cells' chunks are one contiguous ascending range
    kBlockBackground = 8,    // a background chunk: in view at any distance and angle
};
enum : uint32_t {            // rows of block_sets_
    kSetLoaded,              // a resident blob (kept up to date by commitBlob/unloadBlob)
    kSetFixed,               // visited by every update: always loaded, escaping chunks or no sweep entry
    kSetVisit,               // this update: resident, fixed, or bounds near the streaming eye or a view eye
    kSetWanted,              // this update: a cell may pass wanted() without the unload margin
    kSetVisible,             // this update: a cell has a visibility bit
    kBlockSets,
};
constexpr uint32_t kMaxBlockCells = 4096;  // block_loaded_ is 16-bit
constexpr uint32_t kBlockGroups = 4;       // different priorities of one block's reclaim candidates (admissionKey)
constexpr float kSweepLimit = 32000.0f;    // sweep bounds are 16-bit whole metres

inline bool testBit(const uint32_t* set, uint32_t i) { return set[i >> 5] >> (i & 31) & 1; }
inline void setBit(uint32_t* set, uint32_t i) { set[i >> 5] |= 1u << (i & 31); }
inline void clearBit(uint32_t* set, uint32_t i) { set[i >> 5] &= ~(1u << (i & 31)); }
// First set bit at or after `from`, or `count`.
inline uint32_t nextBit(const uint32_t* set, uint32_t from, uint32_t count) {
    for (uint32_t w = from >> 5, bits = from < count ? set[w] & (~0u << (from & 31)) : 0; from < count;) {
        if (bits) return w * 32 + uint32_t(__builtin_ctz(bits));
        from = ++w * 32;
        bits = from < count ? set[w] : 0;
    }
    return count;
}
// Block-level rejects only skip exact per-cell and per-chunk tests, so they must never be
// tighter than those tests. Float distance and plane sums are monotonic in the box, and
// these guards also cover -ffast-math evaluating the two instances differently.
constexpr float kRejectGuard = 1.00001f;
constexpr float kPlaneGuard = 0.05f;

inline float xzDistanceSq(const dsf::Cell& c, const Vec3& eye) {
    float dx = eye.x < c.aabb_min[0] ? c.aabb_min[0] - eye.x : (eye.x > c.aabb_max[0] ? eye.x - c.aabb_max[0] : 0);
    float dz = eye.z < c.aabb_min[2] ? c.aabb_min[2] - eye.z : (eye.z > c.aabb_max[2] ? eye.z - c.aabb_max[2] : 0);
    return dx * dx + dz * dz;
}

// Upper bound of every squared distance d2 with sqrt(d2) <= radius; -1 when nothing can pass.
inline float radiusRejectSq(float radius) { return radius >= 0 ? radius * radius * kRejectGuard + 1e-30f : -1.0f; }

// True only if every box inside [mn, mx] fails Frustum::intersectsAabb.
inline bool boxOutside(const Frustum& f, const float* mn, const float* mx) {
    for (int i = 0; i < 6; i++) {
        float x = f.p[i][0] >= 0 ? mx[0] : mn[0];
        float y = f.p[i][1] >= 0 ? mx[1] : mn[1];
        float z = f.p[i][2] >= 0 ? mx[2] : mn[2];
        if (f.p[i][0] * x + f.p[i][1] * y + f.p[i][2] * z + f.p[i][3] < -kPlaneGuard) return true;
    }
    return false;
}

inline bool drawItemLess(const DrawItem& a, const DrawItem& b) {
    if (a.key != b.key) return a.key < b.key;
    if (a.chunk != b.chunk) return a.chunk < b.chunk;
    return a.batch != b.batch ? a.batch < b.batch : a.first < b.first;
}

// Sorts by drawItemLess. In the chunk-major order a pass/blend bucket is already ordered once
// each chunk's batches are, so most of the list needs one linear scatter instead of a full
// sort. Needs items[n, 2n) as scratch; otherwise, and for short lists, it is a plain sort.
void sortDrawItems(DrawItem* items, uint32_t n, uint32_t capacity) {
    if (n < 64 || uint64_t(n) * 2 > capacity) {
        std::sort(items, items + n, drawItemLess);
        return;
    }
    for (uint32_t i = 0; i < n;) {  // batches of one chunk are adjacent
        uint32_t end = i + 1;
        while (end < n && items[end].chunk == items[i].chunk) ++end;
        if (end - i > 32) {
            std::sort(items + i, items + end, drawItemLess);
        } else {
            for (uint32_t k = i + 1; k < end; ++k) {
                const DrawItem item = items[k];
                uint32_t at = k;
                for (; at > i && drawItemLess(item, items[at - 1]); --at) items[at] = items[at - 1];
                items[at] = item;
            }
        }
        i = end;
    }
    uint32_t offset[256] = {0};  // buckets by the key's top byte: any key prefix keeps the order
    for (uint32_t i = 0; i < n; ++i) ++offset[items[i].key >> 56];
    for (uint32_t k = 0, at = 0; k < 256; ++k) {
        const uint32_t count = offset[k];
        offset[k] = at;
        at += count;
    }
    DrawItem* sorted = items + n;
    for (uint32_t i = 0; i < n; ++i) sorted[offset[items[i].key >> 56]++] = items[i];
    for (uint32_t k = 0, at = 0; k < 256; ++k) {  // offset[k] is now the end of bucket k
        DrawItem* first = sorted + at;
        DrawItem* last = sorted + offset[k];
        if (last - first > 1 && !std::is_sorted(first, last, drawItemLess)) std::sort(first, last, drawItemLess);
        at = offset[k];
    }
    std::memcpy(items, sorted, sizeof(DrawItem) * n);
}

}  // namespace

LoadError Scene::open(const char* scene_path, SceneBackend* backend, BlobReader* reader) {
    close();
    LoadError err = loadScene(scene_path, &data_);
    if (err != LoadError::None) return err;
    uint32_t n = data_.cell_count ? data_.cell_count : 1;
    file_ = fopen(scene_path, "rb");
    blobs_ = static_cast<uint8_t**>(calloc(n * 2, sizeof(uint8_t*)));
    loaded_ = static_cast<uint8_t*>(calloc(n * 2, 1));
    failed_ = static_cast<uint8_t*>(calloc(n * 2, 1));
    cell_refs_ = static_cast<uint8_t*>(calloc(n, 1));
    visible_ = static_cast<uint8_t*>(calloc(n, 1));
    last_visible_ = static_cast<uint32_t*>(calloc(n, sizeof(uint32_t)));
    reclaim_ = static_cast<ReclaimCandidate*>(calloc(n, sizeof(ReclaimCandidate)));
    seen_capacity_ = std::min(data_.chunk_count, kMaxSeen);
    seen_ = static_cast<SeenChunk*>(malloc(sizeof(SeenChunk) * (seen_capacity_ ? seen_capacity_ : 1)));
    // Sized for one block per cell; indexBlocks() returns the unused tail.
    reclaim_groups_ = static_cast<ReclaimGroup*>(calloc(n + 1, sizeof(ReclaimGroup)));
    block_first_ = static_cast<uint32_t*>(calloc(n + 1, sizeof(uint32_t)));
    block_loaded_ = static_cast<uint16_t*>(calloc(n * 2, sizeof(uint16_t)));
    block_distance_ = static_cast<float*>(calloc(n * 2, sizeof(float)));
    block_flags_ = static_cast<uint8_t*>(calloc(n, 1));
    block_min_size_ = static_cast<uint32_t*>(calloc(n * 2, sizeof(uint32_t)));
    block_sets_ = static_cast<uint32_t*>(calloc(size_t(kBlockSets) * ((n + 31) / 32), sizeof(uint32_t)));
    sweep_ = static_cast<SweepEntry*>(calloc(n, sizeof(SweepEntry)));
#ifdef DS_SCENE_SELF_CHECK
    check_age_ = static_cast<uint8_t*>(malloc(n));
    check_visible_ = static_cast<uint8_t*>(calloc(n, 1));
    if (check_age_) std::memset(check_age_, 255, n);
#endif
    if (!file_ || !blobs_ || !loaded_ || !failed_ || !cell_refs_ || !visible_ || !last_visible_ || !reclaim_ ||
        !reclaim_groups_ || !seen_ || !block_first_ || !block_loaded_ || !block_distance_ || !block_flags_ ||
        !block_min_size_ || !block_sets_ || !sweep_) {
        err = file_ ? LoadError::OutOfMemory : LoadError::FileNotFound;
        close();
        return err;
    }
    backend_ = backend;
    reader_ = reader;
    return LoadError::None;
}

void Scene::close() {
    unloadAll();
    if(backend_)backend_->geometryEvent(ResourceOp::ScopeClosed,~0u,-1,nullptr,0);
    if (file_) fclose(file_);
    file_ = nullptr;
    free(blobs_);
    free(loaded_);
    free(failed_);
    free(cell_refs_);
    free(visible_);
    free(last_visible_);
    free(reclaim_);
    free(reclaim_groups_);
    free(seen_);
    free(block_first_);
    free(block_loaded_);
    free(block_distance_);
    free(block_flags_);
    free(block_min_size_);
    free(block_sets_);
    free(sweep_);
#ifdef DS_SCENE_SELF_CHECK
    free(check_age_);
    free(check_visible_);
    check_age_ = check_visible_ = nullptr;
#endif
    reclaim_ = nullptr;
    reclaim_groups_ = nullptr;
    reclaim_count_ = reclaim_group_count_ = 0;
    seen_ = nullptr;
    seen_count_ = seen_capacity_ = 0;
    seen_valid_ = false;
    blobs_ = nullptr;
    mask_runs_ = nullptr;
    mask_cell_first_ = mask_run_order_ = nullptr;
    mask_hidden_ = nullptr;
    mask_run_count_ = 0;
    loaded_ = failed_ = cell_refs_ = nullptr;
    visible_ = nullptr;
    last_visible_ = nullptr;
    block_first_ = nullptr;
    block_loaded_ = nullptr;
    block_distance_ = nullptr;
    block_flags_ = nullptr;
    block_min_size_ = nullptr;
    block_sets_ = nullptr;
    sweep_ = nullptr;
    block_count_ = block_words_ = sweep_count_ = 0;
    max_detail_size_ = 0;
    blocks_ready_ = chunks_regular_ = false;
    visibility_tick_ = 255;
    failed_count_ = 0;
    required_texture_failure_ = false;
    memset(hidden_parts_, 0, sizeof(hidden_parts_));
    clusters_ = ClusterTable();
    free(cluster_data_);
    cluster_data_ = nullptr;
    cluster_bytes_ = 0;
    freeScene(&data_);
    backend_ = nullptr;
}

float Scene::cellDistance(uint32_t cell, const Vec3& eye) const {
    return std::sqrt(xzDistanceSq(data_.cells[cell], eye));
}

float Scene::boundsDistance(uint32_t cell, const Vec3& eye) const {
    const auto& c = data_.cells[cell];
    return std::sqrt(distanceToAabbSq(eye, c.aabb_min, c.aabb_max));
}

void Scene::indexBlocks() {
    blocks_ready_ = true;
    block_count_ = 0;
    max_detail_size_ = 0;
    uint32_t covered = 0;
    for (uint32_t i = 0; i < data_.cell_count;) {
        const auto& c = data_.cells[i];
        const bool always = c.flags & (dsf::kCellAlwaysLoaded|dsf::kCellRequiredCoverage);
        uint32_t end = i + 1;
        if (!always)
            while (end < data_.cell_count && end - i < kMaxBlockCells &&
                   !(data_.cells[end].flags & (dsf::kCellAlwaysLoaded|dsf::kCellRequiredCoverage)) &&
                   !std::memcmp(c.aabb_min, data_.cells[end].aabb_min, sizeof(c.aabb_min)) &&
                   !std::memcmp(c.aabb_max, data_.cells[end].aabb_max, sizeof(c.aabb_max))) ++end;
        uint8_t flags = (always ? kBlockAlways : 0) | kBlockChunkRun;
        uint16_t loaded[2] = {0, 0};
        uint32_t min_size[2] = {~0u, ~0u};
        for (uint32_t j = i; j < end; ++j) {
            const auto& cell = data_.cells[j];
            for (int lod = 0; lod < 2; ++lod) loaded[lod] = uint16_t(loaded[lod] + loaded_[j * 2 + lod]);
            covered += cell.chunk_count;
            for (int lod = 0; lod < 2; ++lod) min_size[lod] = std::min(min_size[lod], cell.blob_size[lod]);
            max_detail_size_ = std::max(max_detail_size_, cell.blob_size[0]);
            if (j > i && cell.first_chunk != data_.cells[j - 1].first_chunk + data_.cells[j - 1].chunk_count)
                flags &= uint8_t(~kBlockChunkRun);
            for (uint32_t k = cell.first_chunk; k < cell.first_chunk + cell.chunk_count; ++k) {
                const auto& ch = data_.chunks[k];
                if (ch.category == dsf::kCatBackground) flags |= kBlockBackground;
                for (int axis = 0; axis < 3; ++axis)
                    if (!(ch.aabb_min[axis] >= c.aabb_min[axis] && ch.aabb_max[axis] <= c.aabb_max[axis]))
                        flags |= kBlockChunksEscape;
            }
        }
        block_first_[block_count_] = i;
        block_loaded_[block_count_ * 2] = loaded[0];
        block_loaded_[block_count_ * 2 + 1] = loaded[1];
        block_flags_[block_count_] = flags;
        block_min_size_[block_count_ * 2] = min_size[0];
        block_min_size_[block_count_ * 2 + 1] = min_size[1];
        ++block_count_;
        i = end;
    }
    block_first_[block_count_] = data_.cell_count;
    // loadScene checks that a cell's chunks name that cell, so the ranges cannot overlap.
    chunks_regular_ = covered == data_.chunk_count;

    const uint32_t n = block_count_ ? block_count_ : 1;
    block_words_ = (n + 31) / 32;
    std::memset(block_sets_, 0, sizeof(uint32_t) * kBlockSets * block_words_);
    sweep_count_ = 0;
    for (uint32_t b = 0; b < block_count_; ++b) {
        if (block_loaded_[b * 2] || block_loaded_[b * 2 + 1]) setBit(block_sets_ + kSetLoaded * block_words_, b);
        const auto& c = data_.cells[block_first_[b]];
        const bool in_sweep = block_count_ <= 0x10000 &&
                              !(block_flags_[b] & (kBlockAlways | kBlockChunksEscape | kBlockBackground)) &&
                              c.aabb_min[0] >= -kSweepLimit && c.aabb_max[0] <= kSweepLimit &&
                              c.aabb_min[2] >= -kSweepLimit && c.aabb_max[2] <= kSweepLimit;
        if (!in_sweep) {
            setBit(block_sets_ + kSetFixed * block_words_, b);
            continue;
        }
        sweep_[sweep_count_++] = {int16_t(std::floor(c.aabb_min[0])), int16_t(std::ceil(c.aabb_max[0])),
                                  int16_t(std::floor(c.aabb_min[2])), int16_t(std::ceil(c.aabb_max[2])), uint16_t(b)};
    }
    std::sort(sweep_, sweep_ + sweep_count_, [](const SweepEntry& a, const SweepEntry& b) {
        return a.min_x != b.min_x ? a.min_x < b.min_x : a.block < b.block;
    });
    // open() sized these for one block per cell.
    if (void* p = realloc(block_first_, sizeof(uint32_t) * (n + 1))) block_first_ = static_cast<uint32_t*>(p);
    if (void* p = realloc(block_loaded_, sizeof(uint16_t) * 2 * n)) block_loaded_ = static_cast<uint16_t*>(p);
    if (void* p = realloc(block_distance_, sizeof(float) * 2 * n)) block_distance_ = static_cast<float*>(p);
    const uint32_t groups = std::min(n * kBlockGroups, data_.cell_count) + 1;
    if (void* p = realloc(reclaim_groups_, sizeof(ReclaimGroup) * groups)) reclaim_groups_ = static_cast<ReclaimGroup*>(p);
    if (void* p = realloc(block_flags_, n)) block_flags_ = static_cast<uint8_t*>(p);
    if (void* p = realloc(block_min_size_, sizeof(uint32_t) * 2 * n)) block_min_size_ = static_cast<uint32_t*>(p);
    if (void* p = realloc(block_sets_, sizeof(uint32_t) * kBlockSets * block_words_)) block_sets_ = static_cast<uint32_t*>(p);
    if (void* p = realloc(sweep_, sizeof(SweepEntry) * (sweep_count_ ? sweep_count_ : 1))) sweep_ = static_cast<SweepEntry*>(p);
}

int Scene::chunkContext(uint32_t index,const uint32_t groups[4],bool use_groups) const {
    if(index>=data_.chunk_count)return -2;
    const auto& ch=data_.chunks[index];
    if(partHidden(ch.part))return -2;
    const uint32_t mask=data_.chunk_contexts?data_.chunk_contexts[index]:0;
    auto intersects=[](const uint32_t* a,const uint32_t* b){return (a[0]&b[0])|(a[1]&b[1])|(a[2]&b[2])|(a[3]&b[3]);};
    if(!mask)return !use_groups || ch.category==dsf::kCatBackground || ch.category==dsf::kCatMarker || intersects(ch.draw_groups,groups)?-1:-2;
    for(uint32_t i=0;i<data_.context_count;++i)if(mask&(1u<<i)) {
        const auto& c=data_.contexts[i];
        if((!use_groups || intersects(c.active_groups,groups)) && intersects(ch.draw_groups,c.source_groups))return int(i);
    }
    return -2;
}

bool Scene::requiredCoverageReady() const {
    if(required_texture_failure_)return false;
    for(uint32_t i=0;i<data_.cell_count;++i) {
        const auto& c=data_.cells[i];
        if(!(c.flags&dsf::kCellRequiredCoverage))continue;
        if(!loaded_[i*2+1])return false;
        for(uint32_t k=0;k<c.texref_count;++k)if(backend_->texturePending(data_.texrefs[c.first_texref+k]))return false;
    }
    return true;
}
uint32_t Scene::requiredCoverageBytes() const {
    uint32_t bytes=0;
    for(uint32_t i=0;i<data_.cell_count;++i)if(data_.cells[i].flags&dsf::kCellRequiredCoverage)bytes+=data_.cells[i].blob_size[1];
    return bytes;
}

uint32_t Scene::requiredTexturesPending() const {
    uint32_t n = 0;
    if (!loaded_ || !backend_) return 0;
    for (uint32_t i = 0; i < data_.cell_count; ++i) {
        const auto& c = data_.cells[i];
        if (!(c.flags & dsf::kCellRequiredCoverage) || !cell_refs_[i]) continue;
        for (uint32_t k = 0; k < c.texref_count; ++k) n += backend_->texturePending(data_.texrefs[c.first_texref + k]);
    }
    return n;
}

void Scene::residency(Residency* out) const {
    *out = Residency();
    if (!loaded_) return;
    for (uint32_t i = 0; i < data_.cell_count; ++i) {
        const auto& c = data_.cells[i];
        const bool l0 = loaded_[i * 2], l1 = loaded_[i * 2 + 1];
        if (!l0 && !l1) continue;
        const uint64_t b0 = l0 ? c.blob_size[0] : 0, b1 = l1 ? c.blob_size[1] : 0;
        if (c.flags & (dsf::kCellAlwaysLoaded | dsf::kCellRequiredCoverage)) out->fixed += b0 + b1;
        else if (visible_[i] & 1) {
            if (l0 && l1) { out->visible_pair_detail += b0; out->visible_pair_coarse += b1; }
            else if (l1) out->visible_sole_coarse += b1;
            else {
                out->visible_sole_detail += b0;
                if (c.blob_size[1] && c.blob_size[0] > c.blob_size[1]) out->sole_detail_over_coarse += c.blob_size[0] - c.blob_size[1];
            }
        } else if (uint32_t(visibility_tick_ - last_visible_[i]) < 30) out->offview_recent += b0 + b1;
        else out->offview_cold += b0 + b1;
    }
    if (pending_.cell >= 0) out->in_flight += data_.cells[pending_.cell].blob_size[pending_.lod];
    if (parked_.cell >= 0) out->in_flight += data_.cells[parked_.cell].blob_size[parked_.lod];
    for (uint32_t i = queued_polled_; i < queued_count_; ++i) out->in_flight += data_.cells[queued_[i].cell].blob_size[1];
}

uint32_t Scene::blockOf(uint32_t cell) const {
    return uint32_t(std::upper_bound(block_first_, block_first_ + block_count_, cell) - block_first_) - 1;
}

// Same visibility rules as buildDrawList for chunks [first_chunk, end_chunk). Draw filtering is
// unchanged; cold sole-copy retirement is restricted to missing current-view coverage.
void Scene::markVisible(const VisParams& view, float far2, float detail2, uint8_t coarse, uint8_t detail,
                        uint32_t first_chunk, uint32_t end_chunk, bool list) {
    for (uint32_t i = first_chunk; i < end_chunk; ++i) {
        const auto& ch = data_.chunks[i];
        const bool background = ch.category == dsf::kCatBackground;
        if ((background && !list) || !(view.category_mask & (1u << ch.category))) continue;
        if (!chunkShown(i, view.draw_groups, view.use_draw_groups)) continue;
        float d2 = 0.0f;
        if (!background) {
            d2 = distanceToAabbSq(view.eye, ch.aabb_min, ch.aabb_max);
            if (d2 > far2 || !view.frustum.intersectsAabb(ch.aabb_min, ch.aabb_max)) continue;
            visible_[ch.cell] |= coarse;
            if (d2 <= detail2 && ch.batch_count) visible_[ch.cell] |= detail;
        }
        if (list) {
            if (seen_count_ < seen_capacity_) seen_[seen_count_] = {i, d2};
            ++seen_count_;  // beyond the capacity: buildDrawList tests every resident chunk itself
        }
    }
}

const Scene::ReclaimGroup& Scene::reclaimWorse(float key) const {
    return *(std::lower_bound(reclaim_groups_ + 1, reclaim_groups_ + reclaim_group_count_, key,
                              [](const ReclaimGroup& g, float value) { return g.priority > value; }) - 1);
}

void Scene::orderReclaimGroups() {
    std::sort(reclaim_groups_ + 1, reclaim_groups_ + reclaim_group_count_,
              [](const ReclaimGroup& a, const ReclaimGroup& b) { return a.priority > b.priority; });
    for (uint32_t g = 2; g < reclaim_group_count_; ++g) {
        reclaim_groups_[g].bytes += reclaim_groups_[g - 1].bytes;
        reclaim_groups_[g].coverage_bytes += reclaim_groups_[g - 1].coverage_bytes;
    }
}

void Scene::sortReclaim() {
    std::sort(reclaim_, reclaim_ + reclaim_count_, [](const ReclaimCandidate& a, const ReclaimCandidate& b) {
        return a.priority != b.priority ? a.priority > b.priority : a.cell < b.cell;
    });
}

void Scene::regroupReclaim() {
    reclaim_group_count_ = 1;
    for (uint32_t r = 0; r < reclaim_count_; ++r) {
        const auto& victim = reclaim_[r];
        if (reclaim_group_count_ == 1 || reclaim_groups_[reclaim_group_count_ - 1].priority != victim.priority) {
            reclaim_groups_[reclaim_group_count_] = reclaim_groups_[reclaim_group_count_ - 1];
            reclaim_groups_[reclaim_group_count_++].priority = victim.priority;
        }
        addReclaimable(&reclaim_groups_[reclaim_group_count_ - 1], victim.cell, victim.cold_cell);
    }
}

float Scene::admissionKey(int lod, uint8_t bits, float distance, const StreamConfig& cfg) const {
    // The radii remain XZ based. Admission priority includes height (the caller's 3D distance
    // to the cell bounds), so an unrelated floor cannot permanently outrank the room the
    // camera is actually in.
    if (cfg.visibility || cfg.prefetch_visibility) {
        // Disjoint order ranges: always-loaded background, visible coarse
        // coverage, visible detail, future coverage/detail, coarse prefetch,
        // then off-screen detail. Distance orders
        // candidates within each range; the keys are not physical distances.
        if (lod == 1 && (bits & 1)) return -4.0f - 1.0f / (1.0f + distance);
        if (lod == 0 && (bits & 2)) return -3.0f - 1.0f / (1.0f + distance);
        if (lod == 1 && (bits & 4)) return -2.0f - 1.0f / (1.0f + distance);
        if (lod == 0 && (bits & 8)) return -1.0f - 1.0f / (1.0f + distance);
        if (lod == 1) return -1.0f / (1.0f + distance);
    }
    return distance + (lod == 0 ? 0.01f : 0.0f);
}

bool Scene::backgroundOnly(uint32_t cell) const {
    const auto& c = data_.cells[cell];
    for (uint32_t j = c.first_chunk; j < c.first_chunk + c.chunk_count; ++j)
        if (data_.chunks[j].category != dsf::kCatBackground) return false;
    return c.chunk_count != 0;
}

bool Scene::wanted(uint32_t cell, int lod, float dist, const StreamConfig& cfg, float margin) const {
    const auto& c = data_.cells[cell];
    if(lod==1 && (c.flags & dsf::kCellRequiredCoverage))return true;
    if (c.flags & dsf::kCellAlwaysLoaded) {
        if (!cfg.load_background && backgroundOnly(cell)) return false;
        // Background draw distance is zero in buildDrawList: a committed full blob
        // always wins over its coarse copy. Keep the fallback until that commit,
        // then release it through the normal deferred-free path. Mixed cells can
        // still select coarse geometry at distance and must retain both blobs.
        if (lod == 1 && loaded_[cell * 2] && c.blob_size[0] && c.chunk_count) {
            for (uint32_t j = c.first_chunk; j < c.first_chunk + c.chunk_count; ++j)
                if (data_.chunks[j].category != dsf::kCatBackground) return true;
            return false;
        }
        return true;
    }
    return lookaheadWanted(cell, lod, cfg) || dist <= (lod == 0 ? cfg.lod0_radius : cfg.load_radius) + margin;
}

bool Scene::beginLoad(uint32_t cell, int lod, const StreamConfig& cfg, StreamStats* stats,
                      uint32_t physical_capacity, bool* reclaim_required) {
    *reclaim_required = false;
    const auto& c = data_.cells[cell];
    uint32_t size = c.blob_size[lod];
    if (size == 0) {  // nothing to stream for this LOD; still counts as resident
        // Its textures are read in the background first, as after a blob's read: commitBlob's
        // acquire would read them synchronously. A pending read without a blob, whose imports wait
        // for the frame boundary like a blob's (defer_texture_imports).
        if (reader_ && cfg.background_textures) {
            pending_.cell = int(cell);
            pending_.lod = lod;
            pending_.background_textures = true;
            pending_.defer_imports = cfg.defer_texture_imports;
            if (readNextTexture()) return true;
            pending_ = Pending();
        }
        commitBlob(cell, lod, nullptr, stats);
        return true;
    }
    if (uint64_t(geometry_bytes_) + size > cfg.geometry_budget) {
        if (stats) stats->budget_skips++;
        return false;
    }
    if(backend_->geometryPendingRelease(cell,lod,size)) {
        if (stats) ++stats->release_waits;
        backend_->geometryEvent(ResourceOp::Deferred,cell,lod,nullptr,size);
        return false; // retain current detail and retry after the natural GPU release boundary
    }
    // Capacity constrains every allocation, including radius-only coarse
    // prefetch. Restricting it to promotions/current-view coverage repeatedly
    // sent the same impossible coarse request to the SDK and blocked the queue.
    if(size>physical_capacity) {
        if (stats) ++stats->capacity_shortfalls;
        backend_->geometryEvent(ResourceOp::CapacityPressure,cell,lod,nullptr,size);
        *reclaim_required=true; // same guarded victim policy, before a known-impossible SDK call
        return false;
    }
    backend_->geometryEvent(ResourceOp::Request,cell,lod,nullptr,size);
    uint8_t* blob = static_cast<uint8_t*>(backend_->allocGeometry(size));
    backend_->geometryEvent(blob ? ResourceOp::Allocated : ResourceOp::Failed,cell,lod,blob,size);
    if (!blob) {
        // Linear RAM may still hold deferred GPU frees. This is not a malformed asset:
        // leave it eligible for the next frame (beginLoad failure ends this update).
        if (stats) ++stats->capacity_shortfalls;
        last_blob_error_ = LoadError::OutOfMemory;
        *reclaim_required = true;
        return false;
    }
    geometry_bytes_ += size;
    dropCapacityBackoff(cell, lod);
    pending_.cell = int(cell);
    pending_.lod = lod;
    pending_.blob = blob;
    pending_.done = 0;
    pending_.crc = 0;
    pending_.async = false;
    pending_.cancelled = false;
    pending_.background_textures = cfg.background_textures;
    pending_.defer_imports = cfg.defer_texture_imports;
    if (reader_) {
        pending_.async = reader_->submit(&data_, cell, lod, blob, cfg.check_crc);
        if (!pending_.async) {  // reader busy (should not happen: one job at a time)
            cancelLoad();
            return false;
        }
    }
    return true;
}

bool Scene::pollAsync(StreamStats* stats, bool hole_ready) {
    if (pending_.cell < 0 || !pending_.async) return false;
    // A deferred import waits for finishTextureImport() during the update that saw its read finish;
    // a later update imports it below, so the read progresses without that call.
    if (pending_.import_ready && pending_.import_update == stream_updates_) return true;
    const int r = pending_.import_ready || pending_.imported ? 1 : reader_->poll();
    if (r == 0) return true;
    if (r == 2) {  // stopped at a part boundary (requestStop): the buffer is the scene's again
        pending_.async = false;
        pending_.stop_requested = false;
        if (pending_.cancelled) {
            cancelLoad();
            return false;
        }
        pending_.done = reader_->stoppedAt();
        parked_ = pending_;
        pending_ = Pending();
        if (stats) ++stats->preemptions;
        return false;
    }
    uint32_t cell = uint32_t(pending_.cell);
    int lod = pending_.lod;
    uint32_t size = data_.cells[cell].blob_size[lod];
    uint8_t* blob = pending_.blob;
    if (pending_.imported) {  // finishTextureImport() imported the cell's last texture
        pending_.imported = false;
        pending_.async = false;
        if (pending_.cancelled) {
            cancelLoad();
            return false;
        }
    } else if (pending_.texture >= 0) {
        // Only a preparation for this blob: after a failed read, commitBlob's acquire loads it.
        const uint32_t texture = uint32_t(pending_.texture);
        const bool ok = r > 0 && !pending_.cancelled;
        // While a hole's coverage could start (holeReady) the import runs now, as without deferral:
        // the commit and the next read, that hole's, stay in this update.
        if (ok && pending_.defer_imports && !pending_.import_ready && !hole_ready) {
            pending_.import_ready = true;
            pending_.import_bytes = reader_->fileBytes();
            pending_.import_fallback = reader_->fileUsedFallback();
            pending_.import_update = stream_updates_;
            return true;
        }
        const uint32_t bytes = pending_.import_ready ? pending_.import_bytes : ok ? reader_->fileBytes() : 0;
        const bool fallback = pending_.import_ready ? pending_.import_fallback : ok && reader_->fileUsedFallback();
        pending_.import_ready = false;
        pending_.texture = -1;
        pending_.async = false;
        backend_->finishTextureRead(texture, ok, ok ? bytes : 0, ok && fallback);
        if (pending_.cancelled) {
            cancelLoad();
            return false;
        }
    } else {
        if (pending_.cancelled || r < 0) {
            if (r < 0 && !pending_.cancelled) {
                failed_count_ += !failed_[cell * 2 + lod];
                failed_[cell * 2 + lod] = 1;
                last_blob_error_ = reader_->error();
            }
            pending_.async = false;
            cancelLoad();
            return false;
        }
        pending_.async = false;
        backend_->geometryWritten(blob, size);
    }
    if (readNextTexture()) return true;
    geometry_bytes_ -= size;  // commitBlob re-adds it
    const bool held = pending_.textures_held;
    pending_ = Pending();
    commitBlob(cell, lod, blob, stats);
    if (held) releaseTextures(cell);  // after the commit's own references
    return false;
}

bool Scene::finishTextureImport(StreamStats* stats, uint64_t (*ticks)(), double ticks_per_ms) {
    if (pending_.cell < 0 || !pending_.import_ready) return false;
    const uint64_t t0 = ticks ? ticks() : 0;
    const uint32_t texture = uint32_t(pending_.texture);
    const bool ok = !pending_.cancelled;
    pending_.import_ready = false;
    pending_.texture = -1;
    backend_->finishTextureRead(texture, ok, ok ? pending_.import_bytes : 0, ok && pending_.import_fallback);
    // The cell's next texture file is read while the frame waits; the next poll takes it as usual.
    if (pending_.cancelled || !readNextTexture()) pending_.imported = true;
    if (stats && ticks) stats->load_ms += float(double(ticks() - t0) / ticks_per_ms);
    return true;
}

bool Scene::readNextTexture() {
    // Textures are held per cell: a cell that already has a resident blob needs no new ones, and
    // no other blob of this cell can commit while this one is pending.
    if (!pending_.background_textures || cell_refs_[pending_.cell]) return false;
    const auto& c = data_.cells[pending_.cell];
    while (pending_.next_texref < c.texref_count) {
        const uint32_t texture = data_.texrefs[c.first_texref + pending_.next_texref++];
        TextureRead read;
        if (!backend_->beginTextureRead(texture, &read)) continue;
        if (reader_->submitFile(read)) {
            pending_.texture = int(texture);
            pending_.async = true;
            return true;
        }
        backend_->finishTextureRead(texture, false, 0, false);
    }
    return false;
}

uint32_t Scene::continueLoad(uint32_t budget, const StreamConfig& cfg, StreamStats* stats) {
    if (pending_.cell < 0) return 0;
    uint32_t cell = uint32_t(pending_.cell);
    int lod = pending_.lod;
    const auto& c = data_.cells[cell];
    uint32_t size = c.blob_size[lod];
    uint32_t n = size - pending_.done;
    if (n > budget) n = budget;
    LoadError err = readAt(file_, c.blob_offset[lod] + pending_.done, pending_.blob + pending_.done, n);
    if (err == LoadError::None && cfg.check_crc) pending_.crc = crc32(pending_.blob + pending_.done, n, pending_.crc);
    pending_.done += n;
    if (err == LoadError::None && pending_.done == size) {
        if (cfg.check_crc && pending_.crc != c.blob_crc32[lod]) err = LoadError::CrcMismatch;
        else err = validateCellBlob(data_, cell, lod, pending_.blob, size, false);
        if (err == LoadError::None) {
            backend_->geometryWritten(pending_.blob, size);
            uint8_t* blob = pending_.blob;
            geometry_bytes_ -= size;  // commitBlob re-adds it
            const bool held = pending_.textures_held;  // a parked read resumed in slices
            pending_ = Pending();
            commitBlob(cell, lod, blob, stats);
            if (held) releaseTextures(cell);
            return n;
        }
    }
    if (err != LoadError::None) {
        failed_count_ += !failed_[cell * 2 + lod];
        failed_[cell * 2 + lod] = 1;
        last_blob_error_ = err;
        cancelLoad();
    }
    return n;
}

void Scene::cancelLoad() {
    if (pending_.cell < 0) return;
    if (pending_.async) {
        // The reader still owns the buffer: wait for it (bounded by one blob read), then take it back.
        // A deferred import's file is already read: the reader has no job.
        if (!pending_.import_ready && !pending_.imported) {
            reader_->wait();
            reader_->poll();
        }
        pending_.async = false;
        if (pending_.texture >= 0) {
            backend_->finishTextureRead(uint32_t(pending_.texture), false, 0, false);
            pending_.texture = -1;
        }
    }
    if (pending_.blob) {  // a LOD without a blob requested no geometry (beginLoad)
        backend_->geometryEvent(ResourceOp::Cancelled,uint32_t(pending_.cell),pending_.lod,
                                pending_.blob,data_.cells[pending_.cell].blob_size[pending_.lod]);
        backend_->geometryEvent(ResourceOp::Retire,uint32_t(pending_.cell),pending_.lod,pending_.blob,
                                data_.cells[pending_.cell].blob_size[pending_.lod]);
        backend_->freeGeometry(pending_.blob);
    }
    geometry_bytes_ -= data_.cells[pending_.cell].blob_size[pending_.lod];
    if (pending_.textures_held) releaseTextures(uint32_t(pending_.cell));
    pending_ = Pending();
}

bool Scene::parkable() const {
    if (pending_.cell < 0 || pending_.texture >= 0 || pending_.cancelled || pending_.no_preempt || queued_count_)
        return false;  // queued reads follow the pending one: the batch is not stopped
    const uint32_t c = uint32_t(pending_.cell);
    if (data_.cells[c].flags & (dsf::kCellAlwaysLoaded | dsf::kCellRequiredCoverage)) return false;
    // The first LOD of a visible cell is coverage itself.
    return !(visible_[c] & 1) || loaded_[c * 2] || loaded_[c * 2 + 1];
}

bool Scene::resumeParked(const StreamConfig& cfg) {
    if (parked_.cell < 0) return false;
    pending_ = parked_;
    pending_.no_preempt = !parked_.covered;  // bounded: a futile preemption is not repeated for this read
    pending_.covered = false;
    parked_ = Pending();
    if (!reader_) return true;  // the next slice continues at pending_.done with the running CRC
    pending_.async = reader_->resume(&data_, uint32_t(pending_.cell), pending_.lod, pending_.blob, cfg.check_crc,
                                     pending_.done);
    if (pending_.async) return true;
    cancelLoad();  // only a reader that stopped a job is asked to resume it: not expected
    return false;
}

void Scene::dropParked() {
    if (parked_.cell < 0) return;
    const uint32_t cell = uint32_t(parked_.cell), size = data_.cells[cell].blob_size[parked_.lod];
    backend_->geometryEvent(ResourceOp::Cancelled, cell, parked_.lod, parked_.blob, size);
    backend_->geometryEvent(ResourceOp::Retire, cell, parked_.lod, parked_.blob, size);
    backend_->freeGeometry(parked_.blob);
    geometry_bytes_ -= size;
    if (parked_.textures_held) releaseTextures(cell);
    parked_ = Pending();
}

bool Scene::texturesReady(uint32_t cell) const {
    if (cell_refs_[cell]) return true;  // a resident blob of the cell holds them
    const auto& c = data_.cells[cell];
    for (uint32_t k = 0; k < c.texref_count; ++k) {
        const uint32_t t = data_.texrefs[c.first_texref + k];
        // A refused import is retried while referenced: a hold would start that retry early.
        if (!backend_->textureReady(t) || backend_->texturePending(t)) return false;
    }
    return true;
}

bool Scene::holdTextures(uint32_t cell) {
    const auto& c = data_.cells[cell];
    for (uint32_t k = 0; k < c.texref_count; ++k)
        if (!backend_->holdTexture(data_.texrefs[c.first_texref + k])) {
            while (k--) backend_->releaseTexture(data_.texrefs[c.first_texref + k]);
            return false;
        }
    return true;
}

void Scene::releaseTextures(uint32_t cell) {
    const auto& c = data_.cells[cell];
    for (uint32_t k = 0; k < c.texref_count; ++k) backend_->releaseTexture(data_.texrefs[c.first_texref + k]);
}

bool Scene::queued(uint32_t cell) const {
    for (uint32_t i = queued_polled_; i < queued_count_; ++i)
        if (queued_[i].cell == int(cell)) return true;
    return false;
}

void Scene::queueCoverage(const uint32_t* holes, int hole_count, uint32_t bytes, const Vec3& eye,
                          const StreamConfig& cfg) {
    // The largest free block, observed after the pending read's allocation and again after each
    // queued one: the scan's observation predates them.
    uint32_t capacity = 0;
    bool observed = false;
    for (int k = 0; k < hole_count && queued_count_ < kQueuedReads; ++k) {
        // The holeReady() conditions, plus the update's read bytes and ready textures: no texture
        // read, eviction or GPU release has to come first.
        const uint32_t h = holes[k], size = data_.cells[h].blob_size[1];
        if (int(h) == pending_.cell || int(h) == parked_.cell || queued(h) || loaded_[h * 2] || loaded_[h * 2 + 1] ||
            failed_[h * 2 + 1] || !size || size > bytes ||
            uint64_t(geometry_bytes_) + size > cfg.geometry_budget || !wanted(h, 1, cellDistance(h, eye), cfg, 0.0f) ||
            backend_->geometryPendingRelease(h, 1, size) || !texturesReady(h))
            continue;
        if (!observed) {
            capacity = backend_->geometryCapacity();
            observed = true;
        }
        if (size > capacity) continue;
        // A texture evicted between this check and the commit could only be loaded synchronously:
        // the commit's references are taken now. The pending read's textures were ready when it
        // started (caller); its poll can no longer read them in the background while this batch
        // is open, so they are held as well.
        if (!pending_.textures_held) {
            if (!holdTextures(uint32_t(pending_.cell))) return;
            pending_.textures_held = true;
        }
        if (!holdTextures(h)) continue;
        backend_->geometryEvent(ResourceOp::Request, h, 1, nullptr, size);
        uint8_t* blob = static_cast<uint8_t*>(backend_->allocGeometry(size));
        backend_->geometryEvent(blob ? ResourceOp::Allocated : ResourceOp::Failed, h, 1, blob, size);
        if (!blob) {  // the next update's scan handles memory
            releaseTextures(h);
            return;
        }
        if (!reader_->enqueue(&data_, h, 1, blob, cfg.check_crc)) {
            backend_->geometryEvent(ResourceOp::Cancelled, h, 1, blob, size);
            backend_->geometryEvent(ResourceOp::Retire, h, 1, blob, size);
            backend_->freeGeometry(blob);
            releaseTextures(h);
            return;
        }
        geometry_bytes_ += size;
        dropCapacityBackoff(h, 1);
        queued_[queued_count_++] = Queued{int(h), blob, false};
        bytes -= size;
        observed = false;  // before the next allocation
    }
}

bool Scene::pollQueued(StreamStats* stats, int* jobs, int limit) {
    for (; queued_polled_ < queued_count_; ++queued_polled_) {
        if (jobs && *jobs >= limit) return true;  // finished reads wait with the reader: batch open
        Queued& q = queued_[queued_polled_];
        const int r = reader_->pollQueued(queued_polled_);
        if (r == 0) return true;
        if (jobs) ++*jobs;
        const uint32_t cell = uint32_t(q.cell), size = data_.cells[cell].blob_size[1];
        geometry_bytes_ -= size;  // commitBlob re-adds it
        if (q.cancelled || r < 0) {
            if (r < 0 && !q.cancelled) {
                failed_count_ += !failed_[cell * 2 + 1];
                failed_[cell * 2 + 1] = 1;
                last_blob_error_ = reader_->queuedError(queued_polled_);
            }
            backend_->geometryEvent(ResourceOp::Cancelled, cell, 1, q.blob, size);
            backend_->geometryEvent(ResourceOp::Retire, cell, 1, q.blob, size);
            backend_->freeGeometry(q.blob);
        } else {
            backend_->geometryWritten(q.blob, size);
            commitBlob(cell, 1, q.blob, stats);
        }
        releaseTextures(cell);  // the hold of queueCoverage, after the commit's own references
        q = Queued();
    }
    queued_count_ = queued_polled_ = 0;
    return false;
}

void Scene::cancelQueued() {
    if (!queued_count_) return;
    reader_->wait();  // bounded by the queued blobs, at most one update's read bytes
    for (uint32_t i = queued_polled_; i < queued_count_; ++i) queued_[i].cancelled = true;
    pollQueued(nullptr);
}

// Every index of the run becomes its first index value. Idempotent. False: the run does not fit
// the batch, the blob of this LOD or its cell (nothing written).
bool Scene::maskRun(uint8_t* blob, int lod, const dsf::BreakableRun& run) {
    if (run.cell >= data_.cell_count || run.batch >= data_.batch_count || !run.index_count) return false;
    const auto& b = data_.batches[run.batch];
    if (b.lod != lod) return false;
    if (uint64_t(run.first_index) + run.index_count > b.index_count) return false;
    if (uint64_t(b.index_offset) + uint64_t(run.first_index + run.index_count) * 2u >
        data_.cells[run.cell].blob_size[lod])
        return false;
    uint16_t* idx = reinterpret_cast<uint16_t*>(blob + b.index_offset) + run.first_index;
    const uint16_t v = idx[0];
    for (uint32_t i = 1; i < run.index_count; i++) idx[i] = v;
    backend_->geometryWritten(idx, uint32_t(run.index_count) * 2u);
    return true;
}

// The batch lies in a LOD0 or LOD1 batch range of the run's cell (a batch carries no cell of its own).
bool Scene::runBelongsToCell(const dsf::BreakableRun& run) const {
    const auto& c = data_.cells[run.cell];
    const int lod = data_.batches[run.batch].lod;
    for (uint32_t j = c.first_chunk; j < c.first_chunk + c.chunk_count; j++) {
        const auto& ch = data_.chunks[j];
        const uint32_t first = lod ? ch.lod1_first_batch : ch.first_batch;
        const uint32_t count = lod ? ch.lod1_batch_count : ch.batch_count;
        if (run.batch >= first && run.batch - first < count) return true;
    }
    return false;
}

bool Scene::setBreakableMask(const dsf::BreakableRun* runs, uint32_t run_count, const uint32_t* cell_first,
                             const uint32_t* run_order, const uint8_t* hidden_bits) {
    mask_runs_ = nullptr;  // off until everything checks out
    mask_cell_first_ = mask_run_order_ = nullptr;
    mask_hidden_ = nullptr;
    mask_run_count_ = 0;
    if (!runs && !cell_first && !run_order && !hidden_bits) return true;  // explicitly off
    if (!runs || !cell_first || !run_order || !hidden_bits || !file_) return false;
    for (uint32_t i = 0; i < run_count; i++) {
        const auto& r = runs[i];
        if (r.cell >= data_.cell_count || r.batch >= data_.batch_count || !r.index_count) return false;
        const auto& b = data_.batches[r.batch];
        if (b.lod > 1 || r.first_index % 3 || r.index_count % 3) return false;
        if (uint64_t(r.first_index) + r.index_count > b.index_count) return false;
        if (uint64_t(b.index_offset) + uint64_t(r.first_index + r.index_count) * 2u >
            data_.cells[r.cell].blob_size[b.lod])
            return false;
        if (!runBelongsToCell(r)) return false;
    }
    if (cell_first[0] != 0 || cell_first[data_.cell_count] != run_count) return false;
    for (uint32_t c = 0; c < data_.cell_count; c++) {
        if (cell_first[c] > cell_first[c + 1]) return false;
        for (uint32_t k = cell_first[c]; k < cell_first[c + 1]; k++)
            if (run_order[k] >= run_count || runs[run_order[k]].cell != c) return false;
    }
    mask_runs_ = runs;
    mask_run_count_ = run_count;
    mask_cell_first_ = cell_first;
    mask_run_order_ = run_order;
    mask_hidden_ = hidden_bits;
    return true;
}

uint32_t Scene::hideBreakable(uint32_t breakable, uint32_t first_run, uint32_t run_count) {
    (void)breakable;  // the caller's bit is already set; commitBlob reads it for later arrivals
    if (!mask_runs_ || !blobs_) return 0;
    if (first_run > mask_run_count_ || run_count > mask_run_count_ - first_run) return 0;
    uint32_t written = 0;
    for (uint32_t i = first_run; i < first_run + run_count; i++) {
        const auto& run = mask_runs_[i];  // validated by setBreakableMask
        const int lod = data_.batches[run.batch].lod;
        uint8_t* blob = blobs_[run.cell * 2 + lod];
        if (blob && maskRun(blob, lod, run)) written++;
    }
    return written;
}

void Scene::commitBlob(uint32_t cell, int lod, uint8_t* blob, StreamStats* stats) {
    const auto& c = data_.cells[cell];
    if (blob && mask_runs_) {  // before the blob is stored: no frame draws it unmasked
        for (uint32_t k = mask_cell_first_[cell]; k < mask_cell_first_[cell + 1]; k++) {
            const auto& run = mask_runs_[mask_run_order_[k]];
            if (data_.batches[run.batch].lod != lod) continue;
            if (mask_hidden_[run.breakable >> 3] & (1u << (run.breakable & 7))) maskRun(blob, lod, run);
        }
    }
    if (blob) {
        geometry_bytes_ += c.blob_size[lod];
        backend_->geometryEvent(ResourceOp::Ready,cell,lod,blob,c.blob_size[lod]);
    }
    if (cell_refs_[cell]++ == 0)
        for (uint32_t k = 0; k < c.texref_count; k++)
            if(!backend_->acquireTexture(data_.texrefs[c.first_texref + k]) && (c.flags&dsf::kCellRequiredCoverage) &&
               !backend_->texturePending(data_.texrefs[c.first_texref + k]))required_texture_failure_=true;
    blobs_[cell * 2 + lod] = blob;
    loaded_[cell * 2 + lod] = 1;
    loaded_count_[lod]++;
    if (blocks_ready_) {
        const uint32_t block = blockOf(cell);
        ++block_loaded_[block * 2 + uint32_t(lod)];
        setBit(block_sets_ + kSetLoaded * block_words_, block);
    }
    if (stats) stats->loads_this_frame++;
}

void Scene::unloadBlob(uint32_t cell, int lod, StreamStats* stats) {
    uint32_t i = cell * 2 + uint32_t(lod);
    if (!loaded_[i]) return;
    const auto& c = data_.cells[cell];
    if (blobs_[i]) {
        backend_->geometryEvent(ResourceOp::Retire,cell,lod,blobs_[i],c.blob_size[lod]);
        backend_->freeGeometry(blobs_[i]);
        geometry_bytes_ -= c.blob_size[lod];
    }
    blobs_[i] = nullptr;
    loaded_[i] = 0;
    loaded_count_[lod]--;
    if (blocks_ready_) {
        const uint32_t block = blockOf(cell);
        --block_loaded_[block * 2 + uint32_t(lod)];
        if (!block_loaded_[block * 2] && !block_loaded_[block * 2 + 1])
            clearBit(block_sets_ + kSetLoaded * block_words_, block);
    }
    if (--cell_refs_[cell] == 0)
        for (uint32_t k = 0; k < c.texref_count; k++) backend_->releaseTexture(data_.texrefs[c.first_texref + k]);
    if (stats) stats->unloads_this_frame++;
}

void Scene::unloadAll() {
    for (auto& e : capacity_backoff_) e = CapacityBackoff();
    if (!loaded_) return;
    cancelLoad();
    cancelQueued();
    dropParked();
    for (uint32_t i = 0; i < data_.cell_count; i++) {
        unloadBlob(i, 0, nullptr);
        unloadBlob(i, 1, nullptr);
    }
}

Scene::CapacityBackoff* Scene::findCapacityBackoff(uint32_t cell, int lod) {
    for (auto& e : capacity_backoff_)
        if (e.cell == cell && e.lod == lod) {
            if (stream_updates_ - e.update < kCapacityBackoffUpdates) return &e;
            e = CapacityBackoff();  // expired: the next attempt starts fresh
            return nullptr;
        }
    return nullptr;
}

void Scene::noteCapacityReclaim(uint32_t cell, int lod, float key, const Vec3& eye, uint32_t capacity,
                                uint64_t retired) {
    CapacityBackoff* e = findCapacityBackoff(cell, lod);
    if (!e) {  // a free entry, else the one updated longest ago
        e = &capacity_backoff_[0];
        for (auto& c : capacity_backoff_) {
            if (c.cell == ~0u) { e = &c; break; }
            if (stream_updates_ - c.update > stream_updates_ - e->update) e = &c;
        }
        *e = CapacityBackoff();
        e->cell = cell;
        e->lod = int8_t(lod);
    }
    // The episode accumulates: with GPU-deferred frees the victims reload while others are
    // still being released, so one pass rarely has every victim retired at the same time.
    e->futile = false;
    e->retired += retired;
    if (capacity > e->capacity) e->capacity = capacity;
    e->key = key;
    e->eye = eye;
    e->update = stream_updates_;
}

// Optional request larger than the largest free block, with `reclaimable` bytes of worse detail.
// Returns true while it keeps its coarse copy without retiring anything.
bool Scene::capacityHeld(uint32_t cell, int lod, float key, uint32_t size, uint32_t capacity,
                         uint64_t reclaimable, const Vec3& eye) {
    CapacityBackoff* own = findCapacityBackoff(cell, lod);
    if (!reclaimable) {  // nothing left to retire: the attempt so far was futile
        if (own) {
            if (!own->futile) own->update = stream_updates_;
            own->futile = true;
            if (capacity > own->capacity) own->capacity = capacity;
        }
        return true;
    }
    if (own) {
        // A block larger than any seen in the episode, or more worse detail than it retired: retry.
        if (own->futile && (capacity > own->capacity || reclaimable > own->retired)) own->futile = false;
        if (capacity > own->capacity) own->capacity = capacity;
        return own->futile;
    }
    for (const auto& e : capacity_backoff_) {
        if (!e.futile || stream_updates_ - e.update >= kCapacityBackoffUpdates) continue;
        const Vec3 moved = e.eye - eye;
        if (dot(moved, moved) < kCapacityBackoffEye2 && key >= e.key && size > e.capacity &&
            capacity <= e.capacity && reclaimable <= e.retired)
            return true;
    }
    return false;
}

void Scene::dropCapacityBackoff(uint32_t cell, int lod) {
    for (auto& e : capacity_backoff_)
        if (e.cell == cell && e.lod == lod) e = CapacityBackoff();
}

void Scene::updateStreaming(const Vec3& eye, const StreamConfig& cfg, StreamStats* stats, uint64_t (*ticks)(),
                            double ticks_per_ms) {
    uint64_t t0 = ticks ? ticks() : 0;
    ++stream_updates_;
    if (stats) {
        stats->loads_this_frame = stats->unloads_this_frame = stats->bytes_read = 0;
        stats->load_ms = 0;
        stats->visible_budget_blocks=0;
        stats->release_waits = stats->capacity_shortfalls = stats->preemptions = 0;
    }
    if (!blocks_ready_) indexBlocks();
    const bool view_driven = cfg.visibility || cfg.prefetch_visibility;
    seen_count_ = 0;
    seen_valid_ = false;
    struct ViewPass {
        const VisParams* view;
        float far2, detail2, reject2;
        uint8_t coarse, detail;
        bool at_eye;  // the 3D distance from this view is at least the streaming XZ distance
    } passes[2];
    int pass_count = 0;
    for (int k = 0; k < 2; ++k) {
        const VisParams* view = k ? cfg.prefetch_visibility : cfg.visibility;
        if (!view) continue;
        const float far2 = view->draw_distance * view->draw_distance;
        passes[pass_count++] = {view, far2, view->lod1_distance * view->lod1_distance, far2 * kRejectGuard,
                                uint8_t(k ? 4 : 1), uint8_t(k ? 8 : 2),
                                view->eye.x == eye.x && view->eye.y == eye.y && view->eye.z == eye.z};
    }
    if (view_driven) {
        std::memset(visible_, 0, data_.cell_count);
        ++visibility_tick_;
        if (!chunks_regular_)
            for (int k = 0; k < pass_count; ++k)
                markVisible(*passes[k].view, passes[k].far2, passes[k].detail2, passes[k].coarse, passes[k].detail,
                            0, data_.chunk_count, false);
    }
    const float near2 = std::max(radiusRejectSq(cfg.load_radius), radiusRejectSq(cfg.lod0_radius));
    uint32_t* const visit = block_sets_ + kSetVisit * block_words_;
    uint32_t* const wanted_set = block_sets_ + kSetWanted * block_words_;
    uint32_t* const visible_set = block_sets_ + kSetVisible * block_words_;
    std::memset(wanted_set, 0, sizeof(uint32_t) * block_words_);
    std::memset(visible_set, 0, sizeof(uint32_t) * block_words_);
    {
        // Blocks to visit: resident or fixed ones, and those whose bounds reach the square
        // around the streaming eye (radii) or a view eye (draw distance). A block outside all
        // of them fails the exact tests below, with a metre to spare for rounding.
        for (uint32_t w = 0; w < block_words_; ++w)
            visit[w] = block_sets_[kSetLoaded * block_words_ + w] | block_sets_[kSetFixed * block_words_ + w];
        struct Square { float x, z, half; } squares[3];
        int square_count = 0;
        auto addSquare = [&](float x, float z, float reject2) {
            if (reject2 < 0) return;
            const float half = std::sqrt(reject2);
            for (int k = 0; k < square_count; ++k)
                if (squares[k].x == x && squares[k].z == z) {
                    squares[k].half = std::max(squares[k].half, half);
                    return;
                }
            squares[square_count++] = {x, z, half};
        };
        addSquare(eye.x, eye.z, near2);
        for (int k = 0; k < pass_count; ++k) addSquare(passes[k].view->eye.x, passes[k].view->eye.z, passes[k].reject2);
        bool all = view_driven && !chunks_regular_;  // visibility bits may be anywhere
        for (int k = 0; k < square_count && !all; ++k) {
            const Square& q = squares[k];
            if (!(q.x - q.half >= -kSweepLimit && q.x + q.half <= kSweepLimit &&
                  q.z - q.half >= -kSweepLimit && q.z + q.half <= kSweepLimit)) {
                all = true;
                break;
            }
            const int lo_x = int(std::floor(q.x - q.half)) - 1, hi_x = int(std::ceil(q.x + q.half)) + 1;
            const int lo_z = int(std::floor(q.z - q.half)) - 1, hi_z = int(std::ceil(q.z + q.half)) + 1;
            for (uint32_t e = 0; e < sweep_count_ && sweep_[e].min_x <= hi_x; ++e) {
                const SweepEntry& r = sweep_[e];
                if (r.max_x >= lo_x && r.min_z <= hi_z && r.max_z >= lo_z) setBit(visit, r.block);
            }
        }
        if (all)
            for (uint32_t e = 0; e < sweep_count_; ++e) setBit(visit, sweep_[e].block);
    }
    // One pass over those blocks: visibility of the chunks that can be in a view, then, for
    // resident cells only, unloading (so the budget is available for nearer blobs) and the
    // reclaim candidates. Each of these reads only the cell's own state, so the order of
    // backend calls is the ascending cell order of the separate passes this replaces.
    reclaim_count_ = 0;
    reclaim_group_count_ = 1;
    // Visible cells without any resident LOD (the first few): candidates to preempt a read.
    constexpr int kHoleProbes = 8;
    uint32_t holes[kHoleProbes];
    int hole_count = 0;
    for (uint32_t b = nextBit(visit, 0, block_count_); b < block_count_; b = nextBit(visit, b + 1, block_count_)) {
        const uint32_t first = block_first_[b], end = block_first_[b + 1];
        const auto& bounds = data_.cells[first];
        const uint8_t flags = block_flags_[b];
        const bool always = flags & kBlockAlways;
        const float xz2 = always ? 0.0f : xzDistanceSq(bounds, eye);
        bool wanted_block = always || xz2 <= near2;
        if (view_driven) {
            bool tested = !chunks_regular_;
            if (chunks_regular_)
                for (int k = 0; k < pass_count; ++k) {
                    const auto& pass = passes[k];
                    // Chunk bounds inside the cell bounds are at least as far and as far outside
                    // any frustum plane as the cell bounds, so these rejects only skip chunks
                    // that markVisible would reject.
                    if (!(flags & (kBlockChunksEscape | kBlockBackground)) &&
                        ((pass.at_eye && !always && xz2 > pass.reject2) ||
                         distanceToAabbSq(pass.view->eye, bounds.aabb_min, bounds.aabb_max) > pass.reject2 ||
                         boxOutside(pass.view->frustum, bounds.aabb_min, bounds.aabb_max))) continue;
                    for (uint32_t i = first; i < end; ++i) {
                        // One call for the whole block when its chunks are one range.
                        const auto& last = data_.cells[(flags & kBlockChunkRun) ? end - 1 : i];
                        markVisible(*pass.view, pass.far2, pass.detail2, pass.coarse, pass.detail,
                                    data_.cells[i].first_chunk, last.first_chunk + last.chunk_count, pass.coarse == 1);
                        if (flags & kBlockChunkRun) break;
                    }
                    tested = true;
                }
            if (tested)
                for (uint32_t i = first; i < end; ++i) {
                    const uint8_t bits = visible_[i];
                    if (!bits) continue;
                    setBit(visible_set, b);
                    if (bits & 12) wanted_block = true;          // lookahead admission ignores the radii
                    if (bits & 5) last_visible_[i] = visibility_tick_;
                    if ((bits & 1) && !loaded_[i * 2] && !loaded_[i * 2 + 1] && hole_count < kHoleProbes)
                        holes[hole_count++] = i;
                }
        }
        const uint16_t* const resident = block_loaded_ + b * 2;  // kept up to date by unloadBlob
        if (wanted_block) setBit(wanted_set, b);
        else if (!resident[0] && !resident[1]) continue;
        const float d = cellDistance(first, eye);
        float distance = -1.0f;  // 3D, shared by the block; computed for its first candidate
        block_distance_[b * 2] = d;
        block_distance_[b * 2 + 1] = distance;
        if (!resident[0] && !resident[1]) continue;
        // wanted() with the unload margin; a radius that keeps the block needs no look at its cells
        const bool leave[2] = {resident[0] && (always || !(d <= cfg.lod0_radius + cfg.unload_margin)),
                               resident[1] && (always || !(d <= cfg.load_radius + cfg.unload_margin))};
        if (leave[0] || leave[1])
            for (uint32_t i = first; i < end; ++i)
                for (int lod = 0; lod < 2; lod++)
                    if (leave[lod] && loaded_[i * 2 + lod] && (always ? !wanted(i, lod, d, cfg, cfg.unload_margin)
                                                                      : !lookaheadWanted(i, lod, cfg)))
                        unloadBlob(i, lod, stats);
        // Candidates: cells with both LODs, and cold ones; a required-coverage cell (a block of its own) is never cold.
        const bool cools = view_driven && !always;
        if ((bounds.flags & dsf::kCellAlwaysLoaded) || !(cools ? resident[0] || resident[1] : resident[0] && resident[1])) continue;
        const uint32_t block_groups = reclaim_group_count_;
        int key_bits = -1;  // of keys[], which depend on nothing else within a block
        float keys[2] = {0, 0};
        bool has_coarse_key = false;
        for (uint32_t v = first; v < end; ++v) {
            const bool detail = loaded_[v * 2], coarse = loaded_[v * 2 + 1];
            if (!detail && !coarse) continue;
            const uint8_t bits = visible_[v];
            // Brief camera reversals retain the sole copy. Only missing current
            // coverage may reclaim cold cells; optional detail/prefetch may not.
            const bool cold = cools && !(bits & 5) && visibility_tick_ - last_visible_[v] >= 30;
            if (!cold && !(detail && coarse && data_.cells[v].blob_size[0])) continue;
            if (key_bits != bits) {
                if (distance < 0) block_distance_[b * 2 + 1] = distance = boundsDistance(first, eye);
                keys[0] = admissionKey(0, bits, distance, cfg);
                key_bits = bits;
                has_coarse_key = false;
            }
            float priority = keys[0];
            if (cold && coarse) {
                if (!has_coarse_key) keys[1] = admissionKey(1, bits, distance, cfg);
                has_coarse_key = true;
                priority = std::min(priority, keys[1]);
            }
            uint32_t g = block_groups;
            while (g < reclaim_group_count_ && reclaim_groups_[g].priority != priority) ++g;
            if (g - block_groups == kBlockGroups) --g;  // only without a finite view: NaN is never found again
            else if (g == reclaim_group_count_) reclaim_groups_[reclaim_group_count_++] = {priority, 0, 0};
            addReclaimable(&reclaim_groups_[g], v, cold);
            reclaim_[reclaim_count_++] = {v, cold, priority};
        }
    }
    if (cfg.visibility) {
        seen_view_ = *cfg.visibility;
        seen_valid_ = chunks_regular_ && seen_count_ <= seen_capacity_;
    }
#ifdef DS_SCENE_SELF_CHECK
    selfCheckUpdate(eye, cfg);
#endif
    // Drop an in-flight load nobody wants.
    if (pending_.cell >= 0 &&
        !wanted(uint32_t(pending_.cell), pending_.lod, cellDistance(uint32_t(pending_.cell), eye), cfg, cfg.unload_margin)) {
        if (pending_.async) pending_.cancelled = true;  // freed when the reader hands it back
        else cancelLoad();
    }
    if (parked_.cell >= 0 &&
        !wanted(uint32_t(parked_.cell), parked_.lod, cellDistance(uint32_t(parked_.cell), eye), cfg, cfg.unload_margin))
        dropParked();
    for (uint32_t i = queued_polled_; i < queued_count_; ++i) {
        const uint32_t cell = uint32_t(queued_[i].cell);
        if (!wanted(cell, 1, cellDistance(cell, eye), cfg, cfg.unload_margin)) queued_[i].cancelled = true;
    }

    uint32_t budget = cfg.bytes_per_frame;
    int new_jobs = 0;
    int evictions_left = std::max(1, cfg.max_async_starts);
    // What the candidates hold is the residency of the moment they are first consulted, and again after a retirement;
    // blobs committed in between do not count. The sums are of the pass above: only a queued read committed before that
    // moment makes them stale. They are ordered on first use, as a settled update never asks.
    bool reclaim_fixed = false, reclaim_stale = false, reclaim_ordered = false, reclaim_sorted = false;
    auto sortVictims = [&]() {
        if (!reclaim_sorted) sortReclaim();
        reclaim_sorted = true;
    };
    auto regroupVictims = [&]() {
        sortVictims();
        regroupReclaim();
        reclaim_ordered = true;
    };
    auto fixReclaim = [&]() {
        if (!reclaim_fixed && reclaim_stale) regroupVictims();
        reclaim_fixed = true;
    };
    auto worseThan = [&](float key) -> const ReclaimGroup& {
        fixReclaim();
        if (!reclaim_ordered) orderReclaimGroups();
        reclaim_ordered = true;
        return reclaimWorse(key);
    };
    // need: the contiguous size of a coverage request above the largest free block, else 0.
    // grown: the last retirement for such a request only grew a block that does not fit it yet.
    bool grown = false;
    auto reclaimWorseDetail = [&](uint32_t protected_cell,float priority,bool coverage,uint32_t need) {
        grown = false;
        if(evictions_left<=0)return false;
        fixReclaim();
        sortVictims();
        auto retire = [&](uint32_t r) {
            const auto& victim=reclaim_[r];const auto v=victim.cell;
            if(v==protected_cell || (!coverage && victim.cold_cell && !(loaded_[v*2] && loaded_[v*2+1])) ||
               (!coverage && !victim.cold_cell && (visible_[v]&2)))return false;
            bool retired=false;
            for(int lod=0;lod<(victim.cold_cell && coverage?2:1) && evictions_left>0;++lod) {
                if(!loaded_[v*2+lod] || (!(victim.cold_cell && coverage) && !loaded_[v*2+1]))continue;
                // freeGeometry remains logical retirement through SceneBackend;
                // only the backend's existing completed-GPU fence frees storage.
                unloadBlob(v,lod,stats);--evictions_left;retired=true;
            }
            if(retired)regroupVictims();
            return retired;
        };
        if(coverage && need) {
            // Smaller victims need not free adjacent storage, so retiring them one per update
            // can leave the largest block short for many updates. The storage of one blob at
            // least as large as the request is itself a block that fits it once the GPU has
            // released it, and so is a blob whose storage joins enough free space next to it
            // (geometryReleaseBlocks, for the worst kReleaseProbes victims). The worst such
            // victim goes first. Otherwise, when the backend knows the blocks, the cold victim
            // whose release leaves the largest block, so that one block grows over the updates
            // instead of scattered holes; else the worst victim.
            constexpr uint32_t kReleaseProbes = 64;
            uint32_t probe[kReleaseProbes], size[kReleaseProbes], block[kReleaseProbes];
            void* blob[kReleaseProbes];
            uint32_t probes = 0, r = 0;
            auto firstBlob = [&](uint32_t c) {  // the blob retire(c) frees first, or -1 when c is no victim here
                const auto v=reclaim_[c].cell;
                const int lod=reclaim_[c].cold_cell && !loaded_[v*2] ? 1 : 0;
                if(v==protected_cell || !loaded_[v*2+lod] || (!reclaim_[c].cold_cell && !loaded_[v*2+1]))return -1;
                return lod;
            };
            for(;r<reclaim_count_ && reclaim_[r].priority>priority && probes<kReleaseProbes;++r) {
                const int lod=firstBlob(r);
                if(lod<0)continue;
                const uint32_t k=reclaim_[r].cell*2+uint32_t(lod);
                probe[probes]=r;size[probes]=data_.cells[reclaim_[r].cell].blob_size[lod];blob[probes++]=blobs_[k];
            }
            const bool known=probes && backend_->geometryReleaseBlocks(blob,probes,block);
            for(uint32_t k=0;k<probes;++k)
                if((size[k]>=need || (known && block[k]>=need)) && retire(probe[k]))return true;
            for(;r<reclaim_count_ && reclaim_[r].priority>priority;++r) {
                const int lod=firstBlob(r);
                if(lod>=0 && data_.cells[reclaim_[r].cell].blob_size[lod]>=need && retire(r))return true;
            }
            if(known) {
                uint32_t grow=probes;
                for(uint32_t k=0;k<probes;++k)
                    if(reclaim_[probe[k]].cold_cell && (grow==probes || block[k]>block[grow]))grow=k;
                if(grow<probes && retire(probe[grow]))return grown=true;
            }
        }
        for(uint32_t r=0;r<reclaim_count_ && reclaim_[r].priority>priority;++r)
            if(retire(r))return true;
        return false;
    };
    // Coverage preempts a read that covers no hole only when the coarse blob of a visible cell
    // without any LOD can start now: within the budget and the largest block, with no GPU release
    // to wait for. A request that still waits for memory leaves the read slot alone. One attempt
    // per update; the parked read resumes as soon as no such coverage is the best candidate.
    bool may_preempt = cfg.preempt_for_coverage && view_driven && hole_count > 0;
    // Coverage requests that could not start this update (budget, largest block, GPU release). A
    // later scan of this update starts only other coverage whose coarse blob fits now, without
    // reclaiming: a hole that can start does not wait behind one that waits for memory, and only
    // the best waiting request retires victims, as before.
    uint32_t waiting[kHoleProbes];
    int waiting_count = 0;
    auto waitCoverage = [&](uint32_t cell) {
        if (waiting_count == kHoleProbes) return false;
        waiting[waiting_count++] = cell;
        return true;
    };
    auto holeReady = [&]() {
        uint32_t capacity = 0;
        for (int k = 0; k < hole_count; ++k) {
            const uint32_t h = holes[k];
            if (int(h) == pending_.cell || int(h) == parked_.cell || queued(h) || loaded_[h * 2] || loaded_[h * 2 + 1] ||
                failed_[h * 2 + 1] || !wanted(h, 1, cellDistance(h, eye), cfg, 0.0f))
                continue;
            const uint32_t size = data_.cells[h].blob_size[1];
            if (uint64_t(geometry_bytes_) + size > cfg.geometry_budget) continue;
            if (!capacity) capacity = backend_->geometryCapacity();
            if (size > capacity || (size && backend_->geometryPendingRelease(h, 1, size))) continue;
            return true;
        }
        return false;
    };
    while (budget > 0) {
        if (pending_.async) {
            fixReclaim();
            // A texture read may leave its import to the frame boundary only while no hole can start.
            const bool hole_ready = pending_.texture >= 0 && pending_.defer_imports && !pending_.import_ready &&
                                    hole_count > 0 && holeReady();
            if (pollAsync(stats, hole_ready)) {  // still reading in the background
                if (may_preempt && !pending_.stop_requested && parked_.cell < 0 && parkable() && holeReady()) {
                    reader_->requestStop();
                    pending_.stop_requested = true;
                }
                break;
            }
            if (++new_jobs > cfg.max_async_starts) break;
            continue;
        }
        // The queued reads' commits count with the pending read's against max_async_starts.
        reclaim_stale |= queued_count_ != 0;
        if (queued_count_ && pollQueued(stats, &new_jobs, std::max(1, cfg.max_async_starts))) break;
        if (may_preempt && pending_.cell >= 0 && parked_.cell < 0 && parkable() && holeReady()) {
            // Synchronous reads stop between slices: park this one with its progress and CRC.
            parked_ = pending_;
            pending_ = Pending();
            if (stats) ++stats->preemptions;
        }
        if (pending_.cell < 0) {
            int best = -1, best_lod = 0;
            float best_d = 1e30f;
            const uint32_t physical_capacity=backend_->geometryCapacity();
            // Cells of a block share their bounds, hence both distances and, for equal
            // visibility bits, the admission key. The reclaim candidates are fixed during a scan.
            float cached_key[2] = {0, 0};
            const ReclaimGroup* cached_worse[2] = {nullptr, nullptr};
            auto worse = [&](int lod, float key) -> const ReclaimGroup& {
                if (!cached_worse[lod] || key != cached_key[lod]) {
                    cached_key[lod] = key;
                    cached_worse[lod] = &worseThan(key);
                }
                return *cached_worse[lod];
            };
            for (uint32_t b = nextBit(wanted_set, 0, block_count_); b < block_count_;
                 b = nextBit(wanted_set, b + 1, block_count_)) {
                const uint32_t first = block_first_[b], block_end = block_first_[b + 1];
                if (block_loaded_[b * 2] == block_end - first && block_loaded_[b * 2 + 1] == block_end - first) continue;
                const bool always = block_flags_[b] & kBlockAlways;
                const float d = (data_.cells[first].flags&dsf::kCellAlwaysLoaded) ? -1.0f : block_distance_[b * 2];
                // wanted() without a margin, for cells that are not always loaded
                const bool in_radius[2] = {d <= cfg.lod0_radius, d <= cfg.load_radius};
                float distance = block_distance_[b * 2 + 1];
                auto measure = [&]() {
                    if (distance < 0) block_distance_[b * 2 + 1] = distance = boundsDistance(first, eye);
                };
                float keys[2] = {0, 0};
                int key_bits[2] = {-1, -1};
                // A cell without visibility bits has the block's key for a LOD and requests
                // no coverage. When the cache cannot take even the block's smallest blob of
                // that LOD, each such cell fails the budget test below, so it is not
                // evaluated. A detail blob above the backend capacity keeps the full path
                // for its capacity event.
                bool blocked[2] = {false, false};
                if (!always && max_detail_size_ <= physical_capacity)
                    for (int lod = 0; lod < 2; lod++) {
                        // Out of reach, or all there: nothing to evaluate either way.
                        blocked[lod] = !in_radius[lod] || block_loaded_[b * 2 + lod] == block_end - first;
                        const uint32_t size = block_min_size_[b * 2 + lod];
                        if (blocked[lod] || uint64_t(geometry_bytes_) + size <= cfg.geometry_budget) continue;
                        measure();
                        keys[lod] = admissionKey(lod, 0, distance, cfg);
                        key_bits[lod] = 0;
                        blocked[lod] = uint64_t(cfg.geometry_budget - std::min(cfg.geometry_budget, geometry_bytes_)) +
                                       worse(lod, keys[lod]).bytes < size;
                    }
                if (blocked[0] && blocked[1] && !testBit(visible_set, b)) {
#ifdef DS_SCENE_SELF_CHECK
                    for (uint32_t i = first; i < block_end; i++)
                        for (int lod = 0; lod < 2; lod++) selfCheckBlocked(i, lod, d, eye, cfg, physical_capacity);
#endif
                    continue;
                }
                for (uint32_t i = first; i < block_end; i++) {
                    for (int lod = 0; lod < 2; lod++) {
                        uint32_t k = i * 2 + uint32_t(lod);
                        if (loaded_[k] || failed_[k] || (int(i) == parked_.cell && lod == parked_.lod)) continue;
                        if (blocked[lod] && !visible_[i]) {
#ifdef DS_SCENE_SELF_CHECK
                            selfCheckBlocked(i, lod, d, eye, cfg, physical_capacity);
#endif
                            continue;
                        }
                        if (always ? !wanted(i, lod, d, cfg, 0.0f) : !(in_radius[lod] || lookaheadWanted(i, lod, cfg))) continue;
                        // Far LOD first at equal distance: it is small and fills the view quickly.
                        const auto size = data_.cells[i].blob_size[lod];
                        if (size > cfg.geometry_budget) continue;
                        if (always) {
                            keys[lod] = loadPriority(i, lod, boundsDistance(i,eye), cfg);
                        } else if (key_bits[lod] != visible_[i]) {
                            measure();
                            keys[lod] = admissionKey(lod, visible_[i], distance, cfg);
                            key_bits[lod] = visible_[i];
                        }
                        const float key = keys[lod];
                        const bool coverage=lod==1 && view_driven && (visible_[i]&1) && !loaded_[i*2];
                        if (waiting_count &&
                            (!coverage || size > physical_capacity ||
                             uint64_t(geometry_bytes_) + size > cfg.geometry_budget ||
                             std::find(waiting, waiting + waiting_count, i) != waiting + waiting_count))
                            continue;
                        if(size>physical_capacity) {
                            const auto& reclaim=worse(lod,key);
                            const uint64_t reclaimable=coverage?reclaim.coverage_bytes:reclaim.bytes;
                            const bool held=!coverage && capacityHeld(i,lod,key,size,physical_capacity,reclaimable,eye);
                            if(!reclaimable || held) {
                                // Keep the coarse copy; no lower-priority detail may be displaced.
                                backend_->geometryEvent(ResourceOp::CapacitySkipped,i,lod,nullptr,size);
                                continue;
                            }
                        }
                        if (uint64_t(geometry_bytes_) + size > cfg.geometry_budget) {
                            // Detail preserves every sole copy. Missing current-view coarse
                            // coverage may also retire strictly worse, cold off-screen cells.
                            const auto& reclaim = worse(lod, key);
                            const uint64_t available = uint64_t(cfg.geometry_budget - std::min(cfg.geometry_budget, geometry_bytes_)) +
                                (coverage ? reclaim.coverage_bytes : reclaim.bytes);
                            if (available < size) {if(stats && coverage)++stats->visible_budget_blocks;continue;}
                        }
                        if (key < best_d) {
                            best = int(i);
                            best_lod = lod;
                            best_d = key;
                        }
                    }
                }
            }
            if (parked_.cell >= 0 &&
                !(best >= 0 && (visible_[best] & 1) && !loaded_[best * 2] && !loaded_[best * 2 + 1])) {
                may_preempt = false;
                resumeParked(cfg);  // on failure the parked read is freed and the scan runs again
                continue;
            }
            if (best < 0) break;
            const uint32_t size = data_.cells[best].blob_size[best_lod];
            const bool coverage=best_lod==1 && view_driven && (visible_[best]&1) && !loaded_[best*2];
            // An optional request above the largest free block: account what this update
            // retired for it (budget and capacity reclaim), so that an attempt that ran out of
            // victims is not repeated against the same heap (capacityHeld).
            const uint32_t resident_before = geometry_bytes_;
            auto noteAttempt = [&]() {
                if (!coverage && size > physical_capacity && geometry_bytes_ < resident_before)
                    noteCapacityReclaim(uint32_t(best), best_lod, best_d, eye, physical_capacity,
                                        resident_before - geometry_bytes_);
            };
            while (uint64_t(geometry_bytes_) + size > cfg.geometry_budget && evictions_left > 0) {
                if (!reclaimWorseDetail(uint32_t(best), best_d, coverage, 0)) break;
            }
            if (uint64_t(geometry_bytes_) + size > cfg.geometry_budget) {
                if (stats) ++stats->budget_skips;
                noteAttempt();
                may_preempt = false;
                if (coverage && waitCoverage(uint32_t(best))) continue;  // other coverage that fits now
                if (resumeParked(cfg)) continue;  // the preempted read is not a refill
                break; // continue promotion next frame; do not refill the reclaimed space
            }
            bool reclaim_required = false;
            fixReclaim();
            if (!beginLoad(uint32_t(best), best_lod, cfg, stats,physical_capacity,&reclaim_required)) {
                // The logical budget does not guarantee an allocatable linear-RAM block:
                // characters, textures and fragmentation share the physical heap. Reclaim only
                // worse detail with a resident fallback. Retry next frame after deferred GPU
                // frees; never retry allocation against still-in-flight storage this frame.
                // A victim that only grows the block a coverage request needs is not enough on its
                // own: more of them, within the update's evictions.
                if (reclaim_required)
                    while (reclaimWorseDetail(uint32_t(best), best_d, coverage, coverage ? size : 0) && grown) {}
                noteAttempt();
                may_preempt = false;
                if (coverage && waitCoverage(uint32_t(best))) continue;  // other coverage that fits now
                if (resumeParked(cfg)) continue;  // it allocates nothing
                break;
            }
            if (parked_.cell >= 0) parked_.covered = true;  // only a hole's coverage starts while parked
            // A hole's read that needs no texture read takes other such holes along: the reader
            // starts each without waiting for the next update's poll.
            if (pending_.async && coverage && texturesReady(uint32_t(best)) && size < cfg.bytes_per_frame)
                queueCoverage(holes, hole_count, cfg.bytes_per_frame - size, eye, cfg);
            continue;  // empty blobs commit now or read textures; async jobs are polled above; else read below
        }
        fixReclaim();
        uint32_t n = continueLoad(budget, cfg, stats);
        if (stats) stats->bytes_read += n;
        budget = n >= budget ? 0 : budget - n;
        if (n == 0) break;
    }
    if (stats) {
        stats->loaded_blobs[0] = loaded_count_[0];
        stats->loaded_blobs[1] = loaded_count_[1];
        stats->geometry_bytes = geometry_bytes_;
        stats->loading = pending_.cell >= 0 || parked_.cell >= 0 || queued_count_;
        stats->read_parked = parked_.cell >= 0;
        stats->hole_ready_idle = hole_count > 0 && pending_.cell < 0 && parked_.cell < 0 && !queued_count_ && holeReady();
        stats->failed_blobs = failed_count_;
        stats->visible_cells=stats->resident_visible_cells=0;stats->visible_coverage_bytes=stats->coverage_floor_bytes=0;
        stats->visible_read_pending=false;
        stats->read_role = kReadIdle;
        stats->read_texture = pending_.cell >= 0 && pending_.texture >= 0;
        if (pending_.cell >= 0) {
            const uint32_t c = uint32_t(pending_.cell);
            const uint8_t bits = view_driven ? visible_[c] : 0;
            if ((bits & 1) && !loaded_[c * 2] && !loaded_[c * 2 + 1]) stats->read_role = kReadMissingCell;
            else if (pending_.lod == 1 && (bits & 1) && !loaded_[c * 2]) stats->read_role = kReadCoverage;
            else if (pending_.lod == 0 && (bits & 2)) stats->read_role = kReadVisibleDetail;
            else stats->read_role = kReadOptional;
        } else if (queued_count_) {
            stats->read_role = kReadMissingCell;  // queued reads are holes' coverage
        }
        if(view_driven) {
            // Always-loaded cells are in fixed blocks. The visit row is free to reuse here.
            for(uint32_t w=0;w<block_words_;++w)visit[w]=block_sets_[kSetFixed*block_words_+w]|visible_set[w];
            for(uint32_t b=nextBit(visit,0,block_count_);b<block_count_;b=nextBit(visit,b+1,block_count_))
                for(uint32_t i=block_first_[b];i<block_first_[b+1];++i) {
                    const auto& cell=data_.cells[i];
                    if(cell.flags&dsf::kCellAlwaysLoaded) {
                        if(cfg.load_background || !backgroundOnly(i))
                            stats->visible_coverage_bytes+=cell.blob_size[0]?cell.blob_size[0]:cell.blob_size[1];
                    }
                    else if(visible_[i]&1) {
                        ++stats->visible_cells;
                        if(loaded_[i*2] || loaded_[i*2+1])++stats->resident_visible_cells;
                        stats->visible_coverage_bytes+=cell.blob_size[1]?cell.blob_size[1]:cell.blob_size[0];
                        if(pending_.cell==int(i) || queued(i))stats->visible_read_pending=true;
                    } else if(cell.flags&dsf::kCellRequiredCoverage)stats->coverage_floor_bytes+=cell.blob_size[1];
                }
            stats->coverage_floor_bytes+=stats->visible_coverage_bytes;
        }
        if (ticks) stats->load_ms = float(double(ticks() - t0) / ticks_per_ms);
    }
}

#ifdef DS_SCENE_SELF_CHECK
namespace {
[[noreturn]] void selfCheckFail(const char* what, uint32_t cell) {
    std::fprintf(stderr, "scene self-check: %s, cell %u\n", what, cell);
    std::abort();
}
}  // namespace

// Test builds: the block pass must agree with the exhaustive per-cell and per-chunk scans it replaces.
void Scene::selfCheckUpdate(const Vec3& eye, const StreamConfig& cfg) {
    const bool view_driven = cfg.visibility || cfg.prefetch_visibility;
    if (view_driven) {
        std::swap(visible_, check_visible_);
        std::memset(visible_, 0, data_.cell_count);
        for (int k = 0; k < 2; ++k)
            if (const VisParams* view = k ? cfg.prefetch_visibility : cfg.visibility)
                markVisible(*view, view->draw_distance * view->draw_distance, view->lod1_distance * view->lod1_distance,
                            uint8_t(k ? 4 : 1), uint8_t(k ? 8 : 2), 0, data_.chunk_count, false);
        std::swap(visible_, check_visible_);
        for (uint32_t i = 0; i < data_.cell_count; ++i) {
            if (visible_[i] != check_visible_[i]) selfCheckFail("visibility bits", i);
            if (visible_[i] & 5) check_age_[i] = 0;
            else if (check_age_[i] < 255) ++check_age_[i];
            if ((visibility_tick_ - last_visible_[i] >= 30) != (check_age_[i] >= 30)) selfCheckFail("visibility age", i);
        }
    }
    {   // The sums by block and priority must be those of the sorted candidates one by one.
        std::vector<ReclaimCandidate> victims(reclaim_, reclaim_ + reclaim_count_);
        std::vector<ReclaimGroup> groups(reclaim_groups_, reclaim_groups_ + reclaim_group_count_);
        if (reclaim_group_count_ > std::min(block_count_ * kBlockGroups, data_.cell_count) + 1) selfCheckFail("reclaim groups", reclaim_group_count_);
        sortReclaim();
        orderReclaimGroups();
        ReclaimGroup sum{0.0f, 0, 0};
        for (uint32_t r = 0; r < reclaim_count_; ++r) {
            addReclaimable(&sum, reclaim_[r].cell, reclaim_[r].cold_cell);
            if (r + 1 < reclaim_count_ && reclaim_[r + 1].priority == reclaim_[r].priority) continue;
            const float below = r + 1 < reclaim_count_ ? reclaim_[r + 1].priority : -1e30f;
            const auto& worse = reclaimWorse(below);
            if (worse.bytes != sum.bytes || worse.coverage_bytes != sum.coverage_bytes) selfCheckFail("reclaim sums", reclaim_[r].cell);
        }
        std::copy(victims.begin(), victims.end(), reclaim_);
        std::copy(groups.begin(), groups.end(), reclaim_groups_);
    }
    uint32_t failed = 0;
    for (uint32_t b = 0; b < block_count_; ++b) {
        const uint32_t first = block_first_[b];
        const bool is_wanted = testBit(block_sets_ + kSetWanted * block_words_, b);
        const bool is_visible = testBit(block_sets_ + kSetVisible * block_words_, b);
        const bool visited = testBit(block_sets_ + kSetVisit * block_words_, b);
        if ((is_wanted || is_visible) && !visited) selfCheckFail("unvisited block marked", first);
        uint32_t loaded = 0;
        for (uint32_t i = first; i < block_first_[b + 1]; ++i) {
            const auto& cell = data_.cells[i];
            loaded += loaded_[i * 2] + loaded_[i * 2 + 1];
            failed += failed_[i * 2] + failed_[i * 2 + 1];
            if (std::memcmp(cell.aabb_min, data_.cells[first].aabb_min, sizeof(cell.aabb_min)) ||
                std::memcmp(cell.aabb_max, data_.cells[first].aabb_max, sizeof(cell.aabb_max))) selfCheckFail("block bounds", i);
            if (bool(cell.flags & (dsf::kCellAlwaysLoaded|dsf::kCellRequiredCoverage)) != bool(block_flags_[b] & kBlockAlways)) selfCheckFail("block always-loaded", i);
            const float d = (cell.flags & dsf::kCellAlwaysLoaded) ? -1.0f : cellDistance(i, eye);
            if (!is_wanted && (wanted(i, 0, d, cfg, 0.0f) || wanted(i, 1, d, cfg, 0.0f))) selfCheckFail("wanted cell skipped", i);
            if (view_driven && !is_visible && visible_[i]) selfCheckFail("visible cell skipped", i);
            for (int lod = 0; lod < 2; ++lod)
                if (cell.blob_size[lod] < block_min_size_[b * 2 + lod] || (lod == 0 && cell.blob_size[0] > max_detail_size_))
                    selfCheckFail("block blob sizes", i);
        }
        if (loaded != uint32_t(block_loaded_[b * 2]) + block_loaded_[b * 2 + 1]) selfCheckFail("block residency", first);
        if ((loaded != 0) != testBit(block_sets_ + kSetLoaded * block_words_, b)) selfCheckFail("resident block set", first);
        if (loaded && !visited) selfCheckFail("resident block not visited", first);
    }
    if (failed != failed_count_) selfCheckFail("failed blob count", 0);
}

// A blob the candidate scan does not evaluate: it must be unwanted, or fail the budget test
// of the full path without a capacity event or a coverage count.
void Scene::selfCheckBlocked(uint32_t cell, int lod, float d, const Vec3& eye, const StreamConfig& cfg,
                             uint32_t physical_capacity) {
    const uint32_t size = data_.cells[cell].blob_size[lod];
    if (loaded_[cell * 2 + lod] || failed_[cell * 2 + lod] || !wanted(cell, lod, d, cfg, 0.0f) || size > cfg.geometry_budget) return;
    // Without a view the bits are an earlier update's and decide nothing.
    if ((cfg.visibility || cfg.prefetch_visibility) && visible_[cell]) selfCheckFail("skipped candidate is visible", cell);
    if (size > physical_capacity) selfCheckFail("skipped candidate exceeds the backend capacity", cell);
    if (!(uint64_t(geometry_bytes_) + size > cfg.geometry_budget)) selfCheckFail("skipped candidate fits the budget", cell);
    const float key = loadPriority(cell, lod, boundsDistance(cell, eye), cfg);
    const uint64_t available = uint64_t(cfg.geometry_budget - std::min(cfg.geometry_budget, geometry_bytes_)) + reclaimWorse(key).bytes;
    if (!(available < size)) selfCheckFail("skipped candidate can reclaim enough", cell);
}
#endif

void Scene::preload(const Vec3& eye, const StreamConfig& cfg, StreamStats* stats) {
    StreamConfig unlimited = cfg;
    unlimited.bytes_per_frame = 0xFFFFFFFFu;
    unlimited.max_async_starts = 1 << 30;
    unlimited.background_textures = false;
    StreamStats local;
    StreamStats* st = stats ? stats : &local;
    uint32_t loads = 0;
    for (;;) {
        updateStreaming(eye, unlimited, st);
        loads += st->loads_this_frame;
        if (pending_.cell < 0 && parked_.cell < 0 && !queued_count_) break;  // nothing in flight and nothing left to start
        if (pending_.async || queued_count_) reader_->wait();  // let the background reader finish its jobs
    }
    st->loads_this_frame = loads;
}

bool Scene::allocDrawList(DrawList* list, uint32_t capacity) {
    freeDrawList(list);
    list->items = static_cast<DrawItem*>(malloc(sizeof(DrawItem) * (capacity ? capacity : 1)));
    list->capacity = list->items ? capacity : 0;
    return list->items != nullptr;
}

void Scene::freeDrawList(DrawList* list) {
    free(list->items);
    *list = DrawList();
}

const char* Scene::loadClusters(const char* path) {
    clusters_ = ClusterTable();
    free(cluster_data_);
    cluster_data_ = nullptr;
    cluster_bytes_ = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return "no file";
    const char* error = "cut short";
    if (!fseek(f, 0, SEEK_END)) {
        const long size = ftell(f);
        if (size > 0 && size <= long(ClusterTable::kMaxBytes) && !fseek(f, 0, SEEK_SET)) {
            cluster_data_ = malloc(size_t(size));
            if (!cluster_data_) error = "no memory";
            else if (fread(cluster_data_, 1, size_t(size), f) == size_t(size)) error = clusters_.parse(cluster_data_, uint32_t(size), data_);
        }
    }
    fclose(f);
    if (!error) {
        cluster_bytes_ = uint32_t(sizeof(ClusterTable::Header) + (data_.batch_count + 1) * 4 + clusters_.first[data_.batch_count] * 6);
        return nullptr;
    }
    clusters_ = ClusterTable();
    free(cluster_data_);
    cluster_data_ = nullptr;
    return error;
}

// The runs of the batch that are in view; a full list drops the rest, like whole batches.
void Scene::addBatch(DrawList* out, uint64_t key, uint32_t chunk, uint32_t batch, ClusterView* view) const {
    const uint32_t all = data_.batches[batch].index_count / 3;
    if (!view) {
        out->items[out->count++] = {key, chunk, 0, batch, 0};
        out->triangles += all;
        return;
    }
    const uint32_t begin = clusters_.first[batch], runs = clusters_.first[batch + 1] - begin;
    const uint8_t* box = clusters_.bounds + size_t(begin) * 6;
    for (uint32_t i = 0; i < runs; ++i, box += 6) {
        if (!view->visible(box)) continue;
        // One hidden run between two visible ones costs the GPU less than another draw costs the CPU: only two end it.
        const uint32_t start = i;
        uint32_t end = i + 1;
        while (++i < runs && i - end < 2) {
            box += 6;
            if (view->visible(box)) end = i + 1;
        }
        --i;
        if (out->count >= out->capacity) return;
        const bool whole = start == 0 && end == runs;
        out->items[out->count++] = {key, chunk, whole ? 0 : start, batch, whole ? 0 : end - start};
        out->triangles += std::min(end * clusters_.triangles, all) - start * clusters_.triangles;
    }
}

bool Scene::addChunk(const VisParams& p, uint32_t chi, float d2, float lod2, DrawList* out) const {
    const auto& ch = data_.chunks[chi];
    const bool background = ch.category == dsf::kCatBackground;
    const bool has0 = loaded_[ch.cell * 2], has1 = loaded_[ch.cell * 2 + 1];
    // LOD: full detail when close and resident; otherwise the far LOD; otherwise whatever is resident.
    const int lod = (has0 && (d2 <= lod2 || !has1)) ? 0 : (has1 ? 1 : 0);
    const uint32_t first = lod ? ch.lod1_first_batch : ch.first_batch;
    const uint32_t count = lod ? ch.lod1_batch_count : ch.batch_count;
    if (count == 0) return true;
    out->visible_chunks++;
    out->lod1_chunks += uint32_t(lod);
    const float dist = std::sqrt(d2);
    if (!background && lod == 1 && !has0 && d2 <= lod2) {
        ++out->detail_fallback_chunks;
        if (out->nearest_detail_fallback < 0 || dist < out->nearest_detail_fallback)
            out->nearest_detail_fallback = dist;
    }
    ClusterView runs;
    ClusterView* view = clusters_ && !background && runs.begin(p.frustum, ch.aabb_min, ch.aabb_max) ? &runs : nullptr;
    for (uint32_t bi = first; bi < first + count; bi++) {
        if (out->count >= out->capacity) return false;  // full: draw what fits, still in order
        const auto& b = data_.batches[bi];
        const auto& m = data_.materials[b.material];
        uint64_t key;
        if (m.pass == dsf::kPassBackground) {
            // No depth test for the far background: draw the largest (farthest) layers first.
            float ext = std::max(ch.aabb_max[0] - ch.aabb_min[0], ch.aabb_max[2] - ch.aabb_min[2]);
            uint32_t far_first = 0xFFFFu - uint32_t(std::min(ext, 65535.0f));
            key = (uint64_t(far_first) << 32) | (uint64_t(b.material) << 16);
        } else if (m.pass == dsf::kPassTransparent) {
            // Back to front: larger distance first.
            uint32_t far_first = 0xFFFFu - uint32_t(std::min(dist * 64.0f, 65535.0f));
            key = (uint64_t(m.pass) << 62) | (uint64_t(far_first) << 32) | (uint64_t(b.material) << 16);
        } else if (p.front_to_back) {
            // Quantized near distance orders opaque chunks for early depth
            // rejection. Within each chunk retain material grouping. No draw
            // is removed; transparent/background keys above are unchanged.
            const uint64_t depth = uint64_t(std::min(dist * 8.0f, 4095.0f));
            key = (uint64_t(m.pass) << 62) | (uint64_t(m.blend) << 60) | (depth << 48) |
                  (uint64_t(std::min<uint32_t>(chi, 0xFFFFFFu)) << 24) |
                  (uint64_t(m.type) << 20) | b.material;
        } else if (p.chunk_major) {
            key = (uint64_t(m.pass) << 62) | (uint64_t(m.blend) << 60) | (uint64_t(chi) << 28) |
                  (uint64_t(m.type) << 24) | b.material;
        } else {
            key = (uint64_t(m.pass) << 62) | (uint64_t(m.type) << 58) | (uint64_t(m.blend) << 56) |
                  (uint64_t(b.material) << 32) | chi;
        }
        addBatch(out, key, chi, bi, view);
    }
    return true;
}

void Scene::buildDrawList(const VisParams& p, DrawList* out) const {
    memcpy(out->display_groups,p.draw_groups,sizeof(out->display_groups));out->use_draw_groups=p.use_draw_groups;
    out->count = out->visible_chunks = out->lod1_chunks = out->culled_frustum = out->culled_groups = 0;
    out->culled_distance = out->not_loaded = out->triangles = 0;
    out->run_triangles = clusters_.triangles;
    out->detail_fallback_chunks = 0;
    out->nearest_detail_fallback = -1.0f;
    float dd2 = p.draw_distance * p.draw_distance;
    float lod2 = p.lod1_distance * p.lod1_distance;
    // What markVisible() tests, but for the order of opaque draws.
    const VisParams& seen = seen_view_;
    out->from_update = seen_valid_ && !std::memcmp(&p.frustum, &seen.frustum, sizeof(p.frustum)) && p.eye.x == seen.eye.x &&
                       p.eye.y == seen.eye.y && p.eye.z == seen.eye.z && p.draw_distance == seen.draw_distance &&
                       p.lod1_distance == seen.lod1_distance && p.use_draw_groups == seen.use_draw_groups &&
                       !std::memcmp(p.draw_groups, seen.draw_groups, sizeof(p.draw_groups)) && p.category_mask == seen.category_mask;
    if (out->from_update) {
        for (uint32_t i = 0; i < seen_count_; ++i) {
            const uint32_t cell = data_.chunks[seen_[i].chunk].cell;
            if ((loaded_[cell * 2] || loaded_[cell * 2 + 1]) && !addChunk(p, seen_[i].chunk, seen_[i].distance2, lod2, out)) break;
        }
        sortDrawItems(out->items, out->count, out->capacity);
        return;
    }
    uint32_t block = 0;  // the block that starts at or after ci
    for (uint32_t ci = 0; ci < data_.cell_count; ci++) {
        if (blocks_ready_ && ci == block_first_[block]) {
            if (!testBit(block_sets_ + kSetLoaded * block_words_, block)) {  // on to the next block with a resident blob, if any
                block = nextBit(block_sets_ + kSetLoaded * block_words_, block + 1, block_count_);
                ci = block_first_[block] - 1;
                continue;
            }
            ++block;
        }
        if (!loaded_[ci * 2] && !loaded_[ci * 2 + 1]) continue;
        const auto& cell = data_.cells[ci];
        for (uint32_t chi = cell.first_chunk; chi < cell.first_chunk + cell.chunk_count; chi++) {
            const auto& ch = data_.chunks[chi];
            if (!(p.category_mask & (1u << ch.category))) continue;
            const bool background = ch.category == dsf::kCatBackground;
            if (!chunkShown(chi, p.draw_groups, p.use_draw_groups)) { ++out->culled_groups; continue; }
            const float d2 = background ? 0.0f : distanceToAabbSq(p.eye, ch.aabb_min, ch.aabb_max);
            if (d2 > dd2) {
                out->culled_distance++;
                continue;
            }
            if (!background && !p.frustum.intersectsAabb(ch.aabb_min, ch.aabb_max)) {
                out->culled_frustum++;
                continue;
            }
            if (!addChunk(p, chi, d2, lod2, out)) goto sort_items;
        }
    }
sort_items:
    sortDrawItems(out->items, out->count, out->capacity);
#ifdef DS_SCENE_SELF_CHECK
    if (!std::is_sorted(out->items, out->items + out->count, drawItemLess)) {
        std::fprintf(stderr, "scene self-check: draw list order\n");
        std::abort();
    }
#endif
}

}  // namespace ds
