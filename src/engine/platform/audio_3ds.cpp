#include "audio_3ds.h"

#include <cstring>
#include <initializer_list>

#include "io_activity.h"
#include "io_trace.h"

namespace ds {

bool Ndsp3dsSampleReader::request(uint32_t slot, uint32_t offset, uint32_t bytes, uint8_t* dst) {
    // No dirty CPU line of the block may be written back over the read.
    GSPGPU_FlushDataCache(dst, bytes);
    if (slot >= SampleCache::kReads || !reader_.request(slot, offset, bytes, dst)) return false;
    target_[slot] = {dst, bytes};
    return true;
}

SampleReader::State Ndsp3dsSampleReader::state(uint32_t slot) {
    switch (reader_.state(slot)) {
        case SlotReader::kPending: return State::Pending;
        case SlotReader::kReady:
            return R_SUCCEEDED(DSP_FlushDataCache(target_[slot].data, target_[slot].bytes)) ? State::Ready : State::Failed;
        case SlotReader::kFailed: return State::Failed;
        default: return State::Idle;
    }
}

bool Ndsp3dsBackend::init() {
    if (ready_) return true;
    if (R_FAILED(ndspInit())) return false;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    for (uint32_t i = 0; i < kVoices; i++) {
        ndspChnReset(int(i));
        ndspChnSetInterp(int(i), NDSP_INTERP_LINEAR);
        ndspChnSetFormat(int(i), NDSP_FORMAT_MONO_ADPCM);
    }
    ready_ = true;
    return true;
}

void Ndsp3dsBackend::shutdown() {
    if (!ready_) return;
    release();
    ndspExit();
    ready_ = false;
}

bool Ndsp3dsBackend::upload(const SoundBankData& bank) {
    const char* const path = stream_path_;
    release();
    if (path && ready_ && !bank.adpcm) {
        for (uint32_t bytes = stream_block_; !adpcm_ && bytes >= stream_block_ / 2; bytes /= 2) {
            adpcm_ = static_cast<u8*>(linearMemAlign(bytes, SampleCache::kAlign));
            bytes_ = bytes;
        }
        if (adpcm_ && sample_reader_.start(path) && cache_.init(&bank, stream_offset_, adpcm_, bytes_, &sample_reader_)) {
            bank_ = &bank;
            return true;
        }
        release();
        return false;
    }
    if (!ready_ || !bank.adpcm || bank.adpcm_size == 0) return false;
    adpcm_ = static_cast<u8*>(linearAlloc(bank.adpcm_size));
    if (!adpcm_) return false;
    memcpy(adpcm_, bank.adpcm, bank.adpcm_size);
    if (R_FAILED(DSP_FlushDataCache(adpcm_, bank.adpcm_size))) {
        linearFree(adpcm_); adpcm_ = nullptr;
        return false;
    }
    bank_ = &bank;
    bytes_ = bank.adpcm_size;
    return true;
}

void Ndsp3dsBackend::streamFrom(const char* path, uint32_t sdat_offset, uint32_t block_bytes) {
    stream_path_ = path;
    stream_offset_ = sdat_offset;
    stream_block_ = block_bytes;
}

bool Ndsp3dsBackend::resident(uint32_t sample) const {
    return !cache_.active() || sample >= bank_->sample_count || cache_.loaded(sample);
}

void Ndsp3dsBackend::want(uint32_t sample) {
    if (cache_.active() && sample < bank_->sample_count) cache_.want(sample);
}

void Ndsp3dsBackend::update() {
    if (!cache_.active()) return;
    for (uint32_t i = 0; i < kVoices; i++)
        if (pinned_[i] && !playing(i)) {
            cache_.unpin(pinned_[i] - 1);
            pinned_[i] = 0;
        }
    for (Draining& d : draining_)
        if (d.on && ndspGetFrameCount() - d.frame >= kDrainFrames) {
            cache_.unpin(d.sample);
            d.on = false;
        }
    cache_.update();
}

// The voice's buffer was cleared while the DSP may still read it: its sample stays a little longer. There are two rows a
// voice; should they all be taken, the oldest one's frames have passed.
void Ndsp3dsBackend::unpinLater(uint32_t voice) {
    if (!pinned_[voice]) return;
    Draining* row = &draining_[0];
    for (Draining& d : draining_) {
        if (!d.on) {
            row = &d;
            break;
        }
        if (int32_t(d.frame - row->frame) < 0) row = &d;
    }
    if (row->on) cache_.unpin(row->sample);
    *row = {pinned_[voice] - 1, ndspGetFrameCount(), true};
    pinned_[voice] = 0;
}

void Ndsp3dsBackend::release() {
    stream_path_ = nullptr;
    sample_reader_.stop();  // no read may write into a freed block
    if (ready_) {
        for (uint32_t i = 0; i < kVoices; i++) clearVoice(i);
        // libctru reports a channel idle as soon as ndspChnWaveBufClear returns, but the DSP keeps
        // decoding the cleared buffer until it applies the clear in a later sound frame. Free nothing
        // a channel may still read before kDrainFrames frames have passed (one bound for all).
        if (busy_ || overlay_draining_) {
            const u32 f0 = ndspGetFrameCount();
            const u64 t0 = svcGetSystemTick();
            const u64 limit = kReleaseWaitNs * SYSCLOCK_ARM11 / 1000000000ULL;
            bool drained = false;
            while (!(drained = ndspGetFrameCount() - f0 >= kDrainFrames) && svcGetSystemTick() - t0 < limit)
                svcSleepThread(500000);  // 0.5 ms
            if (!drained) {
                release_timeouts_++;
                fprintf(stderr, "audio: DSP ran %u of %u sound frames in %u ms after the clears; freeing anyway\n",
                        unsigned(ndspGetFrameCount() - f0), unsigned(kDrainFrames),
                        unsigned(kReleaseWaitNs / 1000000));
            }
        }
    }
    busy_ = overlay_voices_ = overlay_draining_ = 0;
    cache_.reset();
    for (uint32_t& p : pinned_) p = 0;
    for (Draining& d : draining_) d.on = false;
    if (adpcm_) linearFree(adpcm_);
    adpcm_ = nullptr;
    bank_ = nullptr;
    bytes_ = 0;
    if (overlay_) linearFree(overlay_);
    overlay_ = nullptr;
    overlay_bytes_ = 0;
    overlay_bank_ = nullptr;
}

bool Ndsp3dsBackend::overlayReserve(uint32_t bytes) {
    if (!ready_ || overlay_ || bytes == 0) return false;
    overlay_ = static_cast<u8*>(linearAlloc(bytes));
    if (!overlay_) return false;
    overlay_bytes_ = bytes;
    return true;
}

bool Ndsp3dsBackend::overlayCommit(const SoundBankData& meta) {
    if (!ready_ || !overlay_ || overlay_bank_ || !meta.samples) return false;
    for (uint32_t i = 0; i < meta.sample_count; i++) {  // ranges inside the block, first frames as recorded
        const dsf::SoundSample& s = meta.samples[i];
        if (s.offset % 8 || uint64_t(s.offset) + s.bytes > overlay_bytes_ || s.bytes == 0 || s.ps != overlay_[s.offset])
            return false;
    }
    if (R_FAILED(DSP_FlushDataCache(overlay_, overlay_bytes_))) return false;
    overlay_bank_ = &meta;
    return true;
}

bool Ndsp3dsBackend::overlayRelease() {
    if (!overlay_) {
        overlay_bank_ = nullptr;
        return true;
    }
    if (ready_) {
        for (uint32_t i = 0; i < kVoices; i++)
            if ((overlay_voices_ & (1u << i)) && playing(i)) return false;  // still queued or playing
        if (overlay_draining_) {
            if (ndspGetFrameCount() - overlay_clear_frame_ < kDrainFrames) return false;
            overlay_draining_ = 0;
        }
    }
    // Every overlay buffer has finished or its clear has been applied by the DSP.
    busy_ &= ~overlay_voices_;
    overlay_voices_ = 0;
    linearFree(overlay_);
    overlay_ = nullptr;
    overlay_bytes_ = 0;
    overlay_bank_ = nullptr;
    return true;
}

void Ndsp3dsBackend::clearVoice(uint32_t voice) {
    const u32 bit = 1u << voice;
    const u8 st = wave_[voice].status;
    const bool reading = st == NDSP_WBUF_QUEUED || st == NDSP_WBUF_PLAYING;
    ndspChnWaveBufClear(int(voice));
    // libctru marks the cleared buffers DONE although the DSP may still decode them (above); FREE
    // keeps a stopped voice from looking finished-and-read-out to playing() and to the next clear.
    wave_[voice].status = NDSP_WBUF_FREE;
    if (st == NDSP_WBUF_DONE) busy_ &= ~bit;  // the DSP has finished it
    if (reading) unpinLater(voice);
    else if (pinned_[voice]) {
        cache_.unpin(pinned_[voice] - 1);
        pinned_[voice] = 0;
    }
    if (overlay_voices_ & bit) {
        overlay_voices_ &= ~bit;
        if (reading) {
            overlay_draining_ |= bit;
            overlay_clear_frame_ = ndspGetFrameCount();
        }
    }
}

bool Ndsp3dsBackend::start(uint32_t voice, uint32_t sample, float left, float right) {
    return startVoice(voice,sample,left,right,false);
}
bool Ndsp3dsBackend::startLoop(uint32_t voice,uint32_t sample,float left,float right) {
    return startVoice(voice,sample,left,right,true);
}
bool Ndsp3dsBackend::startVoice(uint32_t voice,uint32_t sample,float left,float right,bool loop) {
    if (!ready_ || voice >= kVoices) return false;
    const uint32_t base_count = bank_ ? bank_->sample_count : 0;
    const dsf::SoundSample* sp = nullptr;
    u8* block = nullptr;
    bool from_overlay = false;
    if (sample < base_count) {
        if (!adpcm_) return false;
        sp = &bank_->samples[sample];
        block = adpcm_;
        if (cache_.active()) {
            const uint8_t* data = cache_.use(sample);
            if (!data) return false;
            block = const_cast<u8*>(data) - sp->offset;
        }
    } else {  // sample indices from the base bank's count on are the overlay's
        if (!overlay_bank_ || sample - base_count >= overlay_bank_->sample_count) return false;
        sp = &overlay_bank_->samples[sample - base_count];
        block = overlay_;
        from_overlay = true;
    }
    const dsf::SoundSample& s = *sp;
    const int ch = int(voice);
    clearVoice(voice);
    if (cache_.active() && !from_overlay) {
        cache_.pin(sample);
        pinned_[voice] = sample + 1;
    }
    ndspChnSetRate(ch, float(s.rate));
    u16 coefs[16];
    memcpy(coefs, s.coefs, sizeof(coefs));
    ndspChnSetAdpcmCoefs(ch, coefs);
    state_[voice].index = s.ps;
    state_[voice].history0 = s.hist1;
    state_[voice].history1 = s.hist2;
    ndspWaveBuf& w = wave_[voice];
    memset(&w, 0, sizeof(w));
    w.data_adpcm = block + s.offset;
    w.nsamples = s.samples;
    w.adpcm_data = &state_[voice];
    w.looping = loop;
    setGains(voice, left, right);
    ndspChnWaveBufAdd(ch, &w);
    busy_ |= 1u << voice;
    if (from_overlay) overlay_voices_ |= 1u << voice;
    return true;
}

void Ndsp3dsBackend::setGains(uint32_t voice, float left, float right) {
    if (!ready_ || voice >= kVoices) return;
    float mix[12] = {};
    mix[0] = left;   // front left
    mix[1] = right;  // front right
    ndspChnSetMix(int(voice), mix);
}

void Ndsp3dsBackend::stop(uint32_t voice) {
    if (!ready_ || voice >= kVoices) return;
    clearVoice(voice);
}

bool Ndsp3dsBackend::playing(uint32_t voice) const {
    if (!ready_ || voice >= kVoices) return false;
    const u8 st = wave_[voice].status;
    return st == NDSP_WBUF_QUEUED || st == NDSP_WBUF_PLAYING;
}

bool Ndsp3dsStreamer::init(const AmbienceData* data, uint32_t first_channel, uint32_t slots) {
    shutdown();
    init_error_=InitError::None;service_error_=0;
    if (ready_) {init_error_=InitError::Busy;return false;} // preserve ownership
    if (!data || !data->info || slots == 0 || slots > kSlots ||
        first_channel < Ndsp3dsBackend::kVoices || first_channel > 24 - 2 * slots) {
        init_error_=InitError::Contract;return false;
    }
    service_error_=ndspInit();
    if(R_FAILED(service_error_)){init_error_=InitError::Dsp;return false;}
    first_channel_ = first_channel;
    slot_count_ = slots;
    pump_cursor_ = reads_ = read_failures_ = 0;
    cache_failures_ = 0; last_cache_error_ = 0;
    data_ = data;
    ready_ = true;  // from here shutdown() undoes everything
    file_ = fopen(data->path, "rb");
    const uint32_t block_bytes = data->info->block_frames * 8 * 2;  // up to two channels
    bool ok = file_ != nullptr;
    if(!ok)init_error_=InitError::File;
    for (uint32_t i = 0; i < slot_count_; ++i)
        for (Buffer& b : slots_[i].buf) {
            b = Buffer();
            b.mem = ok ? static_cast<u8*>(linearAlloc(block_bytes)) : nullptr;
            if(ok && !b.mem)init_error_=InitError::Allocation;
            ok = ok && b.mem;
        }
    if (ok) {
        LightEvent_Init(&wake_, RESET_ONESHOT);
        quit_ = false;
        last_join_ = 0;
        playback_stats_ = {};
        for(auto& event:depletion_events_)event={};
        underruns_ = 0;
        starved_ticks_ = 0;
        for (std::atomic<uint32_t>* c : {&max_read_us_, &read_start_ms_, &over_100ms_, &over_250ms_}) c->store(0);
        for (int k = 0; k < StreamReadStats::kClasses; k++) {
            class_count_[k].store(0);
            class_max_us_[k].store(0);
            class_total_100us_[k].store(0);
        }
        s32 prio = 0x30;
        svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
        thread_ = threadCreate(entry, this, 16 * 1024, prio + 1, -2, false);
        ok = thread_ != nullptr;
        if(!ok)init_error_=InitError::Worker;
    }
    if (!ok) shutdown();
    return ok;
}

void Ndsp3dsStreamer::shutdown() {
    if (!ready_) return;
    if (!stopWorker(U64_MAX)) return; // never free resources after an unverified join
    job_ = nullptr;
    for (uint32_t i = 0; i < slot_count_; i++) {
        stop(i);
        for (Buffer& b : slots_[i].buf) {
            if (b.mem) linearFree(b.mem);
            b.mem = nullptr;
        }
    }
    if (file_) fclose(file_);
    file_ = nullptr;
    data_ = nullptr;
    ready_ = false;
    ndspExit();
}

bool Ndsp3dsStreamer::stopWorker(uint64_t timeout_ns) {
    if (!thread_) return last_join_ == 0;
    quit_.store(true, std::memory_order_release);
    LightEvent_Signal(&wake_);
    last_join_ = threadJoin(thread_, timeout_ns);
    if (last_join_ != 0) return false; // libctru timeout is positive, not R_FAILED
    threadFree(thread_); thread_ = nullptr;
    return true;
}

void Ndsp3dsStreamer::entry(void* self) { static_cast<Ndsp3dsStreamer*>(self)->run(); }

void Ndsp3dsStreamer::run() {
    while (true) {
        LightEvent_Wait(&wake_);
        if (quit_.load(std::memory_order_acquire)) break;
        Buffer* b = __atomic_load_n(&job_, __ATOMIC_ACQUIRE);
        if (!b || __atomic_load_n(&b->state, __ATOMIC_ACQUIRE) != kReading) continue;
        const dsf::AmbientStream& st = data_->streams[b->stream];
        const uint32_t bf = data_->info->block_frames;
        const uint32_t frames = (st.samples + 13) / 14, f0 = b->block * bf;
        const uint32_t nf = frames - f0 < bf ? frames - f0 : bf;
        const uint32_t bytes = nf * 8 * st.channels;
        const u64 t0 = svcGetSystemTick();
        read_start_ms_.store(uint32_t(t0 / (SYSCLOCK_ARM11 / 1000)) | 1u, std::memory_order_relaxed);  // 0: none
        const IoActivity::Mark mark = IoActivity::mark();
        const IoUser user = first_channel_ == 22 ? kIoMusic : first_channel_ == 20 ? kIoVoice : kIoAmbience;
        auto micros=[] { return uint64_t(double(svcGetSystemTick()) * (1e6/double(SYSCLOCK_ARM11))); };
        IoActivity::begin(user);
        const uint64_t seek_start=micros();
        const bool sought=fseek(file_,long(st.offset + f0 * 8 * st.channels),SEEK_SET) == 0;
        const uint64_t read_start=micros();
        IoTrace::record(user,kIoSeek,seek_start,read_start,0,0,sought,IoActivity::overlap(mark));
        const size_t got=sought ? fread(b->mem,1,bytes,file_) : 0;
        const uint64_t read_end=micros();
        if(sought)IoTrace::record(user,kIoRead,read_start,read_end,bytes,uint32_t(got),got==bytes,IoActivity::overlap(mark));
        b->ok=sought && got==bytes;
        IoActivity::end(user);
        const uint32_t others = IoActivity::overlap(mark);
        // here, not on the main thread: the flush goes through the DSP service and can block for
        // milliseconds (run 32: main-thread flushes brought back 15 ms spikes)
        b->cache_ok = false; b->cache_result = 0;
        if (b->ok) {
            const uint64_t cache_start=micros();
            b->cache_result = DSP_FlushDataCache(b->mem, bytes);
            b->cache_ok = !R_FAILED(b->cache_result);
            IoTrace::record(user,kIoCache,cache_start,micros(),bytes,b->cache_ok?bytes:0,b->cache_ok);
        }
        const uint32_t us = uint32_t((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000000));
        read_start_ms_.store(0, std::memory_order_relaxed);
        const int k = others & (1u << kIoWriter)     ? StreamReadStats::kWithWriter
                      : others & (1u << kIoGeometry) ? StreamReadStats::kWithGeometry
                                                     : StreamReadStats::kAlone;
        const std::memory_order r = std::memory_order_relaxed;  // one writer: load + store
        class_count_[k].store(class_count_[k].load(r) + 1, r);
        class_total_100us_[k].store(class_total_100us_[k].load(r) + (us + 50) / 100, r);
        if (us > class_max_us_[k].load(r)) class_max_us_[k].store(us, r);
        if (us > max_read_us_.load(r)) max_read_us_.store(us, r);
        if (us >= 100000) over_100ms_.store(over_100ms_.load(r) + 1, r);
        if (us >= 250000) over_250ms_.store(over_250ms_.load(r) + 1, r);
        __atomic_store_n(&job_, static_cast<Buffer*>(nullptr), __ATOMIC_RELAXED);
        __atomic_store_n(&b->state, uint32_t(kFilled), __ATOMIC_RELEASE);
    }
}

StreamReadStats Ndsp3dsStreamer::readStats() const {
    StreamReadStats r;
    const std::memory_order o = std::memory_order_relaxed;
    for (int k = 0; k < StreamReadStats::kClasses; k++) {
        r.count[k] = class_count_[k].load(o);
        r.max_ms[k] = float(class_max_us_[k].load(o)) / 1000.0f;
        r.total_ms[k] = float(class_total_100us_[k].load(o)) / 10.0f;
    }
    r.over_100ms = over_100ms_.load(o);
    r.over_250ms = over_250ms_.load(o);
    return r;
}

float Ndsp3dsStreamer::starvedMs() const {
    u64 ticks = starved_ticks_;
    const u64 now = svcGetSystemTick();
    for (const Slot& s : slots_)
        if (s.starved) ticks += now - s.starved_since;
    return float(double(ticks) / double(SYSCLOCK_ARM11 / 1000));
}

void Ndsp3dsStreamer::finishStarvation(Slot& slot,uint32_t reason) {
    if(!slot.starved)return;
    const u64 now=svcGetSystemTick();starved_ticks_+=now-slot.starved_since;
    if(slot.starved_serial) {
        auto& e=depletion_events_[(slot.starved_serial-1)%kDepletionEvents];
        if(e.serial==slot.starved_serial) {
            e.end_ms=uint32_t(double(now)*1000.0/double(SYSCLOCK_ARM11));e.end_reason=reason;
        }
    }
    slot.starved=false;
}

float Ndsp3dsStreamer::readAgeMs() const {
    const uint32_t start = read_start_ms_.load(std::memory_order_relaxed);
    if (!start) return 0.0f;
    const uint32_t now = uint32_t(svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000));
    return now > start ? float(now - start) : 0.0f;
}

