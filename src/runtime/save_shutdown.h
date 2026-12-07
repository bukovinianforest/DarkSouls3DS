#pragma once
#include <cstdint>
namespace ds::runtime {
struct SaveShutdownResult { bool joined=false, stored=false; };
// Freeze the final snapshot before stopping its sole producer. No synchronous
// fallback can race the worker or block the app thread in filesystem I/O.
// Poll joins at 100 ms, servicing APT between polls, for at most 30 seconds.
// A timeout remains INCOMPLETE; it never authorizes resource release or success.
// Worker destruction has a final bounded join and kernel-exit ownership guard.
template<class Worker, class Snapshot, class Pump>
SaveShutdownResult finishSave(bool enabled, Worker& worker, const Snapshot& snapshot,
                              uint32_t revision, Pump pump, unsigned polls=300) {
    const bool accepted=!enabled || worker.seal(snapshot,revision);
    for(unsigned i=0;i<polls;++i) {
        if(worker.stop(100000000ULL))return {true,!enabled || (accepted && worker.finalStored())};
        if(!pump())break;
    }
    return {false,!enabled};
}
} // namespace ds::runtime
