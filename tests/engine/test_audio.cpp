// Host tests of the sound bank loader and AudioSystem (with a recording backend instead of the DSP).
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "engine/audio/ambience_system.h"
#include "engine/audio/audio_system.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define UCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

struct RecordingBackend : AudioBackend {
    uint32_t voices = 4;
    bool uploaded = false, refuse_upload = false;
    bool allow_loop=true,refuse_start=false;
    uint32_t loop_starts=0;
    struct V {
        bool on = false;
        uint32_t sample = 0;
        float l = 0, r = 0;
    } v[24];
    uint32_t starts = 0, stops = 0;
    // Overlay: a heap block standing in for the linear one. A voice that played an overlay sample keeps
    // being "reported playing" for `drain_polls` overlayRelease() calls after it was stopped (the DSP's lag).
    uint32_t base_samples = 0;
    uint8_t* overlay = nullptr;
    uint32_t overlay_bytes = 0, overlay_frees = 0, drain_polls = 2, draining = 0;
    const SoundBankData* overlay_meta = nullptr;
    uint8_t last_overlay_byte = 0;
    bool overlay_voice[24] = {};
    uint32_t voiceCount() const override { return voices; }
    bool upload(const SoundBankData& b) override {
        base_samples = b.sample_count;
        return uploaded = !refuse_upload;
    }
    void release() override {
        uploaded = false;
        free(overlay);
        overlay = nullptr;
        overlay_meta = nullptr;
    }
    bool start(uint32_t voice, uint32_t sample, float l, float r) override {
        if(refuse_start)return false;
        overlay_voice[voice] = sample >= base_samples;
        if (overlay_voice[voice]) {  // reads the block like the DSP would (ASan: no use after free)
            if (!overlay || !overlay_meta || sample - base_samples >= overlay_meta->sample_count) return false;
            last_overlay_byte = overlay[overlay_meta->samples[sample - base_samples].offset];
        }
        v[voice] = V{true, sample, l, r};
        starts++;
        return true;
    }
    bool overlayReserve(uint32_t bytes) override {
        if (overlay || !bytes) return false;
        overlay = static_cast<uint8_t*>(calloc(bytes, 1));
        overlay_bytes = bytes;
        return overlay != nullptr;
    }
    uint8_t* overlayData() override { return overlay; }
    bool overlayCommit(const SoundBankData& meta) override {
        if (!overlay) return false;
        overlay_meta = &meta;
        return true;
    }
    bool overlayRelease() override {
        if (draining) {
            --draining;
            return false;
        }
        if (overlay) overlay_frees++;
        free(overlay);
        overlay = nullptr;
        overlay_meta = nullptr;
        return true;
    }
    bool startLoop(uint32_t voice,uint32_t sample,float l,float r)override {
        if(!allow_loop || !start(voice,sample,l,r))return false;
        ++loop_starts;return true;
    }
    void setGains(uint32_t voice, float l, float r) override {
        v[voice].l = l;
        v[voice].r = r;
    }
    void stop(uint32_t voice) override {
        if (v[voice].on && overlay_voice[voice]) draining = drain_polls;
        v[voice].on = false;
        stops++;
    }
    bool playing(uint32_t voice) const override { return v[voice].on; }
};

struct SyntheticBank {
    dsf::SoundInfo info{};
    dsf::SoundEvent events[4]{};
    dsf::SoundVariant variants[5]{};
    dsf::SoundSample samples[3]{};
    uint8_t adpcm[64]{};
    SoundBankData bank;
    SyntheticBank() {
        // footsteps (8, 1001): material 1 (two variants 3:1), material 11, and the fallback; a door (3, 854000001)
        auto ev = [](uint8_t t, uint32_t id, uint16_t mat, uint16_t first, uint16_t n) {
            dsf::SoundEvent e{};
            e.type = t;
            e.id = id;
            e.material = mat;
            e.first_variant = first;
            e.variant_count = n;
            e.volume = 0.5f;
            e.min_distance = 2.0f;
            e.max_distance = 20.0f;
            return e;
        };
        events[0] = ev(3, 854000001, dsf::kSoundAnyMaterial, 4, 1);
        events[1] = ev(8, 1001, 1, 0, 2);
        events[2] = ev(8, 1001, 11, 2, 1);
        events[3] = ev(8, 1001, dsf::kSoundAnyMaterial, 3, 1);
        variants[0] = {0, 3};
        variants[1] = {1, 1};
        variants[2] = {2, 1};
        variants[3] = {0, 1};
        variants[4] = {2, 1};
        for (int i = 0; i < 3; i++) {
            samples[i].offset = uint32_t(i) * 16;
            samples[i].samples = 14;
            samples[i].bytes = 8;
            samples[i].rate = 22050;
        }
        info.event_count = 4;
        info.variant_count = 5;
        info.sample_count = 3;
        bank.info = &info;
        bank.events = events;
        bank.event_count = 4;
        bank.variants = variants;
        bank.variant_count = 5;
        bank.samples = samples;
        bank.sample_count = 3;
        bank.adpcm = adpcm;
        bank.adpcm_size = sizeof(adpcm);
    }
};

