// SD card write benchmark for the console (app key sd_bench=1): what makes one file write call slow.
//
// Console runs 52-65 timed the async writer thread's SD writes at ~42 ms per KiB (32 KiB: 1.3-1.5 s,
// 4 KiB: 121-222 ms, a few hundred bytes: 14-42 ms), while 64 KiB stdio writes from the main thread
// took 29-42 ms (run 57), about 80x faster per byte. Both go through the same libctru call (2.6.2:
// newlib write -> archive_write -> one FSFILE_Write of the whole buffer, no chunking), so the
// difference is in who calls it and what runs meanwhile. Each case here changes one of those:
//
// - caller: the main thread, a worker two priority levels below it (the log writer's priority) or
//   one level above it, all on the application core;
// - call: POSIX write (what FileSink does) or FSFILE_Write on a file opened through FSUSER directly;
//   a heap or a linear-memory buffer; chunk sizes from 512 B to 64 KiB;
// - load: none, the main thread busy like a 30 fps frame loop (spins, then sleeps), a reader thread
//   one level below main reading 16 KiB blocks (like the blob reader and the ambience streamer), or
//   both;
// - the real path: an AsyncWriterThread (own instance, 32 KiB sink buffer) draining queued rows.
//
// Every case writes a fresh file in its own directory, stops after `bytes` or `max_ms`, and is timed
// per call with the system tick. The files are deleted afterwards. Nothing here logs while a case
// runs; the caller logs the results afterwards (whether another SD writer, e.g. the app's log
// thread, made a file system call during a case is recorded from IoActivity).
#pragma once

#include <cstdint>

