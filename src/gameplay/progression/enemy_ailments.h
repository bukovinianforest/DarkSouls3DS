#pragma once
#include "player_effects.h"

namespace ds::gameplay {
// Poison, toxic and bleed that the player's weapons and arrows build up on one enemy: the player's own build-up and
// duration rules with NpcParam's tolerances. Not saved.
class EnemyAilments {
public:
    // The enemy with NpcParam row `npc` was hit by a blow with `effect`; `guard_percent` is kept off by its guard.
    PlayerEffects::Contact contact(uint32_t npc,const ailment_source::Effect* effect,float guard_percent) {
        const auto* target=ailment_source::find(ailment_source::kTargets,npc);
        if(!effect || !target || effect->kind>=kKinds || !target->resist[effect->kind])return PlayerEffects::Contact::Rejected;
        if(!target_)for(unsigned k=0;k<kKinds;++k)states_[k].capacity=states_[k].tolerance=target->resist[k];
        target_=target;
        return buildUpAilment(states_[effect->kind],*effect,1,guard_percent);
    }
    // What running ailments take in one simulation step (at most 1/60 second), in source HP of `max_hp`.
    float advance(float dt,float max_hp) {
        if(!target_)return 0;
        float loss=0;bool busy=false;
        for(unsigned k=0;k<kKinds;++k) {
            PlayerEffects::Step step;
            advanceAilment(states_[k],k,dt,&step);
            const float rate=k==ailment_source::kBleed?step.loss_rate*float(target_->bleed)*.01f:step.loss_rate;
            loss+=float(step.source_hp_loss)+max_hp*rate*.01f;
            busy|=states_[k].effect || states_[k].tolerance<states_[k].capacity;
        }
        if(!busy)target_=nullptr; // the tolerance is whole again: nothing left to advance
        return loss;
    }
    void reset(){*this={};}
    bool busy()const{return target_!=nullptr;}
    // Percent of a guarding enemy's build-up that its NpcParam row keeps off.
    static float guard(uint32_t npc,ailment_source::Kind kind) {
        const auto* target=ailment_source::find(ailment_source::kTargets,npc);
        return target && kind<kKinds?float(target->guard[kind]):0;
    }
    const PlayerEffects::Ailment& ailment(ailment_source::Kind kind)const{return states_[kind];}
private:
    static constexpr unsigned kKinds=3; // no attack of the player curses
    const ailment_source::Target* target_=nullptr;
    PlayerEffects::Ailment states_[kKinds]{};
};
} // namespace ds::gameplay
