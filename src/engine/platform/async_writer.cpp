// fopencookie (newlib and glibc declare it for _GNU_SOURCE; g++ defines that only on Linux)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "async_writer.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "io_activity.h"
#include "io_trace.h"

namespace ds {

namespace {

constexpr std::memory_order kRelaxed = std::memory_order_relaxed;
constexpr std::memory_order kAcquire = std::memory_order_acquire;
constexpr std::memory_order kRelease = std::memory_order_release;

uint32_t align4(uint32_t n) { return (n + 3u) & ~3u; }

const char* baseName(const char* path) {
    const char* b = strrchr(path, '/');
    return b ? b + 1 : path;
}

void storeMax(std::atomic<uint32_t>& a, uint32_t v) {  // single writer
    if (v > a.load(kRelaxed)) a.store(v, kRelaxed);
}

std::atomic<AsyncWriter*> g_default_writer{nullptr};
std::atomic<bool> g_text_stdio_fallback{true};

}  // namespace

// --- FileSink -------------------------------------------------------------------------------------

const char* fsOpName(int op) {
    static const char* const kNames[kFsOps] = {"open", "write", "flush", "close"};
    return op >= 0 && op < kFsOps ? kNames[op] : "?";
}

int fsOpBucket(uint32_t us) {
    static const uint32_t kLimits[FsOpStats::kBuckets - 1] = {1000, 10000, 50000, 250000, 1000000};
    int b = 0;
    while (b < FsOpStats::kBuckets - 1 && us >= kLimits[b]) b++;
    return b;
}

FileSink::FileSink() {
    for (int& fd : fds_) fd = -1;
}

uint64_t FileSink::begin(int op) {
    const uint64_t t0 = clock_ ? clock_() : 0;
    if (op != kFsFlush) {
        current_since_ms_.store(uint32_t(t0 / 1000), kRelaxed);
        current_op_.store(op, kRelease);
        IoActivity::begin(kIoWriter);
    }
    return t0;
}

void FileSink::end(int op, uint64_t t0, uint32_t bytes, uint32_t requested, bool ok) {
    if (op != kFsFlush) {
        IoActivity::end(kIoWriter);
        current_op_.store(-1, kRelease);
    }
    const uint64_t end_us = clock_ ? clock_() : t0;
    const uint32_t us = uint32_t(end_us - t0);
    const IoOp kinds[kFsOps] = {kIoOpen, kIoWrite, kIoFlush, kIoClose};
    if (clock_) IoTrace::record(kIoWriter, kinds[op], t0, end_us, requested, bytes, ok);
    AtomicOpStats& o = ops_[op];  // one writer (the consumer): load + store, no read-modify-write
    o.count.store(o.count.load(kRelaxed) + 1, kRelaxed);
    o.total_100us.store(o.total_100us.load(kRelaxed) + (us + 50) / 100, kRelaxed);
    o.bytes.store(o.bytes.load(kRelaxed) + bytes, kRelaxed);
    storeMax(o.max_us, us);
    std::atomic<uint32_t>& b = o.buckets[fsOpBucket(us)];
    b.store(b.load(kRelaxed) + 1, kRelaxed);
    if (us > window_max_us_[op]) window_max_us_[op] = us;
}

FsOpStats FileSink::opStats(int op) const {
    FsOpStats r;
    if (op < 0 || op >= kFsOps) return r;
    const AtomicOpStats& o = ops_[op];
    r.count = o.count.load(kRelaxed);
    r.total_100us = o.total_100us.load(kRelaxed);
    r.max_us = o.max_us.load(kRelaxed);
    r.bytes = o.bytes.load(kRelaxed);
    for (int b = 0; b < FsOpStats::kBuckets; b++) r.buckets[b] = o.buckets[b].load(kRelaxed);
    return r;
}

void FileSink::takeWindowMax(uint32_t max_us[kFsOps]) {
    for (int op = 0; op < kFsOps; op++) {
        max_us[op] = window_max_us_[op];
        window_max_us_[op] = 0;
    }
}

uint32_t FileSink::fsTotal100us() const {
    return ops_[kFsOpen].total_100us.load(kRelaxed) + ops_[kFsWrite].total_100us.load(kRelaxed) +
           ops_[kFsClose].total_100us.load(kRelaxed);
}

int FileSink::currentOp(uint32_t* since_ms) const {
    const int op = current_op_.load(kAcquire);
    if (since_ms) *since_ms = current_since_ms_.load(kRelaxed);
    return op;
}

uint32_t FileSink::bufferedBytes() const {
    uint32_t bytes = 0;
    for (const auto& used : used_) bytes += used.load(kRelaxed);
    return bytes;
}

bool FileSink::init(uint32_t buffer_bytes) {
    shutdown();
    setSessionByteLimit(0);
    for (int op = 0; op < kFsOps; op++) {
        AtomicOpStats& o = ops_[op];
        for (std::atomic<uint32_t>* c : {&o.count, &o.total_100us, &o.max_us, &o.bytes}) c->store(0, kRelaxed);
        for (std::atomic<uint32_t>& b : o.buckets) b.store(0, kRelaxed);
        window_max_us_[op] = 0;
    }
    if (buffer_bytes) {
        buffers_ = static_cast<char*>(malloc(size_t(buffer_bytes) * kStreams));
        if (!buffers_) return false;
    }
    buffer_bytes_ = buffer_bytes;
    return true;
}

void FileSink::shutdown() {
    for (int s = 0; s < kStreams; s++) close(s);
    free(buffers_);
    buffers_ = nullptr;
    buffer_bytes_ = 0;
}

bool FileSink::open(int stream, const char* path) {
    if (stream < 0 || stream >= kStreams || !path) return false;
    close(stream);
    const char* name=std::strrchr(path,'/');name=name?name+1:path;
    critical_[stream]=!std::strcmp(name,"ds3ds.log");
    if(byte_limit_ && (critical_[stream]?accepted_critical_>=byte_limit_/8:accepted_bulk_>=byte_limit_))return false;
    const uint64_t t0 = begin(kFsOpen);
    fds_[stream] = ::open(path, O_WRONLY | O_CREAT | (byte_limit_?O_EXCL:O_TRUNC), 0644);
    end(kFsOpen, t0, 0, 0, fds_[stream] >= 0);
    return fds_[stream] >= 0;
}

ssize_t FileSink::rawWrite(int fd, const void* data, size_t size) { return ::write(fd, data, size); }

bool FileSink::writeAll(int fd, const char* p, uint32_t n) {
    while (n) {
        const uint64_t t0 = begin(kFsWrite);
        const ssize_t w = rawWrite(fd, p, n);
        end(kFsWrite, t0, w > 0 ? uint32_t(w) : 0, n, w > 0);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return false;
        p += w;
        n -= uint32_t(w);
    }
    return true;
}

bool FileSink::drain(int stream) {
    const uint32_t n = used_[stream].exchange(0, kRelaxed);
    return !n || writeAll(fds_[stream], buffers_ + size_t(stream) * buffer_bytes_, n);
}

bool FileSink::write(int stream, const void* data, uint32_t size) {
    if (stream < 0 || stream >= kStreams || fds_[stream] < 0) return false;
    if(byte_limit_) {
        auto& accepted=critical_[stream]?accepted_critical_:accepted_bulk_;
        const uint64_t limit=critical_[stream]?byte_limit_/8:byte_limit_;
        if(size>limit-accepted)return false;
        accepted+=size;
    }
    const char* p = static_cast<const char*>(data);
    if (used_[stream].load(kRelaxed) + size > buffer_bytes_ && !drain(stream)) return false;
    if (size >= buffer_bytes_) return writeAll(fds_[stream], p, size);
    const uint32_t used = used_[stream].load(kRelaxed);
    memcpy(buffers_ + size_t(stream) * buffer_bytes_ + used, p, size);
    used_[stream].store(used + size, kRelaxed);
    return true;
}

bool FileSink::flush(int stream) {
    if (stream < 0 || stream >= kStreams || fds_[stream] < 0) return false;
    if (!used_[stream].load(kRelaxed)) return true;
    flushing_.store(true, kRelease);
    const uint64_t t0 = begin(kFsFlush);
    const bool ok = drain(stream);
    end(kFsFlush, t0, 0, 0, ok);
    flushing_.store(false, kRelease);
    return ok;
}

bool FileSink::close(int stream) {
    if (stream < 0 || stream >= kStreams || fds_[stream] < 0) return true;
    const bool ok = drain(stream);
    const uint64_t t0 = begin(kFsClose);
    const bool closed = ::close(fds_[stream]) == 0;
    end(kFsClose, t0, 0, 0, closed);
    fds_[stream] = -1;
    return ok && closed;
}

// --- AsyncWriter: setup ---------------------------------------------------------------------------

bool AsyncWriter::init(uint32_t capacity_bytes, WriterSink* sink) {
    shutdown();
    if (!sink || capacity_bytes < 4096 || (capacity_bytes & (capacity_bytes - 1))) return false;
    uint8_t* ring = static_cast<uint8_t*>(malloc(capacity_bytes));
    if (!ring) return false;
    lock();
    ring_ = ring;
    capacity_ = capacity_bytes;
    mask_ = capacity_bytes - 1;
    sink_ = sink;
    head_.store(0, kRelaxed);
    tail_.store(0, kRelaxed);
    for (int s = 0; s < kMaxStreams; s++) {
        in_use_[s].store(0, kRelaxed);
        streams_[s] = Stream();
        classes_[s] = StreamClass::Bulk;
        stream_dropped_[s].store(0, kRelaxed);
        noticed_stream_[s] = 0;
    }
    for (std::atomic<uint32_t>* c : {&queued_, &dropped_, &bytes_dropped_, &rejected_, &truncated_, &high_water_,
                                     &critical_dropped_, &written_, &bytes_written_, &discarded_, &open_failures_,
                                     &failures_, &flushes_, &shed_records_, &shed_bytes_, &failed_mask_})
        c->store(0, kRelaxed);
    capacity_stat_.store(capacity_bytes, kRelaxed);
    shed_.store(false, kRelaxed);
    noticed_dropped_ = 0;
    last_notice_ms_ = 0;
    noticed_once_ = false;
    close_status_.store(0,kRelaxed);
    accepting_ = true;
    unlock();
    return true;
}

void AsyncWriter::shutdown() {
    lock();
    free(ring_);
    ring_ = nullptr;
    capacity_ = mask_ = 0;
    sink_ = nullptr;
    accepting_ = false;
    head_.store(0, kRelaxed);
    tail_.store(0, kRelaxed);
    unlock();
}

void AsyncWriter::closeInput() {
    lock();
    accepting_ = false;
    close_status_.fetch_or(kInputClosed,kRelease);
    unlock();
}

void AsyncWriter::setProducerLock(void (*lock)(void*), void (*unlock)(void*), void* ctx) {
    lock_ = lock;
    unlock_ = unlock;
    lock_ctx_ = ctx;
}

void AsyncWriter::setWake(void (*wake)(void*), void* ctx) {
    wake_ = wake;
    wake_ctx_ = ctx;
}

// --- producer side --------------------------------------------------------------------------------

uint32_t AsyncWriter::reserveFor(uint8_t kind, int stream) const {
    if (kind != kData) return 0;
    const bool critical = stream >= 0 && stream < kMaxStreams && classes_[stream] == StreamClass::Critical;
    return kControlReserve + (critical ? 0 : critical_reserve_);
}

void AsyncWriter::countDrop(int stream, uint32_t records, uint32_t bytes) {  // under the producer lock
    dropped_.fetch_add(records, kRelaxed);
    bytes_dropped_.fetch_add(bytes, kRelaxed);
    if (stream >= 0 && stream < kMaxStreams) {
        stream_dropped_[stream].fetch_add(records, kRelaxed);
        if (classes_[stream] == StreamClass::Critical) critical_dropped_.fetch_add(records, kRelaxed);
    }
}

bool AsyncWriter::pushLocked(uint8_t kind, int stream, const void* a, uint32_t na, const void* b, uint32_t nb,
                             bool* wake) {
    const uint32_t payload = na + nb;
    if (!ring_ || !accepting_) {
        rejected_.fetch_add(1, kRelaxed);
        return false;
    }
    if (payload > 0xFFFFu) return false;
    const uint32_t need = align4(kHeader + payload);
    const uint32_t head = head_.load(kRelaxed);
    const uint32_t used = head - tail_.load(kAcquire);
    const uint32_t off = head & mask_;
    const uint32_t contiguous = capacity_ - off;
    const uint32_t total = need <= contiguous ? need : contiguous + need;  // a record never wraps
    const uint32_t reserve = reserveFor(kind, stream);
    if (used + total + reserve > capacity_) {
        countDrop(stream, 1, payload);
        return false;
    }
    uint32_t at = head;
    if (need > contiguous) {
        const Header pad = {0, kPad, 0};
        memcpy(ring_ + off, &pad, kHeader);
        at += contiguous;
    }
    uint8_t* p = ring_ + (at & mask_);
    const Header h = {uint16_t(payload), kind, uint8_t(stream)};
    memcpy(p, &h, kHeader);
    if (na) memcpy(p + kHeader, a, na);
    if (nb) memcpy(p + kHeader + na, b, nb);
    head_.store(at + need, kRelease);
    queued_.fetch_add(1, kRelaxed);
    const uint32_t now_used = used + total;
    if (now_used > high_water_.load(kRelaxed)) high_water_.store(now_used, kRelaxed);
    if (kind != kData || (used <= capacity_ / 2 && now_used > capacity_ / 2)) *wake = true;
    return true;
}

bool AsyncWriter::push(uint8_t kind, int stream, const void* a, uint32_t na, const void* b, uint32_t nb) {
    bool wake = false;
    lock();
    const bool ok = pushLocked(kind, stream, a, na, b, nb, &wake);
    unlock();
    if (wake && wake_) wake_(wake_ctx_);
    return ok;
}

int AsyncWriter::open(const char* path, uint32_t flush_ms, StreamClass cls) {
    const uint32_t len = uint32_t(strnlen(path, kMaxPath - 1));
    uint8_t head[kOpenHeader] = {};
    memcpy(head, &flush_ms, sizeof(flush_ms));
    head[4] = uint8_t(cls);
    bool wake = false;
    int stream = -1;
    lock();
    for (int s = 0; s < kMaxStreams && stream < 0; s++)
        if (in_use_[s].load(kAcquire) == kSlotFree) stream = s;
    if (stream >= 0) {
        in_use_[stream].store(kSlotOpen, kRelaxed);
        classes_[stream] = cls;
        if (!pushLocked(kOpen, stream, head, kOpenHeader, path, len, &wake)) {
            in_use_[stream].store(kSlotFree, kRelaxed);
            stream = -1;
        }
    }
    unlock();
    if (wake && wake_) wake_(wake_ctx_);
    return stream;
}

void AsyncWriter::close(int stream) {
    if (stream < 0 || stream >= kMaxStreams) return;
    bool wake = false;
    lock();
    if (in_use_[stream].load(kRelaxed) == kSlotOpen) {  // a second close is ignored
        // marked before the record is published: the consumer frees the slot once it closed the file
        in_use_[stream].store(kSlotClosing, kRelaxed);
        if (!pushLocked(kClose, stream, nullptr, 0, nullptr, 0, &wake))
            in_use_[stream].store(kSlotOpen, kRelaxed);  // full ring: still open (counted as dropped)
    }
    unlock();
    if (wake && wake_) wake_(wake_ctx_);
}

bool AsyncWriter::write(int stream, const void* data, uint32_t size) {
    if (stream < 0 || stream >= kMaxStreams) return false;
    if (size <= kMaxRecord) return push(kData, stream, data, size, nullptr, 0);
    // Several records, all or none: room for every one plus the worst pad (one, at the ring's end)
    const uint8_t* p = static_cast<const uint8_t*>(data);
    const uint32_t records = (size + kMaxRecord - 1) / kMaxRecord;
    const uint32_t need = (records - 1) * align4(kHeader + kMaxRecord) + align4(kHeader + (size - (records - 1) * kMaxRecord)) +
                          align4(kHeader + kMaxRecord);
    bool wake = false, ok = true;
    lock();
    if (!ring_ || !accepting_) {
        rejected_.fetch_add(records, kRelaxed);
        ok = false;
    } else if (head_.load(kRelaxed) - tail_.load(kAcquire) + need + reserveFor(kData, stream) > capacity_) {
        countDrop(stream, records, size);
        ok = false;
    } else {
        while (size && ok) {
            const uint32_t n = size < kMaxRecord ? size : kMaxRecord;
            ok = pushLocked(kData, stream, p, n, nullptr, 0, &wake);  // cannot fail: the room was checked
            p += n;
            size -= n;
        }
    }
    unlock();
    if (wake && wake_) wake_(wake_ctx_);
    return ok;
}

bool AsyncWriter::vprintLine(int stream, const char* fmt, va_list ap) {
    if (stream < 0 || stream >= kMaxStreams) return false;
    char buf[kMaxRecord];
    const int n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);  // the last byte is kept for '\n'
    uint32_t len = 0;
    if (n >= int(sizeof(buf)) - 1) {
        len = uint32_t(sizeof(buf)) - 2;
        truncated_.fetch_add(1, kRelaxed);
    } else if (n > 0) {
        len = uint32_t(n);
    }
    buf[len] = '\n';
    return push(kData, stream, buf, len + 1, nullptr, 0);
}

