// AudioBackend on the 3DS DSP (libctru ndsp): mono DSP-ADPCM voices on ndsp channels, sample data in
// linear memory. ndspInit needs the DSP firmware (sdmc:/3ds/dspfirm.cdc); without it init() fails
// and the game runs silent. A second linear block holds an optional overlay bank (AudioBackend).
//
// Freeing a block the DSP reads: ndspChnWaveBufClear only queues the clear (libctru reports the
// channel idle and its buffers DONE at once); the DSP applies it in a later sound frame. So a block
// is freed only after kDrainFrames sound frames (ndspGetFrameCount) have passed since the last clear
// of a buffer that was queued or playing: release() waits for that (one bound, kReleaseWaitNs, for
// all channels; a timeout is counted and logged, then the samples are freed anyway), and
// overlayRelease() does not block: it declines while an overlay buffer is still queued or playing,
// or until kDrainFrames have passed since an overlay buffer was cleared (stopped, or replaced).
#pragma once

#include <3ds.h>

#include <atomic>
#include <cstdio>

#include "../audio/ambience_system.h"
#include "../audio/audio_system.h"
#include "../audio/sample_cache.h"
#include "slot_reader_3ds.h"

namespace ds {

// SampleReader over a SlotReader: whole samples into the block the DSP reads.
class Ndsp3dsSampleReader : public SampleReader {
public:
    bool start(const char* path) { return reader_.start(path); }
    void stop() { reader_.stop(); }  // waits for the read in flight
    bool request(uint32_t slot, uint32_t offset, uint32_t bytes, uint8_t* dst) override;
    State state(uint32_t slot) override;
    SlotReader::Stats stats() const { return reader_.stats(); }

private:
    struct Target {
        uint8_t* data = nullptr;
        uint32_t bytes = 0;
    };
    SlotReader reader_;
    Target target_[SampleCache::kReads];
};

class Ndsp3dsBackend : public AudioBackend {
public:
    static constexpr uint32_t kVoices = 16;  // ndsp channels 0..15 (24 exist)
    static constexpr uint32_t kDrainFrames = 3;            // ndsp sound frames (~4.9 ms each) after a clear
    static constexpr uint64_t kReleaseWaitNs = 25000000;   // release()'s bound for those frames (5 frames)

    bool init();            // ndspInit + output mode; false without DSP firmware
    void shutdown();        // stops every voice, frees the samples, ndspExit
    ~Ndsp3dsBackend() override { shutdown(); }
    bool ready() const { return ready_; }
    uint32_t uploadedBytes() const { return bytes_; }
    uint32_t overlayBytes() const { return overlay_bytes_; }  // the reserved overlay block
    uint32_t releaseTimeouts() const { return release_timeouts_; }  // release() waits that timed out

