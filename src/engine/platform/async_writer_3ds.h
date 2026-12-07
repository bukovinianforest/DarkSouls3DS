// Writer thread for AsyncWriter on the console (ds3ds.log and the CSVs).
//
// Threading rules: the thread runs on the application core two priority levels below the thread
// that starts it (one below the blob reader and the ambience streamer), so it only gets CPU while
// those wait (GPU/vsync, FS requests). It sleeps on a LightEvent: producers wake it for control
// records and when the ring passes half full; otherwise it wakes at the next stream flush deadline or
// after `period_ms`. Producers serialise on a LightLock the thread never takes, so no producer ever
// waits for an SD write; the longest wait for that lock is measured (producerWaitMaxUs). Each SD write
// is at most one sink buffer; this bounds bytes per call, not its filesystem/scheduler wall time.
// While it is behind it works in passes of about kPassBytes of records, so between SD writes it can
// report drops and its status.
//
// Measurements (all taken on this thread; readers on other threads only load atomics): every file
// system call (FileSink: open, write, flush, close; durations and buckets), time in each state
// (asleep, working, inside a file system call), the longest stretch of work without sleeping
// ("longest busy", what earlier logs called the slowest pass), records per pass, and how late the
// thread woke after its sleep timed out. A late wake is time the thread was ready but not running:
// scheduling, not the card. File call durations include library/service waits and scheduler delay;
// late-wake observations alone cannot attribute that elapsed time to the SD card.
// With report_ms the thread writes one "async writer: report" line per period into the notice stream
// (past the ring, so it is never dropped while the log works); a long gap between reports is a stall.
//
// Lifetime: all state the thread touches (queue, sink and its files, lock, event, counters) lives in
// one heap State. Its working buffers are freed only after join; the State remains for late FILE adapters.
// A stop that times out keeps it all
// alive (and counts the timeout); at most one such block is kept: start() first collects a finished
// one, and refuses to start a second writer while the first is still stuck.
#pragma once

#include <3ds.h>

#include <atomic>

#include "async_writer.h"