void test_audio_system() {
    SyntheticBank sb;
    RecordingBackend be;
    AudioSystem audio;
    UCHECK(!audio.init(nullptr, &sb.bank) && !audio.init(&be, nullptr));
    be.refuse_upload = true;
    UCHECK(!audio.init(&be, &sb.bank) && !audio.initialized());
    be.refuse_upload = false;
    UCHECK(audio.init(&be, &sb.bank) && be.uploaded);
    // lookup: exact material, else the fallback, else nothing
    UCHECK(audio.findEvent(8, 1001, 1) == 1 && audio.findEvent(8, 1001, 11) == 2);
    UCHECK(audio.findEvent(8, 1001, 46) == 3 && audio.findEvent(8, 1001) == 3);
    UCHECK(audio.findEvent(3, 854000001) == 0 && audio.findEvent(3, 854000001, 7) == 0);
    UCHECK(audio.findEvent(8, 2001, 1) == -1 && audio.findEvent(1, 1001) == -1);
    // gains: full within min distance, inverse beyond, nothing past max; pan follows the listener's yaw
    audio.setListener(Vec3(0, 0, 0), 0.0f);  // facing -z, right +x
    float l, r;
    const dsf::SoundEvent& e = sb.events[0];
    UCHECK(audio.gains(e, Vec3(0, 0, -1), &l, &r) && std::fabs(l - 0.8f) < 1e-5f && std::fabs(r - 0.8f) < 1e-5f);
    UCHECK(audio.gains(e, Vec3(0, 0, -8), &l, &r) && std::fabs(l - 0.2f) < 1e-5f);   // 0.5 * 1.6 * 2 / 8
    UCHECK(!audio.gains(e, Vec3(0, 0, -21), &l, &r));
    UCHECK(audio.gains(e, Vec3(5, 0, 0), &l, &r) && l < 1e-6f && r > 0.3f);          // to the right
    UCHECK(audio.gains(e, Vec3(-5, 0, 0), &l, &r) && r < 1e-6f && l > 0.3f);
    audio.setListener(Vec3(0, 0, 0), 3.14159265f);  // turned around: right is now -x
    UCHECK(audio.gains(e, Vec3(5, 0, 0), &l, &r) && r < 1e-6f && l > 0.3f);
    audio.setListener(Vec3(0, 0, 0), 0.0f);
    // play: missing and out-of-range sounds do not start
    UCHECK(!audio.play(1, 1001, 1, Vec3(0, 0, -1)) && audio.stats().missing == 1);
    UCHECK(!audio.play(3, 854000001, 0xFFFF, Vec3(0, 0, -30)) && audio.stats().culled == 1);
    // weighted variants: material 1 picks sample 0 three times as often as sample 1
    int count0 = 0, count1 = 0;
    for (int i = 0; i < 400; i++) {
        UCHECK(audio.play(8, 1001, 1, Vec3(0, 0, -1)));
        for (uint32_t k = 0; k < be.voices; k++) {
            if (!be.v[k].on) continue;
            (be.v[k].sample == 0 ? count0 : count1)++;
            be.v[k].on = false;  // finished
        }
        audio.update();
    }
    UCHECK(count0 + count1 == 400 && count0 > 250 && count0 < 350);
    UCHECK(audio.play(8, 1001, 11, Vec3(0, 0, -1)) && be.v[0].sample == 2);  // the bone floor's own sound
    audio.update();
    // stealing: four voices busy with quiet far sounds; a near one takes the quietest, a far one does not
    for (uint32_t k = 0; k < be.voices; k++) be.v[k].on = false;
    audio.update();
    const uint32_t stolen = audio.stats().stolen;
    for (int i = 0; i < 4; i++) UCHECK(audio.play(3, 854000001, 0xFFFF, Vec3(0, 0, -15.0f - float(i))));
    UCHECK(audio.play(3, 854000001, 0xFFFF, Vec3(0, 0, -1)) && audio.stats().stolen == stolen + 1 && be.v[3].l > 0.7f);
    UCHECK(!audio.play(3, 854000001, 0xFFFF, Vec3(0, 0, -19.5f)));
    // update re-pans the playing voices to the listener and frees the finished ones
    audio.setListener(Vec3(0, 0, -1), 0.0f);
    audio.update();
    UCHECK(std::fabs(be.v[3].l - 0.8f) < 1e-5f && audio.stats().active == 4);
    be.v[0].on = false;
    audio.update();
    UCHECK(audio.stats().active == 3);
    audio.shutdown();
    UCHECK(!be.uploaded && !audio.initialized() && !audio.play(3, 854000001, 0xFFFF, Vec3(0, 0, 0)));
    printf("audio: lookup with material fallback, gains/pan by distance and yaw, culling, weighted variants, "
           "stealing, re-pan\n");
}

