#include "sd_write_benchmark_3ds.h"

#include <3ds.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../platform/async_writer_3ds.h"

namespace ds {

namespace {

constexpr uint32_t KiB = 1024;
constexpr uint32_t kMaxChunk = 64 * KiB;
constexpr uint32_t kReadBlock = 16 * KiB;
constexpr uint64_t kTicksPerMs = SYSCLOCK_ARM11 / 1000;

// Quiet cases first (caller, chunk size, call path), then the loads one at a time, then together.
// "below": two priority levels below main (the log writer's level), "above": one level above main.
const SdBenchCase kCases[] = {
    {"main posix 512", SdCaller::Main, SdCall::Posix, 512, SdLoad::None, false},
    {"main posix 4K", SdCaller::Main, SdCall::Posix, 4 * KiB, SdLoad::None, false},
    {"main posix 32K", SdCaller::Main, SdCall::Posix, 32 * KiB, SdLoad::None, false},
    {"main posix 64K", SdCaller::Main, SdCall::Posix, 64 * KiB, SdLoad::None, false},
    {"below posix 512", SdCaller::WorkerBelow, SdCall::Posix, 512, SdLoad::None, false},
    {"below posix 4K", SdCaller::WorkerBelow, SdCall::Posix, 4 * KiB, SdLoad::None, false},
    {"below posix 32K", SdCaller::WorkerBelow, SdCall::Posix, 32 * KiB, SdLoad::None, false},
    {"below posix 64K", SdCaller::WorkerBelow, SdCall::Posix, 64 * KiB, SdLoad::None, false},
    {"above posix 4K", SdCaller::WorkerAbove, SdCall::Posix, 4 * KiB, SdLoad::None, false},
    {"above posix 32K", SdCaller::WorkerAbove, SdCall::Posix, 32 * KiB, SdLoad::None, false},
    {"main fsfile 32K", SdCaller::Main, SdCall::FsFile, 32 * KiB, SdLoad::None, false},
    {"below fsfile 32K", SdCaller::WorkerBelow, SdCall::FsFile, 32 * KiB, SdLoad::None, false},
    {"below posix 32K linear", SdCaller::WorkerBelow, SdCall::Posix, 32 * KiB, SdLoad::None, true},
    {"writer 32K", SdCaller::WorkerBelow, SdCall::AsyncWriter, 32 * KiB, SdLoad::None, false},
    {"below posix 4K cpu", SdCaller::WorkerBelow, SdCall::Posix, 4 * KiB, SdLoad::Cpu, false},
    {"below posix 32K cpu", SdCaller::WorkerBelow, SdCall::Posix, 32 * KiB, SdLoad::Cpu, false},
    {"above posix 32K cpu", SdCaller::WorkerAbove, SdCall::Posix, 32 * KiB, SdLoad::Cpu, false},
    {"writer 32K cpu", SdCaller::WorkerBelow, SdCall::AsyncWriter, 32 * KiB, SdLoad::Cpu, false},
    {"main posix 32K read", SdCaller::Main, SdCall::Posix, 32 * KiB, SdLoad::Reader, false},
    {"below posix 4K read", SdCaller::WorkerBelow, SdCall::Posix, 4 * KiB, SdLoad::Reader, false},
    {"below posix 32K read", SdCaller::WorkerBelow, SdCall::Posix, 32 * KiB, SdLoad::Reader, false},
    {"below posix 32K cpu+read", SdCaller::WorkerBelow, SdCall::Posix, 32 * KiB, SdLoad::CpuReader, false},
    {"above posix 32K cpu+read", SdCaller::WorkerAbove, SdCall::Posix, 32 * KiB, SdLoad::CpuReader, false},
    {"writer 32K cpu+read", SdCaller::WorkerBelow, SdCall::AsyncWriter, 32 * KiB, SdLoad::CpuReader, false},
};
constexpr int kCaseCount = int(sizeof(kCases) / sizeof(kCases[0]));

uint32_t ticksToUs(uint64_t t) { return uint32_t(t * 1000000ull / SYSCLOCK_ARM11); }
float ticksToMs(uint64_t t) { return float(double(t) / double(kTicksPerMs)); }

// The main thread's stand-in for a 30 fps frame loop: 22 ms on the CPU, then 11 ms blocked (the
// game's main thread waits for the GPU and vsync). Threads below main run only in the blocked part.
void cpuFrame() {
    const uint64_t end = svcGetSystemTick() + 22 * kTicksPerMs;
    while (svcGetSystemTick() < end) {
    }
    svcSleepThread(11 * 1000000ll);
}

bool isLoad(SdLoad have, SdLoad bit) { return (uint8_t(have) & uint8_t(bit)) != 0; }

const char* fsPath(const char* path) { return strncmp(path, "sdmc:", 5) == 0 ? path + 5 : path; }

// A reader one level below main, like the blob reader and the ambience streamer: 16 KiB reads in a
// loop over a file, `pause_ms` apart.
struct Reader {
    const char* path = nullptr;
    uint32_t file_bytes = 0;
    uint32_t pause_ms = 1;
    uint8_t* buf = nullptr;
    std::atomic<bool> quit{false};
    std::atomic<uint32_t> reads{0};
    uint64_t total_ticks = 0, max_ticks = 0;  // reader thread only, read after the join
    uint32_t over_100ms = 0;                  // reader thread only
    Thread thread = nullptr;

