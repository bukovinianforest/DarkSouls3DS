// Host tests of AsyncWriter (engine/platform/async_writer.h): order and flush policy, a full queue
// (drops counted, control records kept, a notice in the log), producer threads against a consumer
// thread (nothing torn, lost or reordered), sink failures, the FILE adapter and FileSink, short,
// interrupted, failing and slow writes (fault injection through FileSink::rawWrite), and a bounded
// shutdown while the sink hangs. Then the console's writer thread (async_writer_3ds.cpp, unchanged)
// on a host stand-in for libctru (fake_3ds/3ds.h): its lifecycle with real files, a file that cannot
// be created, a full card, a hung card, producers racing the shutdown, repeated start / stop cycles
// and no thread.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "engine/platform/async_writer.h"
#include "engine/platform/async_writer_3ds.h"
#include "engine/platform/io_activity.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define WCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

// In-memory sink with failure injection; `hang` blocks writes until cleared (a stuck SD card).
class MemorySink : public WriterSink {
public:
    std::string data[AsyncWriter::kMaxStreams], paths[AsyncWriter::kMaxStreams];
    int opens = 0, closes = 0, flushes = 0;
    int fail_open = -1, fail_stream = -1, fail_flush = -1, fail_close = -1;
    size_t fail_after = 0;  // bytes of fail_stream that still succeed
    std::atomic<bool> hang{false}, hanging{false};

