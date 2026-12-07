#include "blob_reader_3ds.h"

#include "blob_queue_step.h"
#include "io_activity.h"
#include "io_trace.h"

// Host tests build this file with a pause of their own between a queue pass's two loads.
#ifndef DS_QUEUED_STEP_PAUSE
#define DS_QUEUED_STEP_PAUSE NoQueuedStepPause
#endif

namespace ds {

bool ThreadedBlobReader::start(const char* scene_path) {
    if (thread_ || file_) return false;
    quit_.store(false, std::memory_order_relaxed); // a reader can be started again after stop
    __atomic_store_n(&state_, uint32_t(kIdle), __ATOMIC_RELAXED);
    last_join_ = 0;
    file_ = fopen(scene_path, "rb");
    if (!file_) return false;
    LightEvent_Init(&wake_, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    // Lower priority (higher number) than the main thread, same core (core 1 is mostly unavailable
    // to applications on the Old 3DS).
    thread_ = threadCreate(entry, this, 16 * 1024, prio + 1, -2, false);
    if (!thread_) {
        fclose(file_);
        file_ = nullptr;
        return false;
    }
    return true;
}

void ThreadedBlobReader::stop() {
    if (!stopWorker(U64_MAX)) return;
    if (file_) fclose(file_);
    file_ = nullptr;
}

bool ThreadedBlobReader::stopWorker(uint64_t timeout_ns) {
    if (!thread_) return last_join_ == 0;
    quit_.store(true, std::memory_order_release);
    LightEvent_Signal(&wake_);
    last_join_ = threadJoin(thread_, timeout_ns);
    if (last_join_ != 0) return false;
    threadFree(thread_);
    thread_ = nullptr;
    return true;
}

bool ThreadedBlobReader::submit(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc) {
    if (!resume(scene, cell, lod, dst, check_crc, 0)) return false;
    batch_open_ = true;
    return true;
}

bool ThreadedBlobReader::batchClosed() const {
    if (__atomic_load_n(&state_, __ATOMIC_ACQUIRE) != kIdle) return false;
    for (uint32_t i = 0; i < queue_count_; ++i)
        if (__atomic_load_n(&queue_[i].state, __ATOMIC_ACQUIRE) != kIdle) return false;
    return true;
}

bool ThreadedBlobReader::enqueue(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc) {
    if (!thread_ || !batch_open_ || queue_count_ == kQueueJobs || batchClosed()) return false;
    QueuedJob& j = queue_[queue_count_];
    j.scene = scene;
    j.dst = dst;
    j.cell = cell;
    j.lod = lod;
    j.check_crc = check_crc;
    j.error = LoadError::None;
    __atomic_store_n(&j.state, uint32_t(kBusy), __ATOMIC_RELEASE);
    __atomic_store_n(&queue_count_, queue_count_ + 1, __ATOMIC_RELEASE);
    LightEvent_Signal(&wake_);
    return true;
}

int ThreadedBlobReader::pollQueued(uint32_t index) {
    if (index >= queue_count_) return -1;
    const uint32_t s = __atomic_load_n(&queue_[index].state, __ATOMIC_ACQUIRE);
    if (s == kBusy) return 0;
    __atomic_store_n(&queue_[index].state, uint32_t(kIdle), __ATOMIC_RELAXED);
    return s == kDone ? 1 : -1;
}

bool ThreadedBlobReader::resume(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst, bool check_crc,
                                uint32_t offset) {
    if (!thread_ || !batchClosed()) return false;
    if (offset > scene->cells[cell].blob_size[lod]) return false;
    batch_open_ = false;
    __atomic_store_n(&queue_count_, 0u, __ATOMIC_RELAXED);  // published by the release store below
    scene_ = scene;
    cell_ = cell;
    lod_ = lod;
    dst_ = dst;
    check_crc_ = check_crc;
    offset_ = offset;
    stop_.store(false, std::memory_order_relaxed);  // published by the release store below
    file_job_ = TextureRead();
    __atomic_store_n(&state_, uint32_t(kBusy), __ATOMIC_RELEASE);
    LightEvent_Signal(&wake_);
    return true;
}

bool ThreadedBlobReader::submitFile(const TextureRead& read) {
    if (!thread_ || !read.path || !read.buffer || !batchClosed()) return false;
    batch_open_ = false;
    __atomic_store_n(&queue_count_, 0u, __ATOMIC_RELAXED);
    file_job_ = read;
    stop_.store(false, std::memory_order_relaxed);
    file_bytes_ = 0;
    file_used_fallback_ = false;
    __atomic_store_n(&state_, uint32_t(kBusy), __ATOMIC_RELEASE);
    LightEvent_Signal(&wake_);
    return true;
}

int ThreadedBlobReader::poll() {
    uint32_t s = __atomic_load_n(&state_, __ATOMIC_ACQUIRE);
    if (s == kBusy) return 0;
    __atomic_store_n(&state_, uint32_t(kIdle), __ATOMIC_RELAXED);
    if (s == kDone) return 1;
    if (s == kStopped) return 2;
    if (s == kIdle) error_ = LoadError::BadReference;  // poll without a job
    return -1;
}

void ThreadedBlobReader::wait() {
    for (uint32_t i = 0;;) {
        if (__atomic_load_n(&state_, __ATOMIC_ACQUIRE) == kBusy) {
            svcSleepThread(500000);  // 0.5 ms
        } else if (i < __atomic_load_n(&queue_count_, __ATOMIC_RELAXED)) {
            if (__atomic_load_n(&queue_[i].state, __ATOMIC_ACQUIRE) == kBusy) svcSleepThread(500000);
            else ++i;
        } else {
            return;
        }
    }
}

ThreadedBlobReader::ReadStats ThreadedBlobReader::readStats() const {
    ReadStats s;
    const std::memory_order r = std::memory_order_relaxed;
    s.reads = reads_[0].load(r) + reads_[1].load(r);
    s.with_writer = reads_[1].load(r);
    const uint32_t m0 = max_us_[0].load(r), m1 = max_us_[1].load(r);
    s.max_ms = float(m0 > m1 ? m0 : m1) / 1000.0f;
    s.max_with_writer_ms = float(m1) / 1000.0f;
    s.total_ms = float(total_100us_[0].load(r) + total_100us_[1].load(r)) / 10.0f;
    s.total_with_writer_ms = float(total_100us_[1].load(r)) / 10.0f;
    return s;
}

ThreadedBlobReader::FileStats ThreadedBlobReader::fileStats() const {
    FileStats s;
    const std::memory_order r = std::memory_order_relaxed;
    s.reads = file_reads_.load(r);
    s.failed = file_failed_.load(r);
    s.max_ms = float(file_max_us_.load(r)) / 1000.0f;
    s.total_ms = float(file_total_100us_.load(r)) / 10.0f;
    return s;
}

void ThreadedBlobReader::entry(void* self) { static_cast<ThreadedBlobReader*>(self)->run(); }

void ThreadedBlobReader::readFile() {
    const u64 t0 = svcGetSystemTick();
    const IoActivity::Mark mark = IoActivity::mark();
    IoActivity::begin(kIoGeometry);
    FILE* f = fopen(file_job_.path, "rb");
    bool used_fallback = false;
    if (!f && file_job_.fallback) {
        f = fopen(file_job_.fallback, "rb");
        used_fallback = f != nullptr;
    }
    size_t bytes = 0;
    bool ok = false;
    if (f) {
        bytes = fread(file_job_.buffer, 1, file_job_.capacity, f);
        // A file that does not fit is not an error: the main thread's normal path loads it.
        ok = bytes > 0 && !ferror(f) && fgetc(f) == EOF && feof(f);
        fclose(f);
    }
    IoActivity::end(kIoGeometry);
    const u64 end_ticks = svcGetSystemTick();
    IoTrace::record(kIoGeometry, kIoRead, uint64_t(double(t0) * 1e6 / double(SYSCLOCK_ARM11)),
                    uint64_t(double(end_ticks) * 1e6 / double(SYSCLOCK_ARM11)), file_job_.capacity,
                    ok ? bytes : 0, ok, IoActivity::overlap(mark));
    const uint32_t us = uint32_t((end_ticks - t0) / (SYSCLOCK_ARM11 / 1000000));
    const std::memory_order r = std::memory_order_relaxed;  // one writer: load + store
    file_reads_.store(file_reads_.load(r) + 1, r);
    if (!ok) file_failed_.store(file_failed_.load(r) + 1, r);
    file_total_100us_.store(file_total_100us_.load(r) + (us + 50) / 100, r);
    if (us > file_max_us_.load(r)) file_max_us_.store(us, r);
    file_bytes_ = ok ? uint32_t(bytes) : 0;
    file_used_fallback_ = ok && used_fallback;
    error_ = ok ? LoadError::None : LoadError::ReadFailed;
    last_job_ms_ = float(end_ticks - t0) / float(SYSCLOCK_ARM11 / 1000);
    __atomic_store_n(&state_, uint32_t(ok ? kDone : kFailed), __ATOMIC_RELEASE);
}

LoadError ThreadedBlobReader::readBlob(const SceneData* scene, uint32_t cell, int lod, uint8_t* dst,
                                       bool check_crc, uint32_t offset, bool stoppable, bool* stopped) {
    u64 t0 = svcGetSystemTick();
    const dsf::Cell& c = scene->cells[cell];
    uint32_t size = c.blob_size[lod];
    const IoActivity::Mark mark = IoActivity::mark();
    IoActivity::begin(kIoGeometry);
    LoadError err = LoadError::None;
    uint32_t done = offset;
    *stopped = false;
    while (done < size) {
        if (stoppable && stop_.load(std::memory_order_acquire)) {
            *stopped = true;
            break;
        }
        const uint32_t n = size - done < kPartBytes ? size - done : kPartBytes;
        err = readAt(file_, c.blob_offset[lod] + done, dst + done, n);
        if (err != LoadError::None) break;
        done += n;
    }
    IoActivity::end(kIoGeometry);
    const uint64_t end_ticks=svcGetSystemTick();
    IoTrace::record(kIoGeometry,kIoRead,uint64_t(double(t0)*1e6/double(SYSCLOCK_ARM11)),
                    uint64_t(double(end_ticks)*1e6/double(SYSCLOCK_ARM11)),size - offset,
                    err==LoadError::None?done - offset:0,err==LoadError::None,IoActivity::overlap(mark));
    const int k = IoActivity::overlap(mark) & (1u << kIoWriter) ? 1 : 0;
    const uint32_t us = uint32_t((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000000));
    const std::memory_order r = std::memory_order_relaxed;  // one writer: load + store
    reads_[k].store(reads_[k].load(r) + 1, r);
    total_100us_[k].store(total_100us_[k].load(r) + (us + 50) / 100, r);
    if (us > max_us_[k].load(r)) max_us_[k].store(us, r);
    if (*stopped) {  // between parts, so err is None; the scene parks the job
        stopped_at_ = done;
        return err;
    }
    if (err == LoadError::None && check_crc && crc32(dst, size) != c.blob_crc32[lod]) err = LoadError::CrcMismatch;
    if (err == LoadError::None) err = validateCellBlob(*scene, cell, lod, dst, size, false);
    return err;
}

void ThreadedBlobReader::run() {
    while (true) {
        LightEvent_Wait(&wake_);
        if (quit_.load(std::memory_order_acquire)) break;
        if (__atomic_load_n(&state_, __ATOMIC_ACQUIRE) == kBusy) {
            if (file_job_.path) {
                readFile();
            } else {
                const u64 t0 = svcGetSystemTick();
                bool stopped = false;
                const LoadError err = readBlob(scene_, cell_, lod_, dst_, check_crc_, offset_, true, &stopped);
                last_job_ms_ = float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000);
                if (!stopped) error_ = err;
                __atomic_store_n(&state_, uint32_t(stopped ? kStopped : err == LoadError::None ? kDone : kFailed),
                                 __ATOMIC_RELEASE);
            }
        }
        // Queued jobs, in order, after the job they follow. A job is the worker's from the release of
        // its state to its own release of the result; the scene thread reuses a slot only after
        // pollQueued() has reported it and a new batch has started.
        for (uint32_t q = 0; q < __atomic_load_n(&queue_count_, __ATOMIC_ACQUIRE); ++q) {
            // The main thread can run anywhere in a pass (it has the higher priority) and start the
            // next batch: its head job goes first, in the next pass (queuedStep).
            QueuedJob& j = queue_[q];
            const QueuedStep step = queuedStep<DS_QUEUED_STEP_PAUSE>(&j.state, &state_, kBusy, q);
            if (step == QueuedStep::Yield) break;
            if (step == QueuedStep::Skip) continue;
            bool stopped = false;
            j.error = readBlob(j.scene, j.cell, j.lod, j.dst, j.check_crc, 0, false, &stopped);
            __atomic_store_n(&j.state, uint32_t(j.error == LoadError::None ? kDone : kFailed), __ATOMIC_RELEASE);
        }
    }
}

}  // namespace ds
