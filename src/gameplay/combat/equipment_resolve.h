#pragma once
#include "equipment_source_tables.h"
#include "loadout_source_tables.h"
#include "../progression/equipment_upgrade.h"
#include "../progression/leveling_source_tables.h"

// Equipment rows by item id, upgraded ids included. Clips, packs, meshes, hand rules and bullets belong to
// the base weapon (weaponBase); attack, scaling, guard and stamina damage come from the infusion row and the
// reinforcement level (native 0x5304A0 id resolution, 0x2D81B0 rates).
namespace ds::gameplay {
namespace equipment_detail {
constexpr unsigned kResolvedSlots=16;
// Rows of the last upgraded ids that were asked for, replaced round-robin. The contents depend only on
// the id; a returned pointer stays valid while fewer than kResolvedSlots other upgraded ids are read.
template<typename Row> struct Resolved {
    Row rows[kResolvedSlots]{};
    uint32_t ids[kResolvedSlots]{};
    unsigned next=0;
    const Row* find(uint32_t id) const {
        for(unsigned i=0;i<kResolvedSlots;++i)if(ids[i]==id)return &rows[i];
        return nullptr;
    }
    Row* take(uint32_t id) {
        const unsigned i=next;
        next=(next+1)%kResolvedSlots;ids[i]=id;
        return &rows[i];
    }
};
inline Resolved<combat_source::Equipment> g_weapons;
inline Resolved<loadout_source::Armor> g_armor;
inline float rate(const uint16_t* rates,unsigned which) {return float(rates[which])/100.f;}
}

inline const combat_source::Equipment* baseEquipment(uint32_t id) {return combat_source::equipment(weaponBase(id));}
inline const combat_source::HandRule* equipmentHandRule(uint32_t id) {return combat_source::handRule(weaponBase(id));}

// The row of a weapon or shield id; nullptr when the port has no such weapon or no such level.
inline const combat_source::Equipment* supportedEquipment(uint32_t id) {
    if(const auto* e=combat_source::equipment(id))return e;
    if(!id || id==weaponBase(id))return nullptr;
    if(const auto* e=equipment_detail::g_weapons.find(id))return e;
    const auto* base=baseEquipment(id);const auto* row=weaponRow(id);
    const auto* level=row?weaponReinforce(*row,weaponLevel(id)):nullptr;
    if(!base || !level)return nullptr;
    using equipment_detail::rate;
    using namespace upgrade_source;
    auto* e=equipment_detail::g_weapons.take(id);
    *e=*base;
    e->id=id;e->graph=row->graph;e->humanity=row->humanity;
    e->physical=row->attack[0]*rate(level->rate,AttackPhysical);
    for(unsigned i=0;i<3;++i)e->element[i]=row->attack[i+1]*rate(level->rate,AttackMagic+i);
    e->strength_scaling=row->scaling[0]/10.f*rate(level->rate,ScaleStrength);
    e->dexterity_scaling=row->scaling[1]/10.f*rate(level->rate,ScaleDexterity);
    e->magic_scaling=row->scaling[2]/10.f*rate(level->rate,ScaleIntelligence);
    e->faith_scaling=row->scaling[3]/10.f*rate(level->rate,ScaleFaith);
    e->base_stamina=base->base_stamina*rate(level->rate,AttackStamina);
    // physicsGuardCutRate has no level rate; the three elemental cuts do.
    for(unsigned i=1;i<4;++i)e->guard[i]=base->guard[i]*rate(level->rate,GuardMagic+i-1);
    e->stability=base->stability*rate(level->rate,GuardStability);
    return e;
}

inline const loadout_source::Armor* baseArmor(uint32_t id) {return loadout_source::armor(protectorBase(id));}
// The row of an armor id; nullptr when the port has no such piece or no such level.
inline const loadout_source::Armor* supportedArmor(uint32_t id) {
    if(const auto* a=loadout_source::armor(id))return a;
    if(!id || id==protectorBase(id))return nullptr;
    if(const auto* a=equipment_detail::g_armor.find(id))return a;
    const auto* base=baseArmor(id);const auto* row=protectorRow(id);
    const auto* level=row?protectorReinforce(*row,protectorLevel(id)):nullptr;
    if(!base || !level)return nullptr;
    auto* a=equipment_detail::g_armor.take(id);
    *a=*base;
    a->id=id;
    // defense: physical, strike, slash, thrust, magic, fire, lightning; the three cuts are shares of the physical one.
    for(unsigned i=0;i<7;++i)a->defense[i]=base->defense[i]*equipment_detail::rate(level->rate,i<4?0:i-3);
    return a;
}
// CalcCorrectGraph value (0..1) of a stat for a weapon row (EquipParamWeapon.correctType).
inline float weaponScaling(const combat_source::Equipment& e,unsigned stat) {
    const unsigned i=stat<99u?stat:99u;
    return e.graph?upgrade_source::kScaling1[i]:leveling_source::kScaling[i];
}
} // namespace ds::gameplay