    static void entry(void* p) {
        Reader* r = static_cast<Reader*>(p);
        const int fd = ::open(r->path, O_RDONLY);
        if (fd < 0) return;
        uint32_t offset = 0;
        while (!r->quit.load(std::memory_order_relaxed)) {
            if (offset + kReadBlock > r->file_bytes) offset = 0;
            const uint64_t t0 = svcGetSystemTick();
            lseek(fd, off_t(offset), SEEK_SET);
            const ssize_t n = ::read(fd, r->buf, kReadBlock);
            const uint64_t dt = svcGetSystemTick() - t0;
            if (n <= 0) break;
            offset += uint32_t(n);
            r->total_ticks += dt;
            r->max_ticks = std::max(r->max_ticks, dt);
            if (dt >= 100 * kTicksPerMs) r->over_100ms++;
            r->reads.store(r->reads.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            svcSleepThread(int64_t(r->pause_ms) * 1000000ll);
        }
        ::close(fd);
    }
    bool start(s32 prio) {
        quit.store(false);
        reads.store(0);
        total_ticks = max_ticks = 0;
        over_100ms = 0;
        thread = threadCreate(entry, this, 8 * KiB, prio, -2, false);
        return thread != nullptr;
    }
    void stop() {
        if (!thread) return;
        quit.store(true);
        threadJoin(thread, U64_MAX);
        threadFree(thread);
        thread = nullptr;
    }
};

struct WriteJob {
    const SdBenchCase* c = nullptr;
    const SdBenchConfig* cfg = nullptr;
    const char* path = nullptr;
    const uint8_t* buf = nullptr;
    SdBenchResult* r = nullptr;
    std::atomic<bool> done{false};
};

// Writes until cfg.bytes or cfg.max_ms; every call timed. Runs on the main thread or a worker.
void runWrites(WriteJob* j) {
    const SdBenchCase& c = *j->c;
    SdBenchResult& r = *j->r;
    const uint64_t limit = uint64_t(j->cfg->max_ms) * kTicksPerMs;
    const uint32_t want = j->cfg->bytes;
    uint64_t t0 = svcGetSystemTick(), first = 0, last = 0;
    bool ok = true;
    auto timeCall = [&](uint64_t a, uint64_t b) {
        if (!first) first = a;
        last = b;
        if (r.calls < SdBenchResult::kMaxCalls) r.call_us[r.calls] = ticksToUs(b - a);
        r.calls++;
    };
    auto keepGoing = [&]() {
        if (r.bytes >= want || r.calls >= SdBenchResult::kMaxCalls) return false;
        if (first && last - first > limit) {
            r.stopped_by_time = true;
            return false;
        }
        return true;
    };
    if (c.call == SdCall::Posix) {
        const int fd = ::open(j->path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        r.open_ms = ticksToMs(svcGetSystemTick() - t0);
        if (fd < 0) {
            j->done.store(true, std::memory_order_release);
            return;
        }
        while (keepGoing()) {
            const uint32_t n = std::min(c.chunk, want - r.bytes);
            const uint64_t a = svcGetSystemTick();
            const ssize_t w = ::write(fd, j->buf, n);
            timeCall(a, svcGetSystemTick());
            if (w != ssize_t(n)) {
                ok = false;
                break;
            }
            r.bytes += n;
        }
        t0 = svcGetSystemTick();
        ok = ::close(fd) == 0 && ok;
        r.close_ms = ticksToMs(svcGetSystemTick() - t0);
    } else {  // FsFile
        FS_Archive arch = 0;
        Handle fh = 0;
        bool opened = R_SUCCEEDED(FSUSER_OpenArchive(&arch, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")));
        opened = opened && R_SUCCEEDED(FSUSER_OpenFile(&fh, arch, fsMakePath(PATH_ASCII, fsPath(j->path)),
                                                        FS_OPEN_WRITE | FS_OPEN_CREATE, 0));
        opened = opened && R_SUCCEEDED(FSFILE_SetSize(fh, 0));
        r.open_ms = ticksToMs(svcGetSystemTick() - t0);
        if (opened) {
            while (keepGoing()) {
                const uint32_t n = std::min(c.chunk, want - r.bytes);
                u32 written = 0;
                const uint64_t a = svcGetSystemTick();
                const Result rc = FSFILE_Write(fh, &written, r.bytes, j->buf, n, 0);
                timeCall(a, svcGetSystemTick());
                if (R_FAILED(rc) || written != n) {
                    ok = false;
                    break;
                }
                r.bytes += n;
            }
        }
        t0 = svcGetSystemTick();
        if (fh) FSFILE_Close(fh);
        if (arch) FSUSER_CloseArchive(arch);
        r.close_ms = ticksToMs(svcGetSystemTick() - t0);
        ok = opened && ok;
    }
    r.total_ms = first ? ticksToMs(last - first) : 0.0f;
    r.ok = ok && r.bytes == want;
    j->done.store(true, std::memory_order_release);
}

void writeEntry(void* p) { runWrites(static_cast<WriteJob*>(p)); }

// The real path: an own AsyncWriterThread (main+2, like the app's log writer) drains 128-byte rows
// the main thread queued, writing a sink buffer (c.chunk) per call. Only its FileSink's counters
// time the calls, so there are no per-call durations (median and p90 stay -1).
void runAsyncWriter(const SdBenchCase& c, const SdBenchConfig& cfg, const char* path, SdBenchResult* r,
                    bool cpu) {
    AsyncWriterThread* aw = new (std::nothrow) AsyncWriterThread;
    if (!aw) return;
    if (!aw->start(512 * KiB, c.chunk, 100, 0)) {
        delete aw;  // nothing started (no memory)
        return;
    }
    char row[128];
    for (uint32_t i = 0; i < sizeof(row); i++) row[i] = char('a' + i % 26);
    row[sizeof(row) - 1] = '\n';
    const uint64_t t0 = svcGetSystemTick();
    const int s = aw->writer().open(path, 0, StreamClass::Bulk);
    uint32_t queued = 0;
    bool ok = s >= 0;
    while (ok && queued < cfg.bytes) {
        ok = aw->writer().write(s, row, sizeof(row));
        if (ok) queued += sizeof(row);
    }
    if (s >= 0) aw->writer().close(s);
    const uint64_t limit = uint64_t(cfg.max_ms) * kTicksPerMs * 4;  // the drain is the case: allow more
    if (cpu)
        while (aw->writer().queuedBytes() > 0 && svcGetSystemTick() - t0 < limit) {
            cpuFrame();
            r->cpu_frames++;
        }
    const bool stopped = aw->stop(uint32_t(cfg.max_ms) * 4);
    const uint64_t t1 = svcGetSystemTick();
    const FsOpStats w = aw->sink().opStats(kFsWrite);
    const FsOpStats o = aw->sink().opStats(kFsOpen);
    const FsOpStats cl = aw->sink().opStats(kFsClose);
    const AsyncWriterStats st = aw->writer().stats();
    r->calls = w.count;
    r->bytes = w.bytes;
    r->total_ms = ticksToMs(t1 - t0);
    r->mean_ms = w.count ? float(w.total_100us) / 10.0f / float(w.count) : 0.0f;
    r->max_ms = float(w.max_us) / 1000.0f;
    r->median_ms = r->p90_ms = -1.0f;
    r->open_ms = float(o.max_us) / 1000.0f;
    r->close_ms = float(cl.max_us) / 1000.0f;
    r->ok = ok && stopped && st.records_dropped == 0 && st.write_failures == 0 && w.bytes == queued;
    r->stopped_by_time = !stopped;
    if (stopped) delete aw;  // a stuck one keeps its state alive (it is never touched again)
}

void summarize(SdBenchResult* r, uint32_t* scratch) {
    if (r->c && r->c->call == SdCall::AsyncWriter) {
        r->kib_per_s = r->total_ms > 0 ? float(r->bytes) / KiB / (r->total_ms / 1000.0f) : 0.0f;
        return;
    }
    const uint32_t n = std::min(r->calls, SdBenchResult::kMaxCalls);
    if (!n) return;
    memcpy(scratch, r->call_us, n * sizeof(uint32_t));
    std::sort(scratch, scratch + n);
    uint64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) sum += scratch[i];
    r->median_ms = float(scratch[n / 2]) / 1000.0f;
    r->p90_ms = float(scratch[std::min(n - 1, n * 9 / 10)]) / 1000.0f;
    r->max_ms = float(scratch[n - 1]) / 1000.0f;
    r->mean_ms = float(sum) / 1000.0f / float(n);
    r->kib_per_s = r->total_ms > 0 ? float(r->bytes) / KiB / (r->total_ms / 1000.0f) : 0.0f;
}

void runCase(const SdBenchCase& c, const SdBenchConfig& cfg, const char* path, const char* reader_path,
             const uint8_t* heap_buf, const uint8_t* linear_buf, Reader* reader, SdBenchResult* r) {
    s32 main_prio = 0x30;
    svcGetThreadPriority(&main_prio, CUR_THREAD_HANDLE);
    const bool cpu = isLoad(c.load, SdLoad::Cpu);
    const bool read = isLoad(c.load, SdLoad::Reader);
    const uint32_t log_before = cfg.other_fs_calls ? cfg.other_fs_calls(cfg.ctx) : 0;
    if (read) {
        reader->path = reader_path;
        reader->file_bytes = cfg.reader_file_bytes;
        if (!reader->start(main_prio + 1)) return;
        svcSleepThread(50 * 1000000ll);  // let it reach its loop
    }
    if (c.call == SdCall::AsyncWriter) {
        runAsyncWriter(c, cfg, path, r, cpu);
    } else {
        WriteJob job;
        job.c = &c;
        job.cfg = &cfg;
        job.path = path;
        job.buf = c.linear ? linear_buf : heap_buf;
        job.r = r;
        if (c.caller == SdCaller::Main) {
            runWrites(&job);
        } else {
            const s32 prio = c.caller == SdCaller::WorkerBelow ? std::min<s32>(main_prio + 2, 0x3F) : main_prio - 1;
            Thread t = threadCreate(writeEntry, &job, 16 * KiB, prio, -2, false);
            if (t) {
                if (cpu)
                    while (!job.done.load(std::memory_order_acquire)) {
                        cpuFrame();
                        r->cpu_frames++;
                    }
                threadJoin(t, U64_MAX);
                threadFree(t);
            }
        }
    }
    if (read) {
        reader->stop();
        r->reads = reader->reads.load();
        r->read_mean_ms = r->reads ? ticksToMs(reader->total_ticks) / float(r->reads) : 0.0f;
        r->read_max_ms = ticksToMs(reader->max_ticks);
    }
    if (cfg.other_fs_calls) r->other_writer = cfg.other_fs_calls(cfg.ctx) != log_before;
}

}  // namespace

const SdBenchCase* sdBenchCases(int* count) {
    if (count) *count = kCaseCount;
    return kCases;
}

const char* sdCallerName(SdCaller c) {
    switch (c) {
        case SdCaller::Main: return "main";
        case SdCaller::WorkerBelow: return "main+2";
        case SdCaller::WorkerAbove: return "main-1";
    }
    return "?";
}

const char* sdCallName(SdCall c) {
    switch (c) {
        case SdCall::Posix: return "posix";
        case SdCall::FsFile: return "fsfile";
        case SdCall::AsyncWriter: return "asyncwriter";
    }
    return "?";
}

const char* sdLoadName(SdLoad l) {
    switch (l) {
        case SdLoad::None: return "none";
        case SdLoad::Cpu: return "cpu";
        case SdLoad::Reader: return "reader";
        case SdLoad::CpuReader: return "cpu+reader";
    }
    return "?";
}

int runSdWriteBenchmark(const SdBenchConfig& cfg, SdBenchResult* out, int max, SdBenchResult* prep) {
    const int total = std::min(max, kCaseCount * std::max(cfg.rounds, 0));
    if (total <= 0) return 0;
    uint32_t* calls = static_cast<uint32_t*>(calloc(size_t(total) * SdBenchResult::kMaxCalls, sizeof(uint32_t)));
    uint32_t* scratch = static_cast<uint32_t*>(malloc(SdBenchResult::kMaxCalls * sizeof(uint32_t)));
    uint8_t* heap_buf = static_cast<uint8_t*>(malloc(kMaxChunk));
    uint8_t* linear_buf = static_cast<uint8_t*>(linearAlloc(kMaxChunk));
    Reader* reader = new (std::nothrow) Reader;
    uint8_t* read_buf = static_cast<uint8_t*>(malloc(kReadBlock));
    int done = 0;
    char reader_path[192], path[192];
    snprintf(reader_path, sizeof(reader_path), "%s/reader.bin", cfg.dir);
    if (calls && scratch && heap_buf && linear_buf && reader && read_buf) {
        reader->buf = read_buf;
        for (uint32_t i = 0; i < kMaxChunk; i++) heap_buf[i] = linear_buf[i] = uint8_t('A' + i % 23);
        mkdir(cfg.dir, 0777);
        // The reader's file, written by the main thread in 64 KiB calls (run 57's kind of write).
        static const SdBenchCase kPrep = {"prep main posix 64K", SdCaller::Main, SdCall::Posix, 64 * KiB,
                                          SdLoad::None, false};
        static uint32_t prep_calls[SdBenchResult::kMaxCalls];
        SdBenchResult prep_r;
        prep_r.c = &kPrep;
        prep_r.call_us = prep_calls;
        SdBenchConfig prep_cfg = cfg;
        prep_cfg.bytes = cfg.reader_file_bytes;
        prep_cfg.max_ms = 60000;
        WriteJob job;
        job.c = &kPrep;
        job.cfg = &prep_cfg;
        job.path = reader_path;
        job.buf = heap_buf;
        job.r = &prep_r;
        runWrites(&job);
        summarize(&prep_r, scratch);
        if (prep) {
            *prep = prep_r;
            prep->call_us = nullptr;
        }
        bool stop = !prep_r.ok;
        for (int round = 0; !stop && round < cfg.rounds && done < total; round++) {
            for (int i = 0; !stop && i < kCaseCount && done < total; i++) {
                SdBenchResult& r = out[done];
                r = SdBenchResult();
                r.c = &kCases[i];
                r.round = round;
                r.call_us = calls + size_t(done) * SdBenchResult::kMaxCalls;
                snprintf(path, sizeof(path), "%s/case%02d_r%d.bin", cfg.dir, i, round);
                runCase(kCases[i], cfg, path, reader_path, heap_buf, linear_buf, reader, &r);
                summarize(&r, scratch);
                unlink(path);
                done++;
                stop = cfg.between && !cfg.between(cfg.ctx, done, total, &r);
            }
        }
        unlink(reader_path);
        rmdir(cfg.dir);
    }
    if (!done) free(calls);  // otherwise out[0].call_us owns the block
    free(scratch);
    free(heap_buf);
    if (linear_buf) linearFree(linear_buf);
    delete reader;
    free(read_buf);
    return done;
}

void formatSdBenchResult(const SdBenchResult& r, char* buf, unsigned size) {
    if (!r.c) {
        snprintf(buf, size, "sd bench: empty result");
        return;
    }
    const SdBenchCase& c = *r.c;
    char median[16], p90[16];
    snprintf(median, sizeof(median), r.median_ms < 0 ? "-" : "%.1f", r.median_ms);
    snprintf(p90, sizeof(p90), r.p90_ms < 0 ? "-" : "%.1f", r.p90_ms);
    snprintf(buf, size,
             "sd bench r%d %s: %s %s %lu B %s%s, %lu calls %lu B in %.1f ms (%.0f KiB/s), call median %s p90 %s max "
             "%.1f mean %.1f ms, open %.1f close %.1f ms%s, %s",
             r.round, c.name, sdCallerName(c.caller), sdCallName(c.call), (unsigned long)c.chunk, sdLoadName(c.load),
             c.linear ? " linear" : "", (unsigned long)r.calls, (unsigned long)r.bytes, r.total_ms, r.kib_per_s,
             median, p90, r.max_ms, r.mean_ms, r.open_ms, r.close_ms, r.stopped_by_time ? ", time limit" : "",
             r.ok ? "ok" : "FAILED");
    if (r.reads || r.cpu_frames || r.other_writer) {
        const size_t used = strlen(buf);
        snprintf(buf + used, size > used ? size - used : 0, "; %lu reads (mean %.1f max %.1f ms), %lu cpu frames%s",
                 (unsigned long)r.reads, r.read_mean_ms, r.read_max_ms, (unsigned long)r.cpu_frames,
                 r.other_writer ? ", log writer active" : "");
    }
}

bool writeSdBenchCsv(const char* path, const SdBenchResult* r, int n) {
    FILE* f = fopen(path, "w");
    if (!f) return false;
    bool ok = fputs("case,round,caller,call,chunk,load,linear,index,us\n", f) >= 0;
    for (int i = 0; ok && i < n; i++) {
        const SdBenchResult& x = r[i];
        if (!x.c || !x.call_us || x.c->call == SdCall::AsyncWriter) continue;
        const uint32_t calls = std::min(x.calls, SdBenchResult::kMaxCalls);
        for (uint32_t k = 0; ok && k < calls; k++)
            ok = fprintf(f, "%s,%d,%s,%s,%lu,%s,%d,%lu,%lu\n", x.c->name, x.round, sdCallerName(x.c->caller),
                         sdCallName(x.c->call), (unsigned long)x.c->chunk, sdLoadName(x.c->load), x.c->linear ? 1 : 0,
                         (unsigned long)k, (unsigned long)x.call_us[k]) > 0;
    }
    return fclose(f) == 0 && ok;
}

void freeSdBenchResults(SdBenchResult* out, int n) {
    if (n > 0 && out[0].call_us) free(out[0].call_us);
    for (int i = 0; i < n; i++) out[i].call_us = nullptr;
}

namespace {

constexpr uint32_t kSoakBuffer = 32 * KiB;  // the app's sink buffer: one CSV write call
constexpr uint32_t kSoakRow[2] = {150, 120};

// A text row of exactly `len` bytes ending in '\n'.
void soakRow(char* row, uint32_t len, uint32_t frame, int csv) {
    int n = snprintf(row, len, "%lu,%d,", (unsigned long)frame, csv);
    if (n < 0) n = 0;
    for (uint32_t i = uint32_t(n); i + 1 < len; i++) row[i] = char('0' + (i + frame) % 10);
    row[len - 1] = '\n';
}

// Waits until the writer has nothing queued and no file system call in progress for 300 ms.
void waitWriterIdle(const AsyncWriter* w, const FileSink* sink, uint32_t max_ms) {
    const uint64_t deadline = svcGetSystemTick() + uint64_t(max_ms) * kTicksPerMs;
    uint32_t quiet = 0;
    while (quiet < 30 && svcGetSystemTick() < deadline) {
        uint32_t since = 0;
        quiet = w->queuedBytes() > 0 || sink->currentOp(&since) >= 0 ? 0 : quiet + 1;
        svcSleepThread(10 * 1000000ll);
    }
}

void summarizeCalls(SdSoakPhase* p, uint32_t* us, uint32_t n) {
    if (!n) return;
    std::sort(us, us + n);
    uint64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        sum += us[i];
        p->buckets[fsOpBucket(us[i])]++;
    }
    p->total_ms = float(sum) / 1000.0f;
    p->median_ms = float(us[n / 2]) / 1000.0f;
    p->p90_ms = float(us[std::min(n - 1, n * 9 / 10)]) / 1000.0f;
    p->max_ms = float(us[n - 1]) / 1000.0f;
}

}  // namespace

int runSdSoak(const SdSoakConfig& cfg, SdSoakPhase* out, int max) {
    if (!cfg.writer || !cfg.sink || max < 2) return 0;
    char reader_path[192];
    snprintf(reader_path, sizeof(reader_path), "%s/reader.bin", cfg.dir);
    uint8_t* block = static_cast<uint8_t*>(malloc(kMaxChunk));
    char* direct[2] = {static_cast<char*>(malloc(kSoakBuffer)), static_cast<char*>(malloc(kSoakBuffer))};
    uint32_t* call_us = static_cast<uint32_t*>(calloc(SdBenchResult::kMaxCalls, sizeof(uint32_t)));
    Reader* reader = new (std::nothrow) Reader;
    uint8_t* read_buf = static_cast<uint8_t*>(malloc(kReadBlock));
    int n = 0;
    if (block && direct[0] && direct[1] && call_us && reader && read_buf) {
        mkdir(cfg.dir, 0777);
        for (uint32_t i = 0; i < kMaxChunk; i++) block[i] = uint8_t('A' + i % 23);
        bool ready = false;
        const int fd = ::open(reader_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            ready = true;
            for (uint32_t done = 0; ready && done < cfg.reader_file_bytes; done += kMaxChunk)
                ready = ::write(fd, block, kMaxChunk) == ssize_t(kMaxChunk);
            ready = ::close(fd) == 0 && ready;
        }
        reader->buf = read_buf;
        reader->path = reader_path;
        reader->file_bytes = cfg.reader_file_bytes;
        reader->pause_ms = 50;
        s32 main_prio = 0x30;
        svcGetThreadPriority(&main_prio, CUR_THREAD_HANDLE);
        static const char* const kNames[2] = {"writer", "main"};
        bool stop = !ready;
        for (int phase = 0; !stop && phase < 2; phase++) {
            SdSoakPhase& p = out[n];
            p = SdSoakPhase();
            p.name = kNames[phase];
            const bool via_writer = phase == 0;
            char csv[2][192];
            for (int k = 0; k < 2; k++)
                snprintf(csv[k], sizeof(csv[k]), "%s/%s_%s.csv", cfg.dir, p.name, k ? "gameplay" : "profile");
            int stream[2] = {-1, -1}, fds[2] = {-1, -1};
            uint32_t used[2] = {0, 0}, ncalls = 0;
            bool ok = true;
            for (int k = 0; k < 2; k++) {
                if (via_writer) stream[k] = cfg.writer->open(csv[k], 0, StreamClass::Bulk);
                else fds[k] = ::open(csv[k], O_WRONLY | O_CREAT | O_TRUNC, 0644);
                ok = ok && (via_writer ? stream[k] >= 0 : fds[k] >= 0);
            }
            auto directWrite = [&](int k) {  // the main thread's own 32 KiB call
                if (!used[k]) return;
                const uint64_t a = svcGetSystemTick();
                const ssize_t w = ::write(fds[k], direct[k], used[k]);
                const uint64_t dt = svcGetSystemTick() - a;
                if (ncalls < SdBenchResult::kMaxCalls) call_us[ncalls++] = ticksToUs(dt);
                ok = ok && w == ssize_t(used[k]);
                p.bytes += used[k];
                used[k] = 0;
            };
            const FsOpStats w0 = cfg.sink->opStats(kFsWrite);
            const AsyncWriterStats s0 = cfg.writer->stats();
            ok = reader->start(main_prio + 1) && ok;
            const uint64_t t0 = svcGetSystemTick();
            const uint64_t limit = uint64_t(cfg.seconds) * SYSCLOCK_ARM11;
            uint64_t frame_t = t0;
            uint32_t last_second = 0;
            while (ok && !stop && svcGetSystemTick() - t0 < limit) {
                cpuFrame();
                for (int k = 0; k < 2; k++) {
                    char row[160];
                    soakRow(row, kSoakRow[k], p.frames, k);
                    if (via_writer) {
                        if (cfg.writer->write(stream[k], row, kSoakRow[k])) p.rows++;
                        else p.rows_dropped++;
                    } else {
                        if (used[k] + kSoakRow[k] > kSoakBuffer) directWrite(k);
                        memcpy(direct[k] + used[k], row, kSoakRow[k]);
                        used[k] += kSoakRow[k];
                        p.rows++;
                    }
                    p.csv_bytes += kSoakRow[k];
                }
                p.frames++;
                if (cfg.log && p.frames % 60 == 0) cfg.log(cfg.ctx, p.frames);
                const uint64_t now = svcGetSystemTick();
                p.frame_max_ms = std::max(p.frame_max_ms, ticksToMs(now - frame_t));
                frame_t = now;
                const uint32_t second = uint32_t((now - t0) / SYSCLOCK_ARM11);
                if (second != last_second) {
                    last_second = second;
                    if (cfg.progress && !cfg.progress(cfg.ctx, p.name, second, cfg.seconds)) stop = true;
                }
            }
            p.seconds = ticksToMs(svcGetSystemTick() - t0) / 1000.0f;
            if (via_writer) {
                for (int k = 0; k < 2; k++)
                    if (stream[k] >= 0) cfg.writer->close(stream[k]);
            } else {
                for (int k = 0; k < 2; k++) {
                    directWrite(k);
                    if (fds[k] >= 0) ok = ::close(fds[k]) == 0 && ok;
                }
            }
            waitWriterIdle(cfg.writer, cfg.sink, 30000);  // the CSVs' last writes, the log lines
            reader->stop();
            const FsOpStats w1 = cfg.sink->opStats(kFsWrite);
            const AsyncWriterStats s1 = cfg.writer->stats();
            const float max_ms = w1.max_us > w0.max_us ? float(w1.max_us) / 1000.0f : -1.0f;  // -1: an earlier call
            if (via_writer) {
                p.calls = w1.count - w0.count;
                p.bytes = w1.bytes - w0.bytes;
                p.total_ms = float(w1.total_100us - w0.total_100us) / 10.0f;
                p.max_ms = max_ms;
                for (int b = 0; b < FsOpStats::kBuckets && b < 6; b++) p.buckets[b] = w1.buckets[b] - w0.buckets[b];
                p.rows_dropped += s1.records_dropped - s0.records_dropped;
                ok = ok && s1.write_failures == s0.write_failures;
            } else {
                p.calls = ncalls;
                summarizeCalls(&p, call_us, ncalls);
                p.log_calls = w1.count - w0.count;
                p.log_max_ms = max_ms;
            }
            p.reads = reader->reads.load();
            p.read_mean_ms = p.reads ? ticksToMs(reader->total_ticks) / float(p.reads) : 0.0f;
            p.read_max_ms = ticksToMs(reader->max_ticks);
            p.reads_over_100ms = reader->over_100ms;
            p.ok = ok && p.rows_dropped == 0;
            for (int k = 0; k < 2; k++) unlink(csv[k]);
            n++;
        }
        unlink(reader_path);
        rmdir(cfg.dir);
    }
    free(block);
    free(direct[0]);
    free(direct[1]);
    free(call_us);
    delete reader;
    free(read_buf);
    return n;
}

void formatSdSoakPhase(const SdSoakPhase& p, char* buf, unsigned size) {
    char max[16], median[16], p90[16], log_max[16];
    snprintf(max, sizeof(max), p.max_ms < 0 ? "<= earlier" : "%.1f", p.max_ms);
    snprintf(median, sizeof(median), p.median_ms < 0 ? "-" : "%.1f", p.median_ms);
    snprintf(p90, sizeof(p90), p.p90_ms < 0 ? "-" : "%.1f", p.p90_ms);
    snprintf(log_max, sizeof(log_max), p.log_max_ms < 0 ? "<= earlier" : "%.1f", p.log_max_ms);
    snprintf(buf, size,
             "sd soak %s: %lu frames in %.1f s (longest %.1f ms), %lu rows %lu B (%lu dropped); %lu write calls %lu B "
             "in %.0f ms (%.2f ms per KiB), median %s p90 %s max %s ms, by duration <1/<10/<50/<250/<1000/>=1000 ms: "
             "%lu/%lu/%lu/%lu/%lu/%lu; %lu reads (mean %.1f max %.1f ms, %lu over 100 ms); %s",
             p.name, (unsigned long)p.frames, p.seconds, p.frame_max_ms, (unsigned long)p.rows,
             (unsigned long)p.csv_bytes, (unsigned long)p.rows_dropped, (unsigned long)p.calls, (unsigned long)p.bytes,
             p.total_ms, p.bytes ? p.total_ms / (float(p.bytes) / KiB) : 0.0f, median, p90, max,
             (unsigned long)p.buckets[0], (unsigned long)p.buckets[1], (unsigned long)p.buckets[2],
             (unsigned long)p.buckets[3], (unsigned long)p.buckets[4], (unsigned long)p.buckets[5],
             (unsigned long)p.reads, p.read_mean_ms, p.read_max_ms, (unsigned long)p.reads_over_100ms,
             p.ok ? "ok" : "FAILED");
    if (!strcmp(p.name, "main")) {
        const size_t used = strlen(buf);
        snprintf(buf + used, size > used ? size - used : 0, "; log writer meanwhile: %lu calls, max %s ms",
                 (unsigned long)p.log_calls, log_max);
    }
}

}  // namespace ds
