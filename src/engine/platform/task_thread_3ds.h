#pragma once
#include <3ds.h>

#include <atomic>

namespace ds {

// One thread below the main thread's priority that runs one task at a time, for work that would hold a frame up: reads
// from the SD card above all. The task may use malloc and stdio; linear memory and VRAM have no lock and stay the main
// thread's. What a task touches is the thread's from run() until busy() has told false.
class TaskThread {
public:
    using Task = void (*)(void*);
    TaskThread() = default;
    ~TaskThread() { stop(); }
    TaskThread(const TaskThread&) = delete;
    TaskThread& operator=(const TaskThread&) = delete;

    // The first task starts the thread. False: a task still runs, or there is no thread (nothing was run).
    bool run(Task task, void* context);
    bool busy() const { return busy_.load(std::memory_order_acquire); }
    void wait() const;  // until the task that runs has ended
    void stop();        // after that task; a later run() starts the thread again
    // Whether the caller is a thread this process made (the main thread is none).
    static bool here() { return threadGetCurrent() != nullptr; }

private:
    static void entry(void* self);
    Thread thread_ = nullptr;
    LightEvent wake_{};
    std::atomic<bool> busy_{false}, quit_{false};
    Task task_ = nullptr;
    void* context_ = nullptr;
};

}  // namespace ds
