// Sound playback: the events of a sound bank (sounds.dsb) played at world positions, with distance
// attenuation and stereo panning relative to a listener. Platform independent; the voices are a
// backend's (the 3DS DSP through ndsp, or a recorder in tests).
//
//   Ndsp3dsBackend backend;  AudioSystem audio;
//   audio.init(&backend, &bank);                     // uploads the samples
//   per frame: audio.setListener(eye, view_yaw); audio.update();
//   on a TAE PlaySound event: audio.play(type, id, floor_material, position);
//
// Overlay: one optional second bank whose samples the caller reads straight into the backend's block
// (a map area's cues, loaded near it and freed away from it):
//   backend.overlayReserve(sdat_bytes); read SDAT into backend.overlayData();
//   backend.overlayCommit(meta); audio.attachOverlay(&meta);   // meta from parseSoundBankMeta
//   leaving: retry audio.detachOverlay() each frame until true, then free `meta`.
// Streamed bank: a backend whose samples are read when they are played answers resident() for the ones it holds.
// A sound none of whose variants is held starts within kLateStart of play(), or not at all.
// Lookup searches the base bank first; overlay event indices follow the base's (base event_count +
// overlay index), overlay sample indices follow the base's (base sample_count + overlay index).
#pragma once

#include <cstdint>

#include "../assets/scene_file.h"
#include "../math3d.h"
#include "../core/handle.h"

namespace ds {

class AudioBackend {
public:
    virtual ~AudioBackend() = default;
    virtual uint32_t voiceCount() const = 0;
    virtual bool upload(const SoundBankData& bank) = 0;  // sample data where the hardware reads it
    virtual void release() = 0;                          // the base bank's samples and any overlay's
    // Sample indices below the uploaded bank's sample_count are the base bank's, those from it on the
    // overlay's (index - base sample_count into the committed overlay's samples).
    virtual bool start(uint32_t voice, uint32_t sample, float left, float right) = 0;
    // Optional capability. Whole-sample loops use the same uploaded bank and
    // voice pool; a backend without loop support declines the request.
    virtual bool startLoop(uint32_t, uint32_t, float, float) { return false; }
    virtual void setGains(uint32_t voice, float left, float right) = 0;
    virtual void stop(uint32_t voice) = 0;
    virtual bool playing(uint32_t voice) const = 0;
    // Streamed bank: whether start() has the sample's data now, and a wish to have it soon. update(): once per frame.
    virtual bool resident(uint32_t) const { return true; }
    virtual void want(uint32_t) {}
    virtual void update() {}
    // Optional overlay bank (a backend without it declines). overlayReserve: a block of `bytes` where
    // the hardware reads samples (false if one is already reserved or there is no memory);
    // overlayData: that block (null without one), filled by the caller with the overlay's SDAT;
    // overlayCommit: makes the filled block visible to the hardware and binds `meta`'s sample table
    // (`meta.adpcm` is null; `meta` must stay alive until overlayRelease() returned true);
    // overlayRelease: frees the block, or returns false while a voice started from it is still
    // reported playing (the caller stops those voices and retries next frame); true without a block.
    virtual bool overlayReserve(uint32_t) { return false; }
    virtual uint8_t* overlayData() { return nullptr; }
    virtual bool overlayCommit(const SoundBankData&) { return false; }
    virtual bool overlayRelease() { return true; }
};

struct AudioConfig {
    float master = 1.6f;          // the banks' event volumes are low for small speakers
    uint32_t max_voices = 16;     // at most the backend's voice count
    uint32_t seed = 0x9E3779B9u;  // variant choice
};

struct AudioStats {
    uint32_t played = 0;     // started voices
    uint32_t missing = 0;    // play() for a sound the bank does not have
    uint32_t culled = 0;     // beyond the event's max distance (not started)
    uint32_t stolen = 0;     // quieter voices given to a new sound
    uint32_t waited = 0;     // started later, once their sample was read
    uint32_t late = 0;       // dropped: the sample was not there in time
    uint32_t active = 0;     // after the last update()
};

enum class AudioAdmission : uint8_t { Unavailable, Missing, Culled, NoVoice, BackendFailed, Started, Waiting };
struct AudioPlayTrace {
    AudioAdmission result=AudioAdmission::Unavailable;
    int event=-1,voice=-1,sample=-1;
    float left=0,right=0;
};
struct AudioLoopTag;
using AudioLoopHandle=SlotHandle<AudioLoopTag>;

class AudioSystem {
public:
    AudioSystem() = default;
    ~AudioSystem() { shutdown(); }
    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    // `backend` and `bank` must outlive the system. False if the backend has no voices or the upload fails.
    bool init(AudioBackend* backend, const SoundBankData* bank, const AudioConfig& cfg = AudioConfig());
    void shutdown();  // also drops the overlay (the backend's release() frees its block)
    bool initialized() const { return backend_ != nullptr; }