void test_owned_loops() {
    SyntheticBank sb;RecordingBackend backend;backend.voices=1;AudioSystem audio;
    UCHECK(audio.init(&backend,&sb.bank));audio.setListener({},0);
    const auto loop=audio.playLoop(3,854000001,0xFFFF,{0,0,-15});
    UCHECK(loop && backend.loop_starts==1);
    const auto starts=backend.starts;
    for(unsigned i=0;i<120;++i){UCHECK(audio.moveLoop(loop,{float(i%2),0,-15}));audio.update();}
    UCHECK(backend.starts==starts && audio.stats().active==1);
    UCHECK(!audio.moveLoop(loop,{NAN,0,0}));
    UCHECK(audio.play(3,854000001,0xFFFF,{0,0,-1})); // louder one-shot steals the loop
    const auto stops=backend.stops;
    UCHECK(!audio.stopLoop(loop) && !audio.moveLoop(loop,{}));
    UCHECK(backend.stops==stops && backend.v[0].on); // stale handle cannot stop its replacement
    backend.v[0].on=false;audio.update();
    const auto next=audio.playLoop(3,854000001,0xFFFF,{0,0,-1});UCHECK(next && next!=loop);
    UCHECK(audio.stopLoop(next) && !audio.stopLoop(next));
    const auto session=audio.playLoop(3,854000001,0xFFFF,{0,0,-1});UCHECK(session);
    audio.shutdown();UCHECK(!audio.stopLoop(session));UCHECK(audio.init(&backend,&sb.bank));
    const auto rebound=audio.playLoop(3,854000001,0xFFFF,{0,0,-15});UCHECK(rebound && rebound!=session);
    UCHECK(!audio.stopLoop(session));
    // Failed backend admission after a steal also invalidates the former handle.
    backend.refuse_start=true;UCHECK(!audio.play(3,854000001,0xFFFF,{0,0,-1}));
    UCHECK(!audio.moveLoop(rebound,{}) && !audio.stopLoop(rebound));
    backend.refuse_start=false;backend.allow_loop=false;
    UCHECK(!audio.playLoop(3,854000001,0xFFFF,{0,0,-1}));
    UCHECK(audio.lastPlay().result==AudioAdmission::BackendFailed);
    UCHECK(!audio.playLoop(5,193,0xFFFF,{}) && audio.lastPlay().result==AudioAdmission::Missing);
    audio.shutdown();UCHECK(!audio.playLoop(3,854000001,0xFFFF,{}));
    printf("audio loops: bounded shared voices, position update, steal/failure/rebind generations, stop and unavailable backend\n");
}

// Two type-1 events (ids a, b), one sample each; sample i's first frame header is first + i.
struct TinyBank {
    dsf::SoundInfo info{};
    dsf::SoundEvent events[2]{};
    dsf::SoundVariant variants[2]{};
    dsf::SoundSample samples[2]{};
    uint8_t adpcm[32]{};
    SoundBankData bank;
    TinyBank(uint32_t id_a, uint32_t id_b, uint8_t first) {
        const uint32_t ids[2] = {id_a, id_b};
        for (uint16_t i = 0; i < 2; i++) {
            events[i].type = 1;
            events[i].id = ids[i];
            events[i].material = dsf::kSoundAnyMaterial;
            events[i].first_variant = i;
            events[i].variant_count = 1;
            events[i].volume = 0.5f;
            events[i].min_distance = 2.0f;
            events[i].max_distance = 20.0f;
            variants[i] = {i, 1};
            samples[i].offset = i * 16u;
            samples[i].samples = 14;
            samples[i].bytes = 8;
            samples[i].rate = 22050;
            samples[i].ps = uint16_t(first + i);
            adpcm[i * 16] = uint8_t(first + i);
        }
        info.event_count = info.variant_count = info.sample_count = 2;
        bank.info = &info;
        bank.events = events;
        bank.event_count = 2;
        bank.variants = variants;
        bank.variant_count = 2;
        bank.samples = samples;
        bank.sample_count = 2;
        bank.adpcm = adpcm;
        bank.adpcm_size = sizeof(adpcm);
    }
    // The overlay's view: metadata only, the samples are in the backend's block.
    SoundBankData meta() const {
        SoundBankData m = bank;
        m.adpcm = nullptr;
        return m;
    }
};

// The overlay as the runtime binds it: reserve, fill the block (stands in for the SDAT read), commit, attach.
bool bindOverlay(RecordingBackend* be, AudioSystem* audio, const TinyBank& ov, const SoundBankData* meta) {
    if (!be->overlayReserve(sizeof(ov.adpcm))) return false;
    memcpy(be->overlayData(), ov.adpcm, sizeof(ov.adpcm));
    return be->overlayCommit(*meta) && audio->attachOverlay(meta);
}