void Ndsp3dsStreamer::queueOnDsp(uint32_t slot, Buffer& b) {
    Slot& s=slots_[slot];const u64 now=svcGetSystemTick();
    const float ms=float(double(now-(s.submitted?s.last_submit:s.started_at))*1000.0/double(SYSCLOCK_ARM11));
    float& maximum=s.submitted?playback_stats_.refill_gap_max_ms:playback_stats_.startup_max_ms;
    if(ms>maximum)maximum=ms;
    s.submitted=true;s.last_submit=now;++playback_stats_.submitted;
    const dsf::AmbientStream& st = data_->streams[b.stream];
    const uint32_t bf = data_->info->block_frames;
    const uint32_t frames = (st.samples + 13) / 14, f0 = b.block * bf;
    const uint32_t nf = frames - f0 < bf ? frames - f0 : bf;
    const uint32_t s0 = f0 * 14, ns = st.samples - s0 < nf * 14 ? st.samples - s0 : nf * 14;
    for (uint32_t c = 0; c < st.channels; c++) {
        const dsf::AmbientContext& cx = data_->contexts[st.first_context + b.block * st.channels + c];
        b.ctx[c].index = cx.ps;
        b.ctx[c].history0 = cx.hist1;
        b.ctx[c].history1 = cx.hist2;
        ndspWaveBuf& w = b.wave[c];
        memset(&w, 0, sizeof(w));
        w.data_adpcm = b.mem + c * nf * 8;
        w.nsamples = ns;
        w.adpcm_data = &b.ctx[c];
        ndspChnWaveBufAdd(int(first_channel_ + slot * 2 + c), &w);
    }
    b.state = kQueued;
}

