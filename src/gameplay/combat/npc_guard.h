#pragma once
#include <cmath>
#include "equipment_source_tables.h"
#include "humanoid_profile.h"
#include "../ai/humanoid_motion.h"
#include "../character/combat_resources.h"

namespace ds::gameplay {
// Source capacity/regen/cut/stability and TAE guard activation. Facing (front hemisphere),
// held-pose sampling and guard-break reaction reuse are explicit port policies.
class NpcGuard {
public:
    void reset(const combat_source::NpcVariant* source,float start=combat_source::kNpcGuardStart,float end=combat_source::kNpcGuardEnd) {
        start_=start;end_=end;source_=source;stamina_=source ? source->stamina : 0;clock_=0;requested_=false;
        native_=native_active_=false;carry_=0;impact_serial_=0;
    }
    void resetHumanoid(const combat_source::NpcVariant* source) {
        reset(source,0,1);native_=source!=nullptr;setHumanoidMode(HumanoidWeaponMode::OneHand);
    }
    void setHumanoidMode(HumanoidWeaponMode mode) {
        mode_bound_=mode==HumanoidWeaponMode::OneHand || mode==HumanoidWeaponMode::RightTwoHand;
        if(!mode_bound_)requested_=native_active_=false;
        two_hand_=mode==HumanoidWeaponMode::RightTwoHand;
        const auto* p=source_?humanoidProfile(source_->entity):nullptr;
        if(!p){mode_bound_=false;return;}
        cut_=two_hand_?p->sword_guard[0]:p->shield_guard[0];level_=two_hand_?p->sword_level:p->shield_level;
        stability_=two_hand_?p->sword_stability:p->shield_stability;
    }
    bool native()const{return native_;}
    bool canAct(float minimum=0)const{return source_ && stamina_>minimum && (!native_||mode_bound_);}
    bool spend(float cost) {
        if(!native_ || !std::isfinite(cost)||cost<0||!canAct())return false;
        stamina_=std::fmax(float(combat_source::kStaminaMinimum),stamina_-std::trunc(cost));return true;
    }
    void regenerate(float percent,float dt) {
        if(!native_ || !source_ || !std::isfinite(percent)||percent<0 || !std::isfinite(dt)||dt<0)return;
        // Oscar's confirmed load is class3: 32.8/56. TAE225 is applied to
        // base45 + SpEffect5446's additive20 before the native integer carry.
        const auto* profile=humanoidProfile(source_->entity);if(!profile)return;
        const float delta=source_->stamina_regen*profile->regen_scale*percent*.01f*dt+carry_;
        const float whole=std::trunc(delta);carry_=delta-whole;
        stamina_=std::fmin(source_->stamina,std::fmax(float(combat_source::kStaminaMinimum),stamina_+whole));
    }
    void setNativeActive(bool active) {native_active_=native_ && requested_ && stamina_>0 && active;}
    float clock()const{return clock_;}
    unsigned guardLevel()const{return level_;}
    unsigned guardMotion()const{return two_hand_?2:0;}
    void update(bool requested,bool busy,float dt) {
        if(!source_ || !std::isfinite(dt) || dt<0)return;
        requested_=requested && !busy && canAct();
        if(native_)native_active_=false;
        if(requested_)clock_=native_?clock_+dt:std::fmin(end_,clock_+dt);
        else {
            clock_=0;
            if(!busy && !native_)stamina_=std::fmin(source_->stamina,stamina_+source_->stamina_regen*dt);
        }
    }
    bool active() const {return native_?native_active_:requested_ && clock_>=start_;}
    bool requested() const {return requested_;}
    float poseTime() const {return std::fmin(clock_,end_-0.0001f);}
    float stamina() const {return stamina_;}
    float physicalCut()const{return native_?cut_:source_?source_->guard:0;}
    uint32_t impactSerial()const{return impact_serial_;} // read-only admitted guard-contact observation
    // Attack hit deduplication is owned by CombatWorld, not this response.
    // A mixed-channel caller may supply its already defended/cut HP total.
    // Guard admission, break policy, stamina and the impact receipt stay here.
    bool hit(float front_dot,bool unblockable,float stamina_damage,float* hp_damage,bool* broken,unsigned damage_level=0,float elemental_cut=-1,float guarded_total=-1) {
        if(!hp_damage || !broken)return false;
        *broken=false;
        if(!active() || !std::isfinite(front_dot) || front_dot<0 || unblockable ||
           !std::isfinite(stamina_damage) || stamina_damage<0 || !std::isfinite(guarded_total))return false;
        ++impact_serial_;
        const float cost=native_?std::trunc(stamina_damage*(1-stability_/100)):
                                 stamina_damage*(1-source_->guard_stability/100);
        if(native_) {
            const int before=int(stamina_);
            stamina_=std::fmax(float(combat_source::kStaminaMinimum),stamina_-cost);
            *broken=cost>=before;
            const bool retained=!*broken || !sourceGuardBreakRemovesGuard(damage_level,two_hand_?23:0,before,true);
            if(retained) {
                if(guarded_total>=0)*hp_damage=guarded_total;
                else *hp_damage*=1-(elemental_cut>=0?elemental_cut:cut_)/100;
            }
            if(*broken) {clock_=0;requested_=native_active_=false;}
            return true;
        }
        if(cost>=stamina_) {
            stamina_=clock_=0;requested_=false;*broken=true;*hp_damage=0;
        } else {
            stamina_-=cost;
            if(guarded_total>=0)*hp_damage=guarded_total;
            else *hp_damage*=1-(elemental_cut>=0?elemental_cut:source_->guard)/100;
        }
        return true;
    }
private:
    const combat_source::NpcVariant* source_=nullptr;
    float stamina_=0,clock_=0,start_=combat_source::kNpcGuardStart,end_=combat_source::kNpcGuardEnd;
    bool requested_=false;
    bool native_=false,native_active_=false,two_hand_=false,mode_bound_=false;
    float carry_=0,cut_=0,stability_=0;
    uint8_t level_=4;
    uint32_t impact_serial_=0;
};
} // namespace ds::gameplay
