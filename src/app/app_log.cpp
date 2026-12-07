#include "app_log.h"
#include "engine/platform/io_trace.h"
#include "session_logs.h"
namespace ds::app {
// The writer State outlives AppLog (including retained stdio adapters). Route
// late producers there so closeInput rejects/counts them; never dereference a
// destroyed AppLog or race its shutdown-owned stream_/started_ members.
namespace {
std::atomic<AsyncWriter*> active_writer{nullptr};
std::atomic<int> active_stream{-1};
}
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (auto* writer=active_writer.load(std::memory_order_acquire))
        writer->vprintLine(active_stream.load(std::memory_order_relaxed), fmt, ap);
    va_end(ap);
}

// REMO is transient CPU data. Keep normal-heap room for sounds.dsb (2.3 MiB in the
// ds3ds.log flushed at most 200 ms after a line. The CSVs are written in 32 KiB calls, one about every
// 9 s: with 4 KiB calls (console run 63) ambience and geometry reads waited up to 3.4 s behind the
// writer's calls (two ambience underruns), with 32 KiB calls (run 65) at most 0.9 s, without an
// underrun (one run each; docs/REPORT.md section 25). The log is the critical stream: the last 64 KiB
// of the queue are kept for it, so when the card falls behind CSV rows are dropped first (host model
// of runs 54 and 62: docs/ENGINE_API.md, "Log and CSV output"). The profile and gameplay CSVs follow
// through openTextOutput (bulk).
void AppLog::start(const char* path) {
    startImpl(path,false);
}
void AppLog::startSession(const char* path) {
    startImpl(path,true);
}
void AppLog::startImpl(const char* path,bool session) {
    if (started_) return;
    setTextOutputFallback(!session);
    setDefaultWriter(nullptr);
    active_writer.store(nullptr, std::memory_order_release);
    // Session admission is optional. Keep gameplay, saves and map transitions
    // alive without creating a replacement file in an earlier session/root.
    if(!path || !*path) { path_[0]=0; return; }
    std::snprintf(path_,sizeof(path_),"%s",path);
    started_ = true;
    if (writer_.startBounded(256 * 1024, 32 * 1024, 100, 10000,session?64u*1024u*1024u:0)) {
        writer_.writer().setCriticalReserve(64 * 1024);
        stream_ = writer_.writer().open(path, 200, StreamClass::Critical);
        writer_.writer().setNoticeStream(stream_);
        setDefaultWriter(&writer_.writer());
        active_stream.store(stream_,std::memory_order_relaxed);
        active_writer.store(&writer_.writer(),std::memory_order_release);
    }
    if (stream_ < 0 && !session) {  // standalone legacy startup only
        if (FILE* f = fopen(path, session?"wx":"w")) {
            fputs("log: async writer unavailable (no memory); logging disabled\n", f);
            fclose(f);
        }
    }
}