bool Ndsp3dsStreamer::start(uint32_t slot, uint32_t stream, uint32_t first_block) {
    if (!ready_ || slot >= slot_count_ || stream >= data_->stream_count) return false;
    stop(slot);
    Slot& s = slots_[slot];
    const dsf::AmbientStream& st = data_->streams[stream];
    for (uint32_t c = 0; c < st.channels; c++) {
        const int ch = int(first_channel_ + slot * 2 + c);
        ndspChnReset(ch);
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        ndspChnSetFormat(ch, NDSP_FORMAT_MONO_ADPCM);
        ndspChnSetRate(ch, float(st.rate));
        u16 coefs[16];
        memcpy(coefs, st.coefs[c], sizeof(coefs));
        ndspChnSetAdpcmCoefs(ch, coefs);
        float mix[12] = {};
        ndspChnSetMix(ch, mix);  // silent until setGains
    }
    finishStarvation(s,2);
    s.stream = s.loop_stream = stream;
    s.next_block = first_block < st.block_count ? first_block : 0;
    s.next_seq = s.queue_seq = 0;
    s.finite = s.exhausted = false;
    s.submitted=false;s.started_at=svcGetSystemTick();s.last_submit=0;
    s.on = true;
    return true;  // the blocks are read by the worker and queued by pump()
}

