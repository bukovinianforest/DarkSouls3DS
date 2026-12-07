// The main thread between the two loads of a ThreadedBlobReader queue pass (queuedStep), on the
// reader itself: blob_reader_3ds.cpp is built here against the fake libctru (fake_audio_3ds), with
// a pause that stops the worker at every queuedStep until the test, as the main thread, lets it go.
// Each pause is numbered; the main thread's steps keep the sequence the same however the host
// schedules the two threads (signals sent while the worker is paused or idle, ONESHOT event).
//   - A busy slot of the batch: poll()/pollQueued() cannot close it, so submit(), resume() and
//     submitFile() are refused at that point, and the worker then reads the slot.
//   - The batch closed: the main thread starts the next one between the two loads of a slot the
//     worker read in an earlier pass. The new batch's queued jobs are not read before its head.
//
//   blob_queue_step_tests <map dir>      (any converted map: LOD1 blobs of seven cells are read)
#include <3ds.h>

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

namespace ds {
struct StepPause {
    static void between(uint32_t index);
};
}  // namespace ds
#define DS_QUEUED_STEP_PAUSE StepPause
#include "engine/platform/blob_reader_3ds.cpp"

using namespace ds;
static unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); } } while (0)

namespace {
std::mutex pause_m;
std::condition_variable pause_cv;
bool pause_on = false, paused = false, go = false;
uint32_t pause_calls = 0, pause_index = 0;

// Main thread: waits until the worker is stopped at pause number `call`, at queue slot `index`.
bool atPause(uint32_t call, uint32_t index) {
    std::unique_lock<std::mutex> g(pause_m);
    const bool ok = pause_cv.wait_for(g, std::chrono::seconds(5), [&] { return paused && pause_calls >= call; });
    std::printf("{\"pause\":%u,\"expected\":%u,\"slot\":%u,\"expected_slot\":%u}\n", pause_calls, call, pause_index, index);
    return ok && pause_calls == call && pause_index == index;
}
void release() {
    std::lock_guard<std::mutex> g(pause_m);
    go = true;
    pause_cv.notify_all();
}
void pausesOff() {
    std::lock_guard<std::mutex> g(pause_m);
    pause_on = false;
    pause_cv.notify_all();
}
}  // namespace

void ds::StepPause::between(uint32_t index) {
    std::unique_lock<std::mutex> g(pause_m);
    if (!pause_on) return;
    ++pause_calls;
    pause_index = index;
    paused = true;
    pause_cv.notify_all();
    pause_cv.wait(g, [] { return go || !pause_on; });
    go = paused = false;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: blob_queue_step_tests <map dir>\n"); return 2; }
    const std::string path = std::string(argv[1]) + "/scene.dsm";
    SceneData d;
    CHECK(loadScene(path.c_str(), &d) == LoadError::None);
    // Seven cells with a LOD1 blob: A (head), A0, A1, B (head), B0, B1, C (head).
    std::vector<uint32_t> cells;
    for (uint32_t c = 0; c < d.cell_count && cells.size() < 7; ++c)
        if (d.cells[c].blob_size[1]) cells.push_back(c);
    CHECK(cells.size() == 7);
    if (cells.size() < 7) return 1;
    std::vector<uint8_t*> buf;
    for (uint32_t c : cells) buf.push_back(static_cast<uint8_t*>(std::aligned_alloc(16, (d.cells[c].blob_size[1] + 15u) & ~15u)));
    const uint32_t A = 0, A0 = 1, A1 = 2, B = 3, B0 = 4, B1 = 5, C = 6;

    ThreadedBlobReader reader;
    CHECK(reader.start(path.c_str()));
    uint8_t file_buffer[64];
    TextureRead file_read;
    file_read.path = path.c_str();
    file_read.buffer = file_buffer;
    file_read.capacity = sizeof(file_buffer);
    auto job = [&](uint32_t k, bool queued) {
        return queued ? reader.enqueue(&d, cells[k], 1, buf[k], true) : reader.submit(&d, cells[k], 1, buf[k], true);
    };
    auto refused = [&](uint32_t k) {  // a new batch, of any kind, while this one is open
        return !reader.submit(&d, cells[k], 1, buf[k], true) && !reader.resume(&d, cells[k], 1, buf[k], true, 0) &&
               !reader.submitFile(file_read);
    };
    {
        std::lock_guard<std::mutex> g(pause_m);
        pause_on = true;
    }
    // Batch A: the head is read before anything is queued (its signal is consumed).
    CHECK(job(A, false));
    reader.wait();
    CHECK(job(A0, true));
    // 1. Slot 0 loaded busy, the head not yet: the main thread reports the head but cannot close
    // the batch, so no new batch starts here.
    CHECK(atPause(1, 0));
    CHECK(job(A1, true));  // its signal stays pending: a later pass
    CHECK(reader.poll() == 1);
    CHECK(reader.pollQueued(0) == 0);
    CHECK(refused(B));
    release();
    // 2. Slot 0 read; slot 1 loaded busy: still open.
    CHECK(atPause(2, 1));
    CHECK(reader.pollQueued(0) == 1);
    CHECK(reader.pollQueued(1) == 0);
    CHECK(refused(B));
    release();
    // 3. The pending signal's pass: slot 0, already read and reported, loaded. Here the main thread
    // closes batch A and starts batch B with two queued jobs.
    CHECK(atPause(3, 0));
    CHECK(reader.pollQueued(1) == 1);
    CHECK(job(B, false));
    CHECK(job(B0, true));
    CHECK(job(B1, true));
    release();
    // 4. The worker goes on to slot 1 (B1, busy) and yields to head B: neither B's head nor B0 has
    // been read. The defect read B0 here, after loading head B's state before the switch.
    CHECK(atPause(4, 1));
    CHECK(reader.poll() == 0);
    CHECK(reader.pollQueued(0) == 0);
    release();
    // 5. The next pass: head B read first, then B0 and B1 (a worker without the head check read B1
    // at 4, behind head B's back).
    CHECK(atPause(5, 0));
    CHECK(reader.poll() == 1);
    CHECK(reader.pollQueued(0) == 0);
    CHECK(reader.pollQueued(1) == 0);
    release();
    CHECK(atPause(6, 1));
    CHECK(reader.pollQueued(0) == 1);
    release();
    pausesOff();
    reader.wait();
    CHECK(reader.pollQueued(1) == 1);
    // Batch B closed: the next batch starts and completes.
    CHECK(job(C, false));
    reader.wait();
    CHECK(reader.poll() == 1);
    reader.stop();
    CHECK(reader.workerJoined());
    for (uint8_t* p : buf) std::free(p);
    freeScene(&d);
    std::printf("%u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