bool AsyncWriter::printLine(int stream, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const bool ok = vprintLine(stream, fmt, ap);
    va_end(ap);
    return ok;
}

void AsyncWriter::requestFlush(int stream) {
    push(kFlush, stream >= 0 && stream < kMaxStreams ? stream : 0xFF, nullptr, 0, nullptr, 0);
}

ssize_t AsyncWriter::cookieWrite(void* cookie, const char* data, size_t size) {
    const Cookie* c = static_cast<const Cookie*>(cookie);
    if (c->writer->write(c->stream, data, uint32_t(size))) return ssize_t(size);
    errno = ENOSPC;  // not queued (dropped or rejected, counted by the writer): a stdio write error
    return -1;
}

int AsyncWriter::cookieClose(void* cookie) {
    const Cookie* c = static_cast<const Cookie*>(cookie);
    c->writer->close(c->stream);
    return 0;
}

FILE* AsyncWriter::openFile(const char* path, uint32_t flush_ms, StreamClass cls) {
    const int stream = open(path, flush_ms, cls);
    if (stream < 0) return nullptr;
    cookies_[stream] = Cookie{this, stream};
    cookie_io_functions_t io = {};
    io.write = cookieWrite;
    io.close = cookieClose;
    FILE* f = fopencookie(&cookies_[stream], "w", io);
    if (!f) {
        close(stream);
        return nullptr;
    }
    setvbuf(f, nullptr, _IOLBF, kLineBuffer);  // a line reaches write() whole: queued all or none
    return f;
}

