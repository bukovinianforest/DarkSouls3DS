// Sound playback: the events of a sound bank (sounds.dsb) played at world positions, with distance
// attenuation and stereo panning relative to a listener. Platform independent; the voices are a
// backend's (the 3DS DSP through ndsp, or a recorder in tests).
//
//   Ndsp3dsBackend backend;  AudioSystem audio;
//   audio.init(&backend, &bank);                     // uploads the samples
//   per frame: audio.setListener(eye, view_yaw); audio.update();
//   on a TAE PlaySound event: audio.play(type, id, floor_material, position);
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
    virtual void release() = 0;
    virtual bool start(uint32_t voice, uint32_t sample, float left, float right) = 0;
    // Optional capability. Whole-sample loops use the same uploaded bank and
    // voice pool; a backend without loop support declines the request.
    virtual bool startLoop(uint32_t, uint32_t, float, float) { return false; }
    virtual void setGains(uint32_t voice, float left, float right) = 0;
    virtual void stop(uint32_t voice) = 0;
    virtual bool playing(uint32_t voice) const = 0;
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
    uint32_t active = 0;     // after the last update()
};

enum class AudioAdmission : uint8_t { Unavailable, Missing, Culled, NoVoice, BackendFailed, Started };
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
    void shutdown();
    bool initialized() const { return backend_ != nullptr; }

    // Event index for (type, id, material): the exact material, else the bank's fallback for the
    // sound (kSoundAnyMaterial), else -1.
    int findEvent(uint8_t type, uint32_t id, uint16_t material = dsf::kSoundAnyMaterial) const;
    // Starts one of the event's variants at `position`; false if the bank has no such sound, it is
    // beyond its max distance from the listener, or no voice is free or quieter than it would be.
    bool play(uint8_t type, uint32_t id, uint16_t material, const Vec3& position);
    bool playEvent(int event, const Vec3& position);

    // The listener's position and yaw (the camera's; facing (-sin yaw, 0, -cos yaw), right (cos yaw, 0, -sin yaw)).
    void setListener(const Vec3& position, float yaw);
    // Frees finished voices and re-pans the playing ones to the current listener.
    void update();
    AudioLoopHandle playLoop(uint8_t type,uint32_t id,uint16_t material,const Vec3& position);
    bool moveLoop(AudioLoopHandle handle,const Vec3& position);
    bool stopLoop(AudioLoopHandle handle);

    // Gains a sound would get now (exposed for tests and tools); false if inaudible.
    bool gains(const dsf::SoundEvent& e, const Vec3& position, float* left, float* right) const;
    const AudioStats& stats() const { return stats_; }
    const AudioPlayTrace& lastPlay() const { return last_play_; }

private:
    struct Voice {
        uint16_t gen=1;
        bool live=false,loop=false;
        int event = -1;
        Vec3 position;
        float level = 0;  // left + right at the last update
    };
    bool startEvent(int event,const Vec3& position,bool loop);
    AudioBackend* backend_ = nullptr;
    const SoundBankData* bank_ = nullptr;
    AudioConfig cfg_;
    Voice voices_[24];
    uint32_t voice_count_ = 0;
    Vec3 listener_;
    float yaw_ = 0;
    uint32_t rng_ = 1;
    AudioStats stats_;
    AudioPlayTrace last_play_;
};

}  // namespace ds
