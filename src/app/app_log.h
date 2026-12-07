#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "engine/platform/async_writer_3ds.h"
namespace ds::app {
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
class AppLog {
public:
    ~AppLog() {
        if(started_)stop(); // preserve the original bounded drain on first RAII shutdown
        else stop(0, 0);    // no second 12 s wait after a timed-out explicit shutdown
    }
    void start(const char* path);
    void startSession(const char* path); // null: gameplay without diagnostic files; otherwise bounded/exclusive
    void stop(uint32_t timeout_ms = 12000, uint32_t shed_after_ms = 8000);
    WriterStopStatus stopStatus() const { return writer_.stopStatus(); } // readable after stop; never inferred from a pre-drain sample
    const char* path() const { return path_; } // application log root, unchanged across map sessions
    bool threaded() const { return writer_.threaded(); }
    bool open() const { return stream_ >= 0; }
    bool admitSnapshotPair() { if(snapshot_pairs_>=8)return false;++snapshot_pairs_;return true; }
    float fsCallAgeMs() const { return writer_.fsCallAgeMs(); }
    uint32_t queuedBytes() { return writer_.running()?writer_.writer().queuedBytes():0; }
private:
    void startImpl(const char* path,bool session);
    friend void logf(const char*, ...);
    AsyncWriterThread writer_;
    int stream_ = -1;
    bool started_ = false;
    unsigned snapshot_pairs_=0;
    char path_[AsyncWriter::kMaxPath]{};
};
// Event text is queued in RAM and written by the lower-priority worker, never from a frame update.
struct DeferredLog {
    char text[320] = "";
    size_t used = 0;
    void add(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        char line[sizeof(text)];
        va_list ap;
        va_start(ap, fmt);
        const int n = vsnprintf(line, sizeof(line), fmt, ap);
        va_end(ap);
        if (n <= 0) return;
        const size_t length = std::strlen(line);  // one record is capped to the log API's line buffer
        const size_t separator = used ? 1 : 0;
        if (used + separator + length >= sizeof(text)) flush();
        if (length >= sizeof(text)) return;
        if (used) text[used++] = '\n';
        std::memcpy(text + used, line, length + 1);
        used += length;
    }
    void flush() {
        if (used) logf("%s", text);
        used = 0;
        text[0] = 0;
    }
};

} // namespace ds::app
