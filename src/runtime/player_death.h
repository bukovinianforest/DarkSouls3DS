#pragma once
#include "gameplay/progression/progression_state.h"

namespace ds::runtime {
// Reuse GameRuntime's death timer as the receipt; map placement/respawn already
// reset it to -1. Continue restores an alive controller and a completed snapshot.
// This is transient, not another save field or a second source of progression.
inline bool beginPlayerDeath(gameplay::ProgressionState& progression, Vec3 ground,
                             float& dead_time, gameplay::ProgressionState::DeathResult* result, bool petrified = false) {
    if (dead_time >= 0.0f) return false;
    dead_time = 0.0f;
    *result = progression.resolveDeath(ground, petrified);
    return true;
}
}

namespace ds::runtime {
// Presentation receipt shares the existing death timer; it never owns penalty or respawn.
// Source global_event4000 selects text2 (ordinary) / text10 (sacrifice).
// Source SetTextEffect is immediate; the DRB curve is not interpreted. The 0.5s fade is an explicit port adaptation.
struct DeathPresentation {
    bool active=false, sacrifice=false, sound_requested=false;
    void begin(bool ring) { active=true;sacrifice=ring;sound_requested=false; }
    void clear() { *this={}; }
    bool requestSound(float age) {
        if(!active || sound_requested || age<0.f)return false;
        sound_requested=true;return true;
    }
    uint8_t opacity(float age) const {
        if(!active || age<0.f)return 0;
        const float ramp=age*2.f;
        return ramp>=1.f?255:uint8_t(ramp*255.f);
    }
};
}
