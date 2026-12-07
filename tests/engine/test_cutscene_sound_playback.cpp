#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/audio/audio_system.h"
#include "gameplay/cutscene/cutscene_sound_playback.h"

using namespace ds;
using namespace ds::gameplay;

namespace {
uint32_t crc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

std::vector<uint8_t> cuesData() {
    const dsf::CutsceneSoundCue cues[] = {
        {10, 4, 0, 180101100, 0.2f, 0.3f},
        {10, 4, 0, 180101100, 0.5f, 0.6f},
        {20, 4, 0, 180101100, 0.0f, 0.1f},
    };
    std::vector<uint8_t> data(sizeof(dsf::CutsceneSoundHeader) + sizeof(cues));
    dsf::CutsceneSoundHeader h{dsf::kCutsceneSoundMagic, dsf::kCutsceneSoundVersion,
                               sizeof(dsf::CutsceneSoundHeader), uint32_t(data.size()), 3, 0, 0};
    std::memcpy(data.data() + sizeof(h), cues, sizeof(cues));
    h.payload_crc32 = crc32(data.data() + sizeof(h), data.size() - sizeof(h));
    std::memcpy(data.data(), &h, sizeof(h));
    return data;
}

struct TestBackend : AudioBackend {
    uint32_t starts = 0;
    uint32_t voiceCount() const override { return 4; }
    bool upload(const SoundBankData&) override { return true; }
    void release() override {}
    bool start(uint32_t, uint32_t, float, float) override { ++starts; return true; }
    void setGains(uint32_t, float, float) override {}
    void stop(uint32_t) override {}
    bool playing(uint32_t) const override { return true; }
};
}  // namespace

void runCutsceneSoundPlaybackTests(int* checks, int* failures) {
#define DCHECK(c) do { ++*checks; if (!(c)) { ++*failures; std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); } } while (0)
    const std::vector<uint8_t> bytes = cuesData();
    CutsceneSoundPlayback playback;
    DCHECK(playback.loadData(bytes.data(), bytes.size()));
    DCHECK(playback.cueCount() == 3);
    std::vector<uint8_t> corrupt = bytes;
    corrupt.back() ^= 1;
    CutsceneSoundPlayback bad;
    DCHECK(!bad.loadData(corrupt.data(), corrupt.size()));

    dsf::SoundEvent event{};
    event.type = 4;
    event.material = dsf::kSoundAnyMaterial;
    event.id = 180101100;
    event.first_variant = 0;
    event.variant_count = 1;
    event.volume = 1.0f;
    event.min_distance = 1.0f;
    event.max_distance = 1000.0f;
    dsf::SoundVariant variant{0, 1};
    SoundBankData bank{};
    bank.events = &event;
    bank.event_count = 1;
    bank.variants = &variant;
    bank.variant_count = 1;
    TestBackend backend;
    AudioSystem audio;
    DCHECK(audio.init(&backend, &bank));
    const Vec3 listener(0, 0, 0);
    DCHECK(playback.update(10, 0.1f, listener, &audio) == 0);
    DCHECK(playback.update(10, 0.25f, listener, &audio) == 1);
    DCHECK(playback.update(10, 0.25f, listener, &audio) == 0);  // no duplicate on the same clock sample
    DCHECK(playback.update(10, 0.55f, listener, &audio) == 1);
    DCHECK(playback.update(20, 0.01f, listener, &audio) == 1);  // cut-local clock resets
    DCHECK(backend.starts == 3);
    playback.reset();
    DCHECK(playback.update(10, 0.25f, listener, &audio) == 1);  // safe restart
    DCHECK(backend.starts == 4);
    audio.shutdown();
#undef DCHECK
}
