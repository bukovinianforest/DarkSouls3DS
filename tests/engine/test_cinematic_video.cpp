// CinematicVideo: DSV1 metadata validation and the texture ring schedule (src/gameplay/cutscene/
// cinematic_video.h). The schedule runs against a simulated reader with a latency in frames and checks
// the invariants the console relies on: a slot is never read into while it is drawn in this frame or
// the previous one, a drawn slot holds a resident image of the playing clip no later than the wanted
// one, and images are requested in play order.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <vector>

#include "engine/core/crc32.h"
#include "gameplay/cutscene/cinematic_video.h"

using ds::gameplay::CinematicVideo;
using State = CinematicVideo::SlotState;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

namespace {
constexpr uint32_t kScene = 100100, kImageOffset = 14336, kImageBytes = 51200;

void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); }
void put16(std::vector<uint8_t>& b, size_t at, uint16_t v) { std::memcpy(&b[at], &v, 2); }

struct Pack {
    std::vector<uint8_t> meta;
    uint64_t file_bytes = 0;
};

// The layout of tools/asset_converter/dsconv/cinematic_video.py.
Pack makePack(const std::vector<std::pair<uint32_t, std::vector<uint16_t>>>& clips, uint32_t scene = kScene) {
    uint32_t frames = 0, images = 0;
    for (const auto& c : clips) {
        frames += uint32_t(c.second.size());
        for (uint16_t i : c.second) images = std::max<uint32_t>(images, i + 1u);
    }
    const uint32_t table = 64 + 16 * uint32_t(clips.size()), end = table + 2 * frames;
    const uint32_t data = (end + 4095) & ~4095u;
    Pack p;
    p.meta.assign(end, 0);
    std::memcpy(&p.meta[0], "DSV1", 4);
    put32(p.meta, 4, 1); put32(p.meta, 8, scene); put32(p.meta, 12, 30); put32(p.meta, 16, uint32_t(clips.size()));
    put32(p.meta, 20, frames); put32(p.meta, 24, images); put16(p.meta, 28, 256); put16(p.meta, 30, 512);
    put32(p.meta, 32, 12); put32(p.meta, 36, 65536); put32(p.meta, 40, kImageOffset); put32(p.meta, 44, kImageBytes);
    put32(p.meta, 48, kImageBytes); put32(p.meta, 52, table); put32(p.meta, 56, data);
    uint32_t first = 0, at = table;
    for (size_t i = 0; i < clips.size(); ++i) {
        put32(p.meta, 64 + 16 * i, clips[i].first);
        put32(p.meta, 64 + 16 * i + 4, first);
        put32(p.meta, 64 + 16 * i + 8, uint32_t(clips[i].second.size()));
        for (uint16_t image : clips[i].second) { put16(p.meta, at, image); at += 2; }
        first += uint32_t(clips[i].second.size());
    }
    put32(p.meta, 60, ds::crc32(&p.meta[64], end - 64, ds::crc32(&p.meta[0], 60)));
    p.file_bytes = uint64_t(data) + uint64_t(images) * kImageBytes;
    return p;
}

std::vector<uint16_t> ramp(uint16_t first, uint16_t count) {
    std::vector<uint16_t> v(count);
    for (uint16_t i = 0; i < count; ++i) v[i] = uint16_t(first + i);
    return v;
}

bool openPack(CinematicVideo& v, const Pack& p, uint32_t scene = kScene) {
    return CinematicVideo::metadataBytes(p.meta.data(), 64) == p.meta.size() &&
           v.open(p.meta.data(), uint32_t(p.meta.size()), scene, p.file_bytes);
}

void testValidation() {
    CinematicVideo v;
    const Pack good = makePack({{30, ramp(0, 230)}, {35, std::vector<uint16_t>(200, 230)}});
    CHECK(openPack(v, good));
    CHECK(v.clip(30) == 0 && v.clip(35) == 1 && v.clip(20) == -1);
    CHECK(v.imageCount() == 231 && v.imageOffset() == kImageOffset && v.textureBytes() == 65536);
    CHECK(v.imageAt(0, 0.0f) == 0 && v.imageAt(0, 1.0f) == 30 && v.imageAt(0, 99.0f) == 229 && v.imageAt(1, 3.0f) == 230);
    CHECK(!openPack(v, good, 100105));                       // another scene
    CHECK(!v.valid());
    Pack bad = good; bad.meta[70] ^= 1;                      // clip data under the CRC
    CHECK(!openPack(v, bad));
    bad = good; bad.file_bytes -= 1;                         // truncated image data
    CHECK(!openPack(v, bad));
    CHECK(!openPack(v, makePack({{30, {0, 2, 1}}})));        // images must not go back in play order
    CHECK(!openPack(v, makePack({{30, ramp(0, 2)}, {30, ramp(2, 2)}})));  // one clip per cut
    std::vector<uint8_t> junk(64, 0);
    CHECK(CinematicVideo::metadataBytes(junk.data(), 64) == 0);
}

