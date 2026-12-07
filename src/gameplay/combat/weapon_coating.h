#pragma once
#include "equipment_combat.h"
#include "../progression/coating_source_tables.h"

namespace ds::gameplay {
struct CoatingDamage {
    float fire=0,lightning=0;
    float total()const{return fire+lightning;}
    float guarded(float fire_cut,float lightning_cut)const {
        return fire*(1-fire_cut/100)+lightning*(1-lightning_cut/100);
    }
};
inline CoatingDamage sourceCoatingDamage(const coating_source::Item* item,uint32_t entity) {
    const auto* npc=sourceNpcVariant(entity);
    if(!item || !npc)return {}; // no invented elemental defense for an unbound target
    // Native 2d81b0 adds the SpEffect channels after weapon/attack correction;
    // 2d7b60 then defends each channel independently. Do not multiply resin AR
    // by ordinary or critical physical motion values.
    return {damageAfterDefense(item->fire,npc->defense[5]),
            damageAfterDefense(item->lightning,npc->defense[6])};
}
} // namespace ds::gameplay