bool Ndsp3dsStreamer::startIntroLoop(uint32_t slot, uint32_t intro, uint32_t loop) {
    if (!ready_ || slot >= slot_count_ || intro >= data_->stream_count || loop >= data_->stream_count) return false;
    const auto& a = data_->streams[intro];
    const auto& b = data_->streams[loop];
    if (a.rate != b.rate || a.channels != b.channels || b.loop_start != 0 ||
        memcmp(a.coefs, b.coefs, sizeof(a.coefs)) != 0) return false;
    if (!start(slot, intro, 0)) return false;
    slots_[slot].loop_stream = loop;
    return true;
}

bool Ndsp3dsStreamer::startOneShot(uint32_t slot, uint32_t stream) {
    if (!start(slot, stream, 0)) return false;
    slots_[slot].finite = true;
    return true;
}

void Ndsp3dsStreamer::stop(uint32_t slot) {
    if (!ready_ || slot >= slot_count_) return;
    Slot& s = slots_[slot];
    for (uint32_t c = 0; c < 2; c++) ndspChnWaveBufClear(int(first_channel_ + slot * 2 + c));
    s.gen++;  // a read still in flight for this slot is dropped when it completes
    for (Buffer& b : s.buf) {
        if (__atomic_load_n(&b.state, __ATOMIC_ACQUIRE) == kReading) continue;
        b.state = kIdle;
        b.wave[0].status = b.wave[1].status = NDSP_WBUF_FREE;  // the clear leaves them as they were
    }
    finishStarvation(s,2);
    s.on = false;
}

