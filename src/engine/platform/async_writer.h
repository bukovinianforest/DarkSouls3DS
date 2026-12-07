// Asynchronous text output (ds3ds.log, profile and gameplay CSVs) for code running in the frame loop.
//
// On the Old 3DS one SD write plus fflush blocks the calling thread for about a vsync, and a 64 KiB
// CSV buffer flush for 80-116 ms (console run 42). Producers here never touch the SD card: they copy
// a bounded record into a ring allocated once at init and return; one consumer (the writer thread,
// AsyncWriterThread on the console) drains the ring into a WriterSink and flushes each stream at its
// own interval.
//
// Rules:
// - Producers: any thread. They are serialised by the optional producer lock, never wait for the
//   consumer and never touch a file; a record that does not fit is dropped and counted
//   (records_dropped, bytes_dropped, and per stream), and the consumer writes a notice naming the
//   files into the notice stream (the text log), at most once per second while it is behind and once
//   it catches up. Control records (open, close, flush) may use a small reserve that data records
//   cannot, so a full ring of data does not lose a close. Streams have a class: bulk streams (CSV
//   rows, the default) cannot use the last setCriticalReserve() bytes of the ring, critical streams
//   (the text log) can, so when the card falls behind CSV rows are dropped first. A write() longer
//   than one record is queued whole or dropped whole (no torn line). After closeInput() (shutdown)
//   every producer call is rejected and counted (records_rejected).
// - Formatting is bounded: printLine() formats into kMaxRecord bytes on the caller's stack (longer
//   lines are cut and counted as truncated). No heap allocation after init() except the FILE adapter
//   (one fopencookie FILE and its stdio buffer per openFile()).
// - Consumer: one thread calls service(). A sink failure marks that stream failed; its later records
//   are discarded and counted, nothing is retried and no producer is affected. closeAll() ends the
//   notice stream with a trailer line ("async writer: stopped: ..."): a log without it is incomplete.
//   setShedBulk(true) (a shutdown running out of time) makes the consumer discard queued bulk
//   records instead of writing them (counted as shed). Buffered bulk close still precedes the trailer.
// - The consumer never takes the producer lock; the ring indices are published with release stores
//   and read with acquire loads.
#pragma once

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include <sys/types.h>

namespace ds {

// Where the consumer's bytes go. Called only on the consumer side, one stream id per open file.
class WriterSink {
public:
    virtual ~WriterSink() = default;
    virtual bool open(int stream, const char* path) = 0;
    virtual bool write(int stream, const void* data, uint32_t size) = 0;
    virtual bool flush(int stream) = 0;
    virtual bool close(int stream) = 0;  // flushes first
};

// Timing of one kind of file system call (FileSink): consumer-written, readable from any thread
// (relaxed: fields of one snapshot may come from different calls). Buckets: under 1, 10, 50, 250,
// 1000 ms and longer.
struct FsOpStats {
    static constexpr int kBuckets = 6;
    uint32_t count = 0;
    uint32_t total_100us = 0;  // summed duration in units of 0.1 ms (wraps after 119 hours)
    uint32_t max_us = 0;
    uint32_t bytes = 0;        // writes only
    uint32_t buckets[kBuckets] = {};
};
enum FsOp : int { kFsOpen = 0, kFsWrite = 1, kFsFlush = 2, kFsClose = 3, kFsOps = 4 };
// "open", "write", "flush", "close"
const char* fsOpName(int op);
// Index of the bucket for a duration.
int fsOpBucket(uint32_t us);

// Files written with POSIX open / write / close ("w" semantics, like fopen "w") through one
// consumer-owned buffer per stream, allocated once. Each buffer bounds the size of one SD write (a
// write holds the SD card, which the streaming threads share). Not stdio on purpose: newlib's exit()
// closes every FILE (_cleanup_r), which would pull a FILE from under a writer thread that a timed-out
// stop left running; descriptors are left alone until the process ends.
//
// Instrumentation: with a clock (setClock) every open, write and close system call and every flush
// is timed into FsOpStats (kFsWrite: each write call, whatever caused it; kFsFlush: a flush() that
// had bytes to write, its write calls included), the call in progress is published (currentOp, for
// a frame-loop reader that must not block) and each call is marked as writer I/O in IoActivity.
class FileSink : public WriterSink {
public:
    static constexpr int kStreams = 8;
    FileSink();
    bool init(uint32_t buffer_bytes);  // per stream; 0: unbuffered (one write call per record)
    // Consumer setup only, before starting its worker. Separate critical reserve
    // keeps a bulk quota exhaustion from consuming the final text-log budget.
    void setSessionByteLimit(uint64_t bytes) { byte_limit_=bytes;accepted_bulk_=accepted_critical_=0; }
    void shutdown();                   // closes open files (writing their buffers), frees the buffers
    ~FileSink() override { shutdown(); }
    bool open(int stream, const char* path) override;
    bool write(int stream, const void* data, uint32_t size) override;
    bool flush(int stream) override;
    bool close(int stream) override;

