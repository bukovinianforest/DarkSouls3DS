// The samples of a large sound bank, read from its file when something first asks for them. A fixed block of
// memory the sound hardware reads holds the ones used last; a sample that a voice plays (pinned) stays.
//
//   cache.init(&bank, sdat_offset, block, bytes, &reader);
//   if (const uint8_t* s = cache.use(sample)) play(s); else cache.want(sample);
//   per frame: cache.update();            // finishes reads and starts the next ones
//
// Samples with kSoundSampleKeep are read ahead while nothing else is wanted and the block has free room. No
// allocation; one thread. The reader is the platform's (Ndsp3dsBackend) or a test's.
#pragma once

#include <cstdint>

#include "../assets/scene_file.h"

namespace ds {

class SampleReader {
public:
    enum class State : uint8_t { Idle, Pending, Ready, Failed };
    virtual ~SampleReader() = default;
    // Reads `bytes` at `offset` of the bank's file into `dst`; false if the slot is busy or there is no file.
    virtual bool request(uint32_t slot, uint32_t offset, uint32_t bytes, uint8_t* dst) = 0;
    // Ready: the bytes are where the hardware sees them.
    virtual State state(uint32_t slot) = 0;
};

class SampleCache {
public:
    static constexpr uint32_t kReads = 4;      // reads in flight
    static constexpr uint32_t kEntries = 160;  // samples held at once
    static constexpr uint32_t kQueue = 16;     // samples asked for and not read yet
    static constexpr uint32_t kSamples = 1024; // of one bank
    static constexpr uint32_t kAlign = 64;

    struct Stats {
        uint32_t reads = 0, failed = 0, evicted = 0;
        uint32_t refused = 0;  // no room beside the playing samples, or the queue was full
        uint32_t bytes = 0;    // held now
    };

    // `bank` (metadata; its SDAT starts at `sdat_offset` of the file), `block` (kAlign aligned) and `reader`
    // outlive the cache or reset(). False: more samples than kSamples, or no block.
    bool init(const SoundBankData* bank, uint32_t sdat_offset, uint8_t* block, uint32_t bytes, SampleReader* reader);
    void reset();  // the reader must have no read in flight into the block any more
    bool active() const { return bank_ != nullptr; }

    bool loaded(uint32_t sample) const;
    const uint8_t* use(uint32_t sample);  // its data, or null while it is not loaded
    void want(uint32_t sample);           // read it soon; a repeated wish counts once
    void pin(uint32_t sample);            // a loaded sample: a voice reads it
    void unpin(uint32_t sample);
    void update();
    const Stats& stats() const { return stats_; }

private:
    static constexpr uint8_t kNone = 0xFF;
    struct Entry {
        uint32_t offset = 0, bytes = 0, used = 0;
        uint16_t sample = 0;
        uint8_t pins = 0, slot = kNone;  // slot: the read that fills it
    };
    bool place(uint32_t bytes, bool evict, uint32_t* offset, uint32_t* at);
    void erase(uint32_t at);
    bool startRead(uint32_t sample, bool evict);
    uint32_t find(uint32_t sample) const;

    const SoundBankData* bank_ = nullptr;
    SampleReader* reader_ = nullptr;
    uint8_t* block_ = nullptr;
    uint32_t size_ = 0, sdat_offset_ = 0, clock_ = 0, count_ = 0, keep_next_ = 0, queue_count_ = 0;
    Entry entries_[kEntries];  // by offset
    uint16_t queue_[kQueue] = {};
    uint32_t held_[kSamples / 32] = {};  // samples with an entry
    Stats stats_;
};

}  // namespace ds