bool Ndsp3dsStreamer::slotInfo(uint32_t slot, uint32_t* stream, uint32_t* sample_pos, bool* playing, uint32_t* queued,
                               float gains[4]) const {
    if (!ready_ || slot >= slot_count_ || !slots_[slot].on) return false;
    const Slot& s = slots_[slot];
    const int ch = int(first_channel_ + slot * 2);
    *stream = s.stream;
    *sample_pos = ndspChnGetSamplePos(ch);
    *playing = ndspChnIsPlaying(ch);
    *queued = 0;
    for (const Buffer& b : s.buf) *queued += __atomic_load_n(&b.state, __ATOMIC_ACQUIRE) == kQueued ? 1 : 0;
    memcpy(gains, s.gains, sizeof(s.gains));
    return true;
}

void Ndsp3dsStreamer::setGains(uint32_t slot, const float gains[4]) {
    if (!ready_ || slot >= slot_count_) return;
    memcpy(slots_[slot].gains, gains, sizeof(slots_[slot].gains));
    for (uint32_t c = 0; c < 2; c++) {
        float mix[12] = {};
        mix[0] = gains[c * 2];
        mix[1] = gains[c * 2 + 1];
        ndspChnSetMix(int(first_channel_ + slot * 2 + c), mix);
    }
}

