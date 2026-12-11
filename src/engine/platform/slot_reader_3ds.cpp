#include "slot_reader_3ds.h"

namespace ds {

bool SlotReader::start(const char* path) {
    if (thread_ || file_) return false;
    file_ = fopen(path, "rb");
    if (!file_) return false;
    // Whole images go straight into the caller's buffer: no stdio buffer copy.
    setvbuf(file_, nullptr, _IONBF, 0);
    quit_.store(false, std::memory_order_relaxed);
    head_.store(0, std::memory_order_relaxed);
    tail_.store(0, std::memory_order_relaxed);
    for (auto& s : state_) s.store(kIdle, std::memory_order_relaxed);
    LightEvent_Init(&wake_, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    thread_ = threadCreate(entry, this, 8 * 1024, prio + 1, -2, false);
    if (!thread_) {
        fclose(file_);
        file_ = nullptr;
        return false;
    }
    return true;
}

void SlotReader::stop() {
    if (thread_) {
        quit_.store(true, std::memory_order_release);
        LightEvent_Signal(&wake_);
        threadJoin(thread_, U64_MAX);
        threadFree(thread_);
        thread_ = nullptr;
    }
    if (file_) fclose(file_);
    file_ = nullptr;
    for (auto& s : state_) s.store(kIdle, std::memory_order_relaxed);
}

bool SlotReader::request(uint32_t slot, uint32_t offset, uint32_t bytes, uint8_t* dst) {
    if (!thread_ || slot >= kSlots || !dst || state_[slot].load(std::memory_order_acquire) == kPending) return false;
    const uint32_t head = head_.load(std::memory_order_relaxed);
    if (head - tail_.load(std::memory_order_acquire) >= kSlots) return false;
    jobs_[head % kSlots] = Job{slot, offset, bytes, dst};
    state_[slot].store(kPending, std::memory_order_relaxed);
    head_.store(head + 1, std::memory_order_release);
    LightEvent_Signal(&wake_);
    return true;
}

SlotReader::Stats SlotReader::stats() const {
    const auto r = std::memory_order_relaxed;
    Stats s;
    s.reads = reads_.load(r);
    s.failed = failed_.load(r);
    s.bytes = bytes_.load(r);
    s.max_ms = float(max_us_.load(r)) / 1000.0f;
    s.total_ms = float(total_100us_.load(r)) / 10.0f;
    return s;
}

void SlotReader::entry(void* self) { static_cast<SlotReader*>(self)->run(); }

void SlotReader::run() {
    while (true) {
        LightEvent_Wait(&wake_);
        while (!quit_.load(std::memory_order_acquire)) {
            const uint32_t tail = tail_.load(std::memory_order_relaxed);
            if (tail == head_.load(std::memory_order_acquire)) break;
            const Job job = jobs_[tail % kSlots];
            const u64 t0 = svcGetSystemTick();
            const bool ok = fseek(file_, long(job.offset), SEEK_SET) == 0 &&
                            fread(job.dst, 1, job.bytes, file_) == job.bytes;
            const uint32_t us = uint32_t((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000000));
            const auto r = std::memory_order_relaxed;  // one writer: load + store
            reads_.store(reads_.load(r) + 1, r);
            if (!ok) failed_.store(failed_.load(r) + 1, r);
            else bytes_.store(bytes_.load(r) + job.bytes, r);
            total_100us_.store(total_100us_.load(r) + (us + 50) / 100, r);
            if (us > max_us_.load(r)) max_us_.store(us, r);
            state_[job.slot].store(ok ? kReady : kFailed, std::memory_order_release);
            tail_.store(tail + 1, std::memory_order_release);
        }
        if (quit_.load(std::memory_order_acquire)) break;
    }
}

}  // namespace ds