// --- consumer side --------------------------------------------------------------------------------

void AsyncWriter::fail(int stream, const char* what, std::atomic<uint32_t>* counter) {
    Stream& st = streams_[stream];
    if (st.failed) return;
    st.failed = true;
    counter->fetch_add(1, kRelaxed);
    failed_mask_.fetch_or(1u << stream, kRelaxed);
    notice("async writer: %s %s; its output is discarded", what, st.path);
}

void AsyncWriter::notice(const char* fmt, ...) {
    const int s = notice_stream_.load(kRelaxed);
    if (s < 0 || s >= kMaxStreams || !streams_[s].open || streams_[s].failed) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    const uint32_t len = n < 0 ? 0 : (n < int(sizeof(buf)) - 1 ? uint32_t(n) : uint32_t(sizeof(buf)) - 2);
    buf[len] = '\n';
    if (!sink_->write(s, buf, len + 1)) {
        fail(s, "write failed:", &failures_);
        return;
    }
    streams_[s].dirty = true;
}

void AsyncWriter::process(const Header& h, const uint8_t* payload, uint32_t now_ms) {
    if (h.kind == kFlush) {
        for (int s = 0; s < kMaxStreams; s++) {
            Stream& st = streams_[s];
            if ((h.stream != 0xFF && h.stream != s) || !st.open || st.failed || !st.dirty) continue;
            if (sink_->flush(s)) {
                st.dirty = false;
                flushes_.fetch_add(1, kRelaxed);
            } else {
                fail(s, "flush failed:", &failures_);
            }
        }
        return;
    }
    if (h.stream >= kMaxStreams) {
        discarded_.fetch_add(1, kRelaxed);
        return;
    }
    const int s = h.stream;
    Stream& st = streams_[s];
    switch (h.kind) {
    case kOpen: {
        if (st.open && !sink_->close(s)) {
            failures_.fetch_add(1,kRelaxed);
            close_status_.fetch_or(kCloseFailed,kRelease);
        }
        st = Stream();
        failed_mask_.fetch_and(~(1u << s), kRelaxed);
        memcpy(&st.flush_ms, payload, sizeof(st.flush_ms));
        st.cls = StreamClass(payload[4]);
        uint32_t n = h.size - kOpenHeader;
        if (n > kMaxPath - 1) n = kMaxPath - 1;
        memcpy(st.path, payload + kOpenHeader, n);
        st.path[n] = 0;
        st.open = sink_->open(s, st.path);
        if (!st.open) fail(s, "could not open", &open_failures_);
        break;
    }
    case kData:
        if (!st.open || st.failed || st.close_pending) {
            discarded_.fetch_add(1, kRelaxed);
        } else if (st.cls == StreamClass::Bulk && shed_.load(kAcquire)) {
            shed_records_.fetch_add(1, kRelaxed);
            shed_bytes_.fetch_add(h.size, kRelaxed);
        } else if (!sink_->write(s, payload, h.size)) {
            discarded_.fetch_add(1, kRelaxed);
            fail(s, "write failed:", &failures_);
        } else {
            written_.fetch_add(1, kRelaxed);
            bytes_written_.fetch_add(h.size, kRelaxed);
            if (!st.dirty) {
                st.dirty = true;
                st.dirty_since = now_ms;
            }
        }
        break;
    case kClose:
        // drops of this file are reported while its name is known; later ones belong to the next file
        if (stream_dropped_[s].load(kRelaxed) != noticed_stream_[s]) noticeDrops(now_ms, true);
        noticed_stream_[s] = stream_dropped_[s].load(kRelaxed);
        if (st.open && st.cls == StreamClass::Bulk && shed_.load(kAcquire)) {
            st.close_pending = true;  // shedding: its last buffer goes to the card after the log (closeAll)
            break;
        }
        if (st.open && !sink_->close(s)) {
            close_status_.fetch_or(kCloseFailed,kRelease);
            if(!st.failed)failures_.fetch_add(1,kRelaxed);
        }
        st = Stream();
        in_use_[s].store(kSlotFree, kRelease);  // the producer may reuse the slot now
        break;
    default:
        discarded_.fetch_add(1, kRelaxed);
        break;
    }
}

