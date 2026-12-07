#include "player_effects.h"
#include "status_source_tables.h"
#include "../../engine/core/finite.h"
#include <algorithm>

namespace ds::gameplay {
bool PlayerEffects::setPoisonResistance(unsigned resistance) {
    if(!resistance || resistance>65535)return false;
    if(!state_.poison_capacity)state_.poison_tolerance=uint16_t(resistance);
    else state_.poison_tolerance=uint16_t(std::min(unsigned(state_.poison_tolerance),resistance));
    state_.poison_capacity=uint16_t(resistance);
    return true;
}

PlayerEffects::Contact PlayerEffects::poisonContact(uint32_t attack,bool admitted,
                                                   float source_scale,float guard_percent) {
    if(!admitted || !state_.poison_capacity || poisoned() || !ds::isFinite(source_scale) ||
       source_scale<0 || source_scale>1000 || !ds::isFinite(guard_percent))return Contact::Rejected;
    bool bound=false;
    for(uint32_t id:status_source::kPoisonAttacks)bound|=id==attack;
    if(!bound)return Contact::Rejected;
    // Native 321000: truncate the attack-scaled power before applying the guard
    // multiplier, then truncate again. A zero result cannot activate poison.
    const int power=int(float(status_source::kPoisonPower)*source_scale);
    const float cut=std::clamp(guard_percent,0.f,100.f);
    const int buildup=std::max(0,int(float(power)*(1.f-cut*.01f)));
    if(!buildup)return Contact::Rejected;
    if(buildup<int(state_.poison_tolerance)) {
        state_.poison_tolerance=uint16_t(int(state_.poison_tolerance)-buildup);
        return Contact::Accumulated;
    }
    state_.poison_tolerance=state_.poison_capacity;
    state_.poison_effect=status_source::kPoisonEffect;
    state_.poison_remaining=status_source::kDuration;
    state_.poison_tick_wait=0; // native new effect interval starts at zero
    state_.poison_expiring=false;
    return Contact::Activated;
}

PlayerEffects::Step PlayerEffects::advance(float dt) {
    Step result;
    if(!ds::isFinite(dt) || dt<=0 || dt>1.f/60.f)return result;
    if(coating_.goods) {
        // Same native effect clock/removal ordering as ordinary poison.
        if(coating_.expiring){clearCoating();result.coating_expired=true;}
        else {
            coating_.expiring=coating_.remaining<=0;
            if(coating_.remaining>0)coating_.remaining-=dt;
        }
    }
    if(!state_.poison_capacity)return result;
    // The native tolerance clock advances even at full tolerance. Keep its
    // fractional carry across contacts, cure and equipment recalculation.
    const float recovered=float(status_source::kRecovery)*dt+state_.poison_recovery_carry;
    const unsigned whole=unsigned(recovered);
    state_.poison_recovery_carry=recovered-float(whole);
    state_.poison_tolerance=uint16_t(std::min(unsigned(state_.poison_capacity),
                                            unsigned(state_.poison_tolerance)+whole));
    if(!poisoned())return result;
    if(state_.poison_expiring) {
        state_.poison_effect=0;state_.poison_remaining=state_.poison_tick_wait=0;
        state_.poison_expiring=false;
        result.expired=true;return result;
    }
    state_.poison_expiring=state_.poison_remaining<=0;
    if(state_.poison_tick_wait<=0) {
        result.source_hp_loss=status_source::kPoisonHp;
        state_.poison_tick_wait=status_source::kInterval;
    }
    // Native 4081f0 discards interval overshoot when resetting the countdown;
    // do not replace this with a continuous damage-per-second approximation.
    if(state_.poison_tick_wait>0)state_.poison_tick_wait-=dt;
    if(state_.poison_remaining>0)state_.poison_remaining-=dt;
    return result;
}

void PlayerEffects::curePoison() {
    state_.poison_effect=0;state_.poison_remaining=state_.poison_tick_wait=0;
    state_.poison_expiring=false;
    state_.poison_tolerance=state_.poison_capacity;
}

void PlayerEffects::reset() {
    curePoison();state_.poison_recovery_carry=0;clearCoating();
}

bool PlayerEffects::restore(const Snapshot& state) {
    if(!valid(state))return false;
    state_=state;clearCoating();return true;
}

bool PlayerEffects::canCoat(uint32_t goods,uint32_t weapon,unsigned slot)const {
    return !coating_.goods && slot<2 && coating_source::item(goods) && coating_source::buffable(weapon);
}
bool PlayerEffects::coat(uint32_t goods,uint32_t weapon,unsigned slot) {
    if(!canCoat(goods,weapon,slot))return false;
    coating_={goods,weapon,coating_source::item(goods)->duration,uint8_t(slot),false};return true;
}
bool PlayerEffects::synchronizeCoating(uint32_t weapon,unsigned slot) {
    if(!coating_.goods || (coating_.weapon==weapon && coating_.slot==slot))return false;
    clearCoating();return true;
}
} // namespace ds::gameplay