// Ends the log with the writer's counters, then drains and closes the log and any CSV still open.
// Bounded threaded drain: 12 s total, shed queued bulk after 8 s. A call
// already inside the filesystem cannot be cancelled. A trailer alone cannot
// certify its own subsequent close: stopStatus() retains the actual join,
// close/flush results, queue occupancy and in-flight operation at timeout.
void AppLog::stop(uint32_t timeout_ms, uint32_t shed_after_ms) {
    if (!started_) {
        const auto previous=writer_.stopStatus();
        if(previous.attempted && !previous.joined)writer_.stop(timeout_ms,shed_after_ms);
        return;
    }
    setDefaultWriter(nullptr);
    if (stream_ >= 0) {
        const AsyncWriterStats st = writer_.writer().stats();
        const WriterThreadStats ts = writer_.threadStats();
        FsOpStats op[kFsOps];
        static const char* const users[]={"writer","ambience","geometry","music","save","voice"};
        static_assert(sizeof(users)/sizeof(users[0]) == kIoUsers, "I/O diagnostic user names");
        static const char* const operations[]={"open","seek","read","write","flush","close","cache","commit","remove","rename"};
        static_assert(sizeof(operations)/sizeof(operations[0]) == kIoOps, "I/O diagnostic operation names");
        for(unsigned u=0;u<kIoUsers;++u) {
            logf("io slow ring user=%s events=%lu capacity=%u last_end_ms=%lu (bounded tail, wall time only)",users[u],
                 (unsigned long)IoTrace::events(IoUser(u)),IoTrace::kEvents,(unsigned long)IoTrace::lastEndMs(IoUser(u)));
            for(unsigned k=0;k<kIoOps;++k) {
                const auto s=IoTrace::stats(IoUser(u),IoOp(k));if(!s.count)continue;
                logf("io wall summary user=%s op=%s calls=%lu failed=%lu requested=%lu completed=%lu max_us=%lu "
                     "total_100us=%lu buckets=%lu/%lu/%lu/%lu/%lu/%lu",users[u],operations[k],(unsigned long)s.count,
                     (unsigned long)s.failed,(unsigned long)s.requested,(unsigned long)s.completed,(unsigned long)s.max_us,
                     (unsigned long)s.total_100us,(unsigned long)s.buckets[0],(unsigned long)s.buckets[1],
                     (unsigned long)s.buckets[2],(unsigned long)s.buckets[3],(unsigned long)s.buckets[4],(unsigned long)s.buckets[5]);
            }
            for(unsigned j=0;j<IoTrace::kEvents;++j) {
                IoTrace::Event e;if(!IoTrace::event(IoUser(u),j,&e))continue;
                logf("io slow user=%s serial=%lu op=%s start_ms=%lu end_ms=%lu wall_us=%lu requested=%lu "
                     "completed=%lu ok=%u overlap=0x%lx",users[u],(unsigned long)e.serial,operations[e.op],
                     (unsigned long)e.start_ms,(unsigned long)e.end_ms,(unsigned long)e.elapsed_us,
                     (unsigned long)e.requested,(unsigned long)e.completed,unsigned(e.ok),(unsigned long)e.overlap);
            }
        }
        logf("writer timing semantics: busy_stretch_ms=%.3f service_call_max_ms=%.3f producer_lock_max_ms=%.3f "
             "cpu_time=UNKNOWN syscall_wall_includes_scheduling=1",ts.longest_busy_ms,ts.longest_pass_ms,writer_.producerWaitMaxMs());
        for (int i = 0; i < kFsOps; i++) op[i] = writer_.sink().opStats(i);
        logf("log: %lu records queued, %lu dropped, %lu lines cut, queue %lu of %lu bytes (peak %lu), %lu open and %lu "
             "write failures, writer %s (slowest pass %.1f ms), producer lock wait max %.3f ms",
             (unsigned long)st.records_queued, (unsigned long)st.records_dropped, (unsigned long)st.truncated,
             (unsigned long)st.queued_bytes, (unsigned long)st.capacity, (unsigned long)st.queue_high_water,
             (unsigned long)st.open_failures, (unsigned long)st.write_failures,
             writer_.threaded() ? "thread" : "none, written at exit", writer_.slowestServiceMs(),
             writer_.producerWaitMaxMs());
        logf("log writer: %lu critical dropped; fs calls: %lu writes %lu B (max %.1f ms, %lu over 250 ms), %lu flushes "
             "(max %.1f ms), %lu opens (max %.1f ms), %lu closes (max %.1f ms), %.0f ms in fs; busy %.0f ms (longest "
             "pass %.1f ms, max %lu records), asleep %.0f ms, late wake max %.1f ms (%lu over 20 ms), %lu reports",
             (unsigned long)st.critical_dropped, (unsigned long)op[kFsWrite].count, (unsigned long)op[kFsWrite].bytes,
             op[kFsWrite].max_us / 1000.0f,
             (unsigned long)(op[kFsWrite].buckets[4] + op[kFsWrite].buckets[5]), (unsigned long)op[kFsFlush].count,
             op[kFsFlush].max_us / 1000.0f, (unsigned long)op[kFsOpen].count, op[kFsOpen].max_us / 1000.0f,
             (unsigned long)op[kFsClose].count, op[kFsClose].max_us / 1000.0f, ts.fs_ms, ts.busy_ms,
             ts.longest_pass_ms, (unsigned long)ts.max_pass_records, ts.idle_ms, ts.late_wake_max_ms,
             (unsigned long)ts.late_wakes, (unsigned long)ts.reports);
        stream_ = -1;  // left open: stop() writes its "async writer: stopped:" line into it, then closes it
    }
    // On physical Old 3DS the SD sink has taken over 2.7 s for a single pass. Allow
    // a bounded drain after gameplay ends so the critical log trailer is preserved.
    writer_.stop(timeout_ms, shed_after_ms);
    if(writer_.stopStatus().joined)SessionLogs::completeLog(path_);
    started_ = false;
}

} // namespace ds::app
