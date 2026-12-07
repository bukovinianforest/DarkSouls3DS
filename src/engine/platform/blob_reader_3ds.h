// Background SD reader for scene blobs (one job at a time, plus a short queue behind a blob job).
//
// Threading rules: the worker runs on the application core at a lower priority than the main thread,
// so it only gets CPU while the main thread waits for the GPU/vsync, and it mostly sleeps inside FS
// requests anyway. Between submit() and the poll() that reports completion, the destination buffer
// and the job fields belong to the worker; completion is published with a release store and observed
// with an acquire load. The worker only reads immutable scene metadata. A blob is read in parts of
// kPartBytes; requestStop() (an atomic flag, any time) ends the job at the next part boundary with
// the stopped state, after which resume() continues it at the stopped offset. Each blob read is marked in
// IoActivity and timed: readStats() splits them into reads during the log writer's I/O and the rest
// (overlap, not cause). Queued jobs (enqueue) run after the job they follow, each with its own state
// published the same way; the worker reads them in the same wait of the main thread when it can.
#pragma once

#include <3ds.h>

#include <atomic>
#include <cstdio>

#include "../scene/scene.h"

namespace ds {

class ThreadedBlobReader : public BlobReader {
public:
    bool start(const char* scene_path);
    void stop();
    bool stopWorker(uint64_t timeout_ns);
    bool workerJoined() const { return !thread_ && last_join_ == 0; }
    Result lastJoinResult() const { return last_join_; }
    ~ThreadedBlobReader() override { stop(); }

    bool submit(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc) override;
    bool resume(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc,
                uint32_t offset) override;
    void requestStop() override { stop_.store(true, std::memory_order_release); }
    uint32_t stoppedAt() const override { return stopped_at_; }
    bool submitFile(const TextureRead& read) override;
    uint32_t fileBytes() const override { return file_bytes_; }
    bool fileUsedFallback() const override { return file_used_fallback_; }
    int poll() override;
    void wait() override;
    bool enqueue(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc) override;
    int pollQueued(uint32_t index) override;
    LoadError queuedError(uint32_t index) const override { return index < kQueueJobs ? queue_[index].error : LoadError::BadReference; }
    LoadError error() const override { return error_; }
    float lastJobMs() const { return last_job_ms_; }
    struct FileStats {
        uint32_t reads = 0, failed = 0;
        float max_ms = 0, total_ms = 0;
    };
    FileStats fileStats() const;  // any thread
    struct ReadStats {
        uint32_t reads = 0, with_writer = 0;
        float max_ms = 0, max_with_writer_ms = 0, total_ms = 0, total_with_writer_ms = 0;
    };
    ReadStats readStats() const;  // any thread

private:
    enum : uint32_t { kIdle = 0, kBusy = 1, kDone = 2, kFailed = 3, kStopped = 4 };
    static constexpr uint32_t kPartBytes = 128u << 10;  // the synchronous slice: a stop waits for one part
    static constexpr uint32_t kQueueJobs = 4;
    static void entry(void* self);
    void run();
    void readFile();
    // Reads one blob from `offset`, then checks it unless a stop ended it at a part boundary.
    LoadError readBlob(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc,
                       uint32_t offset, bool stoppable, bool* stopped);
    bool batchClosed() const;  // no job of the last batch is in flight or unreported

    Thread thread_ = nullptr;
    LightEvent wake_;
    FILE* file_ = nullptr;
    std::atomic<bool> quit_{false};
    Result last_join_ = 0;
    uint32_t state_ = kIdle;   // accessed with __atomic builtins
    // Job (written by submit before the release, read by the worker after waking)
    const SceneData* scene_ = nullptr;
    uint32_t cell_ = 0;
    int lod_ = 0;
    uint8_t* dst_ = nullptr;
    bool check_crc_ = true;
    uint32_t offset_ = 0;             // bytes of dst_ read by the stopped job this one continues
    uint32_t stopped_at_ = 0;         // written by the worker before kStopped
    std::atomic<bool> stop_{false};
    TextureRead file_job_{};          // path set: the current job reads this file
    uint32_t file_bytes_ = 0;
    bool file_used_fallback_ = false;
    std::atomic<uint32_t> file_reads_{0}, file_failed_{0}, file_max_us_{0}, file_total_100us_{0};
    LoadError error_ = LoadError::None;
    float last_job_ms_ = 0;
    // Queued blob jobs: each written by enqueue before the release of its state.
    struct QueuedJob {
        const SceneData* scene = nullptr;
        uint8_t* dst = nullptr;
        uint32_t cell = 0;
        int lod = 0;
        bool check_crc = true;
        LoadError error = LoadError::None;  // written by the worker before the state
        uint32_t state = kIdle;             // accessed with __atomic builtins
    } queue_[kQueueJobs];
    uint32_t queue_count_ = 0;  // jobs enqueued in this batch; __atomic, written by the scene thread
    bool batch_open_ = false;   // scene thread only: a submit() opened a batch not yet fully reported
    // written by the worker: [0] reads without writer I/O, [1] with
    std::atomic<uint32_t> reads_[2] = {}, max_us_[2] = {}, total_100us_[2] = {};
};

}  // namespace ds
