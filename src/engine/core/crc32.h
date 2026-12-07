// CRC-32 (zlib/PNG polynomial 0xEDB88320, reflected, init and final XOR 0xFFFFFFFF), the checksum of
// every converter-written container (scene, character, collision, lighting, cutscene, save files).
// The table is built at compile time, so the function is thread safe (the 3DS blob reader thread
// calls it) and needs no initialisation. Chainable: crc32(b, nb, crc32(a, na)) == crc32(a + b).
// Platform independent, header only.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ds {

namespace detail {

struct Crc32Table {
    uint32_t v[256];
};

constexpr Crc32Table makeCrc32Table() {
    Crc32Table t{};
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        t.v[i] = c;
    }
    return t;
}

inline constexpr Crc32Table kCrc32Table = makeCrc32Table();

}  // namespace detail

inline uint32_t crc32(const void* data, size_t size, uint32_t crc = 0) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    crc = ~crc;
    for (size_t i = 0; i < size; i++) crc = detail::kCrc32Table.v[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

}  // namespace ds
