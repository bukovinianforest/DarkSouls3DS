// One slot of ThreadedBlobReader's queue pass: which of its two job states the worker loads first.
// It has no SDK types, so host tests can run the main thread's steps between the two loads (Pause).
#pragma once

#include <cstdint>

namespace ds {

enum class QueuedStep : uint8_t { Skip, Read, Yield };  // Yield: end the pass, the head job goes first

struct NoQueuedStepPause {
    static void between(uint32_t) {}
};

// `slot` and `head` are job states accessed with __atomic builtins, `busy` their in-flight value.
// The slot's state is loaded first, with acquire. A busy slot of the batch the worker is in keeps
// that batch open (no submit, resume or submitFile until the worker reports the slot), so the
// head is not busy then: Read. A busy slot of a newer batch was released after that batch's head
// (submit before enqueue), so this acquire makes the head's busy state visible: Yield, and the
// next pass, whose signal is pending, reads the head first. Loading the head's state first left a
// window in which the main thread could close the batch and start the next one between the loads.
template <class Pause = NoQueuedStepPause>
inline QueuedStep queuedStep(const uint32_t* slot, const uint32_t* head, uint32_t busy, uint32_t index) {
    const bool queued = __atomic_load_n(slot, __ATOMIC_ACQUIRE) == busy;
    Pause::between(index);
    if (!queued) return QueuedStep::Skip;
    return __atomic_load_n(head, __ATOMIC_ACQUIRE) == busy ? QueuedStep::Yield : QueuedStep::Read;
}

}  // namespace ds
