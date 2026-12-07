// Host stand-in for the few libctru calls ds::AsyncWriterThread uses, so the console's writer thread
// code (src/engine/platform/async_writer_3ds.cpp) runs unchanged in the host tests under the
// sanitizers. Only this subset, with libctru's semantics where the writer depends on them:
// threadJoin returns 0 once the thread ended and a non-zero code on timeout (0x09401BFE, like
// svcWaitSynchronization); LightEvent RESET_ONESHOT clears when a wait returns; LightLock is not
// recursive. fake3ds::fail_thread_create makes threadCreate fail (the no-thread mode). Waits use
// system_clock deadlines: GCC 11's
// ThreadSanitizer does not intercept pthread_cond_clockwait (steady_clock waits) and then reports
// false double locks and races.
#pragma once
#include <cstring>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>

typedef int32_t s32;
typedef uint32_t u32;
typedef int64_t s64;
typedef uint64_t u64;
typedef u32 Handle;
typedef s32 Result;

#define R_FAILED(r) ((r)<0)
#define R_SUCCEEDED(r) ((r)>=0)
#define CUR_THREAD_HANDLE 0xFFFF8000
#define SYSCLOCK_ARM11 268111856ULL

enum ResetType { RESET_ONESHOT = 0, RESET_STICKY = 1, RESET_PULSE = 2 };

namespace fake3ds {
inline std::atomic<bool> fail_thread_create{false};
struct ProcessExit {};
inline std::atomic<unsigned> exit_order{0}, apt_exit_order{0}, process_exit_order{0};
inline std::atomic<bool> hold_apt_exit{false}, apt_exit_entered{false};
inline std::atomic<void*> last_created_thread{nullptr}; // test inspection only
template <class Pred>
bool waitFor(std::condition_variable& cv, std::unique_lock<std::mutex>& g, int64_t ns, Pred pred) {
    if (ns == INT64_MAX) { cv.wait(g, pred); return true; } // infinite libctru join, no deadline overflow
    return cv.wait_until(g, std::chrono::system_clock::now() + std::chrono::nanoseconds(ns), pred);
}
}  // namespace fake3ds

inline void aptExit() {
    fake3ds::apt_exit_order=++fake3ds::exit_order;
    fake3ds::apt_exit_entered=true;
    while(fake3ds::hold_apt_exit.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
[[noreturn]] inline void svcExitProcess() {
    fake3ds::process_exit_order=++fake3ds::exit_order;
    throw fake3ds::ProcessExit{}; // service stand-in only: keep the host fault fixture inspectable
}

namespace fake3ds {
inline uint8_t deliver_arg[0x300]{};
inline u64 deliver_sender=0;
inline bool deliver_received=false;
inline Result deliver_result=0;
inline unsigned receive_calls=0;
}
#ifndef MEDIATYPE_SD
#define MEDIATYPE_SD 1
#endif
namespace fake3ds {
inline uint8_t submitted_arg[0x300]{};
inline size_t submitted_size=0;
inline u64 chainloader_target=0;
inline unsigned submissions=0;
}
inline Result APT_GetProgramID(u64* out){*out=UINT64_C(0x000400000D53D300);return 0;}
inline void aptSetChainloader(u64 target,uint8_t){fake3ds::chainloader_target=target;}
inline void aptSetChainloaderArgs(const void* data,size_t size,const void*) {
    fake3ds::submitted_size=size<sizeof(fake3ds::submitted_arg)?size:sizeof(fake3ds::submitted_arg);
    std::memcpy(fake3ds::submitted_arg,data,fake3ds::submitted_size);++fake3ds::submissions;
}
inline Result APT_ReceiveDeliverArg(void* param,size_t size,void* hmac,u64* sender,bool* received) {
    ++fake3ds::receive_calls;
    if(fake3ds::deliver_result<0)return fake3ds::deliver_result;
    std::memcpy(param,fake3ds::deliver_arg,size<sizeof(fake3ds::deliver_arg)?size:sizeof(fake3ds::deliver_arg));
    if(hmac)std::memset(hmac,0,32);
    *sender=fake3ds::deliver_sender;*received=fake3ds::deliver_received;return 0;
}

struct LightLock {
    std::mutex m;
};
inline void LightLock_Init(LightLock*) {}
inline void LightLock_Lock(LightLock* l) { l->m.lock(); }
inline void LightLock_Unlock(LightLock* l) { l->m.unlock(); }

struct LightEvent {
    std::mutex m;
    std::condition_variable cv;
    bool signaled = false;
};
inline void LightEvent_Init(LightEvent* e, ResetType) {
    std::lock_guard<std::mutex> g(e->m);
    e->signaled = false;
}
inline void LightEvent_Signal(LightEvent* e) {
    {
        std::lock_guard<std::mutex> g(e->m);
        e->signaled = true;
    }
    e->cv.notify_all();
}
// 0: signaled, 1: timed out (libctru's return values)
inline int LightEvent_WaitTimeout(LightEvent* e, s64 timeout_ns) {
    std::unique_lock<std::mutex> g(e->m);
    const bool got = fake3ds::waitFor(e->cv, g, timeout_ns, [e] { return e->signaled; });
    e->signaled = false;
    return got ? 0 : 1;
}
inline void LightEvent_Wait(LightEvent* e) { (void)LightEvent_WaitTimeout(e, INT64_MAX); }
inline void svcSleepThread(s64 ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); }

struct FakeThread {
    std::thread thread;
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
};
typedef FakeThread* Thread;
typedef void (*ThreadFunc)(void*);

inline Thread threadCreate(ThreadFunc entry, void* arg, size_t, int, int, bool) {
    if (fake3ds::fail_thread_create.load()) return nullptr;
    FakeThread* t = new FakeThread;
    fake3ds::last_created_thread=t;
    t->thread = std::thread([t, entry, arg] {
        try { entry(arg); } catch(const fake3ds::ProcessExit&) {} // kernel-exit service stand-in only
        std::lock_guard<std::mutex> g(t->m);
        t->done = true;
        t->cv.notify_all();
    });
    return t;
}
inline Result threadJoin(Thread t, u64 timeout_ns) {
    std::unique_lock<std::mutex> g(t->m);
    if (!fake3ds::waitFor(t->cv, g, int64_t(timeout_ns > uint64_t(INT64_MAX) ? INT64_MAX : timeout_ns),
                          [t] { return t->done; }))
        return Result(0x09401BFE);
    g.unlock();
    t->thread.join();
    return 0;
}
inline void threadFree(Thread t) {  // libctru: only for a thread that ended
    if (t->thread.joinable()) t->thread.join();
    void* expected=t;
    fake3ds::last_created_thread.compare_exchange_strong(expected,nullptr);
    delete t;
}

inline Result svcGetThreadPriority(s32* out, Handle) {
    *out = 0x30;
    return 0;
}
inline u64 svcGetSystemTick() {
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count();
    return u64(double(ns) * (double(SYSCLOCK_ARM11) / 1e9));
}
