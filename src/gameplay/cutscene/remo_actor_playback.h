#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>

#include "../../engine/anim/character.h"
#include "../../engine/scene/character_world.h"

namespace ds::gameplay {

// Versioned DCA sidecar reader and source-time sampler. File parsing, name binding and allocation
// happen at load; sample() performs bounded interpolation into caller-owned matrices only.
// Reads actor v1 and object v2 (same layout; zero bones means source root-only object).
// For a root-only sample, skin is left untouched and the caller retains AnimationSystem skin.
class RemoActorPlayback {
public:
    static constexpr uint32_t kMaxActors = 64;
    static constexpr uint32_t kMaxBones = 256;
    static constexpr size_t kMaxFileBytes = 8u * 1024u * 1024u;

    using Allocate = void* (*)(size_t);
    using Release = void (*)(void*);
    explicit RemoActorPlayback(Allocate allocate = std::malloc, Release release = std::free)
        : bytes_(nullptr, release), allocate_(allocate) {}
    RemoActorPlayback(const RemoActorPlayback&) = delete;
    RemoActorPlayback& operator=(const RemoActorPlayback&) = delete;

    bool load(const char* path, uint32_t cut_id, uint32_t entity_id, const CharacterData* model);
    bool loadData(const uint8_t* data, size_t size, uint32_t cut_id, uint32_t entity_id,
                  const CharacterData* model);
    bool select(uint32_t cut_id, uint32_t entity_id, const CharacterData* model);
    // Startup-only, lossless in-memory packing of the validated float32 poses. The disk
    // format and sample times are unchanged. Allocation failure keeps the original data.
    // Sampling either representation allocates nothing; repeated packing is harmless.
    bool compactLossless();
    void shutdown();
    bool loaded() const { return track_ != nullptr; }
    bool allocationFailed() const { return allocation_failed_; }
    size_t residentBytes() const { return size_; }
    uint32_t cutId() const;
    uint32_t entityId() const;
    uint32_t boneCount() const;
    uint32_t sampleCount() const;
    float duration() const;
    const char* rootName() const;

    // Returns a world transform and skin matrices sampled at source cut-local time.
    bool sample(float time, CharTransform* root, Mat34* skin, uint32_t skin_count) const;

private:
    bool parse(uint32_t cut_id, uint32_t entity_id, const CharacterData* model);
    bool bindTrack(uint32_t cut_id, uint32_t entity_id, const CharacterData* model);

    // Checked allocation: throwing vector growth terminates a -fno-exceptions console build.
    // The supplied release function also runs on parse/read failure and explicit shutdown.
    std::unique_ptr<uint8_t, Release> bytes_;
    Allocate allocate_;
    size_t size_ = 0;
    bool allocation_failed_ = false;
    bool packed_ = false;
    uint32_t packed_channels_[kMaxActors]{};
    dsf::CutsceneActorTrack tracks_[kMaxActors]{};
    uint32_t track_count_ = 0;
    const dsf::CutsceneActorTrack* track_ = nullptr;
    const CharacterData* model_ = nullptr;
    int16_t bone_map_[kMaxBones]{};
};

}  // namespace ds::gameplay