    // Microsecond clock for the timings (nullptr: none, the stats count calls only). Set before use.
    void setClock(uint64_t (*now_us)()) { clock_ = now_us; }
    FsOpStats opStats(int op) const;  // any thread
    // Longest call of each kind since the last takeWindowMax() (consumer side), then resets it.
    void takeWindowMax(uint32_t max_us[kFsOps]);
    uint32_t fsTotal100us() const;  // time spent in open, write and close calls (any thread)
    // The call in progress (any thread): its kind (-1: none) and its start on the clock in ms.
    int currentOp(uint32_t* since_ms) const;
    uint32_t bufferedBytes() const;  // consumer-owned bytes not yet passed to write(), atomic snapshot
    bool flushing() const { return flushing_.load(std::memory_order_acquire); }

protected:
    // ::write; tests override it to inject short, slow or failing writes. A short write is continued,
    // EINTR retried, any other error fails the stream.
    virtual ssize_t rawWrite(int fd, const void* data, size_t size);

private:
    struct AtomicOpStats {
        std::atomic<uint32_t> count{0}, total_100us{0}, max_us{0}, bytes{0};
        std::atomic<uint32_t> buckets[FsOpStats::kBuckets] = {};
    };
    bool drain(int stream);  // writes the buffered bytes
    bool writeAll(int fd, const char* p, uint32_t n);
    uint64_t begin(int op);
    void end(int op, uint64_t t0, uint32_t bytes, uint32_t requested = 0, bool ok = true);

    int fds_[kStreams];
    std::atomic<uint32_t> used_[kStreams] = {};
    char* buffers_ = nullptr;
    uint32_t buffer_bytes_ = 0;
    uint64_t byte_limit_=0,accepted_bulk_=0,accepted_critical_=0;
    bool critical_[kStreams]{};
    uint64_t (*clock_)() = nullptr;
    AtomicOpStats ops_[kFsOps];
    uint32_t window_max_us_[kFsOps] = {};  // consumer
    std::atomic<int> current_op_{-1};
    std::atomic<uint32_t> current_since_ms_{0};
    std::atomic<bool> flushing_{false};
};

// Which class of data a stream carries (see the rules at the top).
enum class StreamClass : uint8_t { Bulk = 0, Critical = 1 };

struct AsyncWriterStats {
    uint32_t capacity = 0;          // queue bytes (kept after shutdown)
    uint32_t queued_bytes = 0;      // queue occupancy now
    // producer side
    uint32_t records_queued = 0;
    uint32_t records_dropped = 0;   // ring full
    uint32_t bytes_dropped = 0;
    uint32_t critical_dropped = 0;  // of records_dropped: records of critical streams (log lines)
    uint32_t records_rejected = 0;  // after closeInput() or shutdown()
    uint32_t truncated = 0;         // printLine() lines cut at kMaxRecord
    uint32_t queue_high_water = 0;  // bytes
    // consumer side
    uint32_t records_written = 0;
    uint32_t bytes_written = 0;
    uint32_t records_discarded = 0;  // for a failed or unopened stream
    uint32_t records_shed = 0;       // bulk records discarded by setShedBulk (shutdown out of time)
    uint32_t bytes_shed = 0;
    uint32_t open_failures = 0;      // files that could not be created
    uint32_t write_failures = 0;     // sink write/flush/close errors
    uint32_t flushes = 0;
};

// Lifecycle evidence is independent of counters sampled before a drain. Bits are
// monotonic until init(); readers never block the consumer or touch a file.
struct WriterCloseStatus {
    bool input_closed=false, queue_drained=false, trailer_submitted=false, streams_closed=false;
    bool close_failed=false; // at least one stream close failed; never claim streams_closed in that case
    bool finished()const{return input_closed && queue_drained && trailer_submitted && streams_closed && !close_failed;}
};

class AsyncWriter {
public:
    static constexpr int kMaxStreams = FileSink::kStreams;
    static constexpr uint32_t kMaxRecord = 512;        // payload bytes; write() splits longer data
    static constexpr uint32_t kMaxPath = 160;
    static constexpr uint32_t kControlReserve = 1024;  // ring bytes only control records may use

