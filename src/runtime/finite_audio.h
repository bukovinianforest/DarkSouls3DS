#pragma once
#include "engine/platform/audio_3ds.h"
#include "gameplay/progression/dialogue_voice.h"
#include <cstring>

namespace ds::runtime {
// One existing finite channel pair, owned across map replacement. Death is a
// presentation tail, not a map dialogue. Metadata/file/buffers have this same
// lifetime; no pointer into MapSession is retained. No additional DSP channels.
class FiniteAudio {
public:
    FiniteAudio() = default;
    ~FiniteAudio() { shutdown(); }
    FiniteAudio(const FiniteAudio&) = delete;
    FiniteAudio& operator=(const FiniteAudio&) = delete;
    bool bind(const char* path) {
        if (!path || std::strlen(path)>=sizeof(pending_)) return false;
        if (death_ && voice_.voice()) {
            // Only the newest map's bank is wanted. Load it once after EOF;
            // never unload metadata still referenced by the old worker/DSP.
            std::strcpy(pending_,path);return true;
        }
        return load(path);
    }
    bool play(uint32_t id) {
        if (death_) { pending_voice_=id;return id!=0; }
        return voice_.play(id);
    }
    void stop() { pending_voice_=0;if(!death_)voice_.stop(); }
    bool playDeath() {
        pending_voice_=0;
        // A new death replaces the previous finite request, never stacks it.
        death_=voice_.play(7800);return death_;
    }
    void detachMap() {
        stop();pending_[0]=0;
        if(!death_)shutdown();
    }
    void update() {
        voice_.update();
        if(death_ && !voice_.voice()) {
            death_=false;
            const auto queued=pending_voice_;pending_voice_=0;
            if(pending_[0]) {
                char next[sizeof(pending_)];std::strcpy(next,pending_);pending_[0]=0;
                load(next);
            }
            if(queued)voice_.play(queued);
        }
    }
    void shutdown() {
        pending_[0]=0;pending_voice_=0;death_=false;
        voice_.shutdown();streamer.shutdown();
        if(streamer.workerJoined())freeAmbience(&data_);
    }
    bool initialized() const { return voice_.initialized(); }
    bool deathPlaying() const { return death_ && voice_.voice(); }
    uint32_t voice() const { return voice_.voice(); }
    uint32_t starts() const { return voice_.starts(); }
    uint32_t stops() const { return voice_.stops(); }
    uint32_t finished() const { return voice_.finished(); }
    uint32_t failures() const { return voice_.failures(); }
    uint32_t missing() const { return voice_.missing(); }
    uint32_t streamCount() const { return data_.stream_count; }
    LoadError loadError() const { return error_; }
    uint32_t bindings() const { return bindings_; }
    Ndsp3dsStreamer streamer;
private:
    bool load(const char* path) {
        ++bindings_;
        shutdown();
        if(!streamer.workerJoined())return false;
        error_=loadAmbience(path,&data_);
        if(error_==LoadError::None && streamer.init(&data_,20,1) && voice_.init(&streamer,&data_))return true;
        shutdown();return false;
    }
    AmbienceData data_{};
    gameplay::DialogueVoice voice_{};
    char pending_[192]{};
    uint32_t pending_voice_=0, bindings_=0;
    LoadError error_=LoadError::None;
    bool death_=false;
};
}
