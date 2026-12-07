#pragma once
#include "engine/core/finite.h"
#include <algorithm>
#include <cstdint>

namespace ds::gameplay {
// Gameplay health for one source-defined breakable part. Collision identity and
// attack deduplication belong to CombatWorld; the caller supplies defended damage.
struct PartDamageProfile {
    float health=0, damage_correction=1, body_damage_correction=1;
};
class PartDamage {
public:
    void reset(const PartDamageProfile& profile,bool broken=false) {
        profile_=profile;health_=broken?0:profile.health;broken_=broken;
    }
    float health()const{return health_;}
    bool broken()const{return broken_;}
    void finish(){broken_=true;health_=0;}
    // A depleted part remains pending until its source event admits the break.
    // It still transmits body damage while a TAE suppression window is active.
    float receive(float damage) {
        if(broken_ || !ds::isFinite(damage) || !(damage>0))return 0;
        health_=std::max(0.f,health_-damage*profile_.damage_correction);
        return damage*profile_.body_damage_correction;
    }
private:
    PartDamageProfile profile_{};
    float health_=0;
    bool broken_=false;
};
}
