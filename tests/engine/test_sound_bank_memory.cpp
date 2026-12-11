#include "engine/platform/audio_3ds.h"

#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

using namespace ds;

namespace {
enum class ReallocMode { Normal, Fail, Move };
ReallocMode mode = ReallocMode::Normal;
size_t last_realloc_size = 0;
uint32_t realloc_calls = 0;

SoundBankData ownedBank() {
    // The same owned metadata-before-SDAT layout as loadSoundBank, with a large sample tail.
    SoundBankData b;
    constexpr uint32_t info = 32, event = info + sizeof(dsf::SoundInfo);
    constexpr uint32_t variant = event + sizeof(dsf::SoundEvent);
    constexpr uint32_t sample = variant + sizeof(dsf::SoundVariant);
    constexpr uint32_t payload = (sample + sizeof(dsf::SoundSample) + 15) & ~15u;
    b.adpcm_size = 3u * 1024 * 1024;
    b.size = payload + b.adpcm_size;
    b.data = static_cast<uint8_t*>(calloc(b.size, 1));
    assert(b.data);
    dsf::SoundInfo in{};
    in.event_count = in.variant_count = in.sample_count = 1;
    dsf::SoundEvent ev{};
    ev.type = 1; ev.id = 8000; ev.material = dsf::kSoundAnyMaterial;
    ev.variant_count = 1; ev.volume = 0.5f; ev.min_distance = 2; ev.max_distance = 20;
    dsf::SoundVariant var{};
    var.weight = 1;
    dsf::SoundSample sm{};
    sm.samples = 14; sm.bytes = 8; sm.rate = 22050; sm.ps = 0x11;
    memcpy(b.data + info, &in, sizeof(in));
    memcpy(b.data + event, &ev, sizeof(ev));
    memcpy(b.data + variant, &var, sizeof(var));
    memcpy(b.data + sample, &sm, sizeof(sm));
    b.info = reinterpret_cast<const dsf::SoundInfo*>(b.data + info);
    b.events = reinterpret_cast<const dsf::SoundEvent*>(b.data + event);
    b.variants = reinterpret_cast<const dsf::SoundVariant*>(b.data + variant);
    b.samples = reinterpret_cast<const dsf::SoundSample*>(b.data + sample);
    b.event_count = b.variant_count = b.sample_count = 1;
    b.adpcm = b.data + payload;
    b.data[payload] = 0x11;
    return b;
}

void rejectedLayouts() {
    SoundBankData empty;
    assert(discardSoundBankSamples(nullptr) == 0 && discardSoundBankSamples(&empty) == 0);
    auto b = ownedBank();
    const auto saved = b;
    b.adpcm_size--; // not a final SDAT section
    assert(discardSoundBankSamples(&b) == 0 && b.data == saved.data);
    b = saved;
    b.samples = reinterpret_cast<const dsf::SoundSample*>(b.adpcm); // metadata in sample payload
    assert(discardSoundBankSamples(&b) == 0 && b.data == saved.data);
    b = saved;
    b.sample_count = std::numeric_limits<uint32_t>::max(); // multiplication must not wrap
    assert(discardSoundBankSamples(&b) == 0 && b.data == saved.data);
    b = saved;
    b.events = nullptr;
    assert(discardSoundBankSamples(&b) == 0 && b.data == saved.data);
    b = saved;
    const uint32_t calls = realloc_calls;
    // Empty optional arrays retain their null views when the allocation moves.
    b.events = nullptr; b.event_count = 0;
    b.variants = nullptr; b.variant_count = 0;
    b.samples = nullptr; b.sample_count = 0;
    mode = ReallocMode::Move;
    assert(discardSoundBankSamples(&b) == saved.adpcm_size);
    mode = ReallocMode::Normal;
    assert(realloc_calls == calls + 1 && !b.events && !b.variants && !b.samples && b.info);
    freeSoundBank(&b);
}

void playbackAfterTrim(SoundBankData* b, bool force_move) {
    const uint32_t original_size = b->size, payload_bytes = b->adpcm_size;
    const uint32_t prefix = uint32_t(b->adpcm - b->data);
    std::vector<uint8_t> metadata(b->data, b->data + prefix);
    std::vector<uint8_t> first_bytes;
    for (uint32_t i = 0; i < b->sample_count; ++i) first_bytes.push_back(b->adpcm[b->samples[i].offset]);
    Ndsp3dsBackend backend;
    AudioSystem audio;
    assert(backend.init() && audio.init(&backend, b));
    assert(backend.uploadedBytes() == payload_bytes && fakeaudio::bytes == payload_bytes);
    mode = ReallocMode::Fail;
    const auto saved = *b;
    assert(discardSoundBankSamples(b) == 0);
    assert(b->data == saved.data && b->size == saved.size && b->adpcm == saved.adpcm);
    assert(b->info == saved.info && b->events == saved.events && b->samples == saved.samples);
    mode = force_move ? ReallocMode::Move : ReallocMode::Normal;
    assert(discardSoundBankSamples(b) == payload_bytes);
    mode = ReallocMode::Normal;
    assert(last_realloc_size == prefix && b->size == prefix && original_size - b->size == payload_bytes);
    assert(!b->adpcm && b->adpcm_size == 0 && memcmp(metadata.data(), b->data, prefix) == 0);
    assert(b->info->event_count == b->event_count && b->info->sample_count == b->sample_count);
    const uint32_t calls = realloc_calls;
    assert(discardSoundBankSamples(b) == 0 && realloc_calls == calls);
    for (uint32_t i = 0; i < b->event_count; ++i) {
        const auto& e = b->events[i];
        assert(audio.findEvent(e.type, e.id, e.material) == int(i));
    }
    for (uint32_t i = 0; i < b->sample_count; ++i) {
        const size_t n = fakeaudio::queued.size();
        assert(backend.start(0, i, 1, 1));
        assert(fakeaudio::queued.size() == n + 1 && fakeaudio::queued.back().first == first_bytes[i]);
        assert(fakeaudio::queued.back().samples == b->samples[i].samples);
    }
    const auto& event = b->events[0];
    assert(audio.play(event.type, event.id, event.material, {0, 0, 0}));
    audio.shutdown();
    assert(fakeaudio::bytes == 0);
    assert(!audio.init(&backend, b)); // metadata-only banks cannot be uploaded again
    backend.shutdown();
    assert(fakeaudio::refs == 0 && fakeaudio::bytes == 0);
    printf("sound memory: CPU %u -> %u B, DSP %u B; %u events/%u samples preserved (%s realloc)\n",
           original_size, b->size, payload_bytes, b->event_count, b->sample_count, force_move ? "moving" : "normal");
    freeSoundBank(b);
    freeSoundBank(b);
    assert(!b->data && !b->info && !b->samples);
}
// The overlay block on the NDSP backend: reserve, commit checks, overlay samples read from it, and the
// free deferred until the DSP has applied the clear of a stopped overlay voice. Then release() waits
// for a cleared channel (and gives up, counted, when the DSP keeps reporting it playing).
void overlayOnNdsp() {
    auto b = ownedBank();
    dsf::SoundInfo in{};
    in.event_count = in.variant_count = in.sample_count = 1;
    dsf::SoundEvent ev{};
    ev.type = 1; ev.id = 9000; ev.material = dsf::kSoundAnyMaterial;
    ev.variant_count = 1; ev.volume = 0.5f; ev.min_distance = 2; ev.max_distance = 20;
    dsf::SoundVariant var{};
    var.weight = 1;
    dsf::SoundSample sm{};
    sm.offset = 16; sm.samples = 14; sm.bytes = 8; sm.rate = 22050; sm.ps = 0x22;
    SoundBankData meta;
    meta.info = &in; meta.events = &ev; meta.event_count = 1; meta.variants = &var; meta.variant_count = 1;
    meta.samples = &sm; meta.sample_count = 1; meta.adpcm_size = 32;
    Ndsp3dsBackend backend;
    AudioSystem audio;
    assert(!backend.overlayReserve(32));  // no DSP yet
    assert(backend.init() && audio.init(&backend, &b));
    const size_t base_bytes = fakeaudio::bytes;
    assert(!backend.overlayCommit(meta) && !backend.overlayData());
    assert(backend.overlayReserve(32) && !backend.overlayReserve(32) && fakeaudio::bytes == base_bytes + 32);
    memset(backend.overlayData(), 0, 32);
    assert(!backend.overlayCommit(meta));  // the block does not hold the recorded first frame
    backend.overlayData()[16] = 0x22;
    assert(backend.overlayCommit(meta) && audio.attachOverlay(&meta));
    assert(!backend.start(0, 2, 1, 1));  // past both banks
    fakeaudio::auto_complete = false;
    fakeaudio::clocked = true;
    const size_t n = fakeaudio::queued.size();
    assert(audio.play(1, 9000, dsf::kSoundAnyMaterial, {0, 0, 0}) && audio.lastPlay().sample == 1);
    assert(fakeaudio::queued.size() == n + 1 && fakeaudio::queued.back().first == 0x22);
    const auto& base_event = b.events[0];
    assert(audio.play(base_event.type, base_event.id, base_event.material, {0, 0, 0}));
    assert(fakeaudio::queued.back().first == 0x11);
    // stopped while queued: the DSP may still read it until the clear is applied a few frames later
    assert(!audio.detachOverlay() && backend.overlayBytes() == 32);
    fakeaudio::frames += Ndsp3dsBackend::kDrainFrames - 1;
    assert(!audio.detachOverlay() && backend.overlayBytes() == 32);
    fakeaudio::frames += 1;
    assert(audio.detachOverlay() && backend.overlayBytes() == 0 && fakeaudio::bytes == base_bytes);
    assert(fakeaudio::read_after_free == 0);
    assert(audio.findEvent(1, 9000) < 0 && backend.playing(1));  // the base voice plays on
    // release(): the base voice was queued. libctru reports the channel idle as soon as it is cleared,
    // but the DSP decodes it until it applies the clear in a later sound frame; the fake's frame
    // counter now runs with wall time. Nothing may be freed before those frames have passed.
    fakeaudio::timed_frames = true;
    fakeaudio::frame_epoch = std::chrono::steady_clock::now();
    audio.shutdown();
    assert(fakeaudio::read_after_free == 0 && backend.releaseTimeouts() == 0 && fakeaudio::bytes == 0);
    // a DSP whose sound frames stall: one bounded wait, counted and logged, then freed anyway
    fakeaudio::timed_frames = false;
    assert(audio.init(&backend, &b) && audio.play(base_event.type, base_event.id, base_event.material, {0, 0, 0}));
    const auto t0 = std::chrono::steady_clock::now();
    audio.shutdown();
    const double waited_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    assert(backend.releaseTimeouts() == 1 && fakeaudio::bytes == 0 && fakeaudio::read_after_free == 1);
    assert(waited_ms >= Ndsp3dsBackend::kReleaseWaitNs / 1e6 && waited_ms < 1000.0);
    fakeaudio::read_after_free = 0;
    fakeaudio::auto_complete = true;
    fakeaudio::completeAll();
    backend.shutdown();
    freeSoundBank(&b);
    printf("sound memory overlay: blocks freed only after the DSP applied the clears; "
           "stalled DSP: one bounded wait (%.1f ms, counted)\n", waited_ms);
}
} // namespace

extern "C" void* __real_realloc(void*, size_t);
extern "C" void* __wrap_realloc(void* p, size_t size) {
    ++realloc_calls;
    last_realloc_size = size;
    if (mode == ReallocMode::Fail) return nullptr;
    if (mode == ReallocMode::Move) {
        void* moved = malloc(size);
        assert(moved);
        memcpy(moved, p, size);
        free(p);
        return moved;
    }
    return __real_realloc(p, size);
}

int main(int argc, char** argv) {
    rejectedLayouts();
    overlayOnNdsp();
    auto b = ownedBank();
    playbackAfterTrim(&b, true);
    for (int i = 1; i < argc; ++i) {
        assert(loadSoundBank(argv[i], &b) == LoadError::None);
        playbackAfterTrim(&b, i % 2 == 0);
    }
    puts("sound memory lifecycle: PASS (actual NDSP backend with host DSP recorder)");
}
