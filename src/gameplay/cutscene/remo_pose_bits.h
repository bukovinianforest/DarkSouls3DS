#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ds::gameplay::remo_pose_bits {

// Private RAM layout only. Each channel preserves complete IEEE-754 bit patterns
// as an unsigned base plus exact integer deltas; it is not a DCA file format.
struct Channel {
    uint32_t base, data_offset, bits;
};
static_assert(sizeof(Channel) == 12, "packed channel layout");

inline uint32_t word(const uint8_t* data) {
    uint32_t value;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

inline uint32_t width(uint32_t range) {
    uint32_t bits = 0;
    while (range) { ++bits; range >>= 1; }
    return bits;
}

// The caller supplies a validated width (0..32), zeroed storage rounded to full
// words, and base <= value <= base + the channel's range. No unaligned accesses.
inline void write(uint8_t* data, const Channel& channel, uint32_t sample, uint32_t value) {
    if (!channel.bits) return;
    const uint32_t delta = value - channel.base;
    const size_t bit = size_t(sample) * channel.bits;
    uint8_t* p = data + channel.data_offset + (bit / 32) * 4;
    const uint32_t shift = uint32_t(bit % 32);
    uint32_t value_word = word(p) | (delta << shift);
    std::memcpy(p, &value_word, sizeof(value_word));
    if (shift && channel.bits > 32 - shift) {
        value_word = word(p + 4) | (delta >> (32 - shift));
        std::memcpy(p + 4, &value_word, sizeof(value_word));
    }
}

inline uint32_t read(const uint8_t* data, const Channel& channel, uint32_t sample) {
    if (!channel.bits) return channel.base;
    const size_t bit = size_t(sample) * channel.bits;
    const uint8_t* p = data + channel.data_offset + (bit / 32) * 4;
    const uint32_t shift = uint32_t(bit % 32);
    uint32_t delta = word(p) >> shift;
    if (shift && channel.bits > 32 - shift) delta |= word(p + 4) << (32 - shift);
    if (channel.bits < 32) delta &= (uint32_t(1) << channel.bits) - 1;
    return channel.base + delta;
}

}  // namespace ds::gameplay::remo_pose_bits
