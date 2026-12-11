// The Bell Gargoyles' sound bank (maps/m10_01_00_00/gargoyle_sounds.dsb), resident only near the
// Parish roof: an AudioSystem overlay whose SDAT is read straight into the backend's overlay block.
//
//   open(): at Burg load, the metadata prefix (SINF..SSMP) into a fixed member buffer.
//   update(player): Asleep -> Claiming -> Reading -> Attached -> Releasing -> Asleep.
//     Asleep:    wakes within kSoundWake of region 1012990's centre (bell_gargoyle_source_tables.h).
//     Claiming:  claimBytes() = SDAT bytes from the first frame. Once the caller reports the claim
//                applied to the geometry budget (setClaimApplied), overlayReserve is tried each frame
//                (a failure is logged once per wake).
//     Reading:   one background read of SDAT into overlayData().
//     Attached:  overlayCommit + AudioSystem::attachOverlay.
//     Releasing: beyond kSoundSleep (or after a failure): the read in flight finishes, then
//                detachOverlay() is retried each frame until the backend freed the block; only then
//                the claim drops to 0.
//   A failed read or commit disables the bank for the session (logged).
//   Fixed term (Task 10 size gate, ruling R3): the severed-tail model c5352 joins this roof claim. The
//   caller sets it each frame with setFixedClaim (its resident bytes while it wants or holds the model,
//   else 0); claimBytes() adds it whatever the bank's own state, also without audio.
// One log line per transition, with the bank's KiB, linear free and heap free.
#pragma once
#include <cstdint>

#include "engine/audio/audio_system.h"
#include "engine/math3d.h"
#include "gargoyle_sound_port.h"

namespace ds::runtime {

class GargoyleSoundBank {
public:
    enum class State : uint8_t { Disabled, Asleep, Claiming, Reading, Attached, Releasing };
    // The metadata prefix (Task 3 bank: 2532 B); a larger prefix fails closed (disabled, logged).
    static constexpr uint32_t kMetaCapacity = 4 * 1024;
    static constexpr uint32_t kMaxSdatBytes = 1u << 20;   // larger banks are refused (stay disabled)

    GargoyleSoundBank() = default;
    ~GargoyleSoundBank() { close(); }
    GargoyleSoundBank(const GargoyleSoundBank&) = delete;
    GargoyleSoundBank& operator=(const GargoyleSoundBank&) = delete;

    // `audio` (initialized, with `backend`) and `backend` must outlive the bank or its close(). False:
    // no audio, the file is missing, its metadata prefix exceeds kMetaCapacity, or it is not a usable
    // bank; the bank stays disabled (logged once).
    bool open(const char* path, AudioSystem* audio, AudioBackend* backend);
    void update(const Vec3& player, float dt);
    // Set by the caller after it rebuilt the geometry budget with claimBytes() in it.
    void setClaimApplied(bool applied) {
        claim_applied_ = applied;
        fixed_applied_ = applied && fixed_ != 0;
    }
    // The fixed term: `bytes` while the caller wants (or holds) the model, 0 otherwise; `held` while it
    // is loaded. A changed value is not applied until the next setClaimApplied(true).
    void setFixedClaim(uint32_t bytes, bool held) {
        if (bytes != fixed_) {
            fixed_ = bytes;
            fixed_applied_ = false;
        }
        fixed_held_ = held && bytes != 0;
    }
    // The geometry budget in force has the fixed term out: the model may be loaded.
    bool fixedClaimApplied() const { return fixed_ != 0 && fixed_applied_; }
    // Linear bytes the geometry budget must leave out: SDAT's size from the wake until the backend
    // freed the block, plus the fixed term.
    uint32_t claimBytes() const { return claim_ + fixed_; }
    // Bytes the overlay block and the fixed term's model hold now (reserved or loaded, not yet freed).
    uint32_t heldBytes() const { return (reserved_ ? sdat_bytes_ : 0) + (fixed_held_ ? fixed_ : 0); }
    bool attached() const { return state_ == State::Attached; }
    State state() const { return state_; }
    // Map teardown, before AudioSystem::shutdown and the backend's: waits for the read in flight and
    // detaches. A block still draining is freed by the backend's release() (shutdown) that follows;
    // the metadata stays valid until then (it is not cleared here).
    void close();

private:
    void log(const char* what);
    void startRelease(bool failed, const char* why);

    alignas(4) uint8_t meta_buf_[kMetaCapacity]{};  // parseSoundBankMeta views need 4-byte alignment
    SoundBankData meta_{};
    AudioSystem* audio_ = nullptr;
    AudioBackend* backend_ = nullptr;
    GargoyleSoundPort* port_ = nullptr;
    uint32_t sdat_offset_ = 0, sdat_bytes_ = 0, claim_ = 0;
    State state_ = State::Disabled;
    bool claim_applied_ = false;
    bool reserved_ = false;          // the backend holds an overlay block for us
    bool reading_ = false;           // a read into that block is in flight
    bool reserve_fail_logged_ = false;
    bool release_failed_ = false;    // Releasing ends in Disabled instead of Asleep
    uint32_t fixed_ = 0;             // the caller's fixed term (setFixedClaim)
    bool fixed_applied_ = false, fixed_held_ = false;
};

}  // namespace ds::runtime
