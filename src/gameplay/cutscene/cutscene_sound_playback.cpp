#include "cutscene_sound_playback.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../../engine/assets/dsm_format.h"
#include "../../engine/core/crc32.h"

namespace ds::gameplay {
namespace {
constexpr uint32_t kMaxCues = 4096;
constexpr uint32_t kMaxBytes = 256 * 1024;

}  // namespace

bool CutsceneSoundPlayback::load(const char* path) {
    if (!path) return false;
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return false; }
    const long n = std::ftell(f);
    if (n < 0 || size_t(n) > kMaxBytes || std::fseek(f, 0, SEEK_SET) != 0) { std::fclose(f); return false; }
    std::vector<uint8_t> bytes(static_cast<size_t>(n));
    const bool ok = !bytes.empty() && std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
    std::fclose(f);
    return ok && loadData(bytes.data(), bytes.size());
}

bool CutsceneSoundPlayback::loadData(const uint8_t* data, size_t size) {
    cues_.clear();
    reset();
    if (!data || size < sizeof(dsf::CutsceneSoundHeader) || size > kMaxBytes) return false;
    dsf::CutsceneSoundHeader h{};
    std::memcpy(&h, data, sizeof(h));
    if (h.magic != dsf::kCutsceneSoundMagic || h.version != dsf::kCutsceneSoundVersion ||
        h.header_size != sizeof(h) || h.file_size != size || h.reserved || h.cue_count == 0 ||
        h.cue_count > kMaxCues || size != sizeof(h) + size_t(h.cue_count) * sizeof(dsf::CutsceneSoundCue) ||
        crc32(data + sizeof(h), size - sizeof(h)) != h.payload_crc32) return false;
    std::vector<dsf::CutsceneSoundCue> parsed;
    parsed.reserve(h.cue_count);
    uint32_t previous_cut = 0;
    float previous_time = -1.0f;
    for (uint32_t i = 0; i < h.cue_count; ++i) {
        dsf::CutsceneSoundCue cue{};
        std::memcpy(&cue, data + sizeof(h) + size_t(i) * sizeof(cue), sizeof(cue));
        if (cue.cut_id < 1 || cue.cut_id > 9998 || cue.reserved || cue.sound_type > 255 ||
            !std::isfinite(cue.start_time) || !std::isfinite(cue.end_time) || cue.start_time < 0 ||
            cue.end_time < cue.start_time || (cue.cut_id < previous_cut) ||
            (cue.cut_id == previous_cut && cue.start_time < previous_time)) return false;
        previous_cut = cue.cut_id;
        previous_time = cue.start_time;
        parsed.push_back(cue);
    }
    cues_ = std::move(parsed);
    reset();
    return true;
}

void CutsceneSoundPlayback::reset() {
    cursor_ = 0;
    cut_id_ = 0;
    last_time_ = -1.0f;
}

uint32_t CutsceneSoundPlayback::update(uint32_t cut_id, float local_time, const Vec3& listener, AudioSystem* audio) {
    if (!audio || !audio->initialized() || !std::isfinite(local_time) || local_time < 0 || cut_id < 1) return 0;
    if (cut_id != cut_id_ || local_time < last_time_) {
        cut_id_ = cut_id;
        last_time_ = -1.0f;
        cursor_ = size_t(std::lower_bound(cues_.begin(), cues_.end(), cut_id,
            [](const dsf::CutsceneSoundCue& cue, uint32_t id) { return cue.cut_id < id; }) - cues_.begin());
    }
    uint32_t played = 0;
    while (cursor_ < cues_.size() && cues_[cursor_].cut_id == cut_id && cues_[cursor_].start_time <= local_time) {
        const dsf::CutsceneSoundCue& cue = cues_[cursor_++];
        if (cue.start_time > last_time_ && audio->play(uint8_t(cue.sound_type), cue.sound_id,
                                                        dsf::kSoundAnyMaterial, listener)) ++played;
    }
    last_time_ = local_time;
    return played;
}

}  // namespace ds::gameplay
