#include "ambience_system.h"

#include <cmath>
#include <cstring>

namespace ds {

int32_t findAmbientEmitter(const AmbienceData& data, uint32_t sound_id, const char* name) {
    if (!name || !data.emitters) return -1;
    int32_t found = -1;
    for (uint32_t e = 0; e < data.emitter_count; e++) {
        if (data.emitters[e].sound_id != sound_id || std::strncmp(data.emitters[e].name, name, 16) != 0) continue;
        if (found >= 0) return -2;
        found = int32_t(e);
    }
    return found;
}

void AmbienceSystem::setEmitterEnabled(uint32_t emitter, bool enabled) {
    if (emitter >= kMaxAmbientEmitters) return;
    const uint32_t bit = 1u << (emitter & 31);
    if (enabled) disabled_[emitter >> 5] &= ~bit;
    else disabled_[emitter >> 5] |= bit;
}

bool AmbienceSystem::emitterEnabled(uint32_t emitter) const {
    return emitter >= kMaxAmbientEmitters || !(disabled_[emitter >> 5] & (1u << (emitter & 31)));
}

bool AmbienceSystem::init(StreamBackend* backend, const AmbienceData* data, const AmbienceConfig& cfg) {
    shutdown();
    if (!backend || !data || !data->info) return false;
    uint32_t n = backend->slotCount();
    if (n == 0) return false;
    backend_ = backend;
    data_ = data;
    cfg_ = cfg;
    slots_ = n < kMaxSlots ? n : kMaxSlots;
    for (int& s : slot_stream_) s = -1;
    rng_ = cfg.seed ? cfg.seed : 1;
    starts_ = 0;
    for (uint32_t& w : disabled_) w = 0;
    return true;
}

void AmbienceSystem::shutdown() {
    if (!backend_) return;
    for (uint32_t i = 0; i < slots_; i++)
        if (slot_stream_[i] >= 0) backend_->stop(i);
    backend_ = nullptr;
    data_ = nullptr;
    slots_ = 0;
}

void AmbienceSystem::setListener(const Vec3& position, float yaw) {
    listener_ = position;
    yaw_ = yaw;
}

float AmbienceSystem::distance(uint32_t e, const Vec3& p, Vec3* nearest) const {
    const dsf::AmbientEmitter& em = data_->emitters[e];
    const Vec3 c(em.centre[0], em.centre[1], em.centre[2]);
    const Vec3 d = p - c;
    Vec3 q = c;
    float dist = 0;
    if (em.shape == dsf::kEmitterBox) {
        const float* r = em.rotation;  // local = R^T (p - c)
        float local[3] = {r[0] * d.x + r[3] * d.y + r[6] * d.z, r[1] * d.x + r[4] * d.y + r[7] * d.z,
                          r[2] * d.x + r[5] * d.y + r[8] * d.z};
        float out2 = 0;
        for (int k = 0; k < 3; k++) {
            float cl = local[k] < -em.half[k] ? -em.half[k] : (local[k] > em.half[k] ? em.half[k] : local[k]);
            out2 += (local[k] - cl) * (local[k] - cl);
            local[k] = cl;
        }
        dist = std::sqrt(out2);
        q = Vec3(c.x + r[0] * local[0] + r[1] * local[1] + r[2] * local[2],
                 c.y + r[3] * local[0] + r[4] * local[1] + r[5] * local[2],
                 c.z + r[6] * local[0] + r[7] * local[1] + r[8] * local[2]);
    } else {
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        const float radius = em.shape == dsf::kEmitterSphere ? em.half[0] : 0.0f;
        dist = len > radius ? len - radius : 0.0f;
        if (len > radius && len > 1e-6f) q = c + d * (radius / len);
        else q = p;
    }
    if (nearest) *nearest = q;
    return dist;
}

bool AmbienceSystem::gains(uint32_t e, float out[4], float* level_out) const {
    const dsf::AmbientEmitter& em = data_->emitters[e];
    Vec3 nearest;
    const float d = distance(e, listener_, &nearest);
    if (!(d < em.max_distance)) return false;  // also NaN
    const float near = em.min_distance > 0.05f ? em.min_distance : 0.05f;
    float fade = (em.max_distance - d) / (cfg_.fade * em.max_distance + 1e-6f);
    fade = fade > 1.0f ? 1.0f : fade;
    const float level = em.volume * cfg_.master * (d > near ? near / d : 1.0f) * fade;
    if (level_out) *level_out = level;
    // pan towards the region's nearest point (centred when there or very close)
    const Vec3 dir = nearest - listener_;
    const float hd = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    float pan = hd > 0.25f ? (dir.x * std::cos(yaw_) - dir.z * std::sin(yaw_)) / hd : 0.0f;
    pan = pan < -1.0f ? -1.0f : (pan > 1.0f ? 1.0f : pan);
    const float a = (pan + 1.0f) * 0.78539816f;
    const float pl = std::cos(a) * 1.41421356f, pr = std::sin(a) * 1.41421356f;  // 1, 1 when centred
    if (data_->streams[em.stream].channels == 1) {
        out[0] = level * pl;
        out[1] = level * pr;
        out[2] = out[3] = 0.0f;
    } else {
        // inside: channel 0 left, channel 1 right; collapsing to a panned mono source outside
        float s = d / cfg_.stereo_width;
        s = s > 1.0f ? 1.0f : s;
        out[0] = level * ((1.0f - s) + s * 0.5f * pl);
        out[1] = level * (s * 0.5f * pr);
        out[2] = level * (s * 0.5f * pl);
        out[3] = level * ((1.0f - s) + s * 0.5f * pr);
    }
    for (int k = 0; k < 4; k++) out[k] = out[k] < 1.0f ? out[k] : 1.0f;
    return true;
}

uint32_t AmbienceSystem::playing() const {
    uint32_t n = 0;
    for (uint32_t i = 0; i < slots_; i++) n += slot_stream_[i] >= 0 ? 1 : 0;
    return n;
}

void AmbienceSystem::update() {
    if (!backend_) return;
    // per stream: the gains of its nearest audible emitter
    constexpr uint32_t kMaxStreams = 64;
    float best_gain[kMaxStreams][4];
    float level[kMaxStreams];
    const uint32_t ns = data_->stream_count < kMaxStreams ? data_->stream_count : kMaxStreams;
    for (uint32_t s = 0; s < ns; s++) level[s] = 0.0f;
    for (uint32_t e = 0; e < data_->emitter_count; e++) {
        const uint32_t s = data_->emitters[e].stream;
        float g[4], l = 0.0f;
        if (s >= ns || !emitterEnabled(e) || !gains(e, g, &l)) continue;
        if (l > level[s]) {
            level[s] = l;
            for (int k = 0; k < 4; k++) best_gain[s][k] = g[k];
        }
    }
    // the loudest streams get the slots; the others stop
    bool wanted[kMaxStreams] = {};
    for (uint32_t k = 0; k < slots_; k++) {
        int pick = -1;
        for (uint32_t s = 0; s < ns; s++)
            if (!wanted[s] && level[s] > 0.0f && (pick < 0 || level[s] > level[pick])) pick = int(s);
        if (pick < 0) break;
        wanted[pick] = true;
    }
    for (uint32_t i = 0; i < slots_; i++)
        if (slot_stream_[i] >= 0 && !wanted[slot_stream_[i]]) {
            backend_->stop(i);
            slot_stream_[i] = -1;
        }
    for (uint32_t s = 0; s < ns; s++) {
        if (!wanted[s]) continue;
        int slot = -1;
        for (uint32_t i = 0; i < slots_ && slot < 0; i++)
            if (slot_stream_[i] == int(s)) slot = int(i);
        if (slot < 0) {
            for (uint32_t i = 0; i < slots_ && slot < 0; i++)
                if (slot_stream_[i] < 0) slot = int(i);
            if (slot < 0) continue;
            rng_ ^= rng_ << 13;
            rng_ ^= rng_ >> 17;
            rng_ ^= rng_ << 5;
            const uint32_t blocks = data_->streams[s].block_count;
            if (!backend_->start(uint32_t(slot), s, blocks ? rng_ % blocks : 0)) continue;  // somewhere in the loop
            slot_stream_[slot] = int(s);
            starts_++;
        }
        backend_->setGains(uint32_t(slot), best_gain[s]);
    }
    backend_->pump();
}

}  // namespace ds
