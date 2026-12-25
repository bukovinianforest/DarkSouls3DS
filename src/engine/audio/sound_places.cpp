#include "sound_places.h"

#include <cmath>

namespace ds {
namespace {
constexpr uint8_t kPlaceSound = 3;     // the type of the bank's events
constexpr float kFade = 0.2f;          // of the stop distance: silent there (like AmbienceSystem's regions)
constexpr float kPlayingBonus = 1.25f; // a playing place gives way only to a clearly louder one
}  // namespace

bool SoundPlaces::init(AudioSystem* audio, const SoundBankData* bank, const AmbienceData* data, const SoundPlacesConfig& cfg) {
    shutdown();
    if (!audio || !audio->initialized() || !bank || !data || !data->places || !data->place_count || data->place_count > kPlaces)
        return false;
    audio_ = audio;
    bank_ = bank;
    data_ = data;
    cfg_ = cfg;
    unknown_ = 0;
    for (uint32_t& w : off_) w = 0;
    for (uint32_t i = 0; i < data->place_count; i++) {
        const int e = audio->findEvent(kPlaceSound, data->places[i].sound_id);
        event_[i] = e >= 0 && uint32_t(e) < bank->event_count ? int16_t(e) : int16_t(-1);
        unknown_ += event_[i] < 0 ? 1 : 0;
    }
    return true;
}

void SoundPlaces::shutdown() {
    if (!audio_) return;
    for (Loop& l : loops_) {
        audio_->stopLoop(l.handle);
        l = Loop();
    }
    audio_ = nullptr;
    bank_ = nullptr;
    data_ = nullptr;
}

void SoundPlaces::setEnabled(uint32_t place, bool on) {
    if (place >= kPlaces) return;
    const uint32_t bit = 1u << (place & 31);
    if (on) off_[place >> 5] &= ~bit;
    else off_[place >> 5] |= bit;
}

float SoundPlaces::level(uint32_t i, const Vec3& listener, Vec3* at, float* gain) const {
    const dsf::AmbientPlace& p = data_->places[i];
    const Vec3 centre(p.centre[0], p.centre[1], p.centre[2]);
    const Vec3 d = listener - centre;
    const float reach = p.radius + p.stop_distance, square = d.x * d.x + d.y * d.y + d.z * d.z;
    if (!(square < reach * reach)) return 0.0f;  // most places
    const float len = std::sqrt(square);
    const float dist = len > p.radius ? len - p.radius : 0.0f;
    *at = dist > 0.0f ? centre + d * (p.radius / len) : listener;
    float fade = (p.stop_distance - dist) / (kFade * p.stop_distance);
    fade = fade > 1.0f ? 1.0f : fade;
    if (!(fade > 0.0f)) return 0.0f;
    const dsf::SoundEvent& e = bank_->events[event_[i]];
    const float near = e.min_distance > 0.05f ? e.min_distance : 0.05f;
    *gain = p.gain * cfg_.gain * fade;
    return e.volume * *gain * (dist > near ? near / dist : 1.0f);
}

void SoundPlaces::update(const Vec3& listener) {
    if (!audio_) return;
    struct Pick {
        float order = 0, gain = 0;
        Vec3 at;
        int place = -1;
    } best[kLoops];
    for (uint32_t i = 0; i < data_->place_count; i++) {
        if (event_[i] < 0 || !enabled(i)) continue;
        Pick p;
        p.order = level(i, listener, &p.at, &p.gain);
        if (!(p.order > 0.0f)) continue;
        p.place = int(i);
        for (const Loop& l : loops_)
            if (l.place == p.place) p.order *= kPlayingBonus;
        for (Pick& b : best)
            if (p.order > b.order) {
                const Pick next = b;
                b = p;
                p = next;
            }
    }
    uint32_t bytes = 0, need[kLoops] = {};
    for (uint32_t k = 0; k < kLoops; k++) {
        if (best[k].place < 0) break;
        const dsf::SoundEvent& e = bank_->events[event_[best[k].place]];
        for (uint32_t v = 0; v < e.variant_count; v++) {  // any of them may be the one that plays
            const uint32_t b = bank_->samples[bank_->variants[e.first_variant + v].sample].bytes;
            need[k] = b > need[k] ? b : need[k];
        }
        if (need[k] > cfg_.sample_bytes - bytes) best[k].place = -1;
        else bytes += need[k];
    }
    for (Loop& l : loops_) {
        bool wanted = false;
        for (const Pick& b : best) wanted |= b.place >= 0 && b.place == l.place;
        if (wanted) continue;
        audio_->stopLoop(l.handle);
        l = Loop();
    }
    for (const Pick& b : best) {
        if (b.place < 0) continue;
        Loop* loop = nullptr;
        for (Loop& l : loops_)
            if (l.place == b.place) loop = &l;
        for (Loop& l : loops_)
            if (!loop && l.place < 0) loop = &l;
        loop->place = b.place;  // as many loops as picks: one is free
        if (audio_->moveLoop(loop->handle, b.at, b.gain)) continue;
        loop->handle = {};      // not started yet, or a louder sound took the voice
        if (audio_->freeVoices() > kFreeVoices)
            loop->handle = audio_->playLoop(kPlaceSound, data_->places[b.place].sound_id, dsf::kSoundAnyMaterial, b.at, b.gain);
    }
}

uint32_t SoundPlaces::playing() const {
    uint32_t n = 0;
    for (const Loop& l : loops_) n += l.handle ? 1 : 0;
    return n;
}

}  // namespace ds
