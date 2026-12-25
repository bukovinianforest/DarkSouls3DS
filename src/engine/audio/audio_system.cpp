#include "audio_system.h"
#include "../core/finite.h"

#include <cmath>

namespace ds {

bool AudioSystem::init(AudioBackend* backend, const SoundBankData* bank, const AudioConfig& cfg) {
    shutdown();
    if (!backend || !bank || !bank->events) return false;
    uint32_t n = backend->voiceCount();
    n = n < cfg.max_voices ? n : cfg.max_voices;
    n = n < 24 ? n : 24;
    if (n == 0 || !backend->upload(*bank)) return false;
    backend_ = backend;
    bank_ = bank;
    cfg_ = cfg;
    voice_count_ = n;
    rng_ = cfg.seed ? cfg.seed : 1;
    stats_ = AudioStats();
    last_play_ = {};
    waiting_count_ = 0;
    return true;
}

void AudioSystem::shutdown() {
    if (!backend_) return;
    for (uint32_t i = 0; i < voice_count_; i++) {
        if (voices_[i].live) backend_->stop(i);
        handle_slots::release(voices_[i]);
    }
    backend_->release();
    backend_ = nullptr;
    bank_ = nullptr;
    overlay_ = nullptr;
    voice_count_ = 0;
    waiting_count_ = 0;
}

bool AudioSystem::attachOverlay(const SoundBankData* meta) {
    if (!backend_ || overlay_ || !meta || !meta->events || !meta->variants || !meta->samples) return false;
    overlay_ = meta;
    return true;
}

bool AudioSystem::detachOverlay() {
    if (!backend_) return true;
    const uint32_t first = bank_->event_count;  // overlay events follow the base's
    for (uint32_t i = 0; i < voice_count_; i++) {
        Voice& v = voices_[i];
        if (!v.live || uint32_t(v.event) < first) continue;
        backend_->stop(i);
        handle_slots::release(v);
    }
    uint32_t kept = 0;
    for (uint32_t i = 0; i < waiting_count_; i++)
        if (uint32_t(waiting_[i].event) < first) waiting_[kept++] = waiting_[i];
    waiting_count_ = kept;
    overlay_ = nullptr;
    return backend_->overlayRelease();
}

const SoundBankData* AudioSystem::bankOf(int event, uint32_t* local, uint32_t* sample_base) const {
    if (!bank_ || event < 0) return nullptr;
    uint32_t i = uint32_t(event);
    if (i < bank_->event_count) {
        *local = i;
        *sample_base = 0;
        return bank_;
    }
    i -= bank_->event_count;
    if (!overlay_ || i >= overlay_->event_count) return nullptr;
    *local = i;
    *sample_base = bank_->sample_count;
    return overlay_;
}

int AudioSystem::findEvent(uint8_t type, uint32_t id, uint16_t material) const {
    if (!bank_) return -1;
    auto key = [](uint8_t t, uint32_t i, uint16_t m) { return (uint64_t(t) << 48) | (uint64_t(i) << 16) | m; };
    auto find = [&](const SoundBankData& b, uint64_t k) {
        uint32_t lo = 0, hi = b.event_count;
        while (lo < hi) {  // events are sorted by (type, id, material)
            const uint32_t mid = (lo + hi) / 2;
            const dsf::SoundEvent& e = b.events[mid];
            if (key(e.type, e.id, e.material) < k) lo = mid + 1;
            else hi = mid;
        }
        if (lo < b.event_count) {
            const dsf::SoundEvent& e = b.events[lo];
            if (key(e.type, e.id, e.material) == k) return int(lo);
        }
        return -1;
    };
    auto lookup = [&](const SoundBankData& b) {
        const int i = material != dsf::kSoundAnyMaterial ? find(b, key(type, id, material)) : -1;
        return i >= 0 ? i : find(b, key(type, id, dsf::kSoundAnyMaterial));
    };
    const int i = lookup(*bank_);
    if (i >= 0 || !overlay_) return i;
    const int o = lookup(*overlay_);
    return o >= 0 ? int(bank_->event_count) + o : -1;
}

void AudioSystem::setListener(const Vec3& position, float yaw) {
    listener_ = position;
    yaw_ = yaw;
}

uint32_t AudioSystem::freeVoices() const {
    uint32_t n = 0;
    for (uint32_t i = 0; i < voice_count_; i++) n += voices_[i].live ? 0 : 1;
    return n;
}

bool AudioSystem::gains(const dsf::SoundEvent& e, const Vec3& position, float* left, float* right, float gain) const {
    const Vec3 d = position - listener_;
    const float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (!(dist <= e.max_distance)) return false;  // also NaN
    const float near = e.min_distance > 0.05f ? e.min_distance : 0.05f;
    const float level = e.volume * cfg_.master * (dist > near ? near / dist : 1.0f) * gain;
    // equal-power pan from the horizontal direction; centred when very close
    float pan = 0.0f;
    const float hd = std::sqrt(d.x * d.x + d.z * d.z);
    if (hd > 0.25f) pan = (d.x * std::cos(yaw_) - d.z * std::sin(yaw_)) / hd;
    pan = pan < -1.0f ? -1.0f : (pan > 1.0f ? 1.0f : pan);
    const float a = (pan + 1.0f) * 0.78539816f;
    float l = level * std::cos(a) * 1.41421356f, r = level * std::sin(a) * 1.41421356f;
    *left = l < 1.0f ? l : 1.0f;
    *right = r < 1.0f ? r : 1.0f;
    return true;
}

bool AudioSystem::play(uint8_t type, uint32_t id, uint16_t material, const Vec3& position) {
    last_play_ = {};
    if (!backend_) return false;
    const int e = findEvent(type, id, material);
    if (e < 0) {
        last_play_.result=AudioAdmission::Missing;
        stats_.missing++;
        return false;
    }
    return playEvent(e, position);
}

bool AudioSystem::playEvent(int event, const Vec3& position) {
    return startEvent(event,position,false);
}
AudioLoopHandle AudioSystem::playLoop(uint8_t type,uint32_t id,uint16_t material,const Vec3& position,float gain) {
    last_play_={};if(!backend_)return {};
    const int event=findEvent(type,id,material);
    if(event<0){last_play_.result=AudioAdmission::Missing;++stats_.missing;return {};}
    if(!startEvent(event,position,true,-1,gain))return {};
    return handle_slots::handleOf<AudioLoopHandle>(voices_,unsigned(last_play_.voice));
}
bool AudioSystem::moveLoop(AudioLoopHandle handle,const Vec3& position,float gain) {
    auto* v=handle_slots::find(voices_,voice_count_,handle);
    if(!v || !v->loop || !isFinite(position.x) || !isFinite(position.y) || !isFinite(position.z))return false;
    v->position=position;v->gain=gain;return true;
}
bool AudioSystem::stopLoop(AudioLoopHandle handle) {
    auto* v=handle_slots::find(voices_,voice_count_,handle);
    if(!v || !v->loop || !backend_)return false;
    backend_->stop(handle_slots::slotOf(handle.id));handle_slots::release(*v);return true;
}
bool AudioSystem::startEvent(int event,const Vec3& position,bool loop,int ready,float gain) {
    last_play_={};last_play_.event=event;
    uint32_t local = 0, sample_base = 0;
    const SoundBankData* bank = backend_ ? bankOf(event, &local, &sample_base) : nullptr;
    if (!bank) return false;
    if(!isFinite(position.x)||!isFinite(position.y)||!isFinite(position.z))return false;
    const dsf::SoundEvent& e = bank->events[local];
    float l, r;
    if (!gains(e, position, &l, &r, gain)) {
        last_play_.result=AudioAdmission::Culled;
        stats_.culled++;
        return false;
    }
    last_play_.left=l;last_play_.right=r;
    // a free voice, else the quietest one if it is quieter than this sound
    int slot = -1;
    for (uint32_t i = 0; i < voice_count_ && slot < 0; i++)
        if (!voices_[i].live) slot = int(i);
    const bool steal = slot < 0;
    if (steal) {
        float quietest = l + r;
        for (uint32_t i = 0; i < voice_count_; i++)
            if (voices_[i].level < quietest) {
                quietest = voices_[i].level;
                slot = int(i);
            }
        if (slot < 0) {last_play_.result=AudioAdmission::NoVoice;return false;}
    }
    // weighted variant
    uint32_t sample = uint32_t(ready);
    if (ready < 0) {
        uint32_t total = 0;
        for (uint32_t k = 0; k < e.variant_count; k++) total += bank->variants[e.first_variant + k].weight;
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        uint32_t pick = total ? rng_ % total : 0, k = 0;
        while (k + 1 < e.variant_count && pick >= bank->variants[e.first_variant + k].weight)
            pick -= bank->variants[e.first_variant + k++].weight;
        sample = sample_base + bank->variants[e.first_variant + k].sample;
        if (!backend_->resident(sample)) {  // read it for the next time; now another one, or this one once it is there
            backend_->want(sample);
            const uint32_t missing = sample;
            for (k = 0; k < e.variant_count && sample == missing; k++)
                if (backend_->resident(sample_base + bank->variants[e.first_variant + k].sample))
                    sample = sample_base + bank->variants[e.first_variant + k].sample;
            if (sample == missing) {
                last_play_.sample = int(sample);
                last_play_.result = AudioAdmission::Waiting;
                if (loop) return false;  // its owner asks again
                if (waiting_count_ == kWaiting) stats_.late++;
                else waiting_[waiting_count_++] = {event, sample, position, 0};
                return true;
            }
        }
    }
    if (steal) {
        backend_->stop(uint32_t(slot));
        handle_slots::release(voices_[slot]);
        stats_.stolen++;
    }
    last_play_.voice=slot;last_play_.sample=int(sample);
    const bool started=loop?backend_->startLoop(uint32_t(slot),sample,l,r):backend_->start(uint32_t(slot),sample,l,r);
    if (!started) {last_play_.result=AudioAdmission::BackendFailed;return false;}
    last_play_.result=AudioAdmission::Started;
    Voice& v = voices_[slot];
    handle_slots::acquire(v);v.loop=loop;
    v.event = event;
    v.position = position;
    v.level = l + r;
    v.gain = gain;
    stats_.played++;
    return true;
}

void AudioSystem::update() {
    if (!backend_) return;
    uint32_t active = 0;
    for (uint32_t i = 0; i < voice_count_; i++) {
        Voice& v = voices_[i];
        if (!v.live) continue;
        if (!backend_->playing(i)) {
            handle_slots::release(v);
            continue;
        }
        float l = 0, r = 0;
        uint32_t local = 0, sample_base = 0;
        const SoundBankData* bank = bankOf(v.event, &local, &sample_base);
        if (!bank || !gains(bank->events[local], v.position, &l, &r, v.gain)) l = r = 0;  // moved out of range: silent
        backend_->setGains(i, l, r);
        v.level = l + r;
        active++;
    }
    stats_.active = active;
    backend_->update();
    const AudioPlayTrace asked = last_play_;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < waiting_count_; i++) {
        Waiting w = waiting_[i];
        if (backend_->resident(w.sample)) {
            if (startEvent(w.event, w.position, false, int(w.sample))) stats_.waited++;
        } else if (++w.frames >= kLateStart) {
            stats_.late++;
        } else {
            backend_->want(w.sample);
            waiting_[kept++] = w;
        }
    }
    waiting_count_ = kept;
    last_play_ = asked;
}

}  // namespace ds