void test_overlay_lookup() {
    TinyBank base(5, 7, 0x10), ov(5, 6, 0x40);
    const SoundBankData meta = ov.meta();
    RecordingBackend be;
    AudioSystem audio;
    UCHECK(!audio.attachOverlay(&meta));  // no backend yet
    UCHECK(audio.init(&be, &base.bank));
    audio.setListener(Vec3(0, 0, 0), 0.0f);
    UCHECK(!audio.attachOverlay(nullptr) && audio.overlayBytes() == 0);
    UCHECK(audio.findEvent(1, 6) == -1);
    UCHECK(bindOverlay(&be, &audio, ov, &meta) && audio.overlayBytes() == sizeof(ov.adpcm));
    UCHECK(!audio.attachOverlay(&meta));                        // one overlay at a time
    UCHECK(audio.findEvent(1, 5) == 0 && audio.findEvent(1, 7) == 1);  // the base wins a shared id
    UCHECK(audio.findEvent(1, 6) == 2 + 1);                    // overlay index offset by the base's events
    UCHECK(audio.findEvent(1, 6, 3) == 3 && audio.findEvent(1, 8) == -1);
    UCHECK(audio.play(1, 6, 3, Vec3(0, 0, -1)) && audio.lastPlay().event == 3);
    UCHECK(audio.lastPlay().sample == 2 + 1 && be.last_overlay_byte == 0x41);  // overlay sample, own block
    const int overlay_voice = audio.lastPlay().voice;
    UCHECK(audio.play(1, 5, dsf::kSoundAnyMaterial, Vec3(0, 0, -1)) && audio.lastPlay().sample == 0);
    const int base_voice = audio.lastPlay().voice;
    UCHECK(!audio.playEvent(4, Vec3(0, 0, -1)) && !audio.playEvent(-1, Vec3(0, 0, -1)));
    audio.setListener(Vec3(0, 0, -1), 0.0f);
    audio.update();  // re-pans the overlay voice with the overlay event's distances
    UCHECK(audio.stats().active == 2 && std::fabs(be.v[overlay_voice].l - 0.8f) < 1e-5f);
    be.v[overlay_voice].on = false;  // finished on its own: nothing left reading the block
    audio.update();
    UCHECK(audio.detachOverlay() && be.overlay_frees == 1 && !be.overlay);
    UCHECK(be.v[base_voice].on && audio.overlayBytes() == 0);  // base voices keep playing
    UCHECK(audio.findEvent(1, 6) == -1 && audio.findEvent(1, 5) == 0);
    const uint32_t missing = audio.stats().missing;
    UCHECK(!audio.play(1, 6, dsf::kSoundAnyMaterial, Vec3(0, 0, -1)));
    UCHECK(audio.lastPlay().result == AudioAdmission::Missing && audio.stats().missing == missing + 1);
    UCHECK(audio.detachOverlay() && be.overlay_frees == 1);  // nothing attached: nothing more to free
    // attach again after a detach
    UCHECK(bindOverlay(&be, &audio, ov, &meta) && audio.findEvent(1, 6) == 3);
    audio.shutdown();  // release() frees the overlay block too
    UCHECK(!be.overlay && audio.overlayBytes() == 0 && audio.detachOverlay());  // nothing left to free
    printf("audio overlay: base first, overlay events after the base's, own samples, detach makes them missing\n");
}

void test_overlay_release_waits() {
    TinyBank base(5, 7, 0x10), ov(5, 6, 0x40);
    const SoundBankData meta = ov.meta();
    RecordingBackend be;
    AudioSystem audio;
    UCHECK(audio.init(&be, &base.bank));
    audio.setListener(Vec3(0, 0, 0), 0.0f);
    UCHECK(bindOverlay(&be, &audio, ov, &meta));
    UCHECK(audio.play(1, 6, dsf::kSoundAnyMaterial, Vec3(0, 0, -1)));
    const int overlay_voice = audio.lastPlay().voice;
    UCHECK(audio.play(1, 7, dsf::kSoundAnyMaterial, Vec3(0, 0, -1)));
    const int base_voice = audio.lastPlay().voice;
    const uint8_t* block = be.overlay;
    UCHECK(!audio.detachOverlay());  // the voice is stopped but still reported playing: not freed
    UCHECK(!be.v[overlay_voice].on && be.overlay == block && be.overlay_frees == 0);
    UCHECK(audio.findEvent(1, 6) == -1 && !audio.play(1, 6, dsf::kSoundAnyMaterial, Vec3(0, 0, -1)));
    UCHECK(!audio.detachOverlay() && be.overlay == block && be.overlay_frees == 0);
    UCHECK(audio.detachOverlay() && !be.overlay && be.overlay_frees == 1);
    UCHECK(be.v[base_voice].on);
    audio.update();
    UCHECK(audio.stats().active == 1);
    audio.shutdown();
    printf("audio overlay release: freed only after the stopped overlay voice stops being reported playing\n");
}

// A DSS1 container of `b` as the converter writes it (tools/asset_converter/dsconv/sound.py write_bank).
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
        memcpy(&out[sizeof(dsf::FileHeader) + i * sizeof(e)], &e, sizeof(e));
        out.resize(off + secs[i].size);
        memcpy(&out[off], secs[i].data, secs[i].size);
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
    memcpy(out.data(), &h, sizeof(h));
    return out;
}

