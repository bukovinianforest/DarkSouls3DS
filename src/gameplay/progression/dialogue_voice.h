#pragma once
#include "../../engine/audio/ambience_system.h"
#include "../../engine/core/finite.h"

namespace ds::gameplay {
// ODLG TalkParam voice_id -> DSE1 emitter sound_id. One finite line at a time.
// Text advancement remains owned by the dialogue UI, never by audio availability.
class DialogueVoice {
public:
    // Bounded metadata only: the bank of Firelink's people and the death voice has
    // 1053 streams. Playback still uses one slot and the same three linear buffers.
    static constexpr uint32_t kMaxVoices=2048;
    ~DialogueVoice() { shutdown(); }
    bool init(StreamBackend* backend, const AmbienceData* data) {
        shutdown();
        if (!backend || !backend->slotCount() || !data || !data->emitters || !data->streams ||
            !data->emitter_count || data->emitter_count > kMaxVoices || data->emitter_count != data->stream_count) return false;
        uint32_t highest=0;
        for (uint32_t i=0; i<data->emitter_count; ++i) {
            const auto& e=data->emitters[i];
            if (!e.sound_id || e.stream >= data->stream_count || !ds::isFinite(e.volume) || e.volume <= 0 || e.volume > 1)
                return false;
            const auto& s=data->streams[e.stream];
            if (s.channels != 1 || !s.samples || !s.block_count) return false;
            // Ids ascend, the death voice stands last: only one that does not exceed them all can repeat another.
            if (e.sound_id <= highest) for (uint32_t j=0; j<i; ++j) if (e.sound_id == data->emitters[j].sound_id) return false;
            if (e.sound_id > highest) highest=e.sound_id;
        }
        backend_=backend; data_=data; starts_=stops_=finished_=failures_=missing_=0;
        return true;
    }
    bool play(uint32_t voice) {
        stop();
        if (!voice) return true; // Anastacia's source Event_text is deliberately silent.
        if (!backend_) return false;
        for (uint32_t i=0; i<data_->emitter_count; ++i) {
            const auto& e=data_->emitters[i];
            if (e.sound_id != voice) continue;
            if (!backend_->startOneShot(0,e.stream)) { ++failures_; return false; }
            const float gains[4]={e.volume,e.volume,0,0}; backend_->setGains(0,gains);
            voice_=voice; ++starts_; return true;
        }
        ++missing_; return false;
    }
    void update() {
        if (!backend_) return;
        backend_->pump();
        if (voice_ && !backend_->active(0)) { voice_=0; ++finished_; }
    }
    void stop() { if (backend_ && voice_) { backend_->stop(0); ++stops_; } voice_=0; }
    void shutdown() { stop(); backend_=nullptr; data_=nullptr; }
    bool initialized() const { return backend_ != nullptr; }
    uint32_t voice() const { return voice_; }
    uint32_t starts() const { return starts_; }
    uint32_t stops() const { return stops_; }
    uint32_t finished() const { return finished_; }
    uint32_t failures() const { return failures_; }
    uint32_t missing() const { return missing_; }
private:
    StreamBackend* backend_=nullptr;
    const AmbienceData* data_=nullptr;
    uint32_t voice_=0, starts_=0, stops_=0, finished_=0, failures_=0, missing_=0;
};
}