    // Overlay bank: `meta` is metadata only (adpcm null; its samples are in the backend's committed
    // overlay block) and must outlive the attachment. False without a backend, a usable `meta`, or
    // while an overlay is attached. detachOverlay() makes the overlay's events missing, stops its
    // voices and returns the backend's overlayRelease(): false while the hardware may still read the
    // block (retry next frame); true once it is free (also when nothing is attached).
    bool attachOverlay(const SoundBankData* meta);
    bool detachOverlay();
    uint32_t overlayBytes() const { return overlay_ ? overlay_->adpcm_size : 0; }  // its SDAT size

    // Event index for (type, id, material): the exact material, else the bank's fallback for the
    // sound (kSoundAnyMaterial), else -1. The base bank first, then the attached overlay.
    int findEvent(uint8_t type, uint32_t id, uint16_t material = dsf::kSoundAnyMaterial) const;
    // Starts one of the event's variants at `position`; false if the bank has no such sound, it is
    // beyond its max distance from the listener, or no voice is free or quieter than it would be.
    bool play(uint8_t type, uint32_t id, uint16_t material, const Vec3& position);
    bool playEvent(int event, const Vec3& position);

    // The listener's position and yaw (the camera's; facing (-sin yaw, 0, -cos yaw), right (cos yaw, 0, -sin yaw)).
    void setListener(const Vec3& position, float yaw);
    // Frees finished voices, re-pans the playing ones to the current listener and starts the sounds that waited.
    void update();
    // `gain` is on top of the event's volume and the master.
    AudioLoopHandle playLoop(uint8_t type,uint32_t id,uint16_t material,const Vec3& position,float gain=1.0f);
    bool moveLoop(AudioLoopHandle handle,const Vec3& position,float gain=1.0f);
    bool stopLoop(AudioLoopHandle handle);

    // Gains a sound would get now (exposed for tests and tools); false if inaudible.
    bool gains(const dsf::SoundEvent& e, const Vec3& position, float* left, float* right, float gain = 1.0f) const;
    uint32_t freeVoices() const;
    const AudioStats& stats() const { return stats_; }
    const AudioPlayTrace& lastPlay() const { return last_play_; }

private:
    static constexpr uint32_t kWaiting = 8, kLateStart = 8;  // sounds; frames (0.27 s at 30 FPS)
    struct Waiting {
        int event = -1;
        uint32_t sample = 0;  // of the event's bank
        Vec3 position;
        uint32_t frames = 0;
    };
    struct Voice {
        uint16_t gen=1;
        bool live=false,loop=false;
        int event = -1;
        Vec3 position;
        float level = 0;  // left + right at the last update
        float gain = 1;   // a loop's own
    };
    bool startEvent(int event,const Vec3& position,bool loop,int sample=-1,float gain=1.0f);
    // The bank holding combined event index `event` (its local index, the bank's first sample index
    // in the backend); null if out of range.
    const SoundBankData* bankOf(int event, uint32_t* local, uint32_t* sample_base) const;
    AudioBackend* backend_ = nullptr;
    const SoundBankData* bank_ = nullptr;
    const SoundBankData* overlay_ = nullptr;
    AudioConfig cfg_;
    Voice voices_[24];
    Waiting waiting_[kWaiting];
    uint32_t waiting_count_ = 0;
    uint32_t voice_count_ = 0;
    Vec3 listener_;
    float yaw_ = 0;
    uint32_t rng_ = 1;
    AudioStats stats_;
    AudioPlayTrace last_play_;
};

}  // namespace ds