    // capacity: power of two, >= 4 KiB, allocated once. The sink must outlive the writer. Resets the
    // counters and accepts records.
    bool init(uint32_t capacity_bytes, WriterSink* sink);
    void shutdown();  // consumer must have stopped; frees the ring (open streams are not closed)
    // Stop accepting records (the first step of a shutdown): queued records are still written, later
    // producer calls fail and are counted as rejected.
    void closeInput();
    ~AsyncWriter() { shutdown(); }
    bool initialized() const { return ring_ != nullptr; }

    // Producer lock (e.g. a LightLock on the console); without one there must be a single producer.
    void setProducerLock(void (*lock)(void*), void (*unlock)(void*), void* ctx);
    // Called by producers after queuing a control record or when the ring passes half full.
    void setWake(void (*wake)(void*), void* ctx);
    // Where drop and failure notices go (the text log); -1: nowhere.
    void setNoticeStream(int stream) { notice_stream_.store(stream, std::memory_order_relaxed); }
    // Ring bytes that only critical streams' data may use (default 0). Set before producers start.
    void setCriticalReserve(uint32_t bytes) { critical_reserve_ = bytes; }
    // Any thread: from now on the consumer discards queued records of bulk streams (counted as shed)
    // instead of writing them. For a shutdown running out of time; init() clears it.
    void setShedBulk(bool on) { shed_.store(on, std::memory_order_release); }

