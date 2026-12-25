#include "task_thread_3ds.h"

namespace ds {

bool TaskThread::run(Task task, void* context) {
    if (busy()) return false;
    if (!thread_) {
        LightEvent_Init(&wake_, RESET_ONESHOT);
        quit_.store(false, std::memory_order_relaxed);
        s32 prio = 0x30;
        svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
        // Below the streamed world's reader (prio + 1): the ground is worth more than a character still out of sight.
        thread_ = threadCreate(entry, this, 16 * 1024, prio + 2 > 0x3F ? 0x3F : prio + 2, -2, false);
        if (!thread_) return false;
    }
    task_ = task;
    context_ = context;
    busy_.store(true, std::memory_order_release);
    LightEvent_Signal(&wake_);
    return true;
}

void TaskThread::wait() const {
    while (busy()) svcSleepThread(500000);  // 0.5 ms: the thread has the lower priority
}

void TaskThread::stop() {
    if (!thread_) return;
    quit_.store(true, std::memory_order_release);
    LightEvent_Signal(&wake_);
    threadJoin(thread_, U64_MAX);
    threadFree(thread_);
    thread_ = nullptr;
}

void TaskThread::entry(void* self) {
    auto& t = *static_cast<TaskThread*>(self);
    for (;;) {
        LightEvent_Wait(&t.wake_);
        if (t.busy()) {
            t.task_(t.context_);
            t.busy_.store(false, std::memory_order_release);
        }
        if (t.quit_.load(std::memory_order_acquire)) return;
    }
}

}  // namespace ds
