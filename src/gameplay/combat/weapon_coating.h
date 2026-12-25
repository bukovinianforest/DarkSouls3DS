#pragma once
#include "equipment_combat.h"
#include "../progression/coating_source_tables.h"

namespace ds::gameplay {
// Magic, fire and lightning of one contact, after the target's defense.
struct ElementalDamage {
    float channel[3]={0,0,0};
    float total()const{return channel[0]+channel[1]+channel[2];}
    // Guard cuts in percent, one per channel.
    float guarded(const float cuts[3])const {
        return channel[0]*(1-cuts[0]/100)+channel[1]*(1-cuts[1]/100)+channel[2]*(1-cuts[2]/100);
    }
};
// element: the attack's own channels (EquippedAttack::element). item: the coating on the weapon, or null;
// power: its spell power (PlayerEffects::Coating::power).
inline ElementalDamage sourceElementalDamage(const float element[3],const coating_source::Item* item,uint32_t entity,float power=1) {
    ElementalDamage r;
    const auto* npc=sourceNpcVariant(entity);
    if(!npc)return r; // no invented elemental defense for an unbound target
    // Native 2d81b0 adds the SpEffect channels after weapon/attack correction;
    // 2d7b60 then defends each channel independently. Do not multiply resin AR
    // by ordinary or critical physical motion values.
    const float raw[3]={element[0]+(item?item->magic*power:0),element[1]+(item?item->fire*power:0),
                        element[2]+(item?item->lightning*power:0)};
    for(unsigned i=0;i<3;++i)if(raw[i]>0)r.channel[i]=damageAfterDefense(raw[i],npc->defense[4+i])*elementTaken(entity,i);
    return r;
}
} // namespace ds::gameplay