void AsyncWriter::noticeDrops(uint32_t now_ms, bool force) {
    const uint32_t dropped = dropped_.load(kRelaxed);
    if (dropped == noticed_dropped_) return;
    if (!force && noticed_once_ && now_ms - last_notice_ms_ < 1000) return;  // at most one a second while behind
    char files[200];
    uint32_t len = 0;
    files[0] = 0;
    for (int s = 0; s < kMaxStreams; s++) {
        const uint32_t n = stream_dropped_[s].load(kRelaxed) - noticed_stream_[s];
        if (!n || len >= sizeof(files) - 1) continue;
        const int w = streams_[s].path[0]
                          ? snprintf(files + len, sizeof(files) - len, "%s %s %lu", len ? "," : ":",
                                     baseName(streams_[s].path), (unsigned long)n)
                          : snprintf(files + len, sizeof(files) - len, "%s stream %d %lu", len ? "," : ":", s,
                                     (unsigned long)n);
        len = w < 0 ? len : (len + uint32_t(w) < sizeof(files) ? len + uint32_t(w) : uint32_t(sizeof(files)) - 1);
        noticed_stream_[s] += n;
    }
    notice("async writer: %lu records dropped, the queue was full (%lu bytes dropped since start)%s",
           (unsigned long)(dropped - noticed_dropped_), (unsigned long)bytes_dropped_.load(kRelaxed), files);
    noticed_dropped_ = dropped;
    last_notice_ms_ = now_ms;
    noticed_once_ = true;
}

