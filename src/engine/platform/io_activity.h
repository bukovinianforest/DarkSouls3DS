// Which streaming threads are inside a file system call right now (diagnostics).
//
// The async writer, the ambience streamer and the geometry blob reader share one SD card. Each marks
// its calls here (begin / end: two relaxed atomic increments, no lock, no wait), and a thread that
// timed a read can ask which other users were busy at its start or started or ended a call during
// it. That records overlap, not cause: a slow read that overlapped a write may have been slow anyway.
// The causal test is an A/B run with the writer's I/O changed (docs/ENGINE_API.md, "Log and CSV
// output").
#pragma once

#include <atomic>
#include <cstdint>

namespace ds {

enum IoUser : uint32_t { kIoWriter = 0, kIoAmbience = 1, kIoGeometry = 2, kIoMusic = 3, kIoSave = 4, kIoVoice = 5, kIoUsers = 6 };

class IoActivity {
public:
    struct Mark {
        uint32_t seq[kIoUsers];
        uint32_t busy;  // bit per user
    };
    static void begin(IoUser u) {
        busy_[u].fetch_add(1, std::memory_order_relaxed);
        seq_[u].fetch_add(1, std::memory_order_relaxed);
    }
    static void end(IoUser u) {
        seq_[u].fetch_add(1, std::memory_order_relaxed);
        busy_[u].fetch_sub(1, std::memory_order_relaxed);
    }
    static Mark mark() {
        Mark m;
        m.busy = 0;
        for (uint32_t u = 0; u < kIoUsers; u++) {
            m.seq[u] = seq_[u].load(std::memory_order_relaxed);
            if (busy_[u].load(std::memory_order_relaxed)) m.busy |= 1u << u;
        }
        return m;
    }
    // Users (bit per IoUser) busy at `start` or with a call that began or ended since.
    static uint32_t overlap(const Mark& start) {
        uint32_t mask = start.busy;
        for (uint32_t u = 0; u < kIoUsers; u++)
            if (seq_[u].load(std::memory_order_relaxed) != start.seq[u]) mask |= 1u << u;
        return mask;
    }

private:
    static inline std::atomic<uint32_t> busy_[kIoUsers] = {};
    static inline std::atomic<uint32_t> seq_[kIoUsers] = {};
};

}  // namespace ds
