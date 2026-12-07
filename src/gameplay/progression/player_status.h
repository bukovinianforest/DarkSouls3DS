#pragma once
#include "progression_state.h"
#include "status_source_tables.h"

namespace ds::gameplay {
inline unsigned equippedPoisonResistance(const ProgressionState& state) {
    float armor=0;
    // Native resistance order: body, head, hands, legs. Current supported
    // equipment has full durability and neutral poison multipliers on rings.
    constexpr EquipmentSlot slots[]={EquipmentSlot::Chest,EquipmentSlot::Head,EquipmentSlot::Hands,EquipmentSlot::Legs};
    for(auto slot:slots)for(const auto& row:status_source::kArmor)
        if(row.id==state.equipped(slot)){armor+=row.value;break;}
    return unsigned(float(status_source::kNatural[state.stats().get(Attribute::Resistance)])+armor);
}
inline float equippedPoisonGuard(uint32_t weapon) {
    for(const auto& row:status_source::kGuard)if(row.id==weapon)return row.value;
    return 0;
}
} // namespace ds::gameplay