uint32_t AsyncWriter::service(uint32_t now_ms, bool flush_all, uint32_t max_bytes) {
    if (!ring_) return 0;
    uint32_t records = 0, bytes = 0;
    uint32_t tail = tail_.load(kRelaxed);
    uint32_t head = head_.load(kAcquire);
    while (tail != head && bytes < max_bytes) {
        const uint32_t off = tail & mask_;
        Header h;
        memcpy(&h, ring_ + off, kHeader);
        if (h.kind == kPad) {
            tail += capacity_ - off;
        } else {
            process(h, ring_ + off + kHeader, now_ms);
            tail += align4(kHeader + h.size);
            bytes += kHeader + h.size;
            records++;
        }
        tail_.store(tail, kRelease);  // producers may reuse the space
        if (tail == head) head = head_.load(kAcquire);
    }
    noticeDrops(now_ms, flush_all || tail == head);
    for (int s = 0; s < kMaxStreams; s++) {
        Stream& st = streams_[s];
        if (!st.open || st.failed || !st.dirty) continue;
        if (!flush_all && (st.flush_ms == 0 || now_ms - st.dirty_since < st.flush_ms)) continue;
        if (sink_->flush(s)) {
            st.dirty = false;
            flushes_.fetch_add(1, kRelaxed);
        } else {
            fail(s, "flush failed:", &failures_);
        }
    }
    return records;
}