namespace ds {

enum class SdCaller : uint8_t { Main, WorkerBelow, WorkerAbove };
enum class SdCall : uint8_t { Posix, FsFile, AsyncWriter };
enum class SdLoad : uint8_t { None = 0, Cpu = 1, Reader = 2, CpuReader = 3 };

struct SdBenchCase {
    const char* name;
    SdCaller caller;
    SdCall call;
    uint32_t chunk;   // bytes per write call (AsyncWriter: the sink buffer)
    SdLoad load;
    bool linear;      // write from a linearAlloc buffer instead of the heap
};

struct SdBenchResult {
    const SdBenchCase* c = nullptr;
    int round = 0;
    bool ok = false;           // the file opened and every call wrote everything
    bool stopped_by_time = false;
    uint32_t calls = 0, bytes = 0;
    float open_ms = 0, close_ms = 0, total_ms = 0;  // total: first write call to the last one's end
    float median_ms = 0, p90_ms = 0, max_ms = 0, mean_ms = 0;
    float kib_per_s = 0;
    // the reader thread during the case (Reader / CpuReader)
    uint32_t reads = 0;
    float read_mean_ms = 0, read_max_ms = 0;
    // the main thread's spin/sleep loop during the case (Cpu / CpuReader): frames it ran
    uint32_t cpu_frames = 0;
    bool other_writer = false;  // IoActivity: another writer (kIoWriter) made a call meanwhile
    // per-call durations, microseconds (first `calls`, at most kMaxCalls)
    static constexpr uint32_t kMaxCalls = 1024;
    uint32_t* call_us = nullptr;
};

struct SdBenchConfig {
    const char* dir = "sdmc:/3ds/DarkSouls3DS/sdbench";  // created; files inside deleted afterwards
    uint32_t bytes = 256 * 1024;  // per case
    uint32_t max_ms = 4000;       // per case
    int rounds = 2;               // every case once per round, in the same order
    uint32_t reader_file_bytes = 1024 * 1024;
    // Called between cases (never during one), e.g. to show progress and pump the APT loop;
    // false stops the benchmark.
    bool (*between)(void* ctx, int done, int total, const SdBenchResult* last) = nullptr;
    // Optional: a counter of another writer's file system calls (the app's log thread); a change
    // during a case sets SdBenchResult::other_writer.
    uint32_t (*other_fs_calls)(void* ctx) = nullptr;
    void* ctx = nullptr;
};

// The case list (static storage).
const SdBenchCase* sdBenchCases(int* count);

// Runs every case `rounds` times. `out` holds at least rounds * case count results; each result's
// call_us points into one block allocated here (freeSdBenchResults releases it). `prep` (optional)
// receives the reader file's preparation (main thread, 64 KiB POSIX writes). Returns the results
// written (fewer when `between` stopped it or memory ran out).
int runSdWriteBenchmark(const SdBenchConfig& cfg, SdBenchResult* out, int max, SdBenchResult* prep);
void freeSdBenchResults(SdBenchResult* out, int n);

// Short names for logs and CSVs.
const char* sdCallerName(SdCaller c);
const char* sdCallName(SdCall c);
const char* sdLoadName(SdLoad l);

// One log line for a result (no newline), e.g.
// "sd bench r0 below posix 32K: main+2 posix 32768 B none, 8 calls 262144 B in 41.2 ms (6213 KiB/s),
//  call median 5.1 p90 5.3 max 6.0 mean 5.2 ms, open 3.1 close 2.0 ms, ok".
void formatSdBenchResult(const SdBenchResult& r, char* buf, unsigned size);
// Per-call durations of every result except the AsyncWriter ones (they have none):
// "case,round,caller,call,chunk,load,linear,index,us". Written with stdio by the calling thread.
bool writeSdBenchCsv(const char* path, const SdBenchResult* r, int n);

// --- Sustained game-like writing (app key sd_soak=<seconds per phase>) -------------------------------
// The cases above are short and write one fresh file at a time. In the game the slow writes came
// minutes into a run, with the log and two CSVs growing together. Each soak phase runs a 30 fps
// stand-in frame loop on the main thread (cpuFrame: 22 ms busy, 11 ms blocked), queues a 150 B and a
// 120 B CSV row every frame (the profile and gameplay CSVs' rate, about 8 KB/s) and calls `log`
// every 60 frames, while a reader one level below main reads 16 KiB every 50 ms:
// - "writer": the rows go through `writer` (the app's AsyncWriter; its thread writes a 32 KiB sink
//   buffer per call), the log too. Call statistics from `sink` (log and CSV writes together).
// - "main": the main thread buffers the rows itself and writes 32 KiB with POSIX write from the
//   frame loop, each call timed; the log still goes through `writer`.
struct SdSoakPhase {
    const char* name = "";
    bool ok = false;
    uint32_t frames = 0;
    float seconds = 0, frame_max_ms = 0;
    uint32_t rows = 0, rows_dropped = 0, csv_bytes = 0;
    // writes: the sink's write calls during the phase ("writer"), or the main thread's ("main")
    uint32_t calls = 0, bytes = 0;
    float total_ms = 0, max_ms = 0, median_ms = -1, p90_ms = -1;
    uint32_t buckets[6] = {};  // < 1, < 10, < 50, < 250, < 1000, >= 1000 ms (FsOpStats buckets)
    // the sink's calls in the "main" phase: the log's own writes
    uint32_t log_calls = 0;
    float log_max_ms = 0;
    // the reader
    uint32_t reads = 0, reads_over_100ms = 0;
    float read_mean_ms = 0, read_max_ms = 0;
};

class AsyncWriter;
class FileSink;
struct SdSoakConfig {
    const char* dir = "sdmc:/3ds/DarkSouls3DS/sdsoak";
    uint32_t seconds = 60;  // per phase
    uint32_t reader_file_bytes = 1024 * 1024;
    AsyncWriter* writer = nullptr;   // required (the app's log writer)
    const FileSink* sink = nullptr;  // its sink
    void (*log)(void* ctx, uint32_t frame) = nullptr;  // one log line, every 60 frames
    // once a second; false stops the soak
    bool (*progress)(void* ctx, const char* phase, uint32_t second, uint32_t seconds) = nullptr;
    void* ctx = nullptr;
};

// Runs the "writer" phase, then the "main" phase; returns the phases written to out (max >= 2).
int runSdSoak(const SdSoakConfig& cfg, SdSoakPhase* out, int max);
void formatSdSoakPhase(const SdSoakPhase& p, char* buf, unsigned size);

}  // namespace ds
