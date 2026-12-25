#include "player_effects.h"
#include "status_source_tables.h"
#include "equipment_upgrade.h"
#include "../../engine/core/finite.h"
#include <algorithm>

namespace ds::gameplay {
static_assert(effect_source::kCurePoison==1u<<ailment_source::kPoison && effect_source::kCureToxic==1u<<ailment_source::kToxic &&
              effect_source::kCureBleed==1u<<ailment_source::kBleed && effect_source::kCureCurse==1u<<ailment_source::kCurse);
bool PlayerEffects::setResistance(Kind kind,unsigned resistance) {
    if(kind>=ailment_source::kKinds || !resistance || resistance>65535)return false;
    auto& a=state_.ailments[kind];
    a.tolerance=uint16_t(a.capacity?std::min(unsigned(a.tolerance),resistance):resistance);
    a.capacity=uint16_t(resistance);
    return true;
}

PlayerEffects::Contact PlayerEffects::contact(const ailment_source::Effect* effect,bool admitted,
                                              float source_scale,float guard_percent) {
    if(!effect || !admitted || petrified_)return Contact::Rejected;
    const auto result=buildUpAilment(state_.ailments[effect->kind],*effect,source_scale,guard_percent);
    if(result==Contact::Activated && effect->kind==ailment_source::kCurse)petrified_=true;
    return result;
}

PlayerEffects::Contact buildUpAilment(PlayerEffects::Ailment& a,const ailment_source::Effect& effect,float source_scale,
                                      float guard_percent) {
    using Contact=PlayerEffects::Contact;
    if(!ds::isFinite(source_scale) || source_scale<0 || source_scale>1000 || !ds::isFinite(guard_percent) ||
       !a.capacity || a.effect)return Contact::Rejected;
    // Native 321000: truncate the attack-scaled power before applying the guard
    // multiplier, then truncate again. A zero result cannot start an effect.
    const int power=int(float(effect.power)*source_scale);
    const float cut=std::clamp(guard_percent,0.f,100.f);
    const int buildup=std::max(0,int(float(power)*(1.f-cut*.01f)));
    if(!buildup)return Contact::Rejected;
    if(buildup<int(a.tolerance)) {
        a.tolerance=uint16_t(int(a.tolerance)-buildup);
        return Contact::Accumulated;
    }
    a.tolerance=a.capacity;
    if(effect.kind==ailment_source::kCurse)return Contact::Activated;
    a.effect=effect.id;a.remaining=effect.duration;
    a.tick_wait=0; // native new effect interval starts at zero
    a.expiring=false;
    return Contact::Activated;
}

// Called with every step. Returned HP belongs to the health owner.
void advanceAilment(PlayerEffects::Ailment& a,unsigned kind,float dt,PlayerEffects::Step* result) {
    if(!a.capacity)return;
    // The native tolerance clock advances even at full tolerance. Keep its
    // fractional carry across contacts, cure and equipment recalculation.
    const float recovered=float(status_source::kRecovery)*dt+a.carry;
    const unsigned whole=unsigned(recovered);
    a.carry=recovered-float(whole);
    a.tolerance=uint16_t(std::min(unsigned(a.capacity),unsigned(a.tolerance)+whole));
    if(!a.effect)return;
    if(a.expiring) {
        a.effect=0;a.remaining=a.tick_wait=0;a.expiring=false;
        result->expired|=uint8_t(1u<<kind);return;
    }
    const auto* effect=ailment_source::effect(a.effect);
    a.expiring=a.remaining<=0;
    if(a.tick_wait<=0) {
        result->source_hp_loss+=effect->hp;result->loss_rate+=effect->hp_rate;
        a.tick_wait=effect->interval;
    }
    // Native 4081f0 discards interval overshoot when resetting the countdown;
    // do not replace this with a continuous damage-per-second approximation.
    if(a.tick_wait>0)a.tick_wait-=dt;
    if(a.remaining>0)a.remaining-=dt;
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
    if(const auto* e=activeEffect()) {
        // The clock of an ailment above: an effect ends one update after its time ran out.
        if(buff_.expiring){endBuff();result.buff_expired=true;}
        else {
            buff_.expiring=buff_.remaining<=0 && e->duration>0;
            if(e->interval>0) {
                if(buff_.tick_wait<=0){result.source_hp=e->hp;result.hp_rate=e->hp_rate;buff_.tick_wait=e->interval;}
                if(buff_.tick_wait>0)buff_.tick_wait-=dt;
            }
            if(buff_.remaining>0)buff_.remaining-=dt;
        }
    }
    if(ward_.source) {
        if(ward_.expiring){ward_={};++buff_serial_;result.ward_expired=true;}
        else {
            ward_.expiring=ward_.remaining<=0;
            if(ward_.remaining>0)ward_.remaining-=dt;
        }
    }
    if(light_.source) {
        if(light_.expiring){light_={};result.light_expired=true;}
        else {
            light_.expiring=light_.remaining<=0;
            if(light_.remaining>0)light_.remaining-=dt;
        }
    }
    if(floor_effect_) {
        if(floor_expiring_){result.floor_effect=floor_effect_;floor_effect_=0;floor_expiring_=false;}
        else {
            floor_expiring_=floor_wait_<=0;
            if(floor_wait_>0)floor_wait_-=dt;
        }
    }
    if(wade_>0)wade_-=dt;
    for(unsigned k=0;k<ailment_source::kKinds;++k)advanceAilment(state_.ailments[k],k,dt,&result);
    return result;
}

void PlayerEffects::stand(const ailment_source::Floor* floor) {
    if(!floor)return;
    if(floor->wade>0)wade_=floor->wade;
    if(floor->effect && !floor_effect_){floor_effect_=floor->effect;floor_wait_=floor->delay;floor_expiring_=false;}
}

void PlayerEffects::cure(unsigned kinds) {
    for(unsigned k=0;k<ailment_source::kKinds;++k)if((kinds>>k)&1) {
        auto& a=state_.ailments[k];
        a.effect=0;a.remaining=a.tick_wait=0;a.expiring=false;
        a.tolerance=a.capacity;
    }
}

void PlayerEffects::reset() {
    cure(~0u);petrified_=false;
    for(auto& a:state_.ailments)a.carry=0;
    clearCoating();endBuff();light_={};synchronizeWard(~0u);
    floor_effect_=0;floor_wait_=wade_=0;floor_expiring_=false;
}

bool PlayerEffects::restore(const Snapshot& state) {
    if(!valid(state))return false;
    state_=state;petrified_=false;clearCoating();endBuff();light_={};return true;
}

bool PlayerEffects::canCoat(uint32_t goods,uint32_t weapon,unsigned slot)const {
    return !coating_.goods && slot<2 && coating_source::item(goods) &&
           coating_source::buffable(weaponBase(weapon)) && weaponRow(weapon) && weaponRow(weapon)->enhance;
}
bool PlayerEffects::coat(uint32_t goods,uint32_t weapon,unsigned slot,float power) {
    if(!canCoat(goods,weapon,slot) || !ds::isFinite(power) || power<=0)return false;
    coating_={goods,weapon,coating_source::item(goods)->duration,uint8_t(slot),false,power};return true;
}
bool PlayerEffects::canApply(uint32_t source)const {
    const auto* e=effect_source::effect(source);
    return e && (e->duration==0 || (e->slot==2?!ward_.source:e->slot || !buff_.source));
}
bool PlayerEffects::apply(uint32_t source,float power,uint32_t item) {
    if(!canApply(source))return false;
    const auto& e=*effect_source::effect(source);
    cure(e.cures);
    if(e.duration && e.slot==2){ward_={source,e.duration,0,false,power,item};++buff_serial_;}
    else if(e.duration && e.slot)light_={source,e.duration,0,false};
    else if(e.duration){buff_={source,std::max(0.f,e.duration),0,false,power};++buff_serial_;} // the first tick is at once, as an ailment's
    return true;
}
float PlayerEffects::retort(unsigned blows,float dt) {
    if(!has(effect_source::kStateRetort))return 0;
    constexpr float kMemory=3;constexpr unsigned kBlows=5;
    if((karma_left_-=dt)<=0)karma_=0;
    if(!blows)return 0;
    karma_+=blows;karma_left_=kMemory;
    if(karma_<kBlows)return 0;
    const float power=buff_.power;
    endBuff();return power;
}
bool PlayerEffects::synchronizeCoating(uint32_t weapon,unsigned slot) {
    if(!coating_.goods || (coating_.weapon==weapon && coating_.slot==slot))return false;
    clearCoating();return true;
}
} // namespace ds::gameplay