void Ndsp3dsStreamer::pump() {
    if (!ready_ || data_->stream_count == 0) return;
    // 1. buffers the DSP played out become idle; reads of stopped streams are dropped; filled buffers
    //    are queued on ndsp in the order their blocks were requested
    for (uint32_t i = 0; i < slot_count_; i++) {
        Slot& s = slots_[i];
        const uint32_t channels = data_->streams[s.stream].channels;
        for (Buffer& b : s.buf) {
            const uint32_t st = __atomic_load_n(&b.state, __ATOMIC_ACQUIRE);
            if (st == kQueued) {
                bool idle = true;  // every channel done with it (stereo halves can lag a little)
                for (uint32_t c = 0; c < channels; c++)
                    idle = idle && (b.wave[c].status == NDSP_WBUF_FREE || b.wave[c].status == NDSP_WBUF_DONE);
                if (idle) b.state = kIdle;
            } else if (st == kFilled && (!s.on || b.gen != s.gen)) {
                b.state = kIdle;
            }
        }
        for (bool queued = true; s.on && queued;) {
            queued = false;
            for (Buffer& b : s.buf)
                if (__atomic_load_n(&b.state, __ATOMIC_ACQUIRE) == kFilled && b.gen == s.gen && b.seq == s.queue_seq) {
                    if (b.ok && b.cache_ok) queueOnDsp(i, b);
                    else {
                        b.state = kIdle;
                        if (!b.ok) read_failures_++;
                        else { ++cache_failures_; last_cache_error_ = b.cache_result; }
                    }
                    s.queue_seq++;
                    queued = true;
                }
        }
        // underrun: the slot played blocks and none is left on the DSP (the next one is not read yet)
        bool on_dsp = false;
        for (const Buffer& b : s.buf) on_dsp = on_dsp || __atomic_load_n(&b.state, __ATOMIC_ACQUIRE) == kQueued;
        // EOF is not an underrun. Do not finish when the last read was merely requested:
        // it can still be Reading/Filled/Queued, including after an interrupted generation.
        if (s.on && s.finite && s.exhausted) {
            bool pending = false;
            for (const Buffer& b : s.buf)
                pending = pending || (b.gen == s.gen && __atomic_load_n(&b.state, __ATOMIC_ACQUIRE) != kIdle);
            if (!pending) { finishStarvation(s, 1); s.on = false; }
        }
        const bool starved = s.on && s.submitted && !on_dsp;
        if (starved && !s.starved) {
            underruns_++;
            const bool playing=ndspChnIsPlaying(int(first_channel_+i*2));
            if(playing)++playback_stats_.depleted_still_playing;
            else ++playback_stats_.depleted_not_playing;
            s.starved_since = svcGetSystemTick();
            s.starved_serial=underruns_;
            auto& event=depletion_events_[(underruns_-1)%kDepletionEvents];
            event={underruns_,i,s.stream,uint32_t(double(s.starved_since)*1000.0/double(SYSCLOCK_ARM11)),0,
                   uint32_t(playing),ndspChnGetSamplePos(int(first_channel_+i*2)),0};
        } else if (!starved && s.starved) {
            finishStarvation(s,1);
        }
        s.starved = starved;
    }
    // 2. one new request for the worker: the next block of the slot after the last one served
    if (__atomic_load_n(&job_, __ATOMIC_ACQUIRE) != nullptr) return;
    for (uint32_t k = 0; k < slot_count_; k++) {
        const uint32_t i = (pump_cursor_ + k) % slot_count_;
        Slot& s = slots_[i];
        if (!s.on || s.exhausted) continue;
        for (Buffer& b : s.buf) {
            if (__atomic_load_n(&b.state, __ATOMIC_ACQUIRE) != kIdle) continue;
            const dsf::AmbientStream& st = data_->streams[s.stream];
            b.stream = s.stream;
            b.block = s.next_block;
            b.seq = s.next_seq++;
            b.gen = s.gen;
            if (++s.next_block >= st.block_count) {
                if (s.finite) s.exhausted = true;
                else {
                    s.stream = s.loop_stream;
                    s.next_block = data_->streams[s.stream].loop_start / (data_->info->block_frames * 14);
                }
            }
            reads_++;
            __atomic_store_n(&b.state, uint32_t(kReading), __ATOMIC_RELEASE);
            __atomic_store_n(&job_, &b, __ATOMIC_RELEASE);
            LightEvent_Signal(&wake_);
            pump_cursor_ = i + 1;
            return;
        }
    }
}

}  // namespace ds
