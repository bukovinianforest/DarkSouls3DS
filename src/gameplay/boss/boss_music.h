#pragma once

#include "../../engine/audio/ambience_system.h"
#include <cmath>
#include <cstring>

namespace ds::gameplay {

// EMEVD 11815394/11815395, MSB sound 1813800 (type 6, sound_id 180100001).
// Event coordinator supplies the battle/region gate; death/reset also stops playback.
// Stereo is non-positional. Start failure is retried only on the next encounter edge.
class BossMusic {
public:
    ~BossMusic() { shutdown(); }
    bool init(StreamBackend* backend, const AmbienceData& data, uint32_t source_sound=180100001) {
        shutdown();
        if (!backend || !backend->slotCount() || data.emitter_count != 1 || data.stream_count != 2 ||
            !data.emitters || !data.streams) return false;
        const auto& e = data.emitters[0];
        const auto& a = data.streams[0];
        const auto& b = data.streams[1];
        if (e.sound_id != source_sound || e.stream != 0 || !std::isfinite(e.volume) || e.volume <= 0 || e.volume > 1 ||
            a.channels != 2 || b.channels != 2 || a.rate != b.rate || !a.samples || !b.samples ||
            a.loop_start || b.loop_start || memcmp(a.coefs, b.coefs, sizeof(a.coefs))) return false;
        backend_ = backend;
        gain_ = e.volume;
        starts_ = stops_ = failures_ = 0;
        return true;
    }
    void update(bool encounter_music, bool player_alive) {
        if (!backend_) return;
        const bool desired = encounter_music && player_alive;
        if (desired != requested_) {
            requested_ = desired;
            if (desired) {
                playing_ = backend_->startIntroLoop(0, 0, 1);
                if (playing_) {
                    applyGains();
                    ++starts_;
                } else ++failures_;
            } else stop();
        }
        backend_->pump();
    }
    // Port mix policy: source voice/music levels stay intact; music fades to -9.1 dB
    // during a voiced line (120 ms), then returns over 500 ms. No stream restart.
    // Returns true only on a dialogue edge, for bounded event logging.
    bool setDialogueActive(bool active, float dt) {
        if (!backend_ || !std::isfinite(dt) || dt <= 0) return false;
        const bool changed = active != dialogue_active_;
        dialogue_active_ = active;
        constexpr float duck = 0.35f;
        const float target = active ? duck : 1.0f;
        const float step = (1.0f - duck) * dt / (active ? 0.12f : 0.50f);
        const float next = mix_ > target ? std::fmax(target, mix_ - step) : std::fmin(target, mix_ + step);
        if (next != mix_) { mix_ = next; if (playing_) applyGains(); }
        return changed;
    }
    float gainScale() const { return mix_; }
    void shutdown() { stop(); backend_ = nullptr; requested_ = dialogue_active_ = false; mix_ = 1.0f; }
    bool initialized() const { return backend_ != nullptr; }
    bool playing() const { return playing_; }
    uint32_t starts() const { return starts_; }
    uint32_t stops() const { return stops_; }
    uint32_t failures() const { return failures_; }
private:
    void applyGains() {
        const float gain = gain_ * mix_;
        const float gains[4] = {gain, 0, 0, gain};
        backend_->setGains(0, gains);
    }
    void stop() {
        if (backend_ && playing_) { backend_->stop(0); ++stops_; }
        playing_ = false;
    }
    StreamBackend* backend_ = nullptr;
    float gain_ = 0, mix_ = 1.0f;
    bool requested_ = false, playing_ = false, dialogue_active_ = false;
    uint32_t starts_ = 0, stops_ = 0, failures_ = 0;
};

// Burg (m10_01) boss music: one source track resident at a time on the music streamer (channels 22/23);
// BossMusic::init checks the track's source sound id on every (re)initialisation.
//   Taurus Demon: boss_music.dsb, sound_id 100100001, while the Taurus boss bar shows.
//   Bell Gargoyles: gargoyle_music.dsb = MSB m10_01_00_00 sound 1013800 (sound_id 100100000). EMEVD 11015394
//   enables 1013800 once flag 3 is off, 11010000 and 11015392 (first AI) are on and the player is in 1012990;
//   11015395 disables it at flag 3; event 0 disables it at every load (death reloads the map).
// A switch waits until the resident track is silent; with neither demand the resident track stays.
namespace burg_music {
constexpr uint8_t kNone = 0, kTaurus = 1, kGargoyles = 2;
constexpr uint32_t kTaurusSound = 100100001, kGargoyleSound = 100100000;
inline uint8_t wantedTrack(uint8_t current, bool taurus_hud, bool gargoyle_battle) {
    return taurus_hud ? kTaurus : gargoyle_battle ? kGargoyles : current;
}
// The encounter demand BossMusic::update gets for the resident track.
inline bool encounter(uint8_t track, bool taurus_hud, bool gargoyle_battle) {
    return track == kTaurus ? taurus_hud : track == kGargoyles && gargoyle_battle;
}
} // namespace burg_music
} // namespace ds::gameplay
