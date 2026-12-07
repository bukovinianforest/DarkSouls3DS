#pragma once
#include "humanoid_source_tables.h"
#include "crestfallen_source_tables.h"
#include "solaire_source_tables.h"

namespace ds::gameplay {
// Actor-qualified PC attack rows: two straight swords share AtkParam_PC IDs
// but have different reinforcement/scaling. Never look up total AR by ID alone.
struct HumanoidProfile {
    const CharacterStats* stats;
    unsigned humanity,stamina;
    float regen_add,regen_scale;
    const float *shield_guard,*sword_guard;
    float shield_stability,sword_stability;
    const combat_source::Armor* armor;unsigned armor_count;
    const combat_source::NpcAttack* attacks;unsigned attack_count;
    uint32_t sword_model;
};
inline const HumanoidProfile* humanoidProfile(uint32_t entity) {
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
