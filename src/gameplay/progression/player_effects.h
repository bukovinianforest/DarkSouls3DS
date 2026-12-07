#pragma once
#include <cstdint>
#include "status_source_tables.h"
#include "coating_source_tables.h"
#include "../../engine/core/finite.h"

namespace ds::gameplay {
// One finite player-effect owner. Combat admission, inventory and health remain
// with their existing owners. This value contains no borrowed map/actor handles.
class PlayerEffects {
public:
    struct Snapshot {
        uint16_t poison_capacity=0, poison_tolerance=0;
        float poison_recovery_carry=0, poison_remaining=0, poison_tick_wait=0;
        uint32_t poison_effect=0;
        bool poison_expiring=false; // native duration flag, removed on the next update
    };
    struct Step { int source_hp_loss=0; bool expired=false,coating_expired=false; };
    // saveCategory=-1: deliberately absent from Snapshot and the save wire.
    struct Coating {
        uint32_t goods=0,weapon=0;
        float remaining=0;
        uint8_t slot=0;
        bool expiring=false;
    };
    enum class Contact : uint8_t { Rejected, Accumulated, Activated };

    // First initialization fills tolerance. Later recomputations retain absolute
    // tolerance, clamped to the new maximum, as the native capacity/setter paths do.
    bool setPoisonResistance(unsigned resistance);
    // Only reviewed AtkParam bindings can request ordinary poison. The caller
    // independently decides status admission and the actual guarded-hit cut.
    Contact poisonContact(uint32_t attack, bool admitted, float source_scale,
                          float guard_percent);
    // Called once per existing controller simulation step (at most 1/60 second).
    // Returned points are native HP units, to be applied by the health owner.
    Step advance(float dt);
    void curePoison(); // goods271 -> Bullet180/181 -> effects3060/3061
    void reset(); // accepted death/rest/new-session port lifecycle
    bool canCoat(uint32_t goods,uint32_t weapon,unsigned slot) const;
    bool coat(uint32_t goods,uint32_t weapon,unsigned slot);
    bool synchronizeCoating(uint32_t weapon,unsigned slot);
    void clearCoating(){coating_={};}
    const Coating& coating()const{return coating_;}
    const coating_source::Item* coatingFor(uint32_t weapon,unsigned slot)const {
        return coating_.weapon==weapon && coating_.slot==slot ? coating_source::item(coating_.goods):nullptr;
    }
    bool poisoned() const { return state_.poison_effect!=0; }
    unsigned poisonBuildup() const { return state_.poison_capacity-state_.poison_tolerance; }
    const Snapshot& snapshot() const { return state_; }
    static bool valid(const Snapshot& s) {
        constexpr float minimum=-1.f/60.f;
        if(s.poison_tolerance>s.poison_capacity || !ds::isFinite(s.poison_recovery_carry) ||
           s.poison_recovery_carry<0 || s.poison_recovery_carry>=1 ||
           !ds::isFinite(s.poison_remaining) || s.poison_remaining<minimum ||
           s.poison_remaining>status_source::kDuration || !ds::isFinite(s.poison_tick_wait) ||
           s.poison_tick_wait<minimum || s.poison_tick_wait>status_source::kInterval)return false;
        if(!s.poison_capacity)return !s.poison_tolerance && !s.poison_recovery_carry &&
            !s.poison_effect && !s.poison_remaining && !s.poison_tick_wait && !s.poison_expiring;
        if(!s.poison_effect)return !s.poison_remaining && !s.poison_tick_wait && !s.poison_expiring;
        return s.poison_effect==status_source::kPoisonEffect && (!s.poison_expiring || s.poison_remaining<=0);
    }
    bool restore(const Snapshot& state); // validate fully before mutation
private:
    Snapshot state_{};
    Coating coating_{};
};
} // namespace ds::gameplay
