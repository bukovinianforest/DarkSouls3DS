// Generational handles shared by the engine's slot-based systems (AnimationSystem, CharacterWorld,
// CameraSystem). A handle is a 32-bit id: (generation << 16) | (slot + 1), 0 = invalid. Destroying
// an object bumps its slot's generation, so every handle issued before is rejected afterwards.
//
// Slot records used with the helpers below need two members: `uint16_t gen` (initialised to 1) and
// `bool live` (initialised to false). Everything else in the record is the owner's business.
// Platform independent, header only, no allocation.
#pragma once

#include <cstdint>

namespace ds {

// Named SlotHandle, not Handle: libctru declares a global `Handle` (kernel object), and code that
// says `using namespace ds;` next to <3ds.h> would see two of them.
template <class Tag>
struct SlotHandle {
    uint32_t id = 0;  // (generation << 16) | (slot + 1); 0 = invalid
    explicit operator bool() const { return id != 0; }
    bool operator==(SlotHandle o) const { return id == o.id; }
    bool operator!=(SlotHandle o) const { return id != o.id; }
};

namespace handle_slots {

constexpr uint32_t kMaxSlots = 65534;  // slot + 1 must fit the low 16 bits, 0 stays invalid

inline uint32_t makeId(uint32_t slot, uint16_t gen) { return (uint32_t(gen) << 16) | (slot + 1); }
inline uint32_t slotOf(uint32_t id) { return (id & 0xFFFFu) - 1u; }  // id must be non-zero
inline uint16_t genOf(uint32_t id) { return uint16_t(id >> 16); }
inline uint16_t nextGen(uint16_t gen) {
    uint16_t n = uint16_t(gen + 1);
    return n ? n : 1;  // generation 0 is never issued
}

template <class H, class Slot>
inline H handleOf(const Slot* slots, uint32_t slot) {
    H h;
    h.id = makeId(slot, slots[slot].gen);
    return h;
}

// The live record a handle names, or null for a zero, out-of-range or stale handle.
template <class Slot, class H>
inline Slot* find(Slot* slots, uint32_t count, H h) {
    if (!slots || !h.id) return nullptr;
    uint32_t slot = slotOf(h.id);
    if (slot >= count) return nullptr;
    Slot& s = slots[slot];
    return (s.live && s.gen == genOf(h.id)) ? &s : nullptr;
}

// Resets a free record to its defaults, keeps its generation and marks it live.
template <class Slot>
inline void acquire(Slot& s) {
    uint16_t gen = s.gen;
    s = Slot();
    s.gen = gen;
    s.live = true;
}

// Resets a record to its defaults (not live) and bumps its generation.
template <class Slot>
inline void release(Slot& s) {
    uint16_t gen = nextGen(s.gen);
    s = Slot();
    s.gen = gen;
}

}  // namespace handle_slots
}  // namespace ds