void test_meta_parse() {
    SyntheticBank sb;
    const std::vector<uint8_t> file = bankFile(sb.bank);
    std::vector<uint8_t> whole = file;
    SoundBankData full;
    UCHECK(parseSoundBank(whole.data(), uint32_t(whole.size()), &full) == LoadError::None);
    const uint32_t prefix = soundBankMetaBytes(file.data(), uint32_t(file.size()));
    UCHECK(prefix > sizeof(dsf::FileHeader) && prefix < file.size());
    UCHECK(soundBankMetaBytes(file.data(), uint32_t(sizeof(dsf::FileHeader))) == 0);  // no section table yet
    // only the prefix is in memory: the samples' data is not
    std::vector<uint8_t> head(file.begin(), file.begin() + prefix);
    SoundBankData meta;
    uint32_t sdat_offset = 0, sdat_bytes = 0;
    UCHECK(parseSoundBankMeta(head.data(), prefix, &meta, &sdat_offset, &sdat_bytes) == LoadError::None);
    UCHECK(meta.event_count == full.event_count && meta.variant_count == full.variant_count &&
           meta.sample_count == full.sample_count);
    UCHECK(sdat_offset == uint32_t(full.adpcm - whole.data()) && sdat_bytes == full.adpcm_size);
    UCHECK(sdat_offset == prefix && sdat_offset + sdat_bytes == file.size());
    UCHECK(!meta.adpcm && meta.adpcm_size == sdat_bytes && !meta.data);
    UCHECK(memcmp(meta.events, full.events, full.event_count * sizeof(dsf::SoundEvent)) == 0);
    UCHECK(memcmp(meta.samples, full.samples, full.sample_count * sizeof(dsf::SoundSample)) == 0);
    // the metadata CRC covers SDAT: checked once SDAT has been read
    UCHECK(soundBankCrcMatches(head.data(), prefix, file.data() + sdat_offset, sdat_bytes));
    std::vector<uint8_t> sdat(file.begin() + sdat_offset, file.end());
    sdat[3] ^= 1;
    UCHECK(!soundBankCrcMatches(head.data(), prefix, sdat.data(), sdat_bytes));
    UCHECK(!soundBankCrcMatches(head.data(), prefix, file.data() + sdat_offset, sdat_bytes - 4));
    // a prefix that ends before the sample table, a damaged count, garbage
    UCHECK(parseSoundBankMeta(head.data(), prefix - 4, &meta, &sdat_offset, &sdat_bytes) != LoadError::None);
    std::vector<uint8_t> bad = head;
    dsf::SoundInfo in;
    memcpy(&in, &bad[sizeof(dsf::FileHeader) + 5 * sizeof(dsf::SectionEntry)], sizeof(in));
    in.sample_count++;
    memcpy(&bad[sizeof(dsf::FileHeader) + 5 * sizeof(dsf::SectionEntry)], &in, sizeof(in));
    UCHECK(parseSoundBankMeta(bad.data(), prefix, &meta, &sdat_offset, &sdat_bytes) == LoadError::BadReference);
    bad = head;
    bad[0] ^= 0xFF;
    UCHECK(parseSoundBankMeta(bad.data(), prefix, &meta, &sdat_offset, &sdat_bytes) == LoadError::BadMagic);
    printf("audio meta: SINF..SSMP parsed without SDAT (%u of %u bytes), SDAT located, CRC over prefix + SDAT\n",
           prefix, uint32_t(file.size()));
}

