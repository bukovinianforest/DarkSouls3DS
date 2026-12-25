#pragma once
// The thread that reads a waking model's files while the game goes on (actor_residency.h). The HOST has none: kThread is
// false there and the caller does the work itself, in the same call. A test with DS_WAKE_WORKER_HOST_THREAD gets one.
#ifdef __3DS__
#include "engine/platform/task_thread_3ds.h"
#elif defined(DS_WAKE_WORKER_HOST_THREAD)
#include <atomic>
#include <thread>
#endif
namespace ds::runtime {
#ifdef __3DS__
struct WakeWorker : TaskThread { static constexpr bool kThread=true; };
#elif defined(DS_WAKE_WORKER_HOST_THREAD)
class WakeWorker {
public:
    static constexpr bool kThread=true;
    using Task=void (*)(void*);
    ~WakeWorker(){stop();}
    bool run(Task task,void* context) {
        if(busy())return false;
        stop();busy_.store(true,std::memory_order_release);
        thread_=std::thread([this,task,context]{here_=true;task(context);busy_.store(false,std::memory_order_release);});
        return true;
    }
    bool busy()const{return busy_.load(std::memory_order_acquire);}
    void wait()const{while(busy())std::this_thread::yield();}
    void stop(){if(thread_.joinable())thread_.join();}
    static bool here(){return here_;}
private:
    inline static thread_local bool here_=false;
    std::thread thread_;std::atomic<bool> busy_{false};
};
#else
struct WakeWorker {
    static constexpr bool kThread=false;
    using Task=void (*)(void*);
    bool run(Task,void*){return false;}
    bool busy()const{return false;}
    void wait()const{}
    void stop(){}
    static bool here(){return false;}
};
#endif
} // namespace ds::runtime