namespace ds {

struct WriterThreadStats {
    float longest_busy_ms = 0;  // longest stretch of passes without sleeping
    float longest_pass_ms = 0;  // longest single service() call
    uint32_t passes = 0, max_pass_records = 0;
    float busy_ms = 0, idle_ms = 0, fs_ms = 0;  // fs_ms: inside open/write/close calls (part of busy_ms)
    float late_wake_max_ms = 0;                 // after a timed-out sleep
    uint32_t late_wakes = 0;                    // timed-out sleeps that woke over 20 ms late
    uint32_t reports = 0;
    bool shed = false;  // stop() ran out of time and shed bulk records
};

// Shutdown-owner snapshot, retained after buffers are released. "complete" is
// an observed join + drained/closed sink with a submitted trailer and no I/O
// errors OR reported losses. A timeout snapshot is INCOMPLETE, never a claim of
// final counters. A successful write/close is not fsync/power-loss durability.
struct WriterStopStatus {
    bool attempted=false, joined=false, complete=false, shed=false, finalized=false;
    bool storage_retained=false, flush_in_progress=false;
    Result join_result=0;
    uint32_t timeouts=0, timeout_ms=0, shed_after_ms=0;
    float elapsed_ms=0, fs_call_age_ms=0;
    int fs_operation=-1;
    uint32_t buffered_bytes=0;
    WriterCloseStatus close{};
    AsyncWriterStats counters{};
    const char* completionName() const { return !attempted ? "UNKNOWN" : complete ? "COMPLETE" : "INCOMPLETE"; }
    uint64_t knownLostRecords() const {
        return uint64_t(counters.records_dropped) + counters.records_rejected +
            counters.records_discarded + counters.records_shed;
    }
    // Buffered records may be partly written on an I/O error: their exact lost
    // record count cannot be reconstructed from the pre-error submitted count.
    bool lostRecordsExact() const { return finalized && !counters.write_failures && !counters.open_failures; }
    void classify() {
        finalized=joined && close.finished() && !close.close_failed && !counters.queued_bytes &&
            !buffered_bytes && fs_operation<0 && !flush_in_progress;
        complete=finalized && !counters.open_failures && !counters.write_failures &&
            !knownLostRecords() && !counters.truncated;
    }
};

class AsyncWriterThread {
public:
    static constexpr uint32_t kPassBytes = 8 * 1024;
    // ring: queue bytes (power of two); sink_buffer: FileSink buffer per stream; report_ms: status
    // line period (0: none). false when memory is short or an earlier writer's thread is still stuck in
    // a write. If the worker cannot be created start fails before any producer
    // is installed. stop() never falls back to filesystem I/O on its caller.
    bool start(uint32_t ring, uint32_t sink_buffer, uint32_t period_ms = 100, uint32_t report_ms = 0);
    bool startBounded(uint32_t ring,uint32_t sink_buffer,uint32_t period_ms,uint32_t report_ms,uint64_t bulk_bytes);
    // Stops accepting records, then drains the ring, flushes and closes every stream and waits at
    // most timeout_ms for the thread. After shed_after_ms (if less than timeout_ms) records of bulk
    // streams still queued are discarded and counted (records_shed), so critical streams and the
    // trailer can still be written; with a responsive card the drain finishes before that.
    // true: the thread ended; the ring and the sink buffers are freed, the counters stay readable.
    // false: it did not finish (e.g. a hung SD write) and shutdownTimeouts() counts it. Nothing is
    // freed: the thread keeps its queue, sink and files until it ends or the process exits; producers
    // are rejected without waiting. Calling stop() again waits again (and frees once the thread
    // ended). At timeout a trailer may be missing OR already submitted before a blocked log close.
    // The state block itself is never freed: FILE adapters still open at exit (newlib closes them
    // after main) reach a writer that rejects everything.
    bool stop(uint32_t timeout_ms, uint32_t shed_after_ms = 0xFFFFFFFFu);
    bool running() const { return state_ && state_->running; }
    bool threaded() const { return state_ && state_->thread; }
    AsyncWriter& writer() { return state_->writer; }  // after a successful start(), also after stop()
    const FileSink& sink() const { return state_->sink; }
    float slowestServiceMs() const;  // the longest busy stretch (see WriterThreadStats)
    float producerWaitMaxMs() const;  // longest wait of a producer for the queue lock
    uint32_t shutdownTimeouts() const { return state_ ? state_->shutdown_timeouts : 0; }
    WriterStopStatus stopStatus() const; // shutdown owner only; includes subsequent rejected producers
    WriterThreadStats threadStats() const;  // any thread
    // Any thread, never blocks: how long the file system call in progress has run (0: none).
    float fsCallAgeMs() const;
    static uint64_t clockUs();  // the clock of every timing here (system ticks)

private:
    struct State {
        AsyncWriter writer;
        FileSink sink;
        Thread thread = nullptr;
        LightLock lock;
        LightEvent wake;
        std::atomic<bool> quit{false};
        std::atomic<uint32_t> wait_max_ticks{0};
        // thread-written counters, read by threadStats() (relaxed)
        std::atomic<uint32_t> longest_busy_us{0}, longest_pass_us{0}, passes{0}, max_pass_records{0};
        std::atomic<uint32_t> busy_100us{0}, idle_100us{0}, late_max_us{0}, late_wakes{0}, reports{0};
        uint32_t period_ms = 100, report_ms = 0;
        uint32_t shutdown_timeouts = 0;
        bool running = false;
        bool abandoned = false;  // stop() timed out: the thread may still use everything here
        std::atomic<bool> shed{false};
        // thread only: the previous report's totals and this report window's maxima
        struct Window {
            uint32_t t_ms = 0, written = 0, bytes = 0, dropped = 0, critical = 0, fs_100us = 0;
            uint32_t busy_100us = 0, idle_100us = 0, ops[kFsOps] = {};
            uint32_t queue_max = 0, late_max_us = 0, busy_max_us = 0, pass_records_max = 0;
        } window;
    };
    static void entry(void* state);
    static void report(State* s, uint32_t now_ms);
    static void lockProducers(void* state);
    static void unlockProducers(void* state);
    bool reap(State* s);  // joins a finished abandoned thread and frees its buffers

    State* state_ = nullptr;
    WriterStopStatus stop_status_{};
};

}  // namespace ds