    // --- producer side ------------------------------------------------------------------------
    // Opens `path` ("w") on the consumer. flush_ms: flush the stream at most this long after its
    // first unflushed write (0: only when its sink buffer fills, on flush requests and on close).
    // Returns the stream id, -1 if no stream is free or the ring is full.
    int open(const char* path, uint32_t flush_ms, StreamClass cls = StreamClass::Bulk);
    void close(int stream);
    // Longer than kMaxRecord: split into records that are queued all or none.
    bool write(int stream, const void* data, uint32_t size);
    bool printLine(int stream, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
    bool vprintLine(int stream, const char* fmt, va_list ap);  // appends '\n'
    void requestFlush(int stream);  // -1: every stream
    // FILE* adapter for existing stdio code: line buffered (lines up to kLineBuffer bytes reach
    // write() whole), fclose closes the stream. Do not call setvbuf on it. nullptr if no stream is
    // free. A line that could not be queued (dropped or rejected) is a stdio write error: fprintf
    // fails, ferror() is set, later lines go on.
    static constexpr uint32_t kLineBuffer = 2048;
    FILE* openFile(const char* path, uint32_t flush_ms, StreamClass cls = StreamClass::Bulk);

    // --- consumer side (one thread) ---------------------------------------------------------------
    // Drains queued records (all of them, or until about max_bytes of records were processed, so a
    // caller that is behind gets control back between SD writes), writes notices, flushes streams
    // whose interval passed (all dirty streams with flush_all). Returns the records processed.
    uint32_t service(uint32_t now_ms, bool flush_all, uint32_t max_bytes = 0xFFFFFFFFu);
    // After the last service(): writes the trailer, then flushes and closes the streams left open
    // (bulk first so their failures reach the trailer, then the log), frees the slots.
    void closeAll();
    // Writes one line (a '\n' is appended) straight into the notice stream, past the ring: the writer
    // thread's status reports. Consumer side only.
    void notice(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
    // Milliseconds until the earliest pending interval flush, or `idle_ms` if nothing is dirty.
    uint32_t nextFlushMs(uint32_t now_ms, uint32_t idle_ms) const;

    // Any thread.
    AsyncWriterStats stats() const;
    WriterCloseStatus closeStatus() const;
    uint32_t queuedBytes() const;
    bool streamFailed(int stream) const;  // open, write or flush failed since the stream was opened
    uint32_t streamDropped(int stream) const;  // records dropped for this slot since init()

private:
    enum : uint8_t { kPad = 0, kData = 1, kOpen = 2, kClose = 3, kFlush = 4 };
    enum : uint8_t { kSlotFree = 0, kSlotOpen = 1, kSlotClosing = 2 };
    struct Header {
        uint16_t size;  // payload bytes
        uint8_t kind;
        uint8_t stream;
    };
    static constexpr uint32_t kHeader = sizeof(Header);
    struct Stream {  // consumer side
        bool open = false, failed = false, dirty = false;
        bool close_pending = false;  // a bulk close while shedding: closed by closeAll(), after the log
        StreamClass cls = StreamClass::Bulk;
        uint32_t flush_ms = 0, dirty_since = 0;
        char path[kMaxPath] = "";
    };
    static constexpr uint32_t kOpenHeader = 8;  // open record payload: flush_ms, class, 3 spare, path
    struct Cookie {
        AsyncWriter* writer;
        int stream;
    };

    bool push(uint8_t kind, int stream, const void* a, uint32_t na, const void* b, uint32_t nb);
    bool pushLocked(uint8_t kind, int stream, const void* a, uint32_t na, const void* b, uint32_t nb, bool* wake);
    uint32_t reserveFor(uint8_t kind, int stream) const;  // ring bytes a record of this kind must leave free
    void countDrop(int stream, uint32_t records, uint32_t bytes);
    void process(const Header& h, const uint8_t* payload, uint32_t now_ms);
    void fail(int stream, const char* what, std::atomic<uint32_t>* counter);
    void noticeDrops(uint32_t now_ms, bool force);
    void lock() const { if (lock_) lock_(lock_ctx_); }
    void unlock() const { if (unlock_) unlock_(lock_ctx_); }
    static ssize_t cookieWrite(void* cookie, const char* data, size_t size);
    static int cookieClose(void* cookie);

    enum : uint32_t { kInputClosed=1, kQueueDrained=2, kTrailerSubmitted=4, kStreamsClosed=8, kCloseFailed=16 };
    std::atomic<uint32_t> close_status_{0};
    uint8_t* ring_ = nullptr;
    uint32_t capacity_ = 0, mask_ = 0;
    WriterSink* sink_ = nullptr;
    std::atomic<uint32_t> head_{0};  // producers (under the lock), release
    std::atomic<uint32_t> tail_{0};  // consumer, release
    void (*lock_)(void*) = nullptr;
    void (*unlock_)(void*) = nullptr;
    void* lock_ctx_ = nullptr;
    void (*wake_)(void*) = nullptr;
    void* wake_ctx_ = nullptr;
    bool accepting_ = false;  // under the producer lock
    uint32_t critical_reserve_ = 0;
    StreamClass classes_[kMaxStreams] = {};  // producer side, set by open() under the lock
    std::atomic<int> notice_stream_{-1};
    std::atomic<bool> shed_{false};
    // Stream slots: taken by open(), marked closing by close(), freed by the consumer when it closed the file.
    std::atomic<uint8_t> in_use_[kMaxStreams] = {};
    Cookie cookies_[kMaxStreams] = {};
    Stream streams_[kMaxStreams];
    // counters (producer ones are written under the lock, consumer ones by the consumer)
    std::atomic<uint32_t> capacity_stat_{0};
    std::atomic<uint32_t> queued_{0}, dropped_{0}, bytes_dropped_{0}, rejected_{0}, truncated_{0}, high_water_{0};
    std::atomic<uint32_t> critical_dropped_{0}, stream_dropped_[kMaxStreams] = {};
    std::atomic<uint32_t> written_{0}, bytes_written_{0}, discarded_{0}, open_failures_{0}, failures_{0}, flushes_{0};
    std::atomic<uint32_t> shed_records_{0}, shed_bytes_{0};
    std::atomic<uint32_t> failed_mask_{0};  // bit per stream, set by the consumer
    // consumer: drops already reported, overall and per slot, and when the last notice was written
    uint32_t noticed_dropped_ = 0, noticed_stream_[kMaxStreams] = {}, last_notice_ms_ = 0;
    bool noticed_once_ = false;
};

// The writer that openTextOutput() uses (the app installs its AsyncWriterThread's writer; host tests
// and tools install none).
void setDefaultWriter(AsyncWriter* writer);
AsyncWriter* defaultWriter();
// Tools may use plain stdio without a writer. Gameplay sessions disable that
// fallback so missing/failed diagnostics never write synchronously or truncate
// an earlier file. An installed writer's rejected open always stays rejected.
void setTextOutputFallback(bool allowed);
// fopen(path, "w") for text written from the frame loop: through the default writer when one is
// installed (*queued = true; line buffered, do not setvbuf), otherwise a plain stdio file
// only when fallback is enabled (the default for standalone tools/tests).
FILE* openTextOutput(const char* path, uint32_t flush_ms, bool* queued);

}  // namespace ds