void AsyncWriter::closeAll() {
    if (!sink_) return;
    if(!queuedBytes())close_status_.fetch_or(kQueueDrained,kRelease);
    noticeDrops(last_notice_ms_, true);
    // Close bulk outputs before the final log record so close/drain failures are included in its
    // counters. Keep the notice stream open even if a caller classified it as bulk.
    for (int s = 0; s < kMaxStreams; s++) {
        Stream& st = streams_[s];
        if (!st.open || st.cls != StreamClass::Bulk || s == notice_stream_.load(kRelaxed)) continue;
        if (!sink_->close(s)) {
            close_status_.fetch_or(kCloseFailed,kRelease);
            if(!st.failed)failures_.fetch_add(1,kRelaxed);
        }
        st = Stream();
        in_use_[s].store(kSlotFree, kRelease);
    }
    const uint32_t dropped = dropped_.load(kRelaxed), critical = critical_dropped_.load(kRelaxed);
    const int log=notice_stream_.load(kRelaxed);
    const bool log_open=log>=0 && log<kMaxStreams && streams_[log].open && !streams_[log].failed;
    notice("async writer: stopped: %lu records written, %lu dropped, %lu rejected, %lu discarded, %lu open and %lu "
           "write failures, queue peak %lu of %lu bytes; lost: %lu critical (log) and %lu bulk (CSV) records "
           "dropped, %lu bulk records shed at shutdown; %lu bulk files still to close after this line",
           (unsigned long)written_.load(kRelaxed), (unsigned long)dropped, (unsigned long)rejected_.load(kRelaxed),
           (unsigned long)discarded_.load(kRelaxed), (unsigned long)open_failures_.load(kRelaxed),
           (unsigned long)failures_.load(kRelaxed), (unsigned long)high_water_.load(kRelaxed),
           (unsigned long)capacity_, (unsigned long)critical, (unsigned long)(dropped - critical),
           (unsigned long)shed_records_.load(kRelaxed), 0ul);
    if(log_open && !streams_[log].failed)close_status_.fetch_or(kTrailerSubmitted,kRelease);
    for (int s = 0; s < kMaxStreams; s++) {
        Stream& st = streams_[s];
        if (!st.open) continue;
        if (!sink_->close(s)) {
            close_status_.fetch_or(kCloseFailed,kRelease);
            if(!st.failed)failures_.fetch_add(1,kRelaxed);
        }
        st = Stream();
        in_use_[s].store(kSlotFree, kRelease);
    }
    if(!(close_status_.load(kRelaxed)&kCloseFailed))close_status_.fetch_or(kStreamsClosed,kRelease);
}

