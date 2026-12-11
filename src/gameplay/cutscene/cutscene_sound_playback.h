#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../../engine/audio/audio_system.h"

namespace ds::gameplay {

// Source REMO PlaySound cues, sampled against the current cut's source-local TAE clock.
class CutsceneSoundPlayback {
public:
    bool load(const char* path);
    bool loadData(const uint8_t* data, size_t size);
    void reset();
    void clear() { cues_.clear(); reset(); }  // no cues; keeps the capacity (no allocation)
    uint32_t update(uint32_t cut_id, float local_time, const Vec3& listener, AudioSystem* audio);
    uint32_t cueCount() const { return static_cast<uint32_t>(cues_.size()); }

private:
    std::vector<dsf::CutsceneSoundCue> cues_;
    size_t cursor_ = 0;
    uint32_t cut_id_ = 0;
    float last_time_ = -1.0f;
};

}  // namespace ds::gameplay
