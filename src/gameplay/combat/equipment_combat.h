#pragma once
#include "equipment_source_tables.h"
#include "npc_source.h"
#include <algorithm>
#include "defense_model.h"
#include "equipment_stats.h"
#include "loadout_source_tables.h"
#include "moveset_source_tables.h"
#include "../character/bow_source_tables.h"
#include "../character/character_controller.h"
#include "../character/action_windows.h"
#include "../character/combat_chords.h"
#include "../progression/progression_state.h"

namespace ds::gameplay {
// Legacy unsupported targets keep the old scale; source-bound NPC HP uses defended source AR.
constexpr float kPlayerPhysicalScale=34.0f/82.0f;
// Source NPC HP stays native; player HP remains the accepted 0..100 interface.
constexpr float kNpcPhysicalScale=100.0f/combat_source::kKnightSourceHp;
inline const combat_source::Equipment* supportedEquipment(uint32_t id) {
    return combat_source::equipment(id);
}
// Every right-hand melee motion group of the stage-1 weapon classes; kEquipment (generated from
// weapon_class_source.ENABLED_GROUPS) decides which weapons exist.
inline bool supportedMelee(const combat_source::Equipment* w) {
    if(!w || w->left)return false;
    switch(w->motion) {
        case 20: case 23: case 25: case 26: case 27: case 28: case 30: case 32: case 33: case 35: case 36: case 38:
            return true;
        default: return false;
    }
}
// A right-hand melee weapon the original lets the left hand hold (EquipParamWeapon
// leftHandEquipable, kHandRules). Shields are left items by their own row (Equipment.left).
inline bool leftHandWeapon(const combat_source::Equipment* w) {
    const auto* rule=w?combat_source::handRule(w->id):nullptr;
    return supportedMelee(w) && rule && rule->left_hand;
}
inline bool leftHandItem(const combat_source::Equipment* e) {return e && (e->left || leftHandWeapon(e));}
inline LeftHandRules leftHandRules(uint32_t item) {
    const auto* e=supportedEquipment(item);
    if(!leftHandWeapon(e))return {};
    return {true,e->can_guard,combat_source::handRule(item)->parry};
}
// ESD chr/c0000 1:55 plays 5000 + GetEquipWeaponCategory(2): one-handed, the RIGHT active weapon's
// wepmotionOneHandId (DSR 0x3571B0, KB gameplay_semantics 65; Fists for an empty right hand). The
// source clip of that offset from the left weapon's rows, 0 without one (left-hand-unsupported).
inline uint32_t leftAttackClip(uint32_t left,uint32_t right) {
    if(!leftHandWeapon(supportedEquipment(left)))return 0;
    const auto* rule=right?combat_source::handRule(right):nullptr;
    if(right && !rule)return 0;
    const uint32_t logical=5000u+(rule?rule->one_hand_motion:combat_source::kUnarmedOneHandMotion);
    for(const auto& m:combat_source::kPlayerMotions)if(m.weapon==left && m.logical_clip==logical)return m.clip;
    return 0;
}
inline SourceActionInputs equippedActionInputs(uint32_t weapon) {
    SourceActionInputs inputs;
    if(const auto* w=supportedEquipment(weapon))inputs.set(2,w->weapon_weight_rate);
    return inputs;
}
// Native RVA2dff70: each weight class has its own 0..1 cancel input.
// The discontinuities at 25% and 50%, and overload returning zero, are intentional.
inline bool compressedEquipmentLoad(float weight,float maximum,float* value) {
    if(!value || !std::isfinite(weight) || weight<0 || !std::isfinite(maximum) || maximum<=0)return false;
    using namespace combat_source;
    const float ratio=weight/maximum;
    if(!std::isfinite(ratio))return false;
    float v=0;
    if(ratio<=kEquipLoadLimit) {
        if(ratio>kEquipLoadMedium)v=(ratio-kEquipLoadMedium)/(kEquipLoadLimit-kEquipLoadMedium);
        else if(ratio>kEquipLoadLight) {
            const float width=kEquipLoadLimit-(kEquipLoadLight+kEquipLoadMedium);
            v=(ratio-width)/width;
        } else v=ratio/kEquipLoadLight;
    }
    *value=std::fmax(0.f,std::fmin(1.f,v));return true;
}
inline SourceActionInputs equippedActionInputs(uint32_t weapon,uint32_t shield,const CharacterStats& stats={}) {
    auto inputs=equippedActionInputs(weapon);
    float weight=combat_source::kKnightArmorWeight,value=0;
    const uint32_t items[]={weapon,shield};
    for(uint32_t id:items) {
        if(!id)continue;
        const auto* equipment=supportedEquipment(id);
        if(!equipment)return inputs; // no fabricated load for unsupported equipment
        weight+=equipment->weight;
    }
    if(compressedEquipmentLoad(weight,stats.maxEquipLoad(),&value))inputs.set(1,value);
    return inputs;
}
inline unsigned equipmentWeightClass(float weight,float maximum) {
    if(!std::isfinite(weight)||weight<0||!std::isfinite(maximum)||maximum<=0)return 0;
    const float ratio=weight/maximum;
    if(!std::isfinite(ratio))return 0;
    return ratio>combat_source::kEquipLoadLimit?4:ratio>combat_source::kEquipLoadMedium?3:
           ratio>combat_source::kEquipLoadLight?2:1;
}
inline float equippedWeight(const ProgressionState& state) {
    float weight=0;
    for(unsigned i=0;i<10;++i) {
        const uint32_t id=state.equipped(EquipmentSlot(i));if(!id)continue;
        if(i<4){const auto* e=supportedEquipment(id);if(e)weight+=e->weight;}
        else if(i<8){const auto* a=loadout_source::armor(id);if(a)weight+=a->weight;}
        else {const auto* r=loadout_source::ring(id);if(r && r->supported)weight+=r->weight;}
    }
    return weight;
}
inline float equippedMaxLoad(const ProgressionState& state) {
    float value=state.stats().maxEquipLoad();
    for(unsigned i=8;i<10;++i)if(const auto* r=loadout_source::ring(state.equipped(EquipmentSlot(i))))if(r->supported)value*=r->load;
    return value;
}
inline float applyEquippedHealthRates(const ProgressionState& state,float value) {
    for(unsigned i=8;i<10;++i)if(const auto* r=loadout_source::ring(state.equipped(EquipmentSlot(i))))if(r->supported)value*=r->hp;
    return value;
}
inline float equippedMaxHealth(const ProgressionState& state) {
    return applyEquippedHealthRates(state,state.stats().maxHealth());
}
inline unsigned equippedSourceMaxHealth(const ProgressionState& state) {
    return unsigned(applyEquippedHealthRates(state,float(state.stats().sourceHp())));
}
inline float equippedMaxStamina(const ProgressionState& state) {
    float value=float(state.stats().maxStamina());
    for(unsigned i=8;i<10;++i)if(const auto* r=loadout_source::ring(state.equipped(EquipmentSlot(i))))if(r->supported)value*=r->stamina;
    return value;
}
inline unsigned equippedWeightClass(const ProgressionState& state) {
    return equipmentWeightClass(equippedWeight(state),equippedMaxLoad(state));
}
inline SourceActionInputs equippedActionInputs(const ProgressionState& state) {
    auto inputs=equippedActionInputs(state.weapon());float value=0;
    if(compressedEquipmentLoad(equippedWeight(state),equippedMaxLoad(state),&value))inputs.set(1,value);
    return inputs;
}
inline unsigned equippedWeightClass(uint32_t weapon,uint32_t shield,const CharacterStats& stats={}) {
    float weight=combat_source::kKnightArmorWeight;
    const uint32_t items[]={weapon,shield};
    for(uint32_t id:items) {
        if(!id)continue;
        const auto* e=supportedEquipment(id);if(!e)return 0;
        weight+=e->weight;
    }
    return equipmentWeightClass(weight,stats.maxEquipLoad());
}
inline void applyKnightResources(uint32_t weapon,uint32_t shield,CombatSettings* settings,const CharacterStats& stats={}) {
    if(!settings)return;
    const unsigned cls=equippedWeightClass(weapon,shield,stats);
    if(!cls)return; // unsupported equipment cannot acquire a fabricated native profile
    settings->native_stamina=true;
    settings->native_regen=combat_source::kNativeStaminaRegen;
    settings->stamina_floor=float(combat_source::kStaminaMinimum);
    settings->source_movement_class=uint8_t(cls);
    settings->sprint_exhaustion_seconds=combat_source::kSprintExhaustionSeconds;
    settings->load_regen_scale=cls==4?combat_source::kOverloadStaminaRegen:cls==3?combat_source::kHeavyStaminaRegen:1.f;
    settings->source_poise=true;
}
inline void applyKnightResources(const ProgressionState& state,CombatSettings* settings) {
    if(!settings)return;
    const unsigned cls=equippedWeightClass(state);
    settings->native_stamina=true;settings->native_regen=combat_source::kNativeStaminaRegen;
    settings->stamina_floor=float(combat_source::kStaminaMinimum);
    settings->source_movement_class=uint8_t(cls);
    settings->sprint_exhaustion_seconds=combat_source::kSprintExhaustionSeconds;
    settings->load_regen_scale=cls==4?combat_source::kOverloadStaminaRegen:cls==3?combat_source::kHeavyStaminaRegen:1.f;
    settings->source_poise=true;
}
inline uint8_t sourceGuardAction(unsigned damage_level,unsigned guard_level) {
    return damage_level<12 && guard_level<5 ? combat_source::kGuardActions[guard_level][damage_level] : 0;
}
inline uint64_t equipmentDisplayMask(uint32_t weapon,uint32_t shield) {
    uint64_t mask=0x80000000u;
    const auto* w=supportedEquipment(weapon);const auto* s=supportedEquipment(shield);
    // A class-pack weapon has no c0000 mesh bit (kNoDisplayBit); it is drawn from its pack.
    if(w && !w->left && w->display_bit<64)mask|=1ull<<w->display_bit;
    if(s && s->left && s->display_bit<64)mask|=1ull<<s->display_bit;
    return mask;
}
inline uint64_t equipmentDisplayMask(const ProgressionState& state,bool hide_left=false) {
    uint64_t mask=equipmentDisplayMask(state.weapon(),hide_left?0:state.shield());
    for(unsigned i=0;i<4;++i) {const int bit=creation_source::armorBit(state.equipped(EquipmentSlot(i+4)));if(bit>=0)mask|=1ull<<bit;}
    return mask;
}
// The mesh-only shield pack (wp_a48): the shields whose mesh is not baked into c0000. Their clips
// stay in c0000, so the pack adds no clip to the player's view.
constexpr uint8_t kShieldPackGroup=48;
// Display mask of the class pack of `group` (wp_aNN.dsa, its own material bits, Equipment.pack_bit)
// for the equipped right weapon and left item: the bits of the items whose mesh that pack holds, with
// the enable bit; 0 when it holds neither (draw nothing from it). Items baked into c0000
// (kNoPackBit) never set a pack bit; pack items never set a c0000 bit (equipmentDisplayMask).
inline uint64_t packDisplayMask(uint8_t group,uint32_t right,uint32_t left) {
    if(!group)return 0;
    uint64_t mask=0;
    const auto* w=supportedEquipment(right);const auto* s=supportedEquipment(left);
    if(w && !w->left && w->pack_group==group && w->pack_bit<64)mask|=1ull<<w->pack_bit;
    if(s && s->left && s->pack_group==group && s->pack_bit<64)mask|=1ull<<s->pack_bit;
    return mask?mask|kCharacterMaskEnabled:0;
}
// The pack bit of a right-hand weapon held in the left hand (task 9): drawn by its own pack draw with
// the left-hand skin, never by packDisplayMask's right-hand draw.
inline uint64_t leftWeaponPackMask(uint8_t group,uint32_t left) {
    const auto* s=supportedEquipment(left);
    if(!group || !leftHandWeapon(s) || s->pack_group!=group || s->pack_bit>=64)return 0;
    return (1ull<<s->pack_bit)|kCharacterMaskEnabled;
}
// The c0000 display mask of a baked right-hand weapon held in the left hand: only its bit, drawn by a
// second c0000 draw with the left-hand skin (0 for a pack item, a shield or no item).
inline uint64_t leftWeaponDisplayMask(uint32_t left) {
    const auto* s=supportedEquipment(left);
    if(!leftHandWeapon(s) || s->pack_bit!=combat_source::kNoPackBit || s->display_bit>=64)return 0;
    return (1ull<<s->display_bit)|kCharacterMaskEnabled;
}
constexpr uint64_t equipmentAttachmentBits() {
    uint64_t bits=0;for(const auto& item:combat_source::kEquipment)if(item.display_bit<64)bits|=1ull<<item.display_bit;
    return bits;
}
// Existing NPC/cinematic instances borrowing the shared Knight assembly keep
// their original fixed outfit. Alternate player equipment must not leak through
// the legacy low-24-bit default mask when another attachment is converted.
inline uint32_t knightNpcDisplayMask(uint32_t source_mask) {
    (void)source_mask;
    return 0x8000000fu | (3u<<24);
}
struct EquippedAttack {
    bool supported=false; float damage=0,stamina=0; uint32_t behavior=0,attack=0;
    float source_physical=0; uint8_t attribute=4;
    float stamina_damage=0; bool unblockable=false;
    float poise_damage=0; uint8_t damage_level=0;
};
inline uint32_t equippedKnightAttackClip(uint32_t weapon,bool heavy,uint32_t current,bool chain,bool two_hand=false) {
    uint32_t previous=0;
    for(const auto& m:combat_source::kPlayerMotions)
        if(m.weapon==weapon && m.clip==current && m.logical_clip<5000 && (m.logical_clip>=4000)==two_hand){previous=m.logical_clip;break;}
    uint32_t logical=heavy ? (two_hand?4300u:3300u) : (two_hand?4000u:3000u);
    if(chain) {
        if(two_hand) {
            if(!heavy && (previous==4000 || previous==4002 || previous==4300 || previous==4301))logical=4001;
            else if(!heavy && (previous==4001 || previous==4310))logical=4002;
            else if(heavy && previous==4300)logical=4310;
            else if(heavy && (previous==4000 || previous==4001 || previous==4002))logical=4301;
        } else if(!heavy && (previous==3000 || previous==3002))logical=3001;
        else if(!heavy && previous==3001)logical=3002;
        else if(heavy)for(const auto& motion:combat_source::kPlayerMotions)
            if(motion.weapon==weapon && motion.logical_clip==3300 && motion.clip==current)logical=3301;
    }
    for(const auto& motion:combat_source::kPlayerMotions)
        if(motion.weapon==weapon && motion.logical_clip==logical)return motion.clip;
    return 0;
}
// hit: which attack behaviour of the clip (kPlayerMotions hit; 0 = the first or only one, 1 = the second
// of a two-behaviour heavy, task 10b). Every caller that passes no hit gets the row it always got.
inline EquippedAttack equippedKnightAttack(uint32_t weapon,uint32_t clip,const CharacterStats& stats={},bool two_hand=false,
                                           uint8_t hit=0) {
    const auto* w=supportedEquipment(weapon);
    // Lights share family 23; Broadsword heavies resolve family 53 and its full import.
    // Each weapon retains its own BehaviorParam/AtkParam. No sword attack for a bow.
    if(!supportedMelee(w))return {};
    const unsigned strength=two_hand?unsigned(stats.get(Attribute::Strength)*moveset_source::kTwoHandStrength):stats.get(Attribute::Strength);
    const float str=requirementFactor(w->required_strength,strength,
        1+w->strength_scaling*leveling_source::kScaling[std::min(99u,strength)]/100,
        moveset_source::kRequirementLimit,moveset_source::kRequirementTarget);
    const float dex=requirementFactor(w->required_dexterity,stats.get(Attribute::Dexterity),
        1+w->dexterity_scaling*stats.dexterityScaling()/100,
        moveset_source::kRequirementLimit,moveset_source::kRequirementTarget);
    const float rating=w->physical*combineRequirementFactors(str,dex);
    for(const auto& m:combat_source::kPlayerMotions)if(m.weapon==weapon && m.clip==clip && m.hit==hit) {
        // Left-hand rows (logical 5000+, task 9): one-handed only, never a right-hand clip.
        if(m.logical_clip>=5000 ? two_hand : (m.logical_clip>=4000)!=two_hand)return {};
        const float raw=rating*m.physical_correction/100+m.physical_add;
        return {true,raw,m.stamina,m.behavior,m.attack,raw,m.attribute,
                w->base_stamina*m.stamina_correction/100,m.unblockable,
                w->base_poise*m.poise_correction/100,m.damage_level};
    }
    return {};
}
// The kPlayerMotions row of one hit of a weapon's clip (hit 1 exists only on a two-behaviour clip).
inline const combat_source::PlayerMotion* playerMotionRow(uint32_t weapon,uint32_t clip,uint8_t hit) {
    for(const auto& m:combat_source::kPlayerMotions)if(m.weapon==weapon && m.clip==clip && m.hit==hit)return &m;
    return nullptr;
}
// TAE2 InvokeBulletBehavior of a player clip: Drake Sword a58_4300 (and its full imports
// 4301/4310) launches Bullet 1000 from c0000 dummy 1 at 1.233 s.
inline const combat_source::PlayerBullet* playerBullet(uint32_t weapon,uint32_t clip) {
    for(const auto& b:combat_source::kPlayerBullets)if(b.weapon==weapon && b.clip==clip)return &b;
    return nullptr;
}
// The bullet's AtkParam_Pc on the weapon's attack rating; the rating expression is the
// one equippedKnightAttack uses (kept separate so the melee path stays untouched).
inline EquippedAttack equippedKnightBullet(uint32_t weapon,uint32_t clip,const CharacterStats& stats={},bool two_hand=false) {
    const auto* w=supportedEquipment(weapon);
    const auto* b=playerBullet(weapon,clip);
    if(!w || !b || w->left || w->motion!=23 || (b->logical_clip>=4000)!=two_hand)return {};
    const unsigned strength=two_hand?unsigned(stats.get(Attribute::Strength)*moveset_source::kTwoHandStrength):stats.get(Attribute::Strength);
    const float str=requirementFactor(w->required_strength,strength,
        1+w->strength_scaling*leveling_source::kScaling[std::min(99u,strength)]/100,
        moveset_source::kRequirementLimit,moveset_source::kRequirementTarget);
    const float dex=requirementFactor(w->required_dexterity,stats.get(Attribute::Dexterity),
        1+w->dexterity_scaling*stats.dexterityScaling()/100,
        moveset_source::kRequirementLimit,moveset_source::kRequirementTarget);
    const float raw=w->physical*combineRequirementFactors(str,dex)*b->physical_correction/100+b->physical_add;
    return {true,raw,0,b->behavior,b->attack,raw,b->attribute,
            w->base_stamina*b->stamina_correction/100,b->unblockable,
            w->base_poise*b->poise_correction/100,b->damage_level};
}
// Fixed Knight + supported Standard Arrow. Both the HUD and emitted shot use this
// same default native requirement factor; later damage modifiers remain separate.
inline EquippedAttack equippedKnightArrow(uint32_t weapon,uint32_t ammo,const CharacterStats& stats={}) {
    const auto* w=supportedEquipment(weapon);
    const auto* arrow=bow_source::ammo(ammo);
    if(!w || weapon!=bow_source::kWeapon || !arrow)return {};
    const float str=requirementFactor(w->required_strength,unsigned(stats.get(Attribute::Strength))*3/2,
        1+w->strength_scaling*leveling_source::kScaling[std::min(99u,unsigned(stats.get(Attribute::Strength))*3/2)]/100,bow_source::kReqLimit,bow_source::kReqTarget);
    const float dex=requirementFactor(w->required_dexterity,stats.get(Attribute::Dexterity),
        1+w->dexterity_scaling*stats.dexterityScaling()/100,bow_source::kReqLimit,bow_source::kReqTarget);
    const float raw=(w->physical+arrow->physical)*combineRequirementFactors(str,dex)*
                    arrow->correction/100+arrow->add;
    return {true,raw,bow_source::kStamina,arrow->behavior,arrow->attack,raw,
            arrow->attribute,arrow->stamina_damage,arrow->unblockable};
}
inline void applyKnightGuard(uint32_t shield,CombatSettings* settings,const CharacterStats& stats={},bool two_hand=false) {
    if(!settings)return;
    const auto* s=supportedEquipment(shield);
    // One-handed, a left weapon guards like a shield with its own enableGuard and guard rows.
    if(s && (two_hand ? !supportedMelee(s) : !leftHandItem(s)))s=nullptr;
    settings->physical_guard_fraction=s && s->can_guard ? s->block/100 : 0;
    settings->block_stamina_per_damage=s && s->can_guard ? 1-s->stability/100 : 1;
    settings->source_guard_level=s && s->can_guard ? s->guard_level : 0;
    settings->source_guard_motion=s && s->can_guard ? s->guard_motion : 0;
    settings->source_guard_weapon_motion=s && s->can_guard ? s->motion : 0;
    settings->source_guard_requirements_met=s && s->can_guard &&
        (two_hand?unsigned(stats.get(Attribute::Strength)*moveset_source::kTwoHandStrength):stats.get(Attribute::Strength))>=s->required_strength && stats.get(Attribute::Dexterity)>=s->required_dexterity;
    for(unsigned i=0;i<4;++i)settings->source_guard[i]=s && s->can_guard ? s->guard[i]/100 : 0;
}
inline void applyKnightArmor(const ProgressionState& state,CombatSettings* settings,float hp_fraction=1.f) {
    if(!settings)return;
    settings->poise_max=0;
    float recovery_scale=1;
    float natural[4];
    for(unsigned i=0;i<4;++i)natural[i]=state.stats().naturalDefense(i,state.humanity());
    for(unsigned i=0;i<7;++i)settings->source_defense[i]=natural[i<4?0:i-3];
    for(unsigned slot=4;slot<8;++slot)
        if(const auto* armor=loadout_source::armor(state.equipped(EquipmentSlot(slot)))) {
            for(unsigned i=0;i<7;++i)settings->source_defense[i]+=armor->defense[i];
            settings->poise_max+=armor->poise;
            recovery_scale*=1+armor->recovery;
        }
    // Resident SpEffect of each held weapon (Drake Sword 6810: +15 magic/fire defense),
    // added before the ring rates.
    const uint32_t held[2]={state.weapon(),state.shield()};
    for(unsigned hand=0;hand<2;++hand)if(const auto* w=supportedEquipment(held[hand]))if(!hand || held[1]!=held[0])
        for(unsigned i=0;i<7;++i)settings->source_defense[i]+=w->resident_defense[i];
    for(unsigned slot=8;slot<10;++slot)if(const auto* r=loadout_source::ring(state.equipped(EquipmentSlot(slot)))) {
        if(!r->supported || (r->condition>=0 && hp_fraction*100.f>r->condition))continue;
        for(unsigned i=0;i<7;++i)settings->source_defense[i]*=r->defense[i<4?0:i-3];
    }
    settings->poise_recovery=combat_source::kPoiseRecoverySeconds*recovery_scale;
}
inline float sourcePlayerDamage(float physical,unsigned attribute,uint32_t entity,float fallback) {
    const auto* npc=sourceNpcVariant(entity);
    return npc ? damageAfterDefense(physical,npc->defense[physicalDefenseIndex(attribute)]) : fallback;
}
inline HitInfo sourceNpcHit(uint32_t attack,Vec3 from,float scale=kNpcPhysicalScale,const CombatSettings* defense=nullptr,uint32_t entity=0) {
    HitInfo h;h.from=from;
    const auto* a=sourceNpcAttack(attack,entity);
    if(!a)return h;
    const float raw[4]={a->physical,a->magic,a->fire,a->lightning};
    h.blocked_damage=0;
    for(unsigned i=0;i<4;++i) {
        const unsigned index=i==0 ? physicalDefenseIndex(a->attribute) : i+3;
        const float damage=(defense ? damageAfterDefense(raw[i],defense->source_defense[index]) : raw[i])*scale;
        h.damage+=damage;
        h.blocked_damage+=damage*(1-(defense ? defense->source_guard[i] : 0));
    }
    h.unblockable=a->unblockable;
    h.source_damage_level=int8_t(a->damage_level);
    h.stamina_damage=a->stamina;h.poise_damage=a->poise;
    if(defense && defense->native_stamina)h.guard_action=int8_t(sourceGuardAction(a->damage_level,defense->source_guard_level));
    return h;
}
// The same receiving kernel for an AtkParam_Npc row that sourceNpcAttack does not index (the Bell
// Gargoyle breath rows of bell_gargoyle_source::kBreath). Same arithmetic as the id overload above,
// which stays untouched so its callers keep their code.
inline HitInfo sourceNpcHit(const combat_source::NpcAttack& a,Vec3 from,float scale=kNpcPhysicalScale,const CombatSettings* defense=nullptr) {
    HitInfo h;h.from=from;
    const float raw[4]={a.physical,a.magic,a.fire,a.lightning};
    h.blocked_damage=0;
    for(unsigned i=0;i<4;++i) {
        const unsigned index=i==0 ? physicalDefenseIndex(a.attribute) : i+3;
        const float damage=(defense ? damageAfterDefense(raw[i],defense->source_defense[index]) : raw[i])*scale;
        h.damage+=damage;
        h.blocked_damage+=damage*(1-(defense ? defense->source_guard[i] : 0));
    }
    h.unblockable=a.unblockable;
    h.source_damage_level=int8_t(a.damage_level);
    h.stamina_damage=a.stamina;h.poise_damage=a.poise;
    if(defense && defense->native_stamina)h.guard_action=int8_t(sourceGuardAction(a.damage_level,defense->source_guard_level));
    return h;
}
} // namespace ds::gameplay
