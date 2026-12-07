#pragma once
#include <3ds.h>
#include "save_queue.h"
namespace ds::gameplay {
// Small gameplay save worker; the accepted logging AsyncWriter remains unchanged.
class ProgressionSaveWorker {
public:
    ~ProgressionSaveWorker();
    bool start(const char* path);
    bool submit(const AsylumSaveData& data,uint32_t revision);
    // Seal once from the sole producer. This reserved snapshot is admitted even
    // when the ordinary queue is full; all subsequent submissions are rejected.
    bool seal(const AsylumSaveData&, uint32_t revision);
    bool finalStored() const;
    uint32_t writtenRevision() const;
    uint32_t failures() const;
    int lastError() const;
    AsylumSaveCodec::SaveStage lastStage() const;
    bool stop(uint64_t timeout_ns=5000000000ULL);
private:
    struct State {
        ProgressionSaveQueue queue;
        LightEvent wake;
        std::atomic<bool> quit{false};
        AsylumSaveData final_snapshot{};
        uint32_t final_revision=0;
        bool final_requested=false; // published by quit's release/acquire
        std::atomic<bool> final_stored{false};
        Thread thread=nullptr;
    };
    static void entry(void* opaque);
    State* state_=nullptr;
};
} // namespace ds::gameplay
