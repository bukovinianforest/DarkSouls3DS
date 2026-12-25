// Places of a map that sound by themselves with a short wave (insects, birds, frogs): ambience.dsb names them, the
// waves are events of type 3 in the map's sound bank. The loudest few near the listener play as loops of the map's
// AudioSystem, each from its region's nearest point, quieter with the distance and silent where the game stops it.
//
//   SoundPlaces places;  places.init(&audio, &bank, &ambience, {gain, sample_bytes});
//   per frame, after audio.setListener(): places.update(eye);
//
// Loops start only while the other sounds keep kFreeVoices voices, and any louder sound may take a loop's voice.
#pragma once

#include <cstdint>

#include "audio_system.h"

namespace ds {

struct SoundPlacesConfig {
    float gain = 1.0f;                  // on top of the AudioSystem's master
    uint32_t sample_bytes = 0xFFFFFFFFu; // of the waves playing at once: a streamed bank cannot drop a playing wave
};

class SoundPlaces {
public:
    static constexpr uint32_t kPlaces = 256;    // of one map
    static constexpr uint32_t kLoops = 4;       // heard at once
    static constexpr uint32_t kFreeVoices = 6;  // left free when a loop starts

    SoundPlaces() = default;
    ~SoundPlaces() { shutdown(); }
    SoundPlaces(const SoundPlaces&) = delete;
    SoundPlaces& operator=(const SoundPlaces&) = delete;

    // The three must outlive the places or shutdown(). False: no places, more than kPlaces, or no sound. All start enabled.
    bool init(AudioSystem* audio, const SoundBankData* bank, const AmbienceData* data, const SoundPlacesConfig& cfg = {});
    void shutdown();
    bool initialized() const { return audio_ != nullptr; }

    void setEnabled(uint32_t place, bool on);
    bool enabled(uint32_t place) const { return place < kPlaces && !(off_[place >> 5] >> (place & 31) & 1u); }
    void update(const Vec3& listener);

    uint32_t playing() const;
    int loopPlace(uint32_t loop) const { return loop < kLoops && loops_[loop].handle ? loops_[loop].place : -1; }
    uint32_t unknown() const { return unknown_; }  // places whose sound the bank does not have

private:
    struct Loop {
        AudioLoopHandle handle;
        int place = -1;
    };
    // How loud place `i` is for a listener (0: silent), where it sounds from and the gain of its loop.
    float level(uint32_t i, const Vec3& listener, Vec3* at, float* gain) const;

    AudioSystem* audio_ = nullptr;
    const SoundBankData* bank_ = nullptr;
    const AmbienceData* data_ = nullptr;
    SoundPlacesConfig cfg_;
    Loop loops_[kLoops];
    int16_t event_[kPlaces] = {};  // of the bank; -1: none
    uint32_t off_[kPlaces / 32] = {};
    uint32_t unknown_ = 0;
};

}  // namespace ds