// The converted gameplay set's sounds.dsb: loads, resolves the player's stone footsteps, the door, the
// Hollow's footsteps, and the loader rejects damaged files.
void test_real_bank(const std::string& map) {
    const std::string path = map + "/sounds.dsb";
    SoundBankData b;
    LoadError err = loadSoundBank(path.c_str(), &b);
    if (err == LoadError::FileNotFound) {
        printf("audio real: skipped (no sounds.dsb)\n");
        return;
    }
    UCHECK(err == LoadError::None);
    if (err != LoadError::None) return;
    RecordingBackend be;
    be.voices = 16;
    AudioSystem audio;
    UCHECK(audio.init(&be, &b));
    UCHECK(audio.findEvent(8, 1001, 1) >= 0 && audio.findEvent(8, 2001, 1) >= 0);   // walk / run on stone
    UCHECK(audio.findEvent(8, 1001, 77) == audio.findEvent(8, 1001));                 // unknown floor: fallback
    UCHECK(audio.findEvent(3, 854000001) >= 0);                                        // the cell door
    UCHECK(audio.findEvent(8, 250001001, 1) >= 0);                                     // the Hollow's footsteps
    UCHECK(audio.findEvent(1, 8000) >= 0);                                             // the roll
    audio.shutdown();
    // damaged copies
    std::vector<uint8_t> file(b.data, b.data + b.size);
    {  // metadata-only parse of the same file: same tables, SDAT where parseSoundBank found it
        const uint32_t prefix = soundBankMetaBytes(file.data(), uint32_t(file.size()));
        std::vector<uint8_t> head(file.begin(), file.begin() + prefix);
        SoundBankData meta;
        uint32_t off = 0, bytes = 0;
        UCHECK(prefix && parseSoundBankMeta(head.data(), prefix, &meta, &off, &bytes) == LoadError::None);
        UCHECK(meta.event_count == b.event_count && meta.variant_count == b.variant_count &&
               meta.sample_count == b.sample_count);
        UCHECK(off == uint32_t(b.adpcm - b.data) && bytes == b.adpcm_size);
        UCHECK(soundBankCrcMatches(head.data(), prefix, b.adpcm, b.adpcm_size));
    }
    freeSoundBank(&b);
    dsf::FileHeader h;
    memcpy(&h, file.data(), sizeof(h));
    auto offsetOf = [&](uint32_t type) {
        for (uint32_t i = 0; i < h.section_count; i++) {
            dsf::SectionEntry s;
            memcpy(&s, &file[sizeof(h) + i * sizeof(s)], sizeof(s));
            if (s.type == type) return s.offset;
        }
        return 0u;
    };
    auto parse = [&](auto&& damage) {
        std::vector<uint8_t> c = file;
        damage(&c);
        uint32_t crc = crc32(c.data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
        memcpy(c.data() + offsetof(dsf::FileHeader, meta_crc32), &crc, 4);
        SoundBankData x;
        return parseSoundBank(c.data(), uint32_t(c.size()), &x);
    };
    const uint32_t ev = offsetOf(dsf::kSecSoundEvents), smp = offsetOf(dsf::kSecSoundSamples), var = offsetOf(dsf::kSecSoundVariants);
    UCHECK(parse([](std::vector<uint8_t>*) {}) == LoadError::None);
    UCHECK(parse([&](std::vector<uint8_t>* c) {  // source REMO FEV uses a 1e9 m range for global cues
               float global = 1000000000.0f;
               memcpy(&(*c)[ev + offsetof(dsf::SoundEvent, max_distance)], &global, 4);
           }) == LoadError::None);
    UCHECK(parse([&](std::vector<uint8_t>* c) {  // reject non-source-sized unbounded range
               float too_large = 1010000000.0f;
               memcpy(&(*c)[ev + offsetof(dsf::SoundEvent, max_distance)], &too_large, 4);
           }) == LoadError::BadReference);
    UCHECK(parse([&](std::vector<uint8_t>* c) {  // events out of order
               dsf::SoundEvent a, z;
               memcpy(&a, &(*c)[ev], sizeof(a));
               memcpy(&z, &(*c)[ev + sizeof(a)], sizeof(z));
               memcpy(&(*c)[ev], &z, sizeof(z));
               memcpy(&(*c)[ev + sizeof(a)], &a, sizeof(a));
           }) == LoadError::BadReference);
    UCHECK(parse([&](std::vector<uint8_t>* c) {  // a variant naming a missing sample
               uint16_t big = 0xFFF0;
               memcpy(&(*c)[var], &big, 2);
           }) == LoadError::BadReference);
    UCHECK(parse([&](std::vector<uint8_t>* c) {  // initial predictor that is not the first frame's
               uint16_t ps;
               memcpy(&ps, &(*c)[smp + offsetof(dsf::SoundSample, ps)], 2);
               ps ^= 0x10;
               memcpy(&(*c)[smp + offsetof(dsf::SoundSample, ps)], &ps, 2);
           }) == LoadError::BadReference);
    UCHECK(parse([&](std::vector<uint8_t>* c) {  // NaN volume
               float nan = NAN;
               memcpy(&(*c)[ev + offsetof(dsf::SoundEvent, volume)], &nan, 4);
           }) == LoadError::BadReference);
    printf("audio real: sounds.dsb resolves footsteps by floor, the door, the Hollow and the roll; loader checks\n");
}

struct RecordingStreams : StreamBackend {
    uint32_t slots = 2, pumps = 0, starts = 0;
    int stream[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    uint32_t first_block[8] = {};
    float g[8][4] = {};
    uint32_t slotCount() const override { return slots; }
    bool start(uint32_t slot, uint32_t st, uint32_t block) override {
        stream[slot] = int(st);
        first_block[slot] = block;
        starts++;
        return true;
    }
    void stop(uint32_t slot) override { stream[slot] = -1; }
    void setGains(uint32_t slot, const float gains[4]) override { memcpy(g[slot], gains, sizeof(g[slot])); }
    void pump() override { pumps++; }
};

struct SyntheticAmbience {
    dsf::AmbienceInfo info{};
    dsf::AmbientEmitter em[4]{};
    dsf::AmbientStream st[3]{};
    AmbienceData data;
    SyntheticAmbience() {
        auto emitter = [](uint16_t stream, uint8_t shape, Vec3 c, Vec3 half, float maxd) {
            dsf::AmbientEmitter e{};
            e.stream = stream;
            e.shape = shape;
            e.centre[0] = c.x, e.centre[1] = c.y, e.centre[2] = c.z;
            e.half[0] = half.x, e.half[1] = half.y, e.half[2] = half.z;
            e.rotation[0] = e.rotation[4] = e.rotation[8] = 1.0f;
            e.volume = 0.5f;
            e.min_distance = 2.0f;
            e.max_distance = maxd;
            return e;
        };
        em[0] = emitter(0, dsf::kEmitterBox, Vec3(0, 2, 0), Vec3(5, 2, 3), 10);      // stereo bed, a room
        em[1] = emitter(0, dsf::kEmitterBox, Vec3(40, 2, 0), Vec3(5, 2, 3), 10);     // the same bed elsewhere
        em[2] = emitter(1, dsf::kEmitterSphere, Vec3(0, 1, -8), Vec3(0.5f, 0, 0), 14); // flies (mono)
        em[3] = emitter(2, dsf::kEmitterPoint, Vec3(6, 1, 0), Vec3(0, 0, 0), 12);    // another bed
        for (int i = 0; i < 3; i++) {
            st[i].channels = i == 1 ? 1 : 2;
            st[i].block_count = 150;
            st[i].samples = 150 * 1024 * 14;
            st[i].rate = 22050;
        }
        info.emitter_count = 4;
        info.stream_count = 3;
        info.block_frames = 1024;
        data.info = &info;
        data.emitters = em;
        data.emitter_count = 4;
        data.streams = st;
        data.stream_count = 3;
    }
};

void test_ambience_system() {
    SyntheticAmbience sa;
    RecordingStreams be;
    AmbienceSystem amb;
    AmbienceConfig unity;
    unity.master = 1.6f;  // the effects' master: keeps the expected gains below the 1.0 clamp
    UCHECK(!amb.init(nullptr, &sa.data) && amb.init(&be, &sa.data, unity));
    // distances: inside / outside a box, a turned box, a sphere, a point
    Vec3 q;
    UCHECK(amb.distance(0, Vec3(1, 1, 1)) == 0.0f);
    UCHECK(std::fabs(amb.distance(0, Vec3(8, 2, 0), &q) - 3.0f) < 1e-5f && std::fabs(q.x - 5) < 1e-5f);
    UCHECK(std::fabs(amb.distance(2, Vec3(0, 1, -2)) - 5.5f) < 1e-5f && amb.distance(2, Vec3(0, 1.2f, -8)) == 0.0f);
    UCHECK(std::fabs(amb.distance(3, Vec3(6, 1, 4)) - 4.0f) < 1e-5f);
    dsf::AmbientEmitter turned = sa.em[0];  // turned 90 degrees about y: local x is world -z
    float r[9] = {0, 0, 1, 0, 1, 0, -1, 0, 0};
    memcpy(turned.rotation, r, sizeof(r));
    sa.em[0] = turned;
    UCHECK(std::fabs(amb.distance(0, Vec3(0, 2, 7)) - 2.0f) < 1e-5f && amb.distance(0, Vec3(2.5f, 2, 0)) == 0.0f);
    UCHECK(std::fabs(amb.distance(0, Vec3(4, 2, 0)) - 1.0f) < 1e-5f);
    sa.em[0].rotation[0] = 1, sa.em[0].rotation[2] = 0, sa.em[0].rotation[6] = 0, sa.em[0].rotation[8] = 1;
    // gains: inside the room the stereo bed plays as recorded; outside it collapses towards the room
    float g[4];
    amb.setListener(Vec3(0, 1, 0), 0.0f);
    UCHECK(amb.gains(0, g) && std::fabs(g[0] - 0.8f) < 1e-5f && g[1] == 0.0f && g[2] == 0.0f && std::fabs(g[3] - 0.8f) < 1e-5f);
    amb.setListener(Vec3(-9, 1, 0), 0.0f);  // 4 m left of the room, facing -z: the room is to the right
    UCHECK(amb.gains(0, g) && g[0] + g[2] < 1e-4f && g[1] > 0.1f && g[3] > 0.1f);
    amb.setListener(Vec3(-15, 1, 0), 0.0f);  // 10 m: the fade ends at max distance
    UCHECK(!amb.gains(0, g));
    amb.setListener(Vec3(0, 1, 0), 0.0f);
    UCHECK(amb.gains(2, g) && g[2] == 0.0f && g[3] == 0.0f && std::fabs(g[0] - g[1]) < 1e-5f);  // mono, straight ahead
    // update: the loudest streams get the two slots, each from its nearest region
    amb.update();
    UCHECK(be.starts == 2 && amb.playing() == 2 && be.pumps == 1);
    int bed = -1;
    for (int k = 0; k < 2; k++)
        if (be.stream[k] == 0) bed = k;
    UCHECK(bed >= 0 && std::fabs(be.g[bed][0] - 0.8f) < 1e-5f && be.first_block[bed] < 150);
    UCHECK((be.stream[0] == 2 || be.stream[1] == 2) && be.stream[0] != 1 && be.stream[1] != 1);  // the bed at 6 m beats the flies at 7.5 m
    amb.update();
    UCHECK(be.starts == 2);                                  // no restart while audible
    amb.setListener(Vec3(40, 1, 0), 0.0f);                   // inside the bed's other room: same stream, nearer region
    amb.update();
    UCHECK(be.starts == 2 && std::fabs(be.g[bed][0] - 0.8f) < 1e-5f && amb.playing() == 1);  // the point bed went silent
    amb.setListener(Vec3(200, 1, 0), 0.0f);
    amb.update();
    UCHECK(amb.playing() == 0 && be.stream[0] < 0 && be.stream[1] < 0);
    amb.shutdown();
    UCHECK(!amb.initialized());
    printf("ambience: box / turned box / sphere / point distances, stereo bed inside, collapsed and panned outside, fade, "
           "slots by loudness, nearest region per stream\n");
}

// A disabled emitter takes no part in the loudest-per-stream selection; findAmbientEmitter names one by
// sound id + MSB name.
void test_ambience_emitter_mask() {
    SyntheticAmbience sa;
    RecordingStreams be;
    AmbienceSystem amb;
    AmbienceConfig unity;
    unity.master = 1.6f;
    UCHECK(amb.init(&be, &sa.data, unity));
    UCHECK(amb.emitterEnabled(0) && amb.emitterEnabled(3) && amb.emitterEnabled(100000));  // all start enabled
    amb.setListener(Vec3(0, 1, 0), 0.0f);
    amb.update();
    auto streamPlaying = [&](int s) { return be.stream[0] == s || be.stream[1] == s; };
    UCHECK(streamPlaying(0) && streamPlaying(2) && !streamPlaying(1));  // the bed (inside its room) and the point bed
    // disable the room: its stream has no other emitter in range, so it stops and the flies take the slot
    amb.setEmitterEnabled(0, false);
    UCHECK(!amb.emitterEnabled(0) && amb.emitterEnabled(1));
    amb.update();
    UCHECK(!streamPlaying(0) && streamPlaying(2) && streamPlaying(1));
    // re-enabling switches back
    amb.setEmitterEnabled(0, true);
    UCHECK(amb.emitterEnabled(0));
    amb.update();
    UCHECK(streamPlaying(0) && streamPlaying(2) && !streamPlaying(1));
    // out-of-range indices are ignored and read as enabled
    amb.setEmitterEnabled(kMaxAmbientEmitters, false);
    amb.setEmitterEnabled(0xFFFFFFFFu, false);
    UCHECK(amb.emitterEnabled(kMaxAmbientEmitters) && amb.emitterEnabled(0xFFFFFFFFu));
    // init() resets the mask
    amb.setEmitterEnabled(2, false);
    UCHECK(amb.init(&be, &sa.data, unity) && amb.emitterEnabled(2));
    // lookup by sound id and name
    memcpy(sa.em[0].name, "wind_roof", 10);
    memcpy(sa.em[1].name, "wind_roof", 10);
    memcpy(sa.em[2].name, "wind_roof", 10);
    memcpy(sa.em[3].name, "WIND_ROOFxxxxxxx", 16);  // full 16 bytes, no NUL
    sa.em[0].sound_id = 7, sa.em[1].sound_id = 8, sa.em[2].sound_id = 8, sa.em[3].sound_id = 9;
    UCHECK(findAmbientEmitter(sa.data, 7, "wind_roof") == 0);
    UCHECK(findAmbientEmitter(sa.data, 8, "wind_roof") == -2);      // two matches
    UCHECK(findAmbientEmitter(sa.data, 9, "wind_roof") == -1);      // name differs
    UCHECK(findAmbientEmitter(sa.data, 9, "WIND_ROOFxxxxxxx") == 3);
    UCHECK(findAmbientEmitter(sa.data, 10, "wind_roof") == -1);
    UCHECK(findAmbientEmitter(sa.data, 7, nullptr) == -1);
    amb.shutdown();
    printf("ambience: emitter mask (disable drops the stream, re-enable restores, out of range ignored), "
           "findAmbientEmitter\n");
}

// ambience.dsb of the gameplay set: the regions and streams load; at the player's start the flies
// near the cell are heard; the loader rejects bad stream ranges.
void test_real_ambience(const std::string& map) {
    AmbienceData a;
    LoadError err = loadAmbience((map + "/ambience.dsb").c_str(), &a);
    if (err == LoadError::FileNotFound) {
        printf("ambience real: skipped (no ambience.dsb)\n");
        return;
    }
    UCHECK(err == LoadError::None);
    if (err != LoadError::None) return;
    UCHECK(a.emitter_count == 6 && a.stream_count == 4);
    RecordingStreams be;
    be.slots = 3;
    AmbienceSystem amb;
    UCHECK(amb.init(&be, &a));
    amb.setListener(Vec3(-13.75f, 186.3f, 44.5f), 0.0f);  // the start cell, eye height
    amb.update();
    bool flies = false;
    for (int k = 0; k < 3; k++)
        if (be.stream[k] >= 0 && !strncmp(a.streams[be.stream[k]].name, "fry", 3)) flies = true;
    UCHECK(flies);
    amb.shutdown();
    // a stream reaching past the end of the file is refused
    std::vector<uint8_t> meta(a.meta, a.meta + a.meta_size);
    const uint32_t file_size = a.file_size;
    freeAmbience(&a);
    dsf::FileHeader h;
    memcpy(&h, meta.data(), sizeof(h));
    uint32_t st_off = 0;
    for (uint32_t i = 0; i < h.section_count; i++) {
        dsf::SectionEntry s;
        memcpy(&s, &meta[sizeof(h) + i * sizeof(s)], sizeof(s));
        if (s.type == dsf::kSecAmbienceStreams) st_off = s.offset;
    }
    UCHECK(st_off != 0);
    std::vector<uint8_t> bad = meta;
    uint32_t far_off = file_size;  // offset at the end of the file
    memcpy(&bad[st_off], &far_off, 4);
    uint32_t crc = crc32(bad.data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
    memcpy(bad.data() + offsetof(dsf::FileHeader, meta_crc32), &crc, 4);
    AmbienceData x;
    UCHECK(parseAmbience(bad.data(), uint32_t(bad.size()), file_size, &x) == LoadError::BadReference);
    std::vector<uint8_t> good = meta;
    UCHECK(parseAmbience(good.data(), uint32_t(good.size()), file_size, &x) == LoadError::None);
    UCHECK(parseAmbience(good.data(), uint32_t(good.size()), file_size - 1, &x) != LoadError::None);
    printf("ambience real: 6 regions, 4 streams; the start cell hears the flies; loader checks\n");
}

}  // namespace

void runAudioTests(const char* gameplay_map, int* checks, int* failures) {
    test_audio_system();
    test_owned_loops();
    test_overlay_lookup();
    test_overlay_release_waits();
    test_meta_parse();
    test_ambience_system();
    test_ambience_emitter_mask();
    if (gameplay_map) test_real_bank(gameplay_map);
    if (gameplay_map) test_real_ambience(gameplay_map);
    *checks += g_checks;
    *failures += g_failures;
}