    bool open(int s, const char* path) override {
        if (s == fail_open) return false;
        data[s].clear();
        paths[s] = path;
        opens++;
        return true;
    }
    bool write(int s, const void* d, uint32_t n) override {
        while (hang.load()) {
            hanging = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (s == fail_stream && data[s].size() + n > fail_after) return false;
        data[s].append(static_cast<const char*>(d), n);
        return true;
    }
    bool flush(int s) override {
        if (s == fail_flush) return false;
        flushes++;
        return true;
    }
    bool close(int s) override {
        closes++;
        return s != fail_close;
    }
};

std::mutex g_mutex;
void lockMutex(void*) { g_mutex.lock(); }
void unlockMutex(void*) { g_mutex.unlock(); }

int countLines(const std::string& s) {
    int n = 0;
    for (char c : s) n += c == '\n';
    return n;
}

void test_order_and_flush() {
    MemorySink sink;
    AsyncWriter w;
    WCHECK(!w.init(1000, &sink) && !w.init(2048, &sink) && !w.init(4096, nullptr) && w.init(4096, &sink));
    const int log = w.open("log.txt", 200), csv = w.open("a.csv", 0);
    WCHECK(log == 0 && csv == 1);
    w.setNoticeStream(log);
    WCHECK(w.printLine(log, "hello %d", 1) && w.printLine(log, "second"));
    WCHECK(w.write(csv, "a,b\n", 4));
    WCHECK(sink.opens == 0 && w.queuedBytes() > 0);  // producers never touch the sink
    WCHECK(w.service(1000, false) == 5 && w.queuedBytes() == 0);
    WCHECK(sink.data[0] == "hello 1\nsecond\n" && sink.data[1] == "a,b\n" && sink.paths[1] == "a.csv");
    // the log is flushed 200 ms after its first unflushed line, the CSV (no interval) only on request
    WCHECK(sink.flushes == 0 && w.nextFlushMs(1050, 1000) == 150 && w.nextFlushMs(1300, 1000) == 0);
    w.service(1199, false);
    WCHECK(sink.flushes == 0);
    w.service(1200, false);
    WCHECK(sink.flushes == 1 && w.nextFlushMs(1200, 1000) == 1000);
    w.requestFlush(-1);
    w.service(1201, false);
    WCHECK(sink.flushes == 2);
    // a long line is cut at kMaxRecord (and counted), long data is split and arrives whole
    const std::string big(2000, 'x'), bin(1500, 'y');
    WCHECK(w.printLine(log, "%s", big.c_str()) && w.write(csv, bin.data(), uint32_t(bin.size())));
    w.service(1300, false);
    WCHECK(sink.data[0].size() == 15 + AsyncWriter::kMaxRecord - 1 && sink.data[0].back() == '\n');
    WCHECK(sink.data[1] == "a,b\n" + bin);
    // a closed slot is reused only after the consumer closed its file; a second close is ignored (it
    // would free the slot again after a later open took it)
    w.close(csv);
    w.close(csv);
    WCHECK(w.open("b.csv", 0) == 2);
    w.service(1400, false);
    WCHECK(sink.closes == 1 && w.open("c.csv", 0) == 1);
    w.service(1500, true);
    const AsyncWriterStats st = w.stats();
    WCHECK(st.truncated == 1 && st.records_dropped == 0 && st.write_failures == 0 && st.records_discarded == 0);
    WCHECK(st.records_written == 3 + 1 + 3 && st.records_queued == st.records_written + 4 + 1 + 1);
    w.closeAll();
    WCHECK(sink.closes == 4);  // c.csv, b.csv and the log
    w.shutdown();
    WCHECK(!w.printLine(0, "after shutdown") && w.open("x", 0) == -1);

    // records of every size wrap around the ring (padding at the end) and arrive unchanged
    MemorySink sink2;
    AsyncWriter r;
    WCHECK(r.init(4096, &sink2));
    const int s = r.open("wrap", 0);
    std::string expect;
    for (int i = 0; i < 3000; i++) {
        char line[600];
        const int n = snprintf(line, sizeof(line), "%05d %.*s", i, (i * 37) % 480, big.c_str());
        WCHECK(r.printLine(s, "%s", line));
        expect.append(line, size_t(n)).push_back('\n');
        if (i % 3 == 2) r.service(0, false);
    }
    r.service(0, true);
    WCHECK(sink2.data[0] == expect && r.stats().records_dropped == 0);
    printf("async writer: order, flush interval and requests, cut lines, split data, slot reuse, ring wrap\n");
}

void test_close_failures_are_reported_in_final_trailer() {
    MemorySink sink;
    AsyncWriter w;
    WCHECK(w.init(4096, &sink));
    const int log = w.open("final.log", 0, StreamClass::Critical);
    const int csv = w.open("final.csv", 0, StreamClass::Bulk);
    WCHECK(log >= 0 && csv >= 0);
    w.setNoticeStream(log);
    WCHECK(w.printLine(log, "event"));
    WCHECK(w.printLine(csv, "frame"));
    w.service(1, true);
    sink.fail_close = csv;
    w.closeAll();
    const std::string trailer = sink.data[log];
    WCHECK(trailer.find("async writer: stopped:") != std::string::npos);
    WCHECK(trailer.find("0 open and 1 write failures") != std::string::npos);
    WCHECK(trailer.find("0 bulk files still to close after this line") != std::string::npos);
    WCHECK(w.stats().write_failures == 1);
    w.shutdown();
}

void test_overflow() {
    MemorySink sink;
    AsyncWriter w;
    WCHECK(w.init(4096, &sink));
    const int log = w.open("log", 100);
    w.setNoticeStream(log);
    w.service(0, false);
    // no consumer: data stops at capacity - kControlReserve, every later line is dropped and counted
    int queued = 0, dropped = 0;
    const std::string dots(40, '.');  // 49 characters + '\n' per line
    for (int i = 0; i < 200; i++) (w.printLine(log, "line %03d %s", i, dots.c_str()) ? queued : dropped)++;
    AsyncWriterStats a = w.stats();
    WCHECK(queued > 0 && dropped > 0 && a.records_dropped == uint32_t(dropped) && a.bytes_dropped == uint32_t(dropped) * 50);
    WCHECK(a.queue_high_water <= 4096 - AsyncWriter::kControlReserve);
    // control records still fit in the reserve
    const int csv = w.open("csv", 0);
    WCHECK(csv == 1);
    w.service(10, false);
    // the queued lines arrived in order, then one notice with the count
    WCHECK(countLines(sink.data[0]) == queued + 1);
    char first_dropped[32];
    snprintf(first_dropped, sizeof(first_dropped), "line %03d", queued);
    WCHECK(sink.data[0].find("line 000") == 0 && sink.data[0].find(first_dropped) == std::string::npos);
    char notice[96];
    snprintf(notice, sizeof(notice), "async writer: %d records dropped", dropped);
    WCHECK(sink.data[0].find(notice) != std::string::npos && sink.paths[1] == "csv");
    // the queue works again once drained; no second notice without new drops
    WCHECK(w.printLine(log, "after"));
    w.service(20, false);
    WCHECK(countLines(sink.data[0]) == queued + 2 && sink.data[0].find("after\n") != std::string::npos);
    printf("async writer: full queue drops %d of 200 lines (counted, one notice), control records kept\n", dropped);
}

// Three producer threads print numbered lines, a fourth writes CSV rows through the FILE adapter,
// one consumer thread drains a small ring: every line arrives whole and in its producer's order, and
// lines written + dropped = lines attempted.
void test_threads() {
    MemorySink sink;
    AsyncWriter w;
    WCHECK(w.init(8192, &sink));
    w.setProducerLock(lockMutex, unlockMutex, nullptr);
    const int log = w.open("log", 50);
    w.setNoticeStream(-1);  // keep the log free of notices; drops are checked by count
    std::atomic<bool> stop{false};
    std::thread consumer([&] {
        uint32_t now = 0;
        while (!stop.load()) {
            w.service(now++, false);
            std::this_thread::yield();
        }
        w.service(now, true);
    });
    constexpr int kLines = 6000;
    std::atomic<int> refused{0};
    std::vector<std::thread> producers;
    for (int p = 0; p < 3; p++)
        producers.emplace_back([&, p] {
            for (int i = 0; i < kLines; i++)
                if (!w.printLine(log, "p%d %06d %.*s|", p, i, (i * 13 + p) % 90, "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnop"))
                    refused++;
        });
    std::atomic<int> rows_written{0};
    producers.emplace_back([&] {
        FILE* f = w.openFile("rows.csv", 0);
        if (!f) return;
        for (int i = 0; i < kLines; i++) fprintf(f, "%d,%d,%.2f\n", i, i * 7, i * 0.5);
        fclose(f);
        rows_written = kLines;
    });
    for (std::thread& t : producers) t.join();
    // wait until the CSV's close was processed (slot released) before stopping the consumer
    for (int k = 0; k < 2000 && w.queuedBytes() != 0; k++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    stop = true;
    consumer.join();

    // log: every line well formed, each producer's numbers strictly increasing
    int last[3] = {-1, -1, -1}, lines = 0, bad = 0;
    const std::string& s = sink.data[log];
    for (size_t pos = 0; pos < s.size();) {
        const size_t end = s.find('\n', pos);
        if (end == std::string::npos) { bad++; break; }
        const std::string line = s.substr(pos, end - pos);
        pos = end + 1;
        int p = -1, i = -1;
        if (sscanf(line.c_str(), "p%d %d", &p, &i) != 2 || p < 0 || p > 2 || i <= last[p] || line.back() != '|' ||
            line.size() != 10 + size_t((i * 13 + p) % 90) + 1) {
            bad++;
            continue;
        }
        last[p] = i;
        lines++;
    }
    const AsyncWriterStats st = w.stats();
    WCHECK(bad == 0 && lines + refused.load() == 3 * kLines);
    // rows: whole lines in order (dropped rows leave gaps, never torn rows)
    int rows = 0, row_bad = 0, last_row = -1;
    const std::string& c = sink.data[1];
    for (size_t pos = 0; pos < c.size();) {
        const size_t end = c.find('\n', pos);
        if (end == std::string::npos) { row_bad++; break; }
        int i = -1, j = -1;
        float x = 0;
        if (sscanf(c.c_str() + pos, "%d,%d,%f", &i, &j, &x) != 3 || i <= last_row || j != i * 7) row_bad++;
        last_row = i;
        rows++;
        pos = end + 1;
    }
    WCHECK(rows_written == kLines && row_bad == 0 && rows > 0 && sink.paths[1] == "rows.csv");
    WCHECK(uint32_t(lines + rows) == st.records_written && st.records_dropped == uint32_t(refused.load() + kLines - rows));
    WCHECK(st.write_failures == 0 && st.records_discarded == 0 && st.queue_high_water <= 8192);
    printf("async writer: 3 line producers + 1 FILE producer vs consumer, %d lines + %d rows whole and ordered, "
           "%u dropped (8 KiB ring)\n",
           lines, rows, st.records_dropped);
    w.closeAll();
    w.setProducerLock(nullptr, nullptr, nullptr);
}

void test_failures() {
    MemorySink sink;
    AsyncWriter w;
    WCHECK(w.init(4096, &sink));
    sink.fail_open = 1;
    sink.fail_stream = 2;
    sink.fail_after = 12;
    sink.fail_flush = 3;
    const int log = w.open("log", 100), missing = w.open("no/such/dir.csv", 0), full = w.open("full.csv", 0),
              stuck = w.open("stuck.csv", 0);
    w.setNoticeStream(log);
    // producers keep succeeding: failures are the consumer's business
    WCHECK(w.printLine(missing, "row 1") && w.printLine(full, "0123456789") && w.printLine(full, "more"));
    WCHECK(w.printLine(full, "and more") && w.printLine(stuck, "x") && w.printLine(log, "still logging"));
    w.service(0, false);
    w.requestFlush(stuck);
    w.service(1, false);
    const AsyncWriterStats st = w.stats();
    WCHECK(w.streamFailed(missing) && w.streamFailed(full) && w.streamFailed(stuck) && !w.streamFailed(log));
    WCHECK(st.open_failures == 1 && st.write_failures == 2);
    WCHECK(st.records_discarded == 3);  // row 1, "more" (failed), "and more"
    WCHECK(sink.data[2] == "0123456789\n" && sink.data[3] == "x\n");
    const std::string& l = sink.data[0];
    WCHECK(l.find("could not open no/such/dir.csv") != std::string::npos);
    WCHECK(l.find("write failed: full.csv") != std::string::npos && l.find("flush failed: stuck.csv") != std::string::npos);
    WCHECK(l.find("still logging\n") != std::string::npos);
    // a reopened slot starts healthy again
    w.close(missing);
    w.service(2, false);
    sink.fail_open = -1;
    const int again = w.open("again.csv", 0);
    WCHECK(again == 1);
    w.printLine(again, "ok");
    w.service(3, false);
    WCHECK(!w.streamFailed(again) && sink.data[1] == "ok\n");
    // the log itself failing: no notice loop, the others carry on
    MemorySink sink2;
    sink2.fail_stream = 0;
    AsyncWriter v;
    WCHECK(v.init(4096, &sink2));
    const int vlog = v.open("log", 100), vcsv = v.open("csv", 0);
    v.setNoticeStream(vlog);
    v.printLine(vlog, "this line does not fit in zero bytes");
    v.printLine(vcsv, "row");
    v.service(0, true);
    WCHECK(v.streamFailed(vlog) && sink2.data[0].empty() && sink2.data[1] == "row\n" && v.stats().write_failures == 1);
    printf("async writer: open/write/flush failures mark one stream, discard its records, notice in the log\n");
}

void test_files_and_adapter() {
    char dir[] = "/tmp/ds_async_XXXXXX";
    WCHECK(mkdtemp(dir) != nullptr);
    const std::string a = std::string(dir) + "/a.csv", b = std::string(dir) + "/b.csv", l = std::string(dir) + "/log";
    auto slurp = [](const std::string& path) {
        std::string out;
        if (FILE* f = fopen(path.c_str(), "rb")) {
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
            fclose(f);
        }
        return out;
    };
    // openTextOutput without a default writer: a plain stdio file
    bool queued = true;
    WCHECK(defaultWriter() == nullptr);
    FILE* f = openTextOutput(a.c_str(), 0, &queued);
    WCHECK(f && !queued);
    if (f) {
        fputs("plain\n", f);
        fclose(f);
    }
    WCHECK(slurp(a) == "plain\n");
    // with one: queued through FileSink (real files, small buffers)
    FileSink sink;
    AsyncWriter w;
    WCHECK(sink.init(256) && w.init(4096, &sink));
    setDefaultWriter(&w);
    const int log = w.open(l.c_str(), 100);
    w.setNoticeStream(log);
    f = openTextOutput(b.c_str(), 0, &queued);
    WCHECK(f && queued);
    if (f) {
        for (int i = 0; i < 100; i++) fprintf(f, "%d,%d\n", i, i * i);
        fclose(f);
    }
    WCHECK(slurp(b).empty());  // nothing reaches the file before the consumer runs
    w.printLine(log, "logged");
    w.service(0, false);
    std::string rows;
    for (int i = 0; i < 100; i++) rows += std::to_string(i) + "," + std::to_string(i * i) + "\n";
    WCHECK(slurp(b) == rows);  // closed by fclose -> Close record
    w.service(200, false);
    WCHECK(slurp(l) == "logged\n");  // flushed by its interval
    // a file in a missing directory fails on the consumer and is reported in the log
    const std::string bad = std::string(dir) + "/missing/c.csv";
    f = openTextOutput(bad.c_str(), 0, &queued);
    WCHECK(f && queued);
    if (f) {
        fputs("lost\n", f);
        fclose(f);
    }
    w.service(300, true);
    WCHECK(slurp(l).find("could not open " + bad) != std::string::npos);
    setDefaultWriter(nullptr);
    w.service(400, true);
    w.closeAll();
    w.shutdown();
    sink.shutdown();

    // a line the queue cannot take is a stdio error on the FILE adapter (not a silent success); the
    // next line goes through once there is room, and the CSV keeps its order
    MemorySink mem;
    AsyncWriter q;
    WCHECK(q.init(4096, &mem));
    const int qlog = q.open("log", 0);
    FILE* qf = q.openFile("rows.csv", 0);
    WCHECK(qf != nullptr);
    while (q.printLine(qlog, "filler %s", std::string(200, 'f').c_str())) {
    }
    while (q.printLine(qlog, "f")) {  // the last few bytes: smaller than the row below
    }
    const uint32_t dropped_before = q.stats().records_dropped;
    if (qf) {
        WCHECK(fprintf(qf, "row,1\n") < 0 && ferror(qf));
        WCHECK(q.stats().records_dropped == dropped_before + 1);
        q.service(0, false);
        clearerr(qf);
        WCHECK(fprintf(qf, "row,2\n") > 0 && !ferror(qf));
        fclose(qf);
    }
    q.service(0, true);
    WCHECK(mem.data[1] == "row,2\n");
    unlink(a.c_str());
    unlink(b.c_str());
    unlink(l.c_str());
    rmdir(dir);
    printf("async writer: FILE adapter via openTextOutput (queued / plain), FileSink files, a line the full queue "
           "dropped is a stdio error\n");
}

// The writer thread's shutdown pattern with a hung sink: producers never block, the stop waits a
// bounded time and gives up, and once the sink recovers everything queued is written and closed.
void test_hung_shutdown() {
    MemorySink sink;
    AsyncWriter w;
    WCHECK(w.init(4096, &sink));
    w.setProducerLock(lockMutex, unlockMutex, nullptr);
    const int log = w.open("log", 100);
    w.setNoticeStream(log);
    std::atomic<bool> quit{false}, done{false};
    std::thread consumer([&] {
        for (;;) {
            const bool q = quit.load();
            w.service(0, q);
            if (q) {
                w.closeAll();
                done = true;
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    sink.hang = true;
    w.printLine(log, "first");
    for (int k = 0; k < 1000 && !sink.hanging.load(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    WCHECK(sink.hanging.load());
    const auto t0 = std::chrono::steady_clock::now();
    int refused = 0;
    for (int i = 0; i < 2000; i++) refused += !w.printLine(log, "line %d while the card hangs", i);
    const double producer_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    WCHECK(producer_ms < 500 && refused > 0);  // no waiting on the consumer
    quit = true;
    const auto t1 = std::chrono::steady_clock::now();
    while (!done.load() && std::chrono::steady_clock::now() - t1 < std::chrono::milliseconds(100))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const double waited_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    WCHECK(!done.load() && waited_ms < 300);  // bounded: the stop gives up instead of hanging
    sink.hang = false;
    consumer.join();
    WCHECK(done.load() && sink.closes == 1);
    WCHECK(countLines(sink.data[0]) == 1 + (2000 - refused) + 2);  // first, the queued lines, drop notice, trailer
    w.setProducerLock(nullptr, nullptr, nullptr);
    printf("async writer: hung sink, producers %.1f ms for 2000 lines (%d dropped), stop gave up after %.0f ms, "
           "drained after recovery\n",
           producer_ms, refused, waited_ms);
}

std::string slurpFile(const std::string& path) {
    std::string out;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
        fclose(f);
    }
    return out;
}

double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// FileSink with injected faults (rawWrite): short writes, EINTR, an error after a byte budget on one
// file, slow writes.
class FaultySink : public FileSink {
public:
    enum Mode { kNormal, kShort, kInterrupted, kErrorAfter, kSlow };
    std::atomic<int> mode{kNormal};
    std::atomic<int> fault_fd{-1};  // kErrorAfter: only this descriptor fails
    std::atomic<long> budget{0};
    int slow_ms = 0;
    std::atomic<int> calls{0}, short_writes{0}, interrupts{0};

protected:
    ssize_t rawWrite(int fd, const void* d, size_t n) override {
        const int call = ++calls;
        switch (mode.load()) {
        case kShort:
            if (n > 3) {
                short_writes++;
                return FileSink::rawWrite(fd, d, n / 3);
            }
            break;
        case kInterrupted:
            if (call % 2) {
                interrupts++;
                errno = EINTR;
                return -1;
            }
            break;
        case kErrorAfter:
            if (fd == fault_fd.load()) {
                if (budget.load() < long(n)) {
                    errno = EIO;
                    return -1;
                }
                budget -= long(n);
            }
            break;
        case kSlow:
            std::this_thread::sleep_for(std::chrono::milliseconds(slow_ms));
            break;
        default:
            break;
        }
        return FileSink::rawWrite(fd, d, n);
    }
};

// A consumer thread like the console's (service, then closeAll on quit) for writers built by hand.
struct Consumer {
    std::atomic<bool> quit{false};
    std::thread thread;
    explicit Consumer(AsyncWriter* w)
        : thread([this, w] {
              for (;;) {
                  const bool q = quit.load();
                  w->service(0, q);
                  if (q) {
                      w->closeAll();
                      return;
                  }
                  std::this_thread::sleep_for(std::chrono::milliseconds(1));
              }
          }) {}
    void stop(AsyncWriter* w) {
        w->closeInput();
        quit = true;
        thread.join();
    }
};

void test_sink_faults() {
    char dir[] = "/tmp/ds_faults_XXXXXX";
    WCHECK(mkdtemp(dir) != nullptr);
    const std::string d = dir;
    auto rows = [](int n, const char* tag) {
        std::string out;
        for (int i = 0; i < n; i++) out += std::string(tag) + "," + std::to_string(i) + "," + std::to_string(i * 7) + "\n";
        return out;
    };
    // short writes and EINTR: continued and retried, every byte arrives once and in order
    for (int mode : {int(FaultySink::kShort), int(FaultySink::kInterrupted)}) {
        FaultySink sink;
        AsyncWriter w;
        WCHECK(sink.init(256) && w.init(16384, &sink));
        w.setProducerLock(lockMutex, unlockMutex, nullptr);
        sink.mode = mode;
        const std::string path = d + (mode == FaultySink::kShort ? "/short.csv" : "/eintr.csv");
        const int csv = w.open(path.c_str(), 0);
        Consumer c(&w);
        int refused = 0;
        for (int i = 0; i < 300; i++) {
            while (!w.printLine(csv, "%s,%d,%d", mode == FaultySink::kShort ? "s" : "e", i, i * 7)) {
                refused++;
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        }
        c.stop(&w);
        WCHECK(slurpFile(path) == rows(300, mode == FaultySink::kShort ? "s" : "e"));
        WCHECK(w.stats().write_failures == 0 && (mode == FaultySink::kShort ? sink.short_writes > 0 : sink.interrupts > 0));
        w.setProducerLock(nullptr, nullptr, nullptr);
        w.shutdown();
        sink.shutdown();
        unlink(path.c_str());
    }
    // a write error on one file (EIO after 1000 bytes): that stream fails, is reported and counted,
    // its later records are discarded; the log goes on
    {
        FaultySink sink;
        AsyncWriter w;
        WCHECK(sink.init(128) && w.init(16384, &sink));
        const int log = w.open((d + "/log").c_str(), 0);
        w.setNoticeStream(log);
        const int bad = w.open((d + "/bad.csv").c_str(), 0);
        w.service(0, false);
        int fd = -1;
        for (int probe = 0; probe < 1024 && fd < 0; probe++) {  // the bad file's descriptor
            char link[64], target[512];
            snprintf(link, sizeof(link), "/proc/self/fd/%d", probe);
            const ssize_t n = readlink(link, target, sizeof(target) - 1);
            if (n > 0 && std::string(target, size_t(n)) == d + "/bad.csv") fd = probe;
        }
        WCHECK(fd >= 0);
        sink.fault_fd = fd;
        sink.budget = 1000;
        sink.mode = FaultySink::kErrorAfter;
        for (int i = 0; i < 200; i++) WCHECK(w.printLine(bad, "bad,%d,%d", i, i * 7));
        w.printLine(log, "log line after the error");
        w.service(0, true);
        const AsyncWriterStats st = w.stats();
        WCHECK(w.streamFailed(bad) && !w.streamFailed(log) && st.write_failures == 1 && st.records_discarded > 50);
        if (st.write_failures != 1 || st.records_discarded <= 50)
            printf("  EIO case: failed %d/%d, write failures %lu, discarded %lu, written %lu\n", w.streamFailed(bad),
                   w.streamFailed(log), (unsigned long)st.write_failures, (unsigned long)st.records_discarded,
                   (unsigned long)st.records_written);
        w.closeAll();
        const std::string text = slurpFile(d + "/log");
        WCHECK(text.find("async writer: write failed: " + d + "/bad.csv; its output is discarded") != std::string::npos);
        WCHECK(text.find("log line after the error") != std::string::npos);
        WCHECK(text.find("async writer: stopped:") != std::string::npos);
        const std::string got = slurpFile(d + "/bad.csv");
        WCHECK(got.size() <= 1000 && rows(200, "bad").compare(0, got.size(), got) == 0);  // a clean prefix
        w.shutdown();
        sink.shutdown();
        unlink((d + "/log").c_str());
        unlink((d + "/bad.csv").c_str());
    }
    // slow writes (20 ms per SD write): producers are not slowed, the queue drops what does not fit,
    // every line that was queued arrives in order
    {
        FaultySink sink;
        AsyncWriter w;
        WCHECK(sink.init(256) && w.init(4096, &sink));
        w.setProducerLock(lockMutex, unlockMutex, nullptr);
        sink.slow_ms = 20;
        sink.mode = FaultySink::kSlow;
        const std::string path = d + "/slow.csv";
        const int csv = w.open(path.c_str(), 0);
        Consumer c(&w);
        std::string expect;
        const auto t0 = std::chrono::steady_clock::now();
        int dropped = 0;
        for (int i = 0; i < 1000; i++) {
            if (w.printLine(csv, "slow,%d,%d", i, i * 7)) expect += "slow," + std::to_string(i) + "," + std::to_string(i * 7) + "\n";
            else dropped++;
        }
        const double ms = msSince(t0);
        c.stop(&w);
        WCHECK(ms < 200 && dropped > 0 && slurpFile(path) == expect);
        WCHECK(w.stats().records_dropped == uint32_t(dropped));
        w.setProducerLock(nullptr, nullptr, nullptr);
        w.shutdown();
        sink.shutdown();
        unlink(path.c_str());
        printf("async writer: sink faults: short writes and EINTR (all bytes in order), EIO on one file (reported, "
               "counted, the log goes on), 20 ms writes (1000 lines in %.1f ms, %d dropped, the rest in order)\n",
               ms, dropped);
    }
    rmdir(dir);
}

// AsyncWriterThread keeps its state for the life of the process by design (FILE adapters closed by
// exit() still reach it), so the threads under test are statics: their state stays reachable for
// LeakSanitizer.
AsyncWriterThread g_thread_ok, g_thread_fail, g_thread_hung, g_thread_race, g_thread_cycles, g_thread_none;

void test_writer_thread() {
    char dir[] = "/tmp/ds_writer_XXXXXX";
    WCHECK(mkdtemp(dir) != nullptr);
    const std::string d = dir;

    // 1. Four producer threads and a CSV through the FILE adapter against the writer thread; a clean
    // stop drains, flushes and closes everything, frees the ring, keeps the counters, and the adapter
    // left open is rejected without harm.
    WCHECK(g_thread_ok.start(65536, 512, 20) && g_thread_ok.threaded() && g_thread_ok.running());
    AsyncWriter& w = g_thread_ok.writer();
    const int log = w.open((d + "/log").c_str(), 50);
    w.setNoticeStream(log);
    setDefaultWriter(&w);
    bool queued = false;
    FILE* csv = openTextOutput((d + "/a.csv").c_str(), 0, &queued);
    FILE* late = openTextOutput((d + "/late.csv").c_str(), 0, &queued);  // still open at the stop
    WCHECK(csv && late && queued);
    std::atomic<int> refused{0};
    std::vector<std::thread> producers;
    for (int p = 0; p < 4; p++)
        producers.emplace_back([&, p] {
            for (int i = 0; i < 500; i++) {
                if (!w.printLine(log, "p%d %d", p, i)) refused++;
                if (i % 50 == 0) std::this_thread::yield();
            }
        });
    std::string rows;
    for (int i = 0; csv && i < 200; i++) {
        fprintf(csv, "%d,%d\n", i, 3 * i);
        rows += std::to_string(i) + "," + std::to_string(3 * i) + "\n";
    }
    for (std::thread& t : producers) t.join();
    if (csv) fclose(csv);
    if (late) fputs("before the stop\n", late);
    setDefaultWriter(nullptr);
    WCHECK(g_thread_ok.stop(2000) && !g_thread_ok.running() && !w.initialized());
    const std::string text = slurpFile(d + "/log");
    int lines = 0, out_of_order = 0;
    int last[4] = {-1, -1, -1, -1};
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string::npos) break;
        int p = -1, i = -1;
        if (sscanf(text.c_str() + at, "p%d %d", &p, &i) == 2 && p >= 0 && p < 4) {
            lines++;
            if (i <= last[p]) out_of_order++;
            last[p] = i;
        }
        at = nl + 1;
    }
    const AsyncWriterStats st = w.stats();
    WCHECK(lines + refused.load() == 2000 && out_of_order == 0 && st.records_dropped == uint32_t(refused.load()));
    WCHECK(text.rfind("async writer: stopped: ") != std::string::npos &&
           text.substr(text.rfind("async writer: stopped: ")).find('\n') == text.size() - text.rfind("async writer: stopped: ") - 1);
    WCHECK(slurpFile(d + "/a.csv") == rows);
    WCHECK(slurpFile(d + "/late.csv") == "before the stop\n");  // closed by the stop
    WCHECK(st.write_failures == 0 && st.open_failures == 0 && st.queued_bytes == 0 && st.capacity == 65536);
    WCHECK(st.records_discarded == 0 && st.records_written >= uint32_t(lines) + 1 && g_thread_ok.shutdownTimeouts() == 0);
    if (late) {
        WCHECK(fputs("after the stop\n", late) < 0 && ferror(late));  // rejected, reported to stdio
        fclose(late);
    }
    WCHECK(!w.printLine(log, "after the stop") && w.stats().records_rejected >= 2);
    WCHECK(g_thread_ok.stop(10));  // a second stop is a no-op
    printf("async writer thread: 4 producers x 500 lines + a CSV, %d dropped, clean stop drained, flushed and "
           "closed every file (trailer last), counters kept, later lines rejected\n",
           refused.load());

    // 2. A file that cannot be created and a full card (/dev/full: every write fails, ENOSPC): both
    // reported in the log and counted; the producer never notices.
    WCHECK(g_thread_fail.start(8192, 256, 20));
    AsyncWriter& f = g_thread_fail.writer();
    const int flog = f.open((d + "/log2").c_str(), 50);
    f.setNoticeStream(flog);
    const std::string missing = d + "/missing/x.csv";
    const int bad = f.open(missing.c_str(), 0);
    const bool have_full = access("/dev/full", W_OK) == 0;
    const int full = have_full ? f.open("/dev/full", 0) : -1;
    for (int i = 0; i < 20; i++) {
        WCHECK(f.printLine(bad, "row %d", i));  // queued: the failure is the consumer's business
        if (have_full) WCHECK(f.printLine(full, "row %d", i));
    }
    f.requestFlush(-1);
    WCHECK(g_thread_fail.stop(2000));
    const std::string log2 = slurpFile(d + "/log2");
    WCHECK(log2.find("async writer: could not open " + missing) != std::string::npos);
    WCHECK(!have_full || log2.find("failed: /dev/full") != std::string::npos);
    const AsyncWriterStats fs = f.stats();
    WCHECK(fs.open_failures == 1 && fs.write_failures == (have_full ? 1u : 0u) && fs.records_discarded >= 20);
    WCHECK(f.streamFailed(bad) && (!have_full || f.streamFailed(full)));
    printf("async writer thread: a file that cannot be created and a full card%s reported in the log and counted "
           "(%lu open, %lu write failures, %lu records discarded)\n",
           have_full ? " (/dev/full)" : " (no /dev/full, skipped)", (unsigned long)fs.open_failures,
           (unsigned long)fs.write_failures, (unsigned long)fs.records_discarded);

    // 3. A hung card: the thread blocks opening a FIFO that has no reader. Producers keep going without
    // waiting, stop() gives up after its timeout, counts it and frees nothing; the writer stays valid
    // and a new start() is refused while the old thread is stuck. When the card comes back (a reader
    // opens the FIFO) the thread writes what was queued, closes and ends; a second stop frees it and a
    // start reuses the same state.
    const std::string fifo = d + "/card";
    WCHECK(mkfifo(fifo.c_str(), 0600) == 0);
    WCHECK(g_thread_hung.start(4096, 256, 20));
    AsyncWriter& h = g_thread_hung.writer();
    const int hlog = h.open((d + "/log3").c_str(), 50);
    h.setNoticeStream(hlog);
    const int hung = h.open(fifo.c_str(), 0);
    WCHECK(h.printLine(hung, "queued for the hung card"));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));  // the thread is inside open() now
    auto t0 = std::chrono::steady_clock::now();
    int hrefused = 0;
    for (int i = 0; i < 2000; i++) hrefused += !h.printLine(hlog, "line %d while the card hangs", i);
    const double producer_ms = msSince(t0);
    WCHECK(producer_ms < 500 && hrefused > 0);
    t0 = std::chrono::steady_clock::now();
    const bool stopped = g_thread_hung.stop(100);
    const double stop_ms = msSince(t0);
    WCHECK(!stopped && stop_ms >= 90 && stop_ms < 1000 && !g_thread_hung.running());
    WCHECK(g_thread_hung.shutdownTimeouts() == 1);
    WCHECK(&g_thread_hung.writer() == &h && h.initialized());  // nothing freed under the thread
    WCHECK(!h.printLine(hlog, "after the timed-out stop"));    // rejected
    WCHECK(!g_thread_hung.start(4096, 256, 20));               // one stuck writer at most
    WCHECK(!g_thread_hung.stop(10) && g_thread_hung.shutdownTimeouts() == 1);  // waits again, counted once
    const int rd = open(fifo.c_str(), O_RDONLY | O_NONBLOCK);  // the card is back
    WCHECK(rd >= 0);
    std::string got;
    bool eof = false;
    t0 = std::chrono::steady_clock::now();
    while (rd >= 0 && !eof && msSince(t0) < 3000) {
        char buf[256];
        const ssize_t n = read(rd, buf, sizeof(buf));
        if (n > 0) got.append(buf, size_t(n));
        else if (n == 0 && !got.empty()) eof = true;  // the writer closed its end
        else std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (rd >= 0) close(rd);
    WCHECK(eof && got == "queued for the hung card\n");
    WCHECK(g_thread_hung.stop(2000) && !h.initialized());  // a second stop joins it and frees the writer
    const std::string log3 = slurpFile(d + "/log3");       // closed before the FIFO (lower stream id)
    WCHECK(countLines(log3) >= 2000 - hrefused);
    WCHECK(log3.find("records dropped, the queue was full") != std::string::npos);
    WCHECK(log3.find("async writer: stopped:") != std::string::npos);
    WCHECK(g_thread_hung.start(4096, 256, 20) && &g_thread_hung.writer() == &h);  // same state block
    WCHECK(g_thread_hung.stop(1000));
    printf("async writer thread: hung card, producers %.1f ms for 2000 lines (%d dropped), stop gave up after %.0f ms "
           "with nothing freed, a new start refused while stuck; the thread finished once the card came back, a "
           "second stop freed it, the next start reused the same state\n",
           producer_ms, hrefused, stop_ms);

    // 4. Producers racing the shutdown: four threads keep logging while stop() runs. Every line a
    // producer was told was queued is in the file, once; everything else was dropped or rejected.
    WCHECK(g_thread_race.start(8192, 512, 20));
    AsyncWriter& r = g_thread_race.writer();
    const int rlog = r.open((d + "/log5").c_str(), 50);
    std::atomic<bool> go{true};
    std::atomic<int> attempts{0}, accepted{0};
    std::vector<std::thread> racers;
    for (int p = 0; p < 4; p++)
        racers.emplace_back([&, p] {
            for (int i = 0; go.load(); i++) {
                attempts++;
                if (r.printLine(rlog, "r%d %d", p, i)) accepted++;
            }
        });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    WCHECK(g_thread_race.stop(2000));
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    go = false;
    for (std::thread& t : racers) t.join();
    const std::string rtext = slurpFile(d + "/log5");
    int rlines = 0;
    for (size_t at = 0; (at = rtext.find("\nr", at)) != std::string::npos; at++) rlines++;
    rlines += rtext.compare(0, 1, "r") == 0;
    const AsyncWriterStats rs = r.stats();
    WCHECK(rlines == accepted.load() && rs.records_written >= uint32_t(accepted.load()));
    WCHECK(uint32_t(attempts.load() - accepted.load()) == rs.records_dropped + rs.records_rejected);
    WCHECK(rs.records_rejected > 0);
    printf("async writer thread: 4 producers racing stop(): %d lines tried, %d queued and written, %lu dropped, %lu "
           "rejected after the stop began\n",
           attempts.load(), accepted.load(), (unsigned long)rs.records_dropped, (unsigned long)rs.records_rejected);

    // 5. Repeated start / stop cycles: the same state block each time (no growth), a complete log each
    // time (trailer last), counters reset by each start.
    AsyncWriter* first = nullptr;
    int complete = 0;
    for (int cycle = 0; cycle < 30; cycle++) {
        WCHECK(g_thread_cycles.start(4096, 256, 20));
        AsyncWriter& c = g_thread_cycles.writer();
        if (!first) first = &c;
        WCHECK(&c == first);
        const std::string path = d + "/cycle.log";
        const int cl = c.open(path.c_str(), 50);
        c.setNoticeStream(cl);
        for (int i = 0; i < 10; i++) c.printLine(cl, "cycle %d line %d", cycle, i);
        WCHECK(g_thread_cycles.stop(2000));
        const std::string ctext = slurpFile(path);
        complete += countLines(ctext) == 11 && ctext.find("cycle " + std::to_string(cycle) + " line 9\n") != std::string::npos &&
                    ctext.find("async writer: stopped: 10 records written") != std::string::npos;
        WCHECK(c.stats().records_queued == 11 && c.stats().records_written == 10);  // open and 10 lines
    }
    WCHECK(complete == 30);
    printf("async writer thread: 30 start/stop cycles on one state block, every log complete\n");

    // 6. No thread: fail before installing producers; stop must never do caller-side I/O.
    fake3ds::fail_thread_create = true;
    WCHECK(!g_thread_none.start(4096, 256, 20) && !g_thread_none.threaded());
    fake3ds::fail_thread_create = false;
    AsyncWriter& n = g_thread_none.writer();
    const int nlog = n.open((d + "/log4").c_str(), 200);
    n.setNoticeStream(nlog);
    WCHECK(nlog<0 && !n.printLine(0, "unavailable") && slurpFile(d + "/log4").empty());
    WCHECK(g_thread_none.stop(10));
    const std::string ntext = slurpFile(d + "/log4");
    WCHECK(ntext.empty() && !g_thread_none.stopStatus().complete);
    printf("async writer thread: no thread -> start failure, no synchronous stop fallback\n");

    for (const char* name : {"log", "a.csv", "late.csv", "log2", "log3", "log4", "log5", "cycle.log", "card"})
        unlink((d + "/" + name).c_str());
    rmdir(dir);
}

// --- 2026-11-03: stream classes, whole records, shedding, sink timing, run 62 on a slow card ------

size_t countOf(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) n++;
    return n;
}

// Classes, per-file drop notices, records queued whole, shedding: one writer, consumer by hand.
void test_classes_and_shed() {
    MemorySink sink;
    AsyncWriter w;
    WCHECK(w.init(8192, &sink));
    w.setCriticalReserve(2048);
    const int log = w.open("dir/ds3ds.log", 200, StreamClass::Critical);
    const int csv = w.open("dir/profile.csv", 0);
    w.setNoticeStream(log);
    w.service(0, false);
    // bulk rows stop short of the control and critical reserves; log lines may use the critical one
    std::string row(60, 'r');
    row.back() = '\n';
    int rows = 0;
    while (w.write(csv, row.data(), uint32_t(row.size()))) rows++;
    const uint32_t bulk_full = w.queuedBytes();
    WCHECK(bulk_full <= 8192 - 1024 - 2048 && bulk_full + 64 + 1024 + 2048 > 8192);
    int lines = 0;
    while (w.printLine(log, "event %03d ....................................................", lines)) lines++;
    WCHECK(lines >= 25 && w.queuedBytes() > bulk_full + 2048 - 128);
    AsyncWriterStats st = w.stats();
    WCHECK(st.records_dropped == 2 && st.critical_dropped == 1 && w.streamDropped(csv) == 1 && w.streamDropped(log) == 1);
    w.service(0, false);
    WCHECK(sink.data[csv].size() == size_t(rows) * row.size() && countLines(sink.data[log]) == lines + 1);
    WCHECK(sink.data[log].find("async writer: 2 records dropped, the queue was full (") != std::string::npos);
    WCHECK(sink.data[log].find("since start): ds3ds.log 1, profile.csv 1\n") != std::string::npos);

    // a write longer than one record (a long CSV line from the FILE adapter) is queued whole or not at all
    std::string big(1500, 'b');
    big.back() = '\n';
    sink.data[csv].clear();
    int whole = 0, refused = 0;
    for (int i = 0; i < 20; i++) (w.write(csv, big.data(), uint32_t(big.size())) ? whole : refused)++;
    WCHECK(whole >= 2 && whole + refused == 20 && w.streamDropped(csv) == 1 + 3 * uint32_t(refused));
    w.service(0, false);
    WCHECK(sink.data[csv].size() == size_t(whole) * big.size());

    // shedding (a shutdown out of time): bulk records are counted and skipped, critical ones written
    sink.data[csv].clear();
    sink.data[log].clear();
    for (int i = 0; i < 10; i++) {
        w.printLine(csv, "row %d", i);
        w.printLine(log, "line %d", i);
    }
    w.setShedBulk(true);
    w.service(0, false);
    st = w.stats();
    WCHECK(st.records_shed == 10 && st.bytes_shed == 60 && sink.data[csv].empty() && countLines(sink.data[log]) == 10);
    w.closeInput();
    w.closeAll();
    WCHECK(sink.data[log].find("async writer: stopped: ") != std::string::npos);
    const std::string lost = "; lost: 1 critical (log) and " + std::to_string(1 + 3 * refused) +
                             " bulk (CSV) records dropped, 10 bulk records shed at shutdown; 0 bulk files still to "
                             "close after this line\n";
    WCHECK(sink.data[log].find(lost) != std::string::npos);

    // bounded passes, and drop notices at most once a second while behind, at once when caught up
    MemorySink sink2;
    AsyncWriter w2;
    WCHECK(w2.init(16384, &sink2));
    const int log2 = w2.open("ds3ds.log", 0, StreamClass::Critical), csv2 = w2.open("gameplay.csv", 0);
    w2.setNoticeStream(log2);
    w2.service(0, false);
    std::string r100(99, 'g');
    r100 += '\n';
    auto fill = [&] {  // until the ring refuses a row
        while (w2.write(csv2, r100.data(), uint32_t(r100.size()))) {}
    };
    fill();
    const uint32_t before = w2.queuedBytes();
    const uint32_t r1 = w2.service(1000, false, 1024);
    WCHECK(r1 >= 9 && r1 <= 11 && w2.queuedBytes() > 0 && before - w2.queuedBytes() < 1300);
    WCHECK(countOf(sink2.data[log2], "records dropped") == 1);  // the first drop at once
    fill();
    w2.service(1500, false, 1024);
    WCHECK(countOf(sink2.data[log2], "records dropped") == 1);  // behind, 0.5 s later: not yet
    fill();
    w2.service(2000, false, 1024);
    WCHECK(countOf(sink2.data[log2], "records dropped") == 2);  // a second later
    fill();
    w2.service(2100, false);  // caught up: reported at once
    WCHECK(w2.queuedBytes() == 0 && countOf(sink2.data[log2], "records dropped") == 3);
    WCHECK(sink2.data[log2].find(": gameplay.csv 1\n") != std::string::npos);
    w2.closeInput();
    w2.closeAll();
    printf("async writer: critical reserve keeps %d log lines after bulk rows stop, per-file drop notices, long writes "
           "whole or dropped (%d queued, %d dropped), 10 bulk records shed, bounded passes, notices once a second "
           "while behind\n",
           lines, whole, refused);
}

uint64_t steadyUs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}

// FileSink timings with injected slow writes; the call in progress and IoActivity seen from another thread.
void test_sink_timing() {
    char dir[] = "/tmp/ds_timing_XXXXXX";
    WCHECK(mkdtemp(dir) != nullptr);
    const std::string path = std::string(dir) + "/t.csv";
    FaultySink sink;
    WCHECK(sink.init(256));
    sink.setClock(steadyUs);
    AsyncWriter w;
    WCHECK(w.init(16384, &sink));
    const int csv = w.open(path.c_str(), 0);
    w.service(0, false);
    WCHECK(sink.opStats(kFsOpen).count == 1 && sink.opStats(kFsWrite).count == 0);
    WCHECK(sink.currentOp(nullptr) == -1 && (IoActivity::mark().busy & (1u << kIoWriter)) == 0);
    sink.slow_ms = 30;
    sink.mode = FaultySink::kSlow;
    std::string rows;
    for (int i = 0; i < 20; i++) {  // 20 rows, 330 bytes: one 256-byte buffer written, the rest buffered
        const std::string row = "row," + std::to_string(i) + ",abcdefghij\n";
        WCHECK(w.write(csv, row.data(), uint32_t(row.size())));
        rows += row;
    }
    const IoActivity::Mark before = IoActivity::mark();
    std::atomic<bool> done{false};
    std::thread consumer([&] {
        w.service(0, false);  // one buffer drained: a 30 ms write
        done = true;
    });
    int seen = -1;
    bool busy = false;
    for (int k = 0; k < 2000 && !done.load() && seen != kFsWrite; k++) {
        seen = sink.currentOp(nullptr);
        busy = (IoActivity::mark().busy & (1u << kIoWriter)) != 0;
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    consumer.join();
    WCHECK(seen == kFsWrite && busy && (IoActivity::overlap(before) & (1u << kIoWriter)) != 0);
    FsOpStats ws = sink.opStats(kFsWrite);
    WCHECK(ws.count == 1 && ws.bytes > 200 && ws.bytes <= 256 && ws.max_us >= 29000 && ws.buckets[fsOpBucket(30000)] == 1);
    WCHECK(fsOpBucket(999) == 0 && fsOpBucket(1000) == 1 && fsOpBucket(49999) == 2 && fsOpBucket(2000000) == 5);
    w.requestFlush(csv);  // the rest of the buffer: one flush, its write inside it
    w.service(0, false);
    const FsOpStats fl = sink.opStats(kFsFlush);
    ws = sink.opStats(kFsWrite);
    WCHECK(fl.count == 1 && fl.max_us >= 29000 && ws.count == 2 && ws.bytes == rows.size());
    w.requestFlush(csv);  // nothing buffered: no flush call
    w.service(0, false);
    WCHECK(sink.opStats(kFsFlush).count == 1);
    uint32_t window[kFsOps];
    sink.takeWindowMax(window);
    WCHECK(window[kFsWrite] >= 29000 && window[kFsFlush] >= 29000);
    sink.takeWindowMax(window);
    WCHECK(window[kFsWrite] == 0 && window[kFsFlush] == 0);
    sink.mode = FaultySink::kNormal;
    w.close(csv);
    w.service(0, false);
    WCHECK(sink.opStats(kFsClose).count == 1 && sink.fsTotal100us() >= 580 && sink.currentOp(nullptr) == -1);
    const IoActivity::Mark idle = IoActivity::mark();
    WCHECK(IoActivity::overlap(idle) == 0);
    w.closeInput();
    w.closeAll();
    unlink(path.c_str());
    rmdir(dir);
    printf("async writer: file system calls timed (write max %.1f ms, flush max %.1f ms), the call in progress and "
           "IoActivity visible from another thread\n",
           ws.max_us / 1000.0, fl.max_us / 1000.0);
}

// A card that takes bytes at a set rate: FIFOs (4 KiB pipes) drained by a reader thread, shared
// between them like one SD card shared by every file.
struct SlowCard {
    std::vector<std::string> paths;
    std::vector<int> fds;
    std::vector<std::string> got;
    std::mutex m;
    std::atomic<bool> quit{false};
    std::atomic<double> bytes_per_s{1e9};
    std::thread reader;

    SlowCard(const std::string& dir, std::initializer_list<const char*> names) {
        for (const char* n : names) {
            paths.push_back(dir + "/" + n);
            WCHECK(mkfifo(paths.back().c_str(), 0600) == 0);
            const int fd = open(paths.back().c_str(), O_RDONLY | O_NONBLOCK);  // no writer needed yet
            WCHECK(fd >= 0);
            if (fd >= 0) fcntl(fd, F_SETPIPE_SZ, 4096);
            fds.push_back(fd);
            got.emplace_back();
        }
        reader = std::thread([this] {
            double budget = 0;
            auto last = std::chrono::steady_clock::now();
            size_t next = 0;
            while (!quit.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                const auto now = std::chrono::steady_clock::now();
                budget += bytes_per_s.load() * std::chrono::duration<double>(now - last).count();
                last = now;
                if (budget > 8192) budget = 8192;
                for (size_t k = 0; k < fds.size() && budget >= 1; k++, next++) {
                    const size_t i = next % fds.size();
                    char buf[4096];
                    std::lock_guard<std::mutex> g(m);
                    const ssize_t n = fds[i] >= 0 ? read(fds[i], buf, budget < sizeof(buf) ? size_t(budget) : sizeof(buf)) : -1;
                    if (n > 0) {
                        got[i].append(buf, size_t(n));
                        budget -= double(n);
                    }
                }
            }
        });
    }
    // Everything the writer has handed to the card so far: read, or still in the pipe.
    std::string written(size_t i) {
        std::lock_guard<std::mutex> g(m);
        char buf[4096];
        ssize_t n;
        while (fds[i] >= 0 && (n = read(fds[i], buf, sizeof(buf))) > 0) got[i].append(buf, size_t(n));
        return got[i];
    }
    void finish() {  // after the writer closed its ends
        quit = true;
        reader.join();
        for (size_t i = 0; i < fds.size(); i++) {
            char buf[4096];
            ssize_t n;
            while (fds[i] >= 0 && (n = read(fds[i], buf, sizeof(buf))) > 0) got[i].append(buf, size_t(n));
            if (fds[i] >= 0) close(fds[i]);
            unlink(paths[i].c_str());
        }
    }
};

AsyncWriterThread g_thread_run62_old, g_thread_run62_new;

struct Run62Result {
    bool stopped = false;
    double stop_ms = 0;
    std::string log_at_stop, log, profile, gameplay;
    int frames = 0, events = 0, csv_rows = 0;
    AsyncWriterStats st;
    uint32_t dropped_profile = 0, dropped_gameplay = 0;
};

// Run 62 on the host, time scaled ten times: a card that takes bytes at 80 KB/s; 1 s of play below
// that, then 2.5 s producing CSV rows at 1/0.6 of it (the card falls behind and the queue fills),
// then the app's shutdown: the last log lines, the CSVs closed, the writer stopped with a 300 ms
// timeout. `fixed`: this revision's policy (the log critical with an 8 KiB reserve, status reports,
// bulk shed after 50 ms: the SD write in progress then still has to finish, here up to about 150 ms);
// otherwise the policy of run 62's build (one class, no shedding).
Run62Result runRun62(const std::string& dir, bool fixed) {
    Run62Result r;
    AsyncWriterThread& t = fixed ? g_thread_run62_new : g_thread_run62_old;
    SlowCard card(dir, {fixed ? "new.log" : "old.log", fixed ? "new_profile.csv" : "old_profile.csv",
                        fixed ? "new_gameplay.csv" : "old_gameplay.csv"});
    card.bytes_per_s = 80000;
    WCHECK(t.start(32768, 4096, 100, fixed ? 200 : 0));
    AsyncWriter& w = t.writer();
    if (fixed) w.setCriticalReserve(8192);
    const int log = w.open(card.paths[0].c_str(), 200, fixed ? StreamClass::Critical : StreamClass::Bulk);
    w.setNoticeStream(log);
    const int profile = w.open(card.paths[1].c_str(), 0), gameplay = w.open(card.paths[2].c_str(), 0);
    char pad[96];
    memset(pad, 'x', sizeof(pad) - 1);
    pad[sizeof(pad) - 1] = 0;
    auto play = [&](double seconds, double bytes_per_s) {
        const auto t0 = std::chrono::steady_clock::now();
        double sent = 0;
        while (msSince(t0) < seconds * 1000) {
            w.printLine(profile, "%d,profile,%s", r.frames, pad);
            w.printLine(gameplay, "%d,gameplay,%s", r.frames, pad);
            r.csv_rows += 2;
            sent += 2 * (strlen(pad) + 20);
            if (r.frames % 30 == 0) w.printLine(log, "event %d", r.events++);
            r.frames++;
            std::this_thread::sleep_until(t0 + std::chrono::microseconds(int64_t(sent / bytes_per_s * 1e6)));
        }
    };
    play(1.0, 40000);
    w.printLine(log, "phase B start");
    r.events++;
    play(2.5, 80000 / 0.6);
    w.printLine(log, "phase B end");
    r.events++;
    w.printLine(log, "exit after %d frames", r.frames);
    r.events++;
    w.close(gameplay);
    w.close(profile);
    for (int i = 0; i < 10; i++, r.events++) w.printLine(log, "summary %d", i);
    const auto t0 = std::chrono::steady_clock::now();
    r.stopped = fixed ? t.stop(300, 50) : t.stop(300);
    r.stop_ms = msSince(t0);
    r.log_at_stop = card.written(0);  // what reached the card when the app would have exited
    WCHECK(t.stop(10000));         // the host lets the thread finish
    r.st = w.stats();
    r.dropped_profile = w.streamDropped(profile);
    r.dropped_gameplay = w.streamDropped(gameplay);
    card.finish();
    r.log = card.got[0];
    r.profile = card.got[1];
    r.gameplay = card.got[2];
    return r;
}

// Every line whole ("<frame>,<tag>,<pad>"), frames increasing; returns the rows.
int checkCsv(const std::string& text, const char* tag, int* bad) {
    int rows = 0, last = -1;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string::npos) {
            (*bad)++;  // a torn last line
            break;
        }
        int frame = -1;
        char got[16] = "";
        if (sscanf(text.c_str() + at, "%d,%15[a-z],", &frame, got) != 2 || strcmp(got, tag) || frame <= last ||
            nl - at != size_t(strlen(tag) + 97 + std::to_string(frame).size()))
            (*bad)++;
        last = frame;
        rows++;
        at = nl + 1;
    }
    return rows;
}

void test_run62_slow_card() {
    char dir[] = "/tmp/ds_run62_XXXXXX";
    WCHECK(mkdtemp(dir) != nullptr);
    const Run62Result old_policy = runRun62(dir, false);
    const Run62Result fixed = runRun62(dir, true);
    rmdir(dir);

    // run 62's build: the stop times out and the log on the card has neither the last lines nor the trailer
    WCHECK(!old_policy.stopped && old_policy.stop_ms >= 290);
    WCHECK(old_policy.log_at_stop.find("exit after") == std::string::npos);
    WCHECK(old_policy.log_at_stop.find("async writer: stopped:") == std::string::npos);
    WCHECK(old_policy.st.records_dropped > 0);

    // this revision: the same card and timeout; the log is complete when the stop returns
    const std::string& log = fixed.log_at_stop;
    WCHECK(log.find("summary 9\n") != std::string::npos && log.find("async writer: stopped:") != std::string::npos);
    int events = 0;
    for (int i = 0; i < fixed.events; i++) events += log.find("event " + std::to_string(i) + "\n") != std::string::npos;
    const int named = int(countOf(log, "phase B start\n") + countOf(log, "phase B end\n") + countOf(log, "exit after "));
    WCHECK(fixed.st.critical_dropped == 0 && events + named + 10 == fixed.events);  // every log line
    WCHECK(fixed.st.records_dropped > 0 && fixed.st.records_dropped == fixed.dropped_profile + fixed.dropped_gameplay);
    // drops are reported by file while the card is behind, before the line that ended the burst
    const size_t first_notice = log.find("records dropped, the queue was full");
    WCHECK(first_notice != std::string::npos && first_notice < log.find("phase B end"));
    WCHECK(log.find("_profile.csv ") != std::string::npos && log.find("_gameplay.csv ") != std::string::npos);
    WCHECK(countOf(log, "async writer: report ") >= 3);
    // the CSVs: whole rows only; written + dropped + shed = produced
    int bad = 0;
    const int rows = checkCsv(fixed.profile, "profile", &bad) + checkCsv(fixed.gameplay, "gameplay", &bad);
    WCHECK(bad == 0 && uint32_t(rows) + fixed.st.records_dropped + fixed.st.records_shed == uint32_t(fixed.csv_rows));
    printf("async writer thread: run 62 on a slow card (80 KB/s, 2.5 s at 1/0.6 of it, stop(300 ms)): before, the "
           "stop timed out after %.0f ms with the log %s; now the stop %s after %.0f ms with the log complete (%d "
           "lines, %lu critical dropped), %lu CSV rows dropped and %lu shed of %d, reported in %zu notices; every row "
           "whole\n",
           old_policy.stop_ms, old_policy.log_at_stop.find("async writer: stopped:") == std::string::npos
                                   ? "lacking its last lines and trailer"
                                   : "complete",
           fixed.stopped ? "ended" : "timed out", fixed.stop_ms, fixed.events, (unsigned long)fixed.st.critical_dropped,
           (unsigned long)fixed.st.records_dropped, (unsigned long)fixed.st.records_shed, fixed.csv_rows,
           countOf(log, "records dropped, the queue was full"));
}

}  // namespace

void runAsyncWriterTests(int* checks, int* failures) {
    test_order_and_flush();
    test_close_failures_are_reported_in_final_trailer();
    test_overflow();
    test_threads();
    test_failures();
    test_files_and_adapter();
    test_hung_shutdown();
    test_sink_faults();
    test_writer_thread();
    test_classes_and_shed();
    test_sink_timing();
    test_run62_slow_card();
    *checks += g_checks;
    *failures += g_failures;
}
