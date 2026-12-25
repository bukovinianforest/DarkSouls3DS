#pragma once
#include "people_source.h"
#include "humanoid_source_tables.h"
#include "crestfallen_source_tables.h"
#include "solaire_source_tables.h"

namespace ds::gameplay {
inline const HumanoidProfile* humanoidProfile(uint32_t entity) {
    if(const auto* p=people::profile(entity))return p; // a human of the loaded roster
    if(entity==6001) {
        using namespace solaire_source;
        static const HumanoidProfile p{&kSolaireStats,kHumanity,kStamina,kRegenAdd,1,
            kShieldGuard,kSwordGuard,kShieldStability,kSwordStability,kArmor,unsigned(sizeof(kArmor)/sizeof(kArmor[0])),
            kAttacks,unsigned(sizeof(kAttacks)/sizeof(kAttacks[0])),231};
        return &p;
    }
    if(entity==6024) {
        using namespace humanoid_source;
        static const HumanoidProfile p{&kOscarStats,kHumanity,kStamina,kRegenAdd,combat_source::kHeavyStaminaRegen,
            kShieldGuard,kSwordGuard,kShieldStability,kSwordStability,kArmor,unsigned(sizeof(kArmor)/sizeof(kArmor[0])),
            kAttacks,unsigned(sizeof(kAttacks)/sizeof(kAttacks[0])),271};
        return &p;
    }
    if(entity==6270) {
        using namespace crestfallen_source;
        // Source equipped weight19.2/64: below the native heavy-load penalty.
        static const HumanoidProfile p{&kCrestfallenStats,kHumanity,kStamina,kRegenAdd,1,
            kShieldGuard,kSwordGuard,kShieldStability,kSwordStability,kArmor,unsigned(sizeof(kArmor)/sizeof(kArmor[0])),
            kAttacks,unsigned(sizeof(kAttacks)/sizeof(kAttacks[0])),201};
        return &p;
    }
    return nullptr;
}
inline const combat_source::NpcAttack* humanoidAttack(uint32_t entity,uint32_t id) {
    const auto* p=humanoidProfile(entity);
    if(p)for(unsigned i=0;i<p->attack_count;++i)if(p->attacks[i].id==id)return p->attacks+i;
    return nullptr;
}
}
