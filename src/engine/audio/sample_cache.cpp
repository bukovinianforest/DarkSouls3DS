#include "sample_cache.h"

namespace ds {
namespace {
uint32_t aligned(uint32_t v) { return (v + SampleCache::kAlign - 1) & ~(SampleCache::kAlign - 1); }
}  // namespace

bool SampleCache::init(const SoundBankData* bank, uint32_t sdat_offset, uint8_t* block, uint32_t bytes,
                       SampleReader* reader) {
    reset();
    if (!bank || !bank->samples || bank->sample_count > kSamples || !block || !reader) return false;
    bank_ = bank;
    reader_ = reader;
    block_ = block;
    size_ = bytes & ~(kAlign - 1);
    sdat_offset_ = sdat_offset;
    return true;
}

void SampleCache::reset() {
    bank_ = nullptr;
    reader_ = nullptr;
    block_ = nullptr;
    size_ = sdat_offset_ = clock_ = count_ = keep_next_ = queue_count_ = 0;
    for (auto& word : held_) word = 0;
    stats_ = {};
}

uint32_t SampleCache::find(uint32_t sample) const {
    if (!bank_ || sample >= bank_->sample_count || !(held_[sample / 32] >> (sample % 32) & 1)) return kEntries;
    for (uint32_t i = 0; i < count_; i++)
        if (entries_[i].sample == sample) return i;
    return kEntries;
}

bool SampleCache::loaded(uint32_t sample) const {
    const uint32_t i = find(sample);
    return i < kEntries && entries_[i].slot == kNone;
}

const uint8_t* SampleCache::use(uint32_t sample) {
    const uint32_t i = find(sample);
    if (i == kEntries || entries_[i].slot != kNone) return nullptr;
    entries_[i].used = ++clock_;
    return block_ + entries_[i].offset;
}

void SampleCache::want(uint32_t sample) {
    if (!bank_ || sample >= bank_->sample_count || find(sample) < kEntries) return;
    for (uint32_t i = 0; i < queue_count_; i++)
        if (queue_[i] == sample) return;
    if (queue_count_ == kQueue) {
        stats_.refused++;
        return;
    }
    queue_[queue_count_++] = uint16_t(sample);
}

void SampleCache::pin(uint32_t sample) {
    const uint32_t i = find(sample);
    if (i < kEntries && entries_[i].pins < 0xFF) entries_[i].pins++;
}

void SampleCache::unpin(uint32_t sample) {
    const uint32_t i = find(sample);
    if (i < kEntries && entries_[i].pins) entries_[i].pins--;
}

void SampleCache::erase(uint32_t at) {
    held_[entries_[at].sample / 32] &= ~(1u << (entries_[at].sample % 32));
    stats_.bytes -= entries_[at].bytes;
    for (uint32_t i = at + 1; i < count_; i++) entries_[i - 1] = entries_[i];
    count_--;
}

// Room for `bytes`: a gap, else the run of neighbours whose latest use is the oldest. They go. `at`: the
// place of the new entry among the others.
bool SampleCache::place(uint32_t bytes, bool evict, uint32_t* offset, uint32_t* at) {
    uint32_t best = 0, best_from = 0, best_to = 0, best_used = ~0u;
    bool found = false;
    for (uint32_t from = 0; from <= count_; from++) {
        const uint32_t start = from ? entries_[from - 1].offset + entries_[from - 1].bytes : 0;
        if (start + bytes > size_) break;
        uint32_t to = from, used = 0;
        bool free = true;
        for (; to < count_ && entries_[to].offset < start + bytes; to++) {
            const Entry& e = entries_[to];
            if (!evict || e.pins || e.slot != kNone) {
                free = false;
                break;
            }
            if (e.used > used) used = e.used;
        }
        if (!free || (found && used >= best_used) || (to == from && count_ == kEntries)) continue;
        found = true;
        best = start;
        best_from = from;
        best_to = to;
        best_used = used;
        if (to == from) break;  // a gap
    }
    if (!found) return false;
    for (uint32_t i = best_from; i < best_to; i++) {
        erase(best_from);
        stats_.evicted++;
    }
    *offset = best;
    *at = best_from;
    return true;
}

bool SampleCache::startRead(uint32_t sample, bool evict) {
    uint32_t slot = 0;
    for (uint32_t used = 1; used && slot < kReads; slot += used) {
        used = 0;
        for (uint32_t i = 0; i < count_; i++) used |= entries_[i].slot == slot;
    }
    if (slot >= kReads) return false;
    const dsf::SoundSample& s = bank_->samples[sample];
    uint32_t offset = 0, at = 0;
    if (!place(aligned(s.bytes), evict, &offset, &at)) {
        if (evict) stats_.refused++;
        return evict;  // a wish that finds no room is dropped, reading ahead stops
    }
    if (!reader_->request(slot, sdat_offset_ + s.offset, s.bytes, block_ + offset)) return false;
    for (uint32_t i = count_; i > at; i--) entries_[i] = entries_[i - 1];
    count_++;
    Entry& e = entries_[at];
    e = {};
    e.offset = offset;
    e.bytes = aligned(s.bytes);
    e.used = ++clock_;
    e.sample = uint16_t(sample);
    e.slot = uint8_t(slot);
    held_[sample / 32] |= 1u << (sample % 32);
    stats_.bytes += e.bytes;
    stats_.reads++;
    return true;
}

void SampleCache::update() {
    if (!bank_) return;
    for (uint32_t i = 0; i < count_;) {
        Entry& e = entries_[i];
        const SampleReader::State state = e.slot == kNone ? SampleReader::State::Idle : reader_->state(e.slot);
        const bool bad = state == SampleReader::State::Failed ||
                         (state == SampleReader::State::Ready && block_[e.offset] != bank_->samples[e.sample].ps);
        if (bad) {
            stats_.failed++;
            erase(i);
            continue;
        }
        if (state == SampleReader::State::Ready) e.slot = kNone;
        i++;
    }
    uint32_t done = 0;
    while (done < queue_count_ && startRead(queue_[done], true)) done++;
    for (uint32_t i = done; i < queue_count_; i++) queue_[i - done] = queue_[i];
    queue_count_ -= done;
    while (!queue_count_ && keep_next_ < bank_->sample_count) {
        if (!(bank_->samples[keep_next_].flags & dsf::kSoundSampleKeep) || find(keep_next_) < kEntries) {
            keep_next_++;
            continue;
        }
        if (!startRead(keep_next_, false)) break;
        keep_next_++;
    }
}

}  // namespace ds
