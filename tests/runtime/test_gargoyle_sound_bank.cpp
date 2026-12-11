// GargoyleSoundBank (src/runtime/gargoyle_sound_bank.cpp) against the host port stand-in and a recording
// audio backend: wake/claim/read/attach, the allocation retry, sleep waiting for overlay voices, the
// 55/70 m hysteresis and a missing file. Every step is one 30 FPS frame (dt 1/30).
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "engine/core/crc32.h"
#include "gameplay/boss/bell_gargoyle_source_tables.h"
#include "gargoyle_sound_port_host.h"
#include "runtime/gargoyle_sound_bank.h"

namespace ds::app {
static std::string g_log;
void logf(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_log += line;
    g_log += '\n';
}
}  // namespace ds::app

using namespace ds;
using namespace ds::runtime;
namespace host = ds::runtime::gargoyle_sound_host;
namespace source = ds::gameplay::bell_gargoyle_source;

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        ++g_checks;                                                      \
        if (!(c)) {                                                      \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);      \
            ++g_failed;                                                  \
        }                                                                \
    } while (0)

namespace {
constexpr float kDt = 1.0f / 30.0f;
constexpr uint32_t kOverlayId = 888888888;  // c5352 type 1 cue of the real bank (spec "Sound bank")

// Recording backend with an overlay block (heap stands in for linear memory). A voice that played an
// overlay sample keeps the block "read" for `drain_polls` overlayRelease() calls after it was stopped.
struct FakeBackend : AudioBackend {
    struct V {
        bool on = false;
        uint32_t sample = 0;
    } v[16];
    uint32_t base_samples = 0;
    uint8_t* overlay = nullptr;
    uint32_t overlay_bytes = 0, reserve_calls = 0, reserve_failures = 0, frees = 0, commits = 0;
    uint32_t drain_polls = 0, draining = 0, release_polls = 0;
    const SoundBankData* meta = nullptr;
    uint8_t last_overlay_byte = 0;
    bool overlay_voice[16] = {};
    uint32_t voiceCount() const override { return 16; }
    bool upload(const SoundBankData& b) override {
        base_samples = b.sample_count;
        return true;
    }
    void release() override {
        std::free(overlay);
        overlay = nullptr;
        meta = nullptr;
    }
    bool start(uint32_t voice, uint32_t sample, float, float) override {
        overlay_voice[voice] = sample >= base_samples;
        if (overlay_voice[voice]) {
            if (!overlay || !meta || sample - base_samples >= meta->sample_count) return false;
            last_overlay_byte = overlay[meta->samples[sample - base_samples].offset];
        }
        v[voice] = V{true, sample};
        return true;
    }
    void setGains(uint32_t, float, float) override {}
    void stop(uint32_t voice) override {
        if (v[voice].on && overlay_voice[voice]) draining = drain_polls;
        v[voice].on = false;
    }
    bool playing(uint32_t voice) const override { return v[voice].on; }
    bool overlayReserve(uint32_t bytes) override {
        ++reserve_calls;
        if (reserve_failures) {
            --reserve_failures;
            return false;
        }
        if (overlay || !bytes) return false;
        overlay = static_cast<uint8_t*>(std::calloc(bytes, 1));
        overlay_bytes = bytes;
        return overlay != nullptr;
    }
    uint8_t* overlayData() override { return overlay; }
    bool overlayCommit(const SoundBankData& m) override {
        if (!overlay) return false;
        ++commits;
        meta = &m;
        return true;
    }
    bool overlayRelease() override {
        ++release_polls;
        if (draining) {
            --draining;
            return false;
        }
        if (overlay) ++frees;
        std::free(overlay);
        overlay = nullptr;
        overlay_bytes = 0;
        meta = nullptr;
        return true;
    }
};

// Bank of `events` events (`type`, ids `id`, `id`+1, ...), each with one variant of sample 0 (offset 0,
// 8 bytes), SDAT of `sdat` bytes starting with `marker`.
struct Bank {
    dsf::SoundInfo info{};
    std::vector<dsf::SoundEvent> events;
    dsf::SoundVariant variant{};
    dsf::SoundSample sample{};
    std::vector<uint8_t> sdat;
    SoundBankData data;
    Bank(uint8_t type, uint32_t id, uint32_t sdat_bytes, uint8_t marker, uint32_t event_count = 1)
        : events(event_count), sdat(sdat_bytes, 0x11) {
        sdat[0] = marker;
        for (uint32_t i = 0; i < event_count; ++i) {
        dsf::SoundEvent& event = events[i];
        event.type = type;
        event.id = id + i;
        event.material = dsf::kSoundAnyMaterial;
        event.first_variant = 0;
        event.variant_count = 1;
        event.volume = 0.5f;
        event.min_distance = 2.0f;
        event.max_distance = 40.0f;
        }
        variant = {0, 1};
        sample.offset = 0;
        sample.samples = 14;
        sample.bytes = 8;
        sample.rate = 16000;
        info.event_count = event_count;
        info.variant_count = info.sample_count = 1;
        data.info = &info;
        data.events = events.data();
        data.event_count = event_count;
        data.variants = &variant;
        data.variant_count = 1;
        data.samples = &sample;
        data.sample_count = 1;
        data.adpcm = sdat.data();
        data.adpcm_size = uint32_t(sdat.size());
    }
};

// A DSS1 container of `b` as the converter writes it (tools/asset_converter/dsconv/sound.py write_bank),
// same layout as tests/engine/test_audio.cpp bankFile.
std::vector<uint8_t> bankFile(const SoundBankData& b) {
    struct Sec {
        uint32_t type;
        const void* data;
        uint32_t size, count;
    } secs[5] = {
        {dsf::kSecSoundInfo, b.info, sizeof(dsf::SoundInfo), 1},
        {dsf::kSecSoundEvents, b.events, b.event_count * uint32_t(sizeof(dsf::SoundEvent)), b.event_count},
        {dsf::kSecSoundVariants, b.variants, b.variant_count * uint32_t(sizeof(dsf::SoundVariant)), b.variant_count},
        {dsf::kSecSoundSamples, b.samples, b.sample_count * uint32_t(sizeof(dsf::SoundSample)), b.sample_count},
        {dsf::kSecSoundData, b.adpcm, b.adpcm_size, 1},
    };
    uint32_t off = uint32_t(sizeof(dsf::FileHeader) + 5 * sizeof(dsf::SectionEntry));
    std::vector<uint8_t> out(off);
    for (uint32_t i = 0; i < 5; i++) {
        off = (off + 3) & ~3u;
        dsf::SectionEntry e{};
        e.type = secs[i].type;
        e.offset = off;
        e.size = secs[i].size;
        e.count = secs[i].count;
        std::memcpy(&out[sizeof(dsf::FileHeader) + i * sizeof(e)], &e, sizeof(e));
        out.resize(off + secs[i].size);
        std::memcpy(&out[off], secs[i].data, secs[i].size);
        off += secs[i].size;
    }
    out.resize((off + 3) & ~3u);
    dsf::FileHeader h{};
    h.magic = dsf::kSoundMagic;
    h.version = dsf::kSoundVersion;
    h.header_size = sizeof(h);
    h.file_size = uint32_t(out.size());
    h.section_count = 5;
    h.section_table_offset = sizeof(h);
    h.meta_end = uint32_t(out.size());
    h.meta_crc32 = crc32(out.data() + sizeof(h), out.size() - sizeof(h));
    std::memcpy(out.data(), &h, sizeof(h));
    return out;
}

std::string g_dir;
std::string writeBank(const char* name, uint32_t sdat_bytes, uint32_t events = 1) {
    Bank overlay(1, kOverlayId, sdat_bytes, 0x5A, events);
    const std::vector<uint8_t> file = bankFile(overlay.data);
    const std::string path = g_dir + "/" + name;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return path;
    std::fwrite(file.data(), 1, file.size(), f);
    std::fclose(f);
    return path;
}

// The player `d` metres from the bank's centre along +x.
Vec3 at(float d) { return Vec3(source::kSoundCentre[0] + d, source::kSoundCentre[1], source::kSoundCentre[2]); }

size_t count(const std::string& text, const char* what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
    return n;
}

struct Rig {
    Bank base{8, 1001, 64, 0x01};
    FakeBackend backend;
    AudioSystem audio;
    GargoyleSoundBank bank;
    Rig() {
        host::reset();
        app::g_log.clear();
        audio.init(&backend, &base.data);
        audio.setListener(at(0), 0.0f);
    }
    // One frame in the order of the game: the bank's update (updateAudio), then the caller's budget rebuild
    // (afterActorResidency of the next frame) reports the claim applied.
    void frame(const Vec3& p, bool apply = true) {
        bank.update(p, kDt);
        audio.update();
        if (apply && bank.claimBytes()) bank.setClaimApplied(true);
    }
};

void wake_claims_then_attaches(const std::string& path) {
    Rig r;
    host::polls_before_ready = 3;
    CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
    CHECK(r.bank.claimBytes() == 0 && !r.bank.attached());
    r.bank.update(at(50), kDt);  // frame 1: wake
    CHECK(r.bank.claimBytes() == 4096 && r.bank.state() == GargoyleSoundBank::State::Claiming);
    r.bank.update(at(50), kDt);  // the claim is not applied yet: no block
    CHECK(r.backend.reserve_calls == 0 && r.backend.overlay == nullptr);
    r.bank.setClaimApplied(true);
    r.bank.update(at(50), kDt);  // reserve + request
    CHECK(r.backend.reserve_calls == 1 && r.backend.overlay_bytes == 4096 && host::requests == 1);
    CHECK(r.bank.state() == GargoyleSoundBank::State::Reading && !r.bank.attached());
    CHECK(r.audio.findEvent(1, kOverlayId) < 0);  // silent until the read completes
    for (int i = 0; i < 2; ++i) r.bank.update(at(50), kDt);
    CHECK(r.bank.state() == GargoyleSoundBank::State::Reading);
    r.bank.update(at(50), kDt);  // third poll: read, commit, attach
    CHECK(r.bank.attached() && r.backend.commits == 1 && r.audio.overlayBytes() == 4096);
    CHECK(r.bank.claimBytes() == 4096 && r.bank.heldBytes() == 4096);
    CHECK(r.backend.overlay && r.backend.overlay[0] == 0x5A);  // SDAT, not the prefix
    CHECK(r.audio.findEvent(1, kOverlayId) == 1);              // base event_count + 0
    CHECK(r.audio.play(1, kOverlayId, dsf::kSoundAnyMaterial, at(1)) && r.backend.last_overlay_byte == 0x5A);
    CHECK(count(app::g_log, "gargoyle sounds:") == 4);  // open, wake, reserved/reading, attached
    CHECK(count(app::g_log, "linear_free=") == 3 && count(app::g_log, "heap_free=") == 3);
    r.bank.close();
    CHECK(r.backend.overlay == nullptr && r.backend.frees == 1 && host::closes == 1);
    std::printf("gargoyle sounds: wake_claims_then_attaches\n");
}

void alloc_failure_retries(const std::string& path) {
    Rig r;
    CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
    r.backend.reserve_failures = 3;
    int frames = 0;
    while (!r.bank.attached() && frames < 30) {
        r.frame(at(50));
        ++frames;
        if (r.backend.reserve_calls <= 3) CHECK(r.bank.claimBytes() == 4096 && r.backend.overlay == nullptr);
    }
    CHECK(r.bank.attached() && r.backend.reserve_calls == 4);
    CHECK(count(app::g_log, "allocation failed") == 1);
    r.bank.close();
    std::printf("gargoyle sounds: alloc_failure_retries (%d frames)\n", frames);
}

void sleep_waits_for_voices(const std::string& path) {
    Rig r;
    CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
    for (int i = 0; i < 10 && !r.bank.attached(); ++i) r.frame(at(50));
    CHECK(r.bank.attached());
    r.backend.drain_polls = 3;
    CHECK(r.audio.play(1, kOverlayId, dsf::kSoundAnyMaterial, at(1)));
    int overlay_voice = -1;
    for (int i = 0; i < 16; ++i)
        if (r.backend.v[i].on && r.backend.overlay_voice[i]) overlay_voice = i;
    CHECK(overlay_voice >= 0);
    r.frame(at(75));  // sleep: Releasing
    CHECK(r.bank.state() == GargoyleSoundBank::State::Releasing && r.bank.claimBytes() == 4096);
    uint32_t frames = 0;
    while (r.bank.claimBytes() && frames < 30) {
        CHECK(r.backend.overlay != nullptr);  // the claim lasts as long as the block
        r.frame(at(75));
        ++frames;
    }
    CHECK(overlay_voice >= 0 && !r.backend.v[overlay_voice].on);  // stopped by detachOverlay
    CHECK(frames == 4 && r.backend.release_polls == 4);  // 3 declined polls, then the free
    CHECK(r.bank.claimBytes() == 0 && r.backend.overlay == nullptr && r.backend.frees == 1);
    CHECK(r.bank.state() == GargoyleSoundBank::State::Asleep && r.audio.findEvent(1, kOverlayId) < 0);
    r.bank.close();
    std::printf("gargoyle sounds: sleep_waits_for_voices (%u frames)\n", frames);
}

void hysteresis(const std::string& path) {
    {
        Rig r;  // asleep at 60/65 m stays asleep
        CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
        for (int i = 0; i < 20; ++i) {
            r.frame(at(i % 2 ? 65.f : 60.f));
            CHECK(r.bank.state() == GargoyleSoundBank::State::Asleep && r.bank.claimBytes() == 0);
        }
        CHECK(r.backend.reserve_calls == 0);
    }
    {
        Rig r;  // attached, then 60/65 m stays attached
        CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
        for (int i = 0; i < 10 && !r.bank.attached(); ++i) r.frame(at(50));
        CHECK(r.bank.attached());
        for (int i = 0; i < 20; ++i) {
            r.frame(at(i % 2 ? 65.f : 60.f));
            CHECK(r.bank.attached() && r.bank.claimBytes() == 4096);
        }
        CHECK(r.backend.reserve_calls == 1 && r.backend.frees == 0);
        // The radii themselves: awake through 70 m, asleep beyond it.
        r.frame(at(source::kSoundSleep - 0.01f));
        CHECK(r.bank.attached());
        r.frame(at(source::kSoundSleep + 0.01f));
        CHECK(!r.bank.attached());
    }
    std::printf("gargoyle sounds: hysteresis\n");
}

void missing_file() {
    Rig r;
    const std::string path = g_dir + "/no_such_gargoyle_sounds.dsb";
    CHECK(!r.bank.open(path.c_str(), &r.audio, &r.backend));
    CHECK(r.bank.state() == GargoyleSoundBank::State::Disabled && r.bank.claimBytes() == 0);
    for (int i = 0; i < 10; ++i) r.frame(at(i % 2 ? 1.f : 80.f));
    CHECK(r.bank.claimBytes() == 0 && r.backend.reserve_calls == 0 && host::requests == 0);
    CHECK(count(app::g_log, "missing") == 1);
    r.bank.close();
    r.bank.close();
    std::printf("gargoyle sounds: missing_file\n");
}

// Task 10 (ruling R3): the caller's fixed term (c5352) joins the claim with or without audio, is applied only
// after a setClaimApplied that saw it, counts as held while loaded, and goes at close().
void fixed_term(const std::string& path) {
    Rig r;
    GargoyleSoundBank silent;  // no audio: disabled, the fixed term still counts
    silent.setFixedClaim(1000, false);
    CHECK(silent.state() == GargoyleSoundBank::State::Disabled && silent.claimBytes() == 1000 && !silent.fixedClaimApplied());
    silent.setClaimApplied(true);
    CHECK(silent.fixedClaimApplied() && silent.heldBytes() == 0);
    silent.setFixedClaim(1000, true);
    CHECK(silent.fixedClaimApplied() && silent.heldBytes() == 1000);
    silent.setFixedClaim(2000, true);  // a changed term waits for the next application
    CHECK(!silent.fixedClaimApplied() && silent.claimBytes() == 2000 && silent.heldBytes() == 2000);
    silent.setClaimApplied(false);
    CHECK(!silent.fixedClaimApplied());
    silent.setFixedClaim(0, true);  // no term: nothing held, nothing applied
    silent.setClaimApplied(true);
    CHECK(silent.claimBytes() == 0 && silent.heldBytes() == 0 && !silent.fixedClaimApplied());
    // With the bank's own claim: both add up; close() drops both.
    CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
    r.bank.setFixedClaim(1000, false);
    r.frame(at(50));
    CHECK(r.bank.claimBytes() == 4096 + 1000 && r.bank.fixedClaimApplied());
    r.bank.setFixedClaim(1000, true);
    for (int i = 0; i < 8 && !r.bank.attached(); ++i) r.frame(at(50));
    CHECK(r.bank.attached() && r.bank.heldBytes() == 4096 + 1000);
    r.bank.close();
    CHECK(r.bank.claimBytes() == 0 && r.bank.heldBytes() == 0 && !r.bank.fixedClaimApplied());
    std::printf("gargoyle sounds: fixed_term\n");
}

// Beyond the brief: the 1 MiB SDAT cap, a bank without audio, and close() in the middle of a read.
void edges(const std::string& path, const std::string& big, const std::string& wide) {
    {
        // A metadata prefix beyond the 4 KiB buffer fails closed: disabled, one line, nothing reserved.
        Rig r;
        CHECK(!r.bank.open(wide.c_str(), &r.audio, &r.backend));
        CHECK(r.bank.state() == GargoyleSoundBank::State::Disabled && count(app::g_log, "gargoyle sounds:") == 1);
        CHECK(count(app::g_log, "exceeds") == 1);
        r.frame(at(1));
        CHECK(r.bank.claimBytes() == 0 && r.backend.reserve_calls == 0 && host::requests == 0);
    }
    {
        Rig r;
        CHECK(!r.bank.open(big.c_str(), &r.audio, &r.backend));
        CHECK(r.bank.state() == GargoyleSoundBank::State::Disabled && count(app::g_log, "unusable") == 1);
        r.frame(at(1));
        CHECK(r.bank.claimBytes() == 0 && r.backend.reserve_calls == 0);
    }
    {
        Rig r;
        AudioSystem silent;  // not initialized (no DSP)
        CHECK(!r.bank.open(path.c_str(), &silent, &r.backend) && r.bank.claimBytes() == 0);
    }
    {
        Rig r;
        host::polls_before_ready = 100;
        CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
        for (int i = 0; i < 4; ++i) r.frame(at(50));
        CHECK(r.bank.state() == GargoyleSoundBank::State::Reading && host::pending);
        r.frame(at(80));  // sleep during the read: the block stays until the read is done
        CHECK(r.bank.state() == GargoyleSoundBank::State::Releasing && r.backend.overlay && r.bank.claimBytes() == 4096);
        r.bank.close();  // reader closed first, then the block freed
        CHECK(host::closes == 1 && !host::pending && r.backend.overlay == nullptr && r.backend.frees == 1);
        CHECK(r.bank.claimBytes() == 0 && r.bank.state() == GargoyleSoundBank::State::Disabled);
    }
    {
        Rig r;
        host::fail_read = true;
        CHECK(r.bank.open(path.c_str(), &r.audio, &r.backend));
        for (int i = 0; i < 10; ++i) r.frame(at(50));
        CHECK(r.bank.state() == GargoyleSoundBank::State::Disabled && r.bank.claimBytes() == 0);
        CHECK(r.backend.overlay == nullptr && r.backend.frees == 1 && count(app::g_log, "read failed") == 1);
    }
    std::printf("gargoyle sounds: edges (4 KiB prefix cap, SDAT cap, no audio, close while reading, failed read)\n");
}
// Optional: the converter's real bank (Task 3 output, local only). It must open, wake and attach, with the
// c5352 cue 888888888 (type 1), 535099999 (type 5) and 130300002 (type 3) found in the overlay.
void real_bank(const char* real) {
    Rig r;
    CHECK(r.bank.open(real, &r.audio, &r.backend));
    for (int i = 0; i < 10 && !r.bank.attached(); ++i) r.frame(at(0));
    CHECK(r.bank.attached() && r.audio.overlayBytes() == r.bank.claimBytes() && r.bank.claimBytes() > 300000);
    CHECK(r.audio.findEvent(1, 888888888) >= 1 && r.audio.findEvent(5, 535099999) >= 1 && r.audio.findEvent(3, 130300002) >= 1);
    const uint32_t sdat = r.audio.overlayBytes();
    for (int i = 0; i < 10 && r.bank.claimBytes(); ++i) r.frame(at(80));
    CHECK(r.bank.claimBytes() == 0 && r.backend.frees == 1);
    std::printf("gargoyle sounds: real bank %s SDAT %lu B attached and released\n%s", real, (unsigned long)sdat,
                app::g_log.c_str());
}
}  // namespace

int main(int argc, char** argv) {
    g_dir = argc > 1 ? argv[1] : ".";
    const std::string path = writeBank("gargoyle_sounds_test.dsb", 4096);
    const std::string big = writeBank("gargoyle_sounds_big_test.dsb", GargoyleSoundBank::kMaxSdatBytes + 16);
    // Enough events that the prefix (header, table, SINF..SSMP) outgrows kMetaCapacity.
    const uint32_t wide_events = GargoyleSoundBank::kMetaCapacity / uint32_t(sizeof(dsf::SoundEvent)) + 1;
    const std::string wide = writeBank("gargoyle_sounds_wide_test.dsb", 4096, wide_events);
    wake_claims_then_attaches(path);
    alloc_failure_retries(path);
    sleep_waits_for_voices(path);
    hysteresis(path);
    missing_file();
    fixed_term(path);
    edges(path, big, wide);
    if (argc > 2) real_bank(argv[2]);
    std::remove(path.c_str());
    std::remove(big.c_str());
    std::remove(wide.c_str());
    std::printf("gargoyle_sound_bank_tests: %d checks, %d failures\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
