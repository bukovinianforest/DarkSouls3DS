// DebrisCache: the debris models of the current map streamed from maps/<map>/breakables/debris.pack, an
// set under a fixed 256 KiB budget. Between frames update() finishes at most one upload and requests at
// most one model (the nearest unbroken prop within kRadius whose model is not resident). A newcomer takes the
// place only of models whose own nearest prop is kSwapMargin farther, the farthest first: where the props around
// the player need more than the budget the nearest stay, and nothing is read over and over. A model drawn by
// an active pile is never evicted. Selection, budget and block validation live here (host-tested);
// the reader and the renderer are behind breakable_debris_port.h. start() allocates the fixed arrays; the
// only allocation afterwards is the plan-mandated block buffer of the one read in flight (pack_bytes, freed
// after the upload); a failed allocation skips and retries after kRetrySeconds, never blocking.
//
// Deferred frees: an evicted model is NOT freed at once (the GPU may still draw the previous frame with it).
// It stays in its own slot as Pending, counts no bytes and cannot be requested again until the caller runs
// releasePending(r), which frees the GPU copy first, then the clone. Call it once per frame right after
// releaseResidencyGpu (runtime_render.cpp), after beginFrame, when the previous frame has completed.
// Callers must stop(renderer) before destruction: stop(nullptr) cannot free GPU memory (the destructor
// only releases the cache's own arrays).
#pragma once
#include <cstdint>

#include "breakable_debris_port.h"
#include "engine/math3d.h"
#include "gameplay/props/breakable_system.h"
#include "gameplay/props/debris_pool.h"

namespace ds::runtime {

class DebrisCache {
public:
    static constexpr uint32_t kBudget = 256u << 10;
    static constexpr float kRadius = 15.0f;  // metres
    static constexpr float kSwapMargin = 2.0f;
    static constexpr float kRetrySeconds = 2.0f;

    DebrisCache() = default;
    ~DebrisCache() { stop(nullptr); }
    DebrisCache(const DebrisCache&) = delete;
    DebrisCache& operator=(const DebrisCache&) = delete;

    // `table` must outlive the cache. False: no models, no pack, or allocation failed.
    bool start(const char* pack_path, const BreakableTable* table);
    // Frees every model through `r` and stops the reader (waits for a read in flight).
    void stop(Renderer* r);
    // `dt`: seconds since the last update (drives the allocation retry timer).
    void update(const Vec3& player, const BreakableSystem& breakables, const DebrisPool& piles, Renderer* r,
                float dt);
    // Frees the models evicted since the last call (GPU first, then the clone). See the contract above.
    void releasePending(Renderer* r);
    // nullptr if not resident; notes the use (the older one goes first among equally far models).
    const CharacterGpu* resident(uint16_t debris_model);
    // True when `debris_model` can spawn a pile now. Otherwise logs "debris resident=0" and the caller
    // spawns nothing (the prop broke before its model streamed in).
    bool canSpawn(uint16_t debris_model);
    uint32_t residentBytes() const;
    uint32_t residentCount() const;
    bool bad(uint16_t debris_model) const;  // header rejected or read failed: never retried
    bool loading() const { return reading_ >= 0; }

    // Test hook: replaces malloc for the block buffer (nullptr: malloc). Never called on the console.
    static void setBlockAllocatorForTest(void* (*alloc)(size_t));

private:
    enum class State : uint8_t { Absent, Resident, Pending, Bad };
    static constexpr float kFar = 1e9f;  // no unbroken prop of the model within kRadius
    struct Entry {
        State state;
        uint8_t read_failures, bad_after_release;
        uint32_t gpu_bytes, last_used;
        uint32_t real_bytes;  // GPU size seen at the last upload, 0 before the first
        float distance;       // to the nearest unbroken prop, at the last update
    };
    bool pinned(uint16_t model, const DebrisPool& piles) const;
    void measure(const Vec3& player, const BreakableSystem& breakables);
    bool givesWay(uint32_t model, uint32_t newcomer, const DebrisPool& piles) const;
    int victim(const DebrisPool& piles, uint32_t newcomer) const;  // -1: none
    uint32_t need(uint32_t model) const;
    bool fits(uint32_t model, const DebrisPool& piles) const;
    void evict(uint32_t model, bool then_bad);  // Resident -> Pending (freed by releasePending)
    void finishRead(const DebrisPool& piles, Renderer* r);
    void startRead(const DebrisPool& piles);
    void* storage(uint32_t model) const { return storage_ + size_t(model) * stride_; }
    void dropBlock();

    const BreakableTable* table_ = nullptr;
    DebrisPort* port_ = nullptr;
    Entry* entries_ = nullptr;
    uint8_t* storage_ = nullptr;
    size_t stride_ = 0;
    uint8_t* block_ = nullptr;
    int32_t reading_ = -1;
    uint32_t clock_ = 0;
    float now_ = 0, retry_at_ = 0;
};

}  // namespace ds::runtime