// The schedule against one sequential reader (as SlotReader): a read ends `latency` frames after the
// previous one ended.
struct Sim {
    CinematicVideo v;
    State state[CinematicVideo::kSlots]{};
    int ready_at[CinematicVideo::kSlots]{};
    int requested_image[CinematicVideo::kSlots];
    int frame = 0, previous_drawn = -1, last_requested = -1, queue_end = 0;
    uint32_t reads = 0, draws = 0;
    Sim() { for (auto& r : requested_image) r = -1; }
    int step(int playing, float time, int upcoming, int latency) {
        for (uint32_t s = 0; s < CinematicVideo::kSlots; ++s)
            if (state[s] == State::Pending && frame >= ready_at[s]) state[s] = State::Ready;
        CinematicVideo::Read r[CinematicVideo::kSlots];
        uint32_t n = 0;
        const int drawn = v.tick(playing, time, upcoming, state, r, &n);
        for (uint32_t i = 0; i < n; ++i) {
            CHECK(r[i].slot < CinematicVideo::kSlots && state[r[i].slot] != State::Pending);
            CHECK(int(r[i].slot) != drawn && int(r[i].slot) != previous_drawn);  // GPU may still read them
            CHECK(int(r[i].image) > last_requested);                             // play order
            CHECK(r[i].bytes == kImageBytes);
            last_requested = int(r[i].image);
            state[r[i].slot] = State::Pending;
            queue_end = std::max(queue_end, frame) + latency;
            ready_at[r[i].slot] = queue_end;
            requested_image[r[i].slot] = int(r[i].image);
            ++reads;
        }
        if (drawn >= 0) {
            CHECK(state[drawn] == State::Ready);
            const int want = v.imageAt(playing, time);
            CHECK(requested_image[drawn] <= want && v.slotImage(uint32_t(drawn)) == requested_image[drawn]);
            ++draws;
        }
        if (playing < 0) CHECK(drawn < 0);
        previous_drawn = drawn;
        ++frame;
        return drawn;
    }
};

void testPrebufferAndPlay() {
    Sim s;
    CHECK(openPack(s.v, makePack({{30, ramp(0, 230)}, {35, std::vector<uint16_t>(200, 230)}})));
    // Cut 20 (3.5 s) plays first: the ring fills with clip 0's first images.
    for (int i = 0; i < 105; ++i) s.step(-1, i / 30.0f, 0, 2);
    CHECK(s.reads == CinematicVideo::kSlots);
    for (uint32_t k = 0; k < CinematicVideo::kSlots; ++k) CHECK(s.v.slotImage(k) == int(k));
    // Cut 30 at 30 fps, one read per frame: every frame shows its own image.
    for (int i = 0; i < 230; ++i) CHECK(s.step(0, i / 30.0f, 1, 1) == i % int(CinematicVideo::kSlots));
    CHECK(s.v.heldFrames() == 0 && s.v.blankFrames() == 0 && s.v.skippedImages() == 0);
    // Cut 35: one image for 200 frames, read during cut 30.
    for (int i = 0; i < 200; ++i) CHECK(s.step(1, i / 30.0f, -1, 1) == 230 % int(CinematicVideo::kSlots));
    CHECK(s.reads == 231 && s.v.blankFrames() == 0);
}

void testSlowReader() {
    Sim s;
    CHECK(openPack(s.v, makePack({{30, ramp(0, 230)}, {35, std::vector<uint16_t>(200, 230)}})));
    for (int i = 0; i < 10; ++i) s.step(-1, 0, 0, 1);
    // Reads of 2-3 frames each (an SD card at a third of the rate): the ring drains, then frames are
    // held or skipped, never shown out of order, and the static clip still appears.
    for (int i = 0; i < 230; ++i) s.step(0, i / 30.0f, 1, 2 + i % 2);
    int shown = 0;
    for (int i = 0; i < 200; ++i) shown += s.step(1, i / 30.0f, -1, 3) >= 0;
    // The static clip's image waits behind the reads queued for the end of the previous clip.
    CHECK(shown >= 175 && s.v.heldFrames() > 0 && s.v.skippedImages() > 0);
    std::printf("slow reader: draws=%u held=%u blank=%u skipped=%u reads=%u\n", s.draws, s.v.heldFrames(),
                s.v.blankFrames(), s.v.skippedImages(), s.reads);
}

void testJumpWithoutPrebuffer() {
    // A pack opened late (no prebuffer) and a clip whose wanted image collides with the held one.
    Sim s;
    CHECK(openPack(s.v, makePack({{30, ramp(0, 40)}, {35, std::vector<uint16_t>(60, 40)}})));
    int blank = 0;
    for (int i = 0; i < 40; ++i) blank += s.step(0, i / 30.0f, 1, 1) < 0;
    CHECK(blank <= 2);
    for (int i = 0; i < 60; ++i) s.step(1, i / 30.0f, -1, 1);
    CHECK(s.step(1, 1.9f, -1, 1) == 40 % int(CinematicVideo::kSlots));
    // Jump far ahead inside a clip: the image is read and shown within a few frames.
    Sim j;
    CHECK(openPack(j.v, makePack({{30, ramp(0, 400)}})));
    for (int i = 0; i < 3; ++i) j.step(0, 0.0f, -1, 1);
    int late = 0;
    while (j.step(0, 10.0f, -1, 1) < 0 && late < 10) ++late;
    CHECK(late < 4 && j.v.skippedImages() > 0);
}
}  // namespace

int main() {
    testValidation();
    testPrebufferAndPlay();
    testSlowReader();
    testJumpWithoutPrebuffer();
    if (failures) {
        std::fprintf(stderr, "cinematic_video_tests: %d failures\n", failures);
        return 1;
    }
    std::printf("cinematic_video_tests: PASS\n");
    return 0;
}