WriterCloseStatus AsyncWriter::closeStatus() const {
    const auto bits=close_status_.load(kAcquire);
    return {bool(bits&kInputClosed),bool(bits&kQueueDrained),bool(bits&kTrailerSubmitted),bool(bits&kStreamsClosed),bool(bits&kCloseFailed)};
}

uint32_t AsyncWriter::nextFlushMs(uint32_t now_ms, uint32_t idle_ms) const {
    uint32_t next = idle_ms;
    for (const Stream& st : streams_) {
        if (!st.open || st.failed || !st.dirty || st.flush_ms == 0) continue;
        const uint32_t age = now_ms - st.dirty_since;
        const uint32_t left = age >= st.flush_ms ? 0 : st.flush_ms - age;
        if (left < next) next = left;
    }
    return next;
}

AsyncWriterStats AsyncWriter::stats() const {
    AsyncWriterStats s;
    s.capacity = capacity_stat_.load(kRelaxed);
    s.queued_bytes = queuedBytes();
    s.records_queued = queued_.load(kRelaxed);
    s.records_dropped = dropped_.load(kRelaxed);
    s.bytes_dropped = bytes_dropped_.load(kRelaxed);
    s.critical_dropped = critical_dropped_.load(kRelaxed);
    s.records_rejected = rejected_.load(kRelaxed);
    s.truncated = truncated_.load(kRelaxed);
    s.queue_high_water = high_water_.load(kRelaxed);
    s.records_written = written_.load(kRelaxed);
    s.bytes_written = bytes_written_.load(kRelaxed);
    s.records_discarded = discarded_.load(kRelaxed);
    s.records_shed = shed_records_.load(kRelaxed);
    s.bytes_shed = shed_bytes_.load(kRelaxed);
    s.open_failures = open_failures_.load(kRelaxed);
    s.write_failures = failures_.load(kRelaxed);
    s.flushes = flushes_.load(kRelaxed);
    return s;
}

uint32_t AsyncWriter::queuedBytes() const { return head_.load(kAcquire) - tail_.load(kAcquire); }

bool AsyncWriter::streamFailed(int stream) const {
    return stream >= 0 && stream < kMaxStreams && (failed_mask_.load(kRelaxed) >> stream) & 1u;
}

uint32_t AsyncWriter::streamDropped(int stream) const {
    return stream >= 0 && stream < kMaxStreams ? stream_dropped_[stream].load(kRelaxed) : 0;
}

// --- default writer -------------------------------------------------------------------------------

void setDefaultWriter(AsyncWriter* writer) { g_default_writer.store(writer, kRelease); }

AsyncWriter* defaultWriter() { return g_default_writer.load(kAcquire); }
void setTextOutputFallback(bool allowed) { g_text_stdio_fallback.store(allowed,kRelease); }

FILE* openTextOutput(const char* path, uint32_t flush_ms, bool* queued) {
    *queued=false;
    if (AsyncWriter* w = defaultWriter()) {
        FILE* f=w->openFile(path,flush_ms);
        *queued=f!=nullptr;
        return f;
    }
    return g_text_stdio_fallback.load(kAcquire) ? fopen(path,"w") : nullptr;
}

}  // namespace ds
