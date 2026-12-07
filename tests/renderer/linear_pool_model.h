#pragma once
// HOST model of libctru's linear heap allocator, for admission tests only.
// Same placement rule as libctru MemPool::Allocate (address-ordered free list,
// first block that fits after start alignment, size padded to the alignment)
// and MemPool::Deallocate (adjacent free blocks coalesce). linearMemAlign uses
// at least 16-byte alignment, linearAlloc 128. It is not the console allocator:
// metadata nodes in the normal heap and the real base address are not modelled.
#include <cstdint>
#include <iterator>
#include <map>

namespace ds::test {
class LinearPoolModel {
public:
    explicit LinearPoolModel(uint32_t bytes, uint32_t base = 0x14000000u) : base_(base), bytes_(bytes) {
        free_[base] = bytes;
    }
    // Returns the block address or 0. The live size is the padded size.
    uint32_t allocate(uint32_t size, uint32_t alignment = 16) {
        if (alignment < 16) alignment = 16;
        const uint32_t mask = alignment - 1;
        if (!size || (alignment & mask)) return 0;
        size = (size + mask) & ~mask;
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            const uint32_t start = it->first, length = it->second;
            const uint32_t waste = (alignment - (start & mask)) & mask;
            if (waste > length || length - waste < size) continue;
            const uint32_t address = start + waste, tail = length - waste - size;
            free_.erase(it);
            if (waste) free_[start] = waste;
            if (tail) free_[address + size] = tail;
            live_[address] = size;
            return address;
        }
        ++refusals_;
        return 0;
    }
    bool release(uint32_t address) {
        const auto it = live_.find(address);
        if (it == live_.end()) return false;
        uint32_t start = address, length = it->second;
        live_.erase(it);
        auto next = free_.lower_bound(start);
        if (next != free_.end() && start + length == next->first) { length += next->second; next = free_.erase(next); }
        if (next != free_.begin()) {
            auto prev = std::prev(next);
            if (prev->first + prev->second == start) { start = prev->first; length += prev->second; free_.erase(prev); }
        }
        free_[start] = length;
        return true;
    }
    uint32_t freeBytes() const { uint64_t n = 0; for (const auto& f : free_) n += f.second; return uint32_t(n); }
    // Largest request of this alignment that would succeed now (what the runtime observer reports).
    uint32_t largest(uint32_t alignment = 16) const {
        const uint32_t mask = alignment - 1;
        uint32_t best = 0;
        for (const auto& f : free_) {
            const uint32_t waste = (alignment - (f.first & mask)) & mask;
            if (waste >= f.second) continue;
            const uint32_t usable = (f.second - waste) & ~mask;
            if (usable > best) best = usable;
        }
        return best;
    }
    // Usable bytes at `alignment` of the free block the live block at `address` would join once
    // released, nothing else changing (LinearMemoryLedger::releaseBlocks); 0 for an unknown address.
    uint32_t releaseBlock(uint32_t address, uint32_t alignment = 16) const {
        const auto it = live_.find(address);
        if (it == live_.end()) return 0;
        uint64_t start = address, end = uint64_t(address) + it->second;
        const auto next = free_.find(uint32_t(end));
        if (next != free_.end()) end += next->second;
        const auto after = free_.lower_bound(address);
        if (after != free_.begin()) {
            const auto prev = std::prev(after);
            if (uint64_t(prev->first) + prev->second == start) start = prev->first;
        }
        const uint64_t mask = alignment - 1, aligned = (start + mask) & ~mask;
        return end > aligned ? uint32_t((end - aligned) & ~mask) : 0;
    }
    uint32_t liveBytes() const { uint64_t n = 0; for (const auto& l : live_) n += l.second; return uint32_t(n); }
    uint32_t liveCount() const { return uint32_t(live_.size()); }
    uint32_t refusals() const { return refusals_; }
    uint32_t bytes() const { return bytes_; }
private:
    uint32_t base_, bytes_, refusals_ = 0;
    std::map<uint32_t, uint32_t> free_, live_;
};
}  // namespace ds::test
