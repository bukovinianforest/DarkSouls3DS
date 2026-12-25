#pragma once
#include "progression_state.h"
#include "../combat/equipment_combat.h"

namespace ds::gameplay {
// Maximum tolerance of one kind (native 0x2DC2D0): the graph of its attribute plus the armor, times the worn rates.
// ReinforceParamProtector has one rate for the four resistances (checked by dsconv.gameplay.ailments).
inline unsigned equippedResistance(const ProgressionState& state,ailment_source::Kind kind) {
    float armor=0;
    // Native resistance order: body, head, hands, legs; the state of a piece scales its share (native 0x35EB80).
    constexpr EquipmentSlot slots[]={EquipmentSlot::Chest,EquipmentSlot::Head,EquipmentSlot::Hands,EquipmentSlot::Legs};
    for(auto slot:slots) {
        const uint32_t id=state.equipped(slot);
        const auto* piece=ailment_source::find(ailment_source::kArmor,protectorBase(id));
        const float value=piece?piece->value[kind]:0;
        const auto* row=value>0?protectorRow(id):nullptr;
        const auto* level=row?protectorReinforce(*row,protectorLevel(id)):nullptr;
        if(value>0)armor+=(level?value*level->rate[4]/100:value)*state.wearFactor(ItemKind::Protector,id);
    }
    float rate=1;
    forEachWornEffect(state,1.f,[&](const loadout_source::Effect& e){rate*=e.resist[kind];});
    const unsigned attribute=kind==ailment_source::kCurse?unsigned(state.humanity()):
        state.stats().get(kind==ailment_source::kBleed?Attribute::Endurance:Attribute::Resistance);
    return unsigned((float(ailment_source::kNatural[kind][std::min(99u,attribute)])+armor)*rate);
}
inline void applyResistances(const ProgressionState& state,PlayerEffects& effects) {
    for(unsigned k=0;k<ailment_source::kKinds;++k)effects.setResistance(ailment_source::Kind(k),equippedResistance(state,ailment_source::Kind(k)));
}
// Percentage of a kind's build-up the guarding weapon keeps away (native 0x35F180).
inline float equippedStatusGuard(uint32_t weapon,ailment_source::Kind kind) {
    const auto* row=ailment_source::find(ailment_source::kGuards,weaponBase(weapon));
    return row?row->value[kind]:0;
}
} // namespace ds::gameplay
