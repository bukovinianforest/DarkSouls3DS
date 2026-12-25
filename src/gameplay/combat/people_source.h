// The assembled humans of the loaded map (encounters.dse, section HUMN): what CharaInitParam gives them, computed with
// the rules and equipment tables of the player, because the game builds both the same way. One set at a time, owned by
// the loaded roster (map_encounters.cpp); without one every lookup is a null test.
#pragma once
#include "equipment_source_tables.h"
#include "engine/assets/dsm_format.h"
#include "../ai/humanoid_motion.h"
#include "../progression/burg_encounter_tables.h"
#include "../progression/character_stats.h"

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
    uint8_t shield_level=4,sword_level=2; // guard levels of the reviewed shields and swords
};
namespace people {
enum Hand : uint8_t { kRight, kRightSecond, kLeft, kHands };
// One strike a human can make: `logical` as the player's (3000 light, 3300 heavy, 4000.. two-handed, 5000.. left).
struct Motion { uint32_t clip; uint16_t logical; Hand hand; float stamina; };
struct Person {
    static constexpr unsigned kMotions=28,kAttacks=48,kSpells=5;
    uint32_t key;
    const dsf::EncounterHuman* source;
    CharacterStats stats;
    combat_source::Armor armor[4];
    float guard[kHands][4],stability[kHands];
    uint8_t guard_level[kHands];
    Motion motions[kMotions];
    combat_source::NpcAttack attacks[kAttacks];
    unsigned motion_count,attack_count;
    HumanoidProfile profile;
    uint32_t caster;                 // the catalyst, talisman or flame in the right hand, or 0
    Hand caster_hand;
    uint16_t roll;                   // clip of its forward roll at its equip load; back, left and right follow
    float cast_power;                // percent the caster gives its spells

    const Motion* byClip(uint32_t clip)const {
        for(unsigned i=0;i<motion_count;++i)if(motions[i].clip==clip)return &motions[i];
        return nullptr;
    }
    const Motion* byLogical(Hand hand,unsigned logical)const {
        for(unsigned i=0;i<motion_count;++i)if(motions[i].hand==hand && motions[i].logical==logical)return &motions[i];
        return nullptr;
    }
};
struct Table { Person* rows=nullptr; uint32_t count=0; };
inline Table g_people;
inline const Person* byKey(uint32_t key) {
    for(uint32_t i=0;i<g_people.count;++i)if(g_people.rows[i].key==key)return &g_people.rows[i];
    return nullptr;
}
inline const HumanoidProfile* profile(uint32_t key) {
    const Person* p=byKey(key);
    return p?&p->profile:nullptr;
}
// NPC_ATK_* requests of the AI scripts (ai_define.lua) that name a strike.
enum Request : uint32_t { kNormalRight=0, kLargeRight=1, kPushRight=2, kNormalLeft=3, kSwitchHands=8, kStepForward=9,
                          kStepBack=10, kStepLeft=11, kStepRight=12, kChangeRight1=13, kChangeRight2=14, kChangeLeft1=15,
                          kChangeLeft2=16, kBackstepBack=18, kMagicRight=21, kMagicLeft=6 };
// The strike for a request with the weapon of `hand` in the right hand; null: it has none, or none follows `previous`.
const Motion* motion(const Person& p,Hand hand,uint32_t request,HumanoidWeaponMode mode,uint32_t previous,bool chain);
// Computes the row of a human and writes its health, stamina, defence and poise into its roster row. `rates`: what its
// standing effects multiply, or null; its attacks stay as they are, their reader multiplies them (npc_source.h).
void compute(const dsf::EncounterHuman& source,Person* out,burg_encounter::Npc* row,const dsf::EncounterRates* rates=nullptr);
} // namespace people
} // namespace ds::gameplay
