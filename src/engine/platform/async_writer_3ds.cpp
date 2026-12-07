#include "async_writer_3ds.h"

#include <initializer_list>
#include <new>

namespace ds {

namespace {

constexpr std::memory_order kRelaxed = std::memory_order_relaxed;

uint32_t clockMs() { return uint32_t(AsyncWriterThread::clockUs() / 1000); }

void add100us(std::atomic<uint32_t>& a, uint64_t us) { a.store(a.load(kRelaxed) + uint32_t((us + 50) / 100), kRelaxed); }

void storeMax(std::atomic<uint32_t>& a, uint32_t v) {  // one writer
    if (v > a.load(kRelaxed)) a.store(v, kRelaxed);
}

}  // namespace

uint64_t AsyncWriterThread::clockUs() { return uint64_t(double(svcGetSystemTick()) * (1e6 / double(SYSCLOCK_ARM11))); }

void AsyncWriterThread::lockProducers(void* state) {
    State* s = static_cast<State*>(state);
    const uint64_t t0 = svcGetSystemTick();
    LightLock_Lock(&s->lock);
    const uint32_t waited = uint32_t(svcGetSystemTick() - t0);
    if (waited > s->wait_max_ticks.load(std::memory_order_relaxed))
        s->wait_max_ticks.store(waited, std::memory_order_relaxed);  // under the lock: no lost update
}

void AsyncWriterThread::unlockProducers(void* state) { LightLock_Unlock(&static_cast<State*>(state)->lock); }

bool AsyncWriterThread::reap(State* s) {
    if (s->thread) {
        if (threadJoin(s->thread, 0) != 0) return false;  // still inside a write
        threadFree(s->thread);
        s->thread = nullptr;
    }
    s->abandoned = false;
    s->writer.shutdown();
    s->sink.shutdown();
    return true;
}

bool AsyncWriterThread::start(uint32_t ring, uint32_t sink_buffer, uint32_t period_ms, uint32_t report_ms) {
    return startBounded(ring,sink_buffer,period_ms,report_ms,0);
}
bool AsyncWriterThread::startBounded(uint32_t ring,uint32_t sink_buffer,uint32_t period_ms,uint32_t report_ms,uint64_t bulk_bytes) {
    if (running()) return true;
    if (state_ && state_->abandoned && !reap(state_)) return false;  // one stuck writer at most
    stop_status_={};
    State* s = state_ ? state_ : new (std::nothrow) State;
    if (!s) return false;
    state_ = s;
    if (!s->sink.init(sink_buffer) || !s->writer.init(ring, &s->sink)) {
        s->writer.shutdown();
        s->sink.shutdown();
        return false;
    }
    s->sink.setClock(clockUs);
    s->sink.setSessionByteLimit(bulk_bytes);
    LightLock_Init(&s->lock);
    LightEvent_Init(&s->wake, RESET_ONESHOT);
    s->quit.store(false);
    s->wait_max_ticks.store(0);
    for (std::atomic<uint32_t>* c : {&s->longest_busy_us, &s->longest_pass_us, &s->passes, &s->max_pass_records,
                                     &s->busy_100us, &s->idle_100us, &s->late_max_us, &s->late_wakes, &s->reports})
        c->store(0);
    s->shed.store(false);
    s->period_ms = period_ms ? period_ms : 100;
    s->report_ms = report_ms;
    s->window = State::Window();
    s->window.t_ms = clockMs();
    s->writer.setWake(nullptr, nullptr);
    s->writer.setProducerLock(lockProducers, unlockProducers, s);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s->thread = threadCreate(entry, s, 16 * 1024, prio + 2 > 0x3F ? 0x3F : prio + 2, -2, false);
    if (!s->thread) {
        s->writer.closeInput();
        s->writer.shutdown();
        s->sink.shutdown();
        return false;
    }
    s->writer.setWake([](void* e) { LightEvent_Signal(static_cast<LightEvent*>(e)); }, &s->wake);
    stop_status_={};
    s->running = true;
    return true;
}

// One status line for the window since the previous one (counts and times are deltas, "max" are the
// window's maxima). Written straight into the notice stream by this thread.
void AsyncWriterThread::report(State* s, uint32_t now_ms) {
    State::Window& w = s->window;
    const AsyncWriterStats st = s->writer.stats();
    FsOpStats op[kFsOps];
    uint32_t op_max_us[kFsOps];
    for (int i = 0; i < kFsOps; i++) op[i] = s->sink.opStats(i);
    s->sink.takeWindowMax(op_max_us);
    const uint32_t fs = s->sink.fsTotal100us(), busy = s->busy_100us.load(kRelaxed), idle = s->idle_100us.load(kRelaxed);
    s->writer.notice(
        "async writer: report %lu.%lu s: queue %lu B (max %lu of %lu), written %lu records %lu B, dropped %lu (%lu "
        "critical); fs calls: %lu writes max %lu ms, %lu flushes max %lu ms, %lu opens max %lu ms, %lu closes max "
        "%lu ms, %lu ms in fs; busy %lu ms (longest %lu ms, max %lu records a pass), asleep %lu ms, late wake max "
        "%lu ms",
        (unsigned long)(now_ms / 1000), (unsigned long)(now_ms % 1000 / 100), (unsigned long)st.queued_bytes,
        (unsigned long)w.queue_max, (unsigned long)st.capacity, (unsigned long)(st.records_written - w.written),
        (unsigned long)(st.bytes_written - w.bytes), (unsigned long)(st.records_dropped - w.dropped),
        (unsigned long)(st.critical_dropped - w.critical), (unsigned long)(op[kFsWrite].count - w.ops[kFsWrite]),
        (unsigned long)(op_max_us[kFsWrite] / 1000), (unsigned long)(op[kFsFlush].count - w.ops[kFsFlush]),
        (unsigned long)(op_max_us[kFsFlush] / 1000), (unsigned long)(op[kFsOpen].count - w.ops[kFsOpen]),
        (unsigned long)(op_max_us[kFsOpen] / 1000), (unsigned long)(op[kFsClose].count - w.ops[kFsClose]),
        (unsigned long)(op_max_us[kFsClose] / 1000), (unsigned long)((fs - w.fs_100us) / 10),
        (unsigned long)((busy - w.busy_100us) / 10), (unsigned long)(w.busy_max_us / 1000),
        (unsigned long)w.pass_records_max, (unsigned long)((idle - w.idle_100us) / 10),
        (unsigned long)(w.late_max_us / 1000));
    s->reports.store(s->reports.load(kRelaxed) + 1, kRelaxed);
    w = State::Window();
    w.t_ms = now_ms;
    w.written = st.records_written;
    w.bytes = st.bytes_written;
    w.dropped = st.records_dropped;
    w.critical = st.critical_dropped;
    w.fs_100us = fs;
    w.busy_100us = busy;
    w.idle_100us = idle;
    for (int i = 0; i < kFsOps; i++) w.ops[i] = op[i].count;
}

void AsyncWriterThread::entry(void* state) {
    State* s = static_cast<State*>(state);
    uint64_t busy_since = clockUs();
    for (;;) {
        const bool quit = s->quit.load(std::memory_order_acquire);
        const uint32_t queued = s->writer.queuedBytes();
        if (queued > s->window.queue_max) s->window.queue_max = queued;
        const uint64_t t0 = clockUs();
        const uint32_t records = s->writer.service(uint32_t(t0 / 1000), false, kPassBytes);
        const bool backlog = s->writer.queuedBytes() > 0;  // after closeInput() it only shrinks
        if (quit && !backlog) {
            s->writer.service(clockMs(), true);
            s->writer.closeAll();
        }
        const uint64_t t1 = clockUs();
        add100us(s->busy_100us, t1 - t0);
        storeMax(s->longest_pass_us, uint32_t(t1 - t0));
        s->passes.store(s->passes.load(kRelaxed) + 1, kRelaxed);
        storeMax(s->max_pass_records, records);
        if (records > s->window.pass_records_max) s->window.pass_records_max = records;
        const uint32_t busy_us = uint32_t(t1 - busy_since);  // this stretch of work so far
        if (busy_us > s->window.busy_max_us) s->window.busy_max_us = busy_us;
        if (!quit && s->report_ms && uint32_t(t1 / 1000) - s->window.t_ms >= s->report_ms)
            report(s, uint32_t(t1 / 1000));  // also while behind: a backlog must not silence the reports
        if (backlog) continue;               // behind: the next pass right away
        storeMax(s->longest_busy_us, busy_us);
        if (quit) return;
        const uint32_t wait_ms = s->writer.nextFlushMs(clockMs(), s->period_ms);
        const uint64_t w0 = clockUs();
        const bool timed_out = LightEvent_WaitTimeout(&s->wake, int64_t(wait_ms ? wait_ms : 1) * 1000000) != 0;
        busy_since = clockUs();
        add100us(s->idle_100us, busy_since - w0);
        if (timed_out) {  // ready since the timeout: anything beyond it was spent waiting for the CPU
            const uint64_t slept = busy_since - w0, asked = uint64_t(wait_ms ? wait_ms : 1) * 1000;
            const uint32_t late = slept > asked ? uint32_t(slept - asked) : 0;
            storeMax(s->late_max_us, late);
            if (late > s->window.late_max_us) s->window.late_max_us = late;
            if (late > 20000) s->late_wakes.store(s->late_wakes.load(kRelaxed) + 1, kRelaxed);
        }
    }
}

bool AsyncWriterThread::stop(uint32_t timeout_ms, uint32_t shed_after_ms) {
    State* s = state_;
    if (!s || (!s->running && !s->abandoned)) return true;
    const uint64_t stop_start=clockUs();
    stop_status_={};stop_status_.attempted=true;stop_status_.timeout_ms=timeout_ms;
    stop_status_.shed_after_ms=shed_after_ms;
    const auto observe=[&](bool joined,Result result) {
        stop_status_.joined=joined;stop_status_.join_result=result;
        stop_status_.elapsed_ms=float(clockUs()-stop_start)/1000.0f;
        stop_status_.shed=s->shed.load(kRelaxed);stop_status_.timeouts=s->shutdown_timeouts;
        stop_status_.fs_operation=s->sink.currentOp(nullptr);stop_status_.fs_call_age_ms=fsCallAgeMs();
        stop_status_.buffered_bytes=s->sink.bufferedBytes();
        stop_status_.flush_in_progress=s->sink.flushing();
        stop_status_.storage_retained=!joined;
        stop_status_.close=s->writer.closeStatus();stop_status_.counters=s->writer.stats();
        stop_status_.classify();
    };
    if (s->running) {
        s->running = false;
        s->writer.closeInput();  // producers are rejected from here on
        s->quit.store(true, std::memory_order_release);
        LightEvent_Signal(&s->wake);
    }
    if (s->thread) {
        // threadJoin returns 0 once the thread ended; a timeout is a non-failure code, so compare to 0
        const bool shed = shed_after_ms < timeout_ms && !s->shed.load(kRelaxed);
        const auto remainingNs=[&](uint32_t deadline_ms) {
            const uint64_t elapsed=clockUs()-stop_start, deadline=uint64_t(deadline_ms)*1000;
            return elapsed<deadline ? (deadline-elapsed)*1000 : uint64_t(0);
        };
        Result r = threadJoin(s->thread, remainingNs(shed ? shed_after_ms : timeout_ms));
        if (r != 0 && shed) {  // out of time: bulk records go, the log and its trailer stay
            s->shed.store(true, kRelaxed);
            s->writer.setShedBulk(true);
            LightEvent_Signal(&s->wake);
            r = threadJoin(s->thread, remainingNs(timeout_ms));
        }
        if (r != 0) {
            if (!s->abandoned) s->shutdown_timeouts++;
            s->abandoned = true;  // still writing: leave it all alive (a later stop() waits again)
            observe(false,r);
            return false;
        }
        threadFree(s->thread);
        s->thread = nullptr;
    }
    s->abandoned = false;
    observe(true,0);
    s->writer.shutdown();
    s->sink.shutdown();
    return true;
}

WriterStopStatus AsyncWriterThread::stopStatus() const {
    auto result=stop_status_;
    if(result.attempted && state_) {
        // Rejections can still arrive via a retained FILE adapter after join.
        // Do not refresh consumer completion/operation evidence after a timeout:
        // it describes the deadline, not an unjoined worker's eventual state.
        const auto current=state_->writer.stats();
        result.counters.records_rejected=current.records_rejected;
        result.classify();
    }
    return result;
}

float AsyncWriterThread::slowestServiceMs() const {
    return state_ ? float(state_->longest_busy_us.load(kRelaxed)) / 1000.0f : 0.0f;
}

float AsyncWriterThread::producerWaitMaxMs() const {
    return state_ ? float(state_->wait_max_ticks.load(std::memory_order_relaxed)) / float(SYSCLOCK_ARM11 / 1000)
                  : 0.0f;
}

WriterThreadStats AsyncWriterThread::threadStats() const {
    WriterThreadStats r;
    if (!state_) return r;
    const State* s = state_;
    r.longest_busy_ms = float(s->longest_busy_us.load(kRelaxed)) / 1000.0f;
    r.longest_pass_ms = float(s->longest_pass_us.load(kRelaxed)) / 1000.0f;
    r.passes = s->passes.load(kRelaxed);
    r.max_pass_records = s->max_pass_records.load(kRelaxed);
    r.busy_ms = float(s->busy_100us.load(kRelaxed)) / 10.0f;
    r.idle_ms = float(s->idle_100us.load(kRelaxed)) / 10.0f;
    r.fs_ms = float(s->sink.fsTotal100us()) / 10.0f;
    r.late_wake_max_ms = float(s->late_max_us.load(kRelaxed)) / 1000.0f;
    r.late_wakes = s->late_wakes.load(kRelaxed);
    r.reports = s->reports.load(kRelaxed);
    r.shed = s->shed.load(kRelaxed);
    return r;
}

float AsyncWriterThread::fsCallAgeMs() const {
    if (!state_) return 0.0f;
    uint32_t since_ms = 0;
    if (state_->sink.currentOp(&since_ms) < 0) return 0.0f;
    const uint32_t now = clockMs();
    return now > since_ms ? float(now - since_ms) : 0.0f;
}

}  // namespace ds
