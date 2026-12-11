// Platform half of the Bell Gargoyle sound bank (gargoyle_sound_bank.h). The console build is
// gargoyle_sound_port_3ds.cpp (SlotReader thread, linearSpaceFree, mallinfo); host tests link
// tests/runtime/gargoyle_sound_port_host.cpp. Same split as breakable_debris_port.h.
#pragma once
#include <cstdint>

namespace ds::runtime {

struct GargoyleSoundPort;
enum class GargoyleSoundRead : uint8_t { Idle, Pending, Ready, Failed };

// Opens `path` and reads its first bytes (at most `capacity`) into `prefix` at once (map load: a
// blocking read), setting *prefix_bytes. Null: the file is missing or the reader did not start.
GargoyleSoundPort* gargoyleSoundPortOpen(const char* path, uint8_t* prefix, uint32_t capacity,
                                         uint32_t* prefix_bytes);
// Waits for a read in flight, then closes the file: `dst` of the last request is no longer written.
void gargoyleSoundPortClose(GargoyleSoundPort* port);
// One background read at a time of `bytes` at `offset` into `dst`, which belongs to the reader until
// the state is Ready or Failed. False: refused (a read in flight, or no reader).
bool gargoyleSoundPortRequest(GargoyleSoundPort* port, uint32_t offset, uint32_t bytes, uint8_t* dst);
GargoyleSoundRead gargoyleSoundPortState(GargoyleSoundPort* port);

// For the bank's log lines: free linear memory and free normal heap (bytes).
struct GargoyleSoundMemory {
    uint32_t linear_free = 0, heap_free = 0;
};
GargoyleSoundMemory gargoyleSoundMemory();

}  // namespace ds::runtime