    uint32_t voiceCount() const override { return ready_ ? kVoices : 0; }
    bool upload(const SoundBankData& bank) override;
    void release() override;
    // Streamed bank (kSoundBankStreamed): call before the upload() of its metadata. The samples then come from
    // `path` (SDAT at `sdat_offset`) into a block of `block_bytes`, or of half of it when there is no more memory.
    void streamFrom(const char* path, uint32_t sdat_offset, uint32_t block_bytes);
    bool resident(uint32_t sample) const override;
    void want(uint32_t sample) override;
    void update() override;
    const SampleCache& cache() const { return cache_; }
    SlotReader::Stats readStats() const { return sample_reader_.stats(); }
    bool start(uint32_t voice, uint32_t sample, float left, float right) override;
    bool startLoop(uint32_t voice,uint32_t sample,float left,float right) override;
    void setGains(uint32_t voice, float left, float right) override;
    void stop(uint32_t voice) override;
    bool playing(uint32_t voice) const override;
    bool overlayReserve(uint32_t bytes) override;
    uint8_t* overlayData() override { return overlay_; }
    bool overlayCommit(const SoundBankData& meta) override;
    bool overlayRelease() override;

private:
    bool startVoice(uint32_t voice,uint32_t sample,float left,float right,bool loop);
    void unpinLater(uint32_t voice);
    // A sample whose cleared buffer the DSP may still read until kDrainFrames have passed.
    struct Draining {
        uint32_t sample = 0;
        u32 frame = 0;
        bool on = false;
    };
    SampleCache cache_;
    Ndsp3dsSampleReader sample_reader_;
    const char* stream_path_ = nullptr;
    uint32_t stream_offset_ = 0, stream_block_ = 0;
    uint32_t pinned_[kVoices] = {};       // the streamed sample a voice plays, plus 1; 0: none
    Draining draining_[kVoices * 2];
    void clearVoice(uint32_t voice);  // ndspChnWaveBufClear + the bookkeeping of what may still be read
    bool ready_ = false;
    const SoundBankData* bank_ = nullptr;
    u8* adpcm_ = nullptr;   // linear memory copy of SDAT
    uint32_t bytes_ = 0;
    u8* overlay_ = nullptr;  // the overlay's SDAT, filled by the caller
    uint32_t overlay_bytes_ = 0;
    const SoundBankData* overlay_bank_ = nullptr;  // committed metadata (caller-owned)
    uint32_t overlay_voices_ = 0;  // channels whose current buffer is an overlay sample
    uint32_t overlay_draining_ = 0;  // channels whose overlay buffer was cleared while queued/playing
    u32 overlay_clear_frame_ = 0;    // ndspGetFrameCount() at the last such clear
    uint32_t busy_ = 0;              // channels whose buffer the DSP may still read (release())
    uint32_t release_timeouts_ = 0;
    ndspWaveBuf wave_[kVoices] = {};
    ndspAdpcmData state_[kVoices] = {};
};

// StreamBackend on ndsp: kSlots streams on channels 16.. (two per slot), each with kBuffers block
// buffers in linear memory. A worker thread (lower priority, same core, like the scene's blob reader)
// reads the blocks from the ambience file, one request at a time, while the main thread waits for the
// GPU; pump() (main thread) hands buffers that played out to the worker and queues filled ones on
// ndsp in block order. Every buffer carries its block's decoder context, so starts anywhere in a
// stream and loop restarts are exact, and an underrun only leaves a gap. Threading: a buffer's state
// moves Idle -> Reading (owned by the worker) -> Filled (published with a release store) -> Queued
// (owned by the DSP) -> Idle; reads that finish after their stream stopped are dropped by generation.
//
// Diagnostics: each block read is timed and classed by what else used the card meanwhile
// (IoActivity: the log writer, or geometry reads only, or nothing), which records overlap, not cause.
// pump() counts observations with no DSP-owned buffers after a successful submission.
// They are logical depletion observations, not a measurement of continuous audible silence.
struct StreamReadStats {
    enum : int { kAlone = 0, kWithWriter = 1, kWithGeometry = 2, kClasses = 3 };
    uint32_t count[kClasses] = {};
    float max_ms[kClasses] = {}, total_ms[kClasses] = {};
    uint32_t over_100ms = 0, over_250ms = 0;
};

class Ndsp3dsStreamer : public StreamBackend {
public:
    static constexpr uint32_t kSlots = 3, kBuffers = 3, kFirstChannel = 16;

    enum class InitError : uint8_t { None, Busy, Contract, Dsp, File, Allocation, Worker };
    InitError initError() const { return init_error_; }
    Result serviceError() const { return service_error_; }
    bool init(const AmbienceData* data, uint32_t first_channel = kFirstChannel, uint32_t slots = kSlots);
    void shutdown();
    // Bounded join probe: on false all resources remain owned, no buffers/files are freed.
    // shutdown() retains the established wait-for-completion policy; SD reads are not cancellable.
    bool stopWorker(uint64_t timeout_ns);
    bool workerJoined() const { return thread_ == nullptr && last_join_ == 0; }
    Result lastJoinResult() const { return last_join_; }
    ~Ndsp3dsStreamer() override { shutdown(); }
    uint32_t readBlocks() const { return reads_; }
    uint32_t readFailures() const { return read_failures_; }
    uint32_t cacheFailures() const { return cache_failures_; }
    Result lastCacheError() const { return last_cache_error_; }
    float maxReadMs() const { return float(max_read_us_.load(std::memory_order_relaxed)) / 1000.0f; }
    StreamReadStats readStats() const;  // any thread; fields may come from different reads
    uint32_t underruns() const { return underruns_; }  // main thread
    float starvedMs() const;                           // main thread: summed time slots were starved
    float readAgeMs() const;                           // any thread: the read in progress (0: none)
    struct PlaybackStats {
        uint32_t submitted=0, depleted_not_playing=0, depleted_still_playing=0;
        float startup_max_ms=0, refill_gap_max_ms=0;
    };
    PlaybackStats playbackStats() const { return playback_stats_; } // main thread
    static constexpr unsigned kDepletionEvents = 8;
    struct DepletionEvent {
        uint32_t serial=0, slot=0, requested_stream=0, start_ms=0, end_ms=0;
        uint32_t dsp_playing=0, sample_pos=0, end_reason=0; // 0 open, 1 refill, 2 stop
    };
    // Main thread only; bounded tail. Events use the same system-tick epoch as IoTrace.
    bool depletionEvent(unsigned index, DepletionEvent* out) const {
        if(!out || index>=kDepletionEvents || !depletion_events_[index].serial)return false;
        *out=depletion_events_[index];return true;
    }
    // Diagnostics of a slot: false if idle; else its stream, the DSP's sample position on channel 0,
    // whether ndsp reports channel 0 playing, buffers queued on ndsp, and the gains last set.
    bool slotInfo(uint32_t slot, uint32_t* stream, uint32_t* sample_pos, bool* playing, uint32_t* queued,
                  float gains[4]) const;

