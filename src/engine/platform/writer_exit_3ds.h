#pragma once
#include "async_writer_3ds.h"

namespace ds {
// A retained State protects C++ ownership, but returning through libctru's
// __libctru_exit would release the ENTIRE normal/linear heaps while an unjoined
// thread can still access them. On this failure path hand off through the
// already configured APT chainloader, then let the kernel terminate all threads
// atomically. No unmount, fclose, writer-buffer free, retry, or unbounded wait.
// APT itself contains indefinite IPC/thread waits in the pinned SDK. Run its
// existing handoff on a separate thread with a 200 ms owner deadline; on failure
// terminate the process directly (automatic agent return is then UNKNOWN).
// The report must be copied to APT before this call.
constexpr uint64_t kWriterExitHandoffNs=200000000;
inline void writerExitHandoff(void*) {
    aptExit();
    svcExitProcess();
}
inline void exitWithOutstandingWriter(const WriterStopStatus& status,bool handoff_requested=true) {
    if(status.attempted && !status.joined) {
        // No configured target/report: do not attempt an unrelated HOME/APT
        // path while a worker is live. Kernel termination preserves ownership.
        if(!handoff_requested)svcExitProcess();
        s32 priority=0x30;
        svcGetThreadPriority(&priority,CUR_THREAD_HANDLE);
        Thread handoff=threadCreate(writerExitHandoff,nullptr,16*1024,priority,-2,false);
        if(handoff && threadJoin(handoff,kWriterExitHandoffNs)==0)threadFree(handoff);
        // A failed thread creation or stuck APT must not reach __libctru_exit.
        // An unjoined handoff's stack is retained, just like the logger State.
        svcExitProcess();
    }
}
} // namespace ds
