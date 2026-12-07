#pragma once
#include "progression_state.h"
#include <atomic>
namespace ds::gameplay {
// One frame-loop producer / one filesystem consumer. Fixed capacity; a full queue asks the caller
// to retry the latest snapshot later. Successful revision is published only after file promotion.
class ProgressionSaveQueue {
public:
    bool init(const char* path);
    bool submit(const AsylumSaveData& data, uint32_t revision);
    bool serviceOne(); // consumer only
    bool serviceOne(const AsylumSaveCodec::FileTrace* trace); // optional consumer observation
    // Consumer only, after the producer has sealed the queue. The final snapshot
    // supersedes queued (not in-flight) revisions without running gameplay again.
    void discardPending();
    bool commit(const AsylumSaveData&, uint32_t revision, const AsylumSaveCodec::FileTrace*);
    bool pending() const { return read_.load(std::memory_order_acquire)!=write_.load(std::memory_order_acquire); }
    uint32_t writtenRevision() const { return written_.load(std::memory_order_acquire); }
    uint32_t failures() const { return failures_.load(std::memory_order_acquire); }
    AsylumSaveCodec::SaveStage lastStage() const { return AsylumSaveCodec::SaveStage(stage_.load(std::memory_order_relaxed)); }
    int lastError() const { return error_.load(std::memory_order_relaxed); }
private:
    struct Job { AsylumSaveData data; uint32_t revision=0; } jobs_[3];
    char path_[256]{};
    std::atomic<unsigned> read_{0},write_{0};
    std::atomic<uint32_t> written_{0},failures_{0};
    std::atomic<int> error_{0};
    std::atomic<uint8_t> stage_{0};
};
} // namespace ds::gameplay