    uint32_t slotCount() const override { return ready_ ? slot_count_ : 0; }
    bool start(uint32_t slot, uint32_t stream, uint32_t first_block) override;
    bool startIntroLoop(uint32_t slot, uint32_t intro, uint32_t loop) override;
    bool startOneShot(uint32_t slot, uint32_t stream) override;
    bool active(uint32_t slot) const override { return ready_ && slot < slot_count_ && slots_[slot].on; }
    void stop(uint32_t slot) override;
    void setGains(uint32_t slot, const float gains[4]) override;
    void pump() override;

private:
    enum : uint32_t { kIdle, kReading, kFilled, kQueued };
    struct Buffer {
        uint32_t state = kIdle;   // atomic
        uint32_t stream = 0, block = 0, seq = 0, gen = 0;  // the request (the slot may restart meanwhile)
        bool ok = false;
        bool cache_ok = false;
        Result cache_result = 0;
        u8* mem = nullptr;
        ndspWaveBuf wave[2] = {};
        ndspAdpcmData ctx[2] = {};
    };
    struct Slot {
        bool on = false;
        bool finite = false, exhausted = false;
        bool starved = false;  // played something, now nothing queued (pump)
        bool submitted = false;
        u64 started_at = 0, last_submit = 0;
        u64 starved_since = 0;
        uint32_t starved_serial = 0;
        float gains[4] = {};
        uint32_t stream = 0, loop_stream = 0, next_block = 0, gen = 0;
        uint32_t next_seq = 0, queue_seq = 0;  // requested / next to queue on ndsp
        Buffer buf[kBuffers];
    };
    static void entry(void* self);
    void run();
    void queueOnDsp(uint32_t slot, Buffer& b);
    void finishStarvation(Slot& slot, uint32_t reason);
    InitError init_error_=InitError::None;
    Result service_error_=0;
    bool ready_ = false;
    uint32_t first_channel_ = kFirstChannel, slot_count_ = kSlots;
    const AmbienceData* data_ = nullptr;
    FILE* file_ = nullptr;
    Thread thread_ = nullptr;
    LightEvent wake_;
    std::atomic<bool> quit_{false};
    Result last_join_ = 0;
    Buffer* job_ = nullptr;       // the worker's request (set while it is idle)
    Slot slots_[kSlots];
    uint32_t pump_cursor_ = 0, reads_ = 0, read_failures_ = 0;
    uint32_t cache_failures_ = 0;
    Result last_cache_error_ = 0;
    uint32_t underruns_ = 0;
    u64 starved_ticks_ = 0;
    PlaybackStats playback_stats_{};
    DepletionEvent depletion_events_[kDepletionEvents]{};
    // written by the worker
    std::atomic<uint32_t> max_read_us_{0}, read_start_ms_{0}, over_100ms_{0}, over_250ms_{0};
    std::atomic<uint32_t> class_count_[StreamReadStats::kClasses] = {}, class_max_us_[StreamReadStats::kClasses] = {};
    std::atomic<uint32_t> class_total_100us_[StreamReadStats::kClasses] = {};
};

}  // namespace ds
