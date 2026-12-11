#include "gargoyle_sound_bank.h"

#include "app/app_log.h"
#include "gameplay/boss/bell_gargoyle_source_tables.h"

namespace ds::runtime {
namespace source = gameplay::bell_gargoyle_source;

void GargoyleSoundBank::log(const char* what) {
    const GargoyleSoundMemory m = gargoyleSoundMemory();
    app::logf("gargoyle sounds: %s bank=%lu KiB claim=%lu KiB linear_free=%lu KiB heap_free=%lu KiB", what,
              (unsigned long)(sdat_bytes_ / 1024), (unsigned long)(claim_ / 1024),
              (unsigned long)(m.linear_free / 1024), (unsigned long)(m.heap_free / 1024));
}

bool GargoyleSoundBank::open(const char* path, AudioSystem* audio, AudioBackend* backend) {
    close();
    state_ = State::Disabled;
    if (!path || !audio || !backend || !audio->initialized()) {
        app::logf("gargoyle sounds: no audio; disabled");
        return false;
    }
    uint32_t got = 0;
    port_ = gargoyleSoundPortOpen(path, meta_buf_, kMetaCapacity, &got);
    if (!port_) {
        app::logf("gargoyle sounds: %s missing; disabled", path);
        return false;
    }
    const uint32_t meta_bytes = soundBankMetaBytes(meta_buf_, got);
    if (meta_bytes > got) {  // the table fits, the sections up to SDAT do not
        app::logf("gargoyle sounds: %s metadata prefix %lu B exceeds the %lu B buffer; disabled", path,
                  (unsigned long)meta_bytes, (unsigned long)kMetaCapacity);
        gargoyleSoundPortClose(port_);
        port_ = nullptr;
        return false;
    }
    uint32_t offset = 0, bytes = 0;
    meta_ = SoundBankData{};
    const LoadError e = meta_bytes ? parseSoundBankMeta(meta_buf_, meta_bytes, &meta_, &offset, &bytes)
                                   : LoadError::Truncated;
    if (e != LoadError::None || bytes == 0 || bytes > kMaxSdatBytes) {
        app::logf("gargoyle sounds: %s unusable (%s, prefix %lu of %lu B, SDAT %lu B, limit %lu); disabled", path,
                  loadErrorString(e), (unsigned long)meta_bytes, (unsigned long)got, (unsigned long)bytes,
                  (unsigned long)kMaxSdatBytes);
        gargoyleSoundPortClose(port_);
        port_ = nullptr;
        meta_ = SoundBankData{};
        return false;
    }
    audio_ = audio;
    backend_ = backend;
    sdat_offset_ = offset;
    sdat_bytes_ = bytes;
    claim_ = 0;
    claim_applied_ = reserved_ = reading_ = reserve_fail_logged_ = release_failed_ = false;
    state_ = State::Asleep;
    app::logf("gargoyle sounds: %lu events, %lu samples, prefix %lu B, SDAT %lu KiB; asleep",
              (unsigned long)meta_.event_count, (unsigned long)meta_.sample_count, (unsigned long)meta_bytes,
              (unsigned long)(bytes / 1024));
    return true;
}

void GargoyleSoundBank::startRelease(bool failed, const char* why) {
    release_failed_ = release_failed_ || failed;
    state_ = State::Releasing;
    log(why);
}

void GargoyleSoundBank::update(const Vec3& player, float) {
    if (state_ == State::Disabled) return;
    const Vec3 centre(source::kSoundCentre[0], source::kSoundCentre[1], source::kSoundCentre[2]);
    const float distance = length(player - centre);
    const bool wake = distance <= source::kSoundWake, sleep = distance > source::kSoundSleep;
    switch (state_) {
        case State::Asleep:
            if (!wake) return;
            claim_ = sdat_bytes_;
            claim_applied_ = false;  // the caller reports the budget rebuilt with this claim
            reserve_fail_logged_ = false;
            state_ = State::Claiming;
            log("wake, claiming");
            return;
        case State::Claiming:
            if (sleep) {  // nothing reserved yet
                claim_ = 0;
                state_ = State::Asleep;
                log("sleep before the claim was used");
                return;
            }
            if (!claim_applied_) return;
            if (!backend_->overlayReserve(sdat_bytes_)) {
                if (!reserve_fail_logged_) log("overlay block allocation failed; retrying each frame");
                reserve_fail_logged_ = true;
                return;
            }
            reserved_ = true;
            if (!gargoyleSoundPortRequest(port_, sdat_offset_, sdat_bytes_, backend_->overlayData())) {
                startRelease(true, "SDAT read refused; disabling");
                return;
            }
            reading_ = true;
            state_ = State::Reading;
            log("block reserved, reading SDAT");
            return;
        case State::Reading: {
            const GargoyleSoundRead r = gargoyleSoundPortState(port_);
            if (r == GargoyleSoundRead::Pending) {
                // The read finishes in Releasing before the block may go.
                if (sleep) startRelease(false, "sleep while reading; release after the read");
                return;
            }
            reading_ = false;
            if (r != GargoyleSoundRead::Ready) {
                startRelease(true, "SDAT read failed; disabling");
                return;
            }
            if (sleep) {  // read but not needed any more: free the uncommitted block
                startRelease(false, "sleep");
                return;
            }
            // No CRC over the SDAT on purpose (final review 2026-12-11): hashing ~330 KB on the ARM11 stalls this frame
            // by about 10 ms. overlayCommit's sample-range and first-frame predictor checks are the guard.
            if (!backend_->overlayCommit(meta_)) {
                startRelease(true, "overlay commit refused (sample ranges or first frames); disabling");
                return;
            }
            if (!audio_->attachOverlay(&meta_)) {
                startRelease(true, "overlay attach refused; disabling");
                return;
            }
            state_ = State::Attached;
            log("attached");
            return;
        }
        case State::Attached:
            if (sleep) startRelease(false, "sleep");
            return;
        case State::Releasing:
            if (reading_) {
                if (gargoyleSoundPortState(port_) == GargoyleSoundRead::Pending) return;
                reading_ = false;
            }
            // Stops the overlay voices; false while the hardware may still read the block.
            if (!audio_->detachOverlay()) return;
            reserved_ = false;
            claim_ = 0;
            claim_applied_ = false;
            if (release_failed_) {
                state_ = State::Disabled;
                log("released; disabled for the session");
            } else {
                state_ = State::Asleep;
                log("released, asleep");
            }
            return;
        case State::Disabled:
            return;
    }
}

void GargoyleSoundBank::close() {
    // The reader stops first: the block is no longer written when the backend frees it.
    if (port_) gargoyleSoundPortClose(port_);
    port_ = nullptr;
    reading_ = false;
    if (audio_ && reserved_ && !audio_->detachOverlay())
        app::logf("gargoyle sounds: overlay still draining at close; the backend's release frees it");
    reserved_ = false;
    claim_ = 0;
    claim_applied_ = false;
    fixed_ = 0;  // map teardown: the caller's model goes with the map's actors
    fixed_applied_ = fixed_held_ = false;
    state_ = State::Disabled;
    audio_ = nullptr;
    backend_ = nullptr;
}

}  // namespace ds::runtime
