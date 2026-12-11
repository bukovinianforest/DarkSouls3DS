// Background reads of byte ranges of one file into caller buffers (pre-rendered cutscene frames).
//
// One worker thread on the application core, one priority below the main thread (as the geometry
// ThreadedBlobReader), reads requests in the order they were made. Slot rule: request(slot, ...)
// hands the slot's buffer to the worker until state(slot) reports Ready or Failed (acquire load of
// the worker's release store); the caller neither touches nor re-requests the slot before. At most
// one request per slot is in flight, so the FIFO never holds more than kSlots requests.
#pragma once

#include <3ds.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

namespace ds {

class SlotReader {
public:
    static constexpr uint32_t kSlots = 8;
    enum State : uint32_t { kIdle = 0, kPending = 1, kReady = 2, kFailed = 3 };
    struct Stats {
        uint32_t reads = 0, failed = 0, bytes = 0;
        float max_ms = 0, total_ms = 0;
    };
    ~SlotReader() { stop(); }
    bool start(const char* path);
    void stop();  // waits for the read in flight; the slots return to Idle
    bool running() const { return thread_ != nullptr; }
    // False: not running, slot out of range, or the slot's previous request is still in flight.
    bool request(uint32_t slot, uint32_t offset, uint32_t bytes, uint8_t* dst);
    State state(uint32_t slot) const {
        return slot < kSlots ? State(state_[slot].load(std::memory_order_acquire)) : kFailed;
    }
    Stats stats() const;  // any thread; the counters are relaxed

private:
    struct Job {
        uint32_t slot = 0, offset = 0, bytes = 0;
        uint8_t* dst = nullptr;
    };
    static void entry(void* self);
    void run();
    Thread thread_ = nullptr;
    LightEvent wake_;
    FILE* file_ = nullptr;
    std::atomic<bool> quit_{false};
    Job jobs_[kSlots];
    std::atomic<uint32_t> head_{0}, tail_{0};  // head: written by request(), tail: by the worker
    std::atomic<uint32_t> state_[kSlots]{};
    std::atomic<uint32_t> reads_{0}, failed_{0}, bytes_{0}, max_us_{0}, total_100us_{0};
};

}  // namespace ds
