#pragma once
#include "equipment_source_tables.h"
#include "npc_source.h"
#include <algorithm>
#include "defense_model.h"
#include "equipment_stats.h"
#include "loadout_source_tables.h"
#include "../ai/hearing_source_tables.h"
#include "../progression/bonfire_source_tables.h"
#include "equipment_resolve.h"
#include "moveset_source_tables.h"
#include "../character/bow_source_tables.h"
#include "../character/magic_source_tables.h"
#include "../progression/effect_source_tables.h"
#include "../character/player_appearance.h"
#include "../character/character_controller.h"
#include "../character/action_windows.h"
#include "../character/combat_chords.h"
#include "../progression/progression_state.h"

namespace ds::gameplay {
// Legacy unsupported targets keep the old scale; source-bound NPC HP uses defended source AR.
constexpr float kPlayerPhysicalScale=34.0f/82.0f;
// Source NPC HP stays native; player HP remains the accepted 0..100 interface.
constexpr float kNpcPhysicalScale=100.0f/combat_source::kKnightSourceHp;
// Every right-hand melee motion group; kEquipment (generated from weapon_class_source.ENABLED_GROUPS)
// decides which weapons exist.
inline bool supportedMelee(const combat_source::Equipment* w) {
    if(!w || w->left)return false;
    switch(w->motion) {
        case 20: case 23: case 25: case 26: case 27: case 28: case 29: case 30: case 32: case 33: case 35: case 36: case 38: case 42: case 43:
            return true;
        default: return false;
    }
}
// A right-hand melee weapon the original lets the left hand hold (EquipParamWeapon
// leftHandEquipable, kHandRules). Shields are left items by their own row (Equipment.left).
inline bool leftHandWeapon(const combat_source::Equipment* w) {
    const auto* rule=w?equipmentHandRule(w->id):nullptr;
    return supportedMelee(w) && rule && rule->left_hand;
}
// The launcher of a bow or crossbow (any upgrade level), else null.
inline const bow_source::Launcher* rangedWeapon(uint32_t item) {return bow_source::launcher(weaponBase(item));}
inline bool heldBow(uint32_t item) {const auto* l=rangedWeapon(item);return l && l->bow;}
// A crossbow fires from either hand (ESD chr/c0000 1:72 fires the left one). A bow is drawn with both hands
// from the right slot only: the port has no two-handed stance of the left weapon.
inline bool leftHandCrossbow(const combat_source::Equipment* e) {
    const auto* l=e?bow_source::launcher(e->id):nullptr;const auto* rule=e?equipmentHandRule(e->id):nullptr;
    return l && !l->bow && rule && rule->left_hand;
}
inline bool leftHandItem(const combat_source::Equipment* e) {return e && (e->left || leftHandWeapon(e) || leftHandCrossbow(e));}
// Held in both hands, a weapon blocks with its own guard rows. enableGuard is the left hand's alone ("guards on L1 when in
// the left hand"), so daggers and whips guard here too: PadManipulator slot 8 (SHA-256 7316a495..., RVA 0x397260, KB
// gameplay_semantics 66) asks for the guard whenever two hands hold the weapon, and ESD chr/c0000 1:0 answers with a guard
// state for every category but bows and crossbows (44..46). Caestus and claws have no two-handed stance (bothHandEquipable).
inline bool twoHandGuard(const combat_source::Equipment* w) {
    const auto* rule=w?equipmentHandRule(w->id):nullptr;
    return supportedMelee(w) && rule && rule->two_hand;
}
// The clips of that guard. With both hands on the weapon the game asks for guard category 0 (native 0x324070, KB
// gameplay_semantics) and plays the clips of the weapon's stance: family wepmotionBothHandId. Only a shield keeps its own
// category; its stance has no guard of its own. Pack kTwoHandGuardPack + stance holds them. 0: no such guard.
constexpr uint8_t kTwoHandGuardPack=233;
inline uint8_t twoHandGuardStance(const combat_source::Equipment* w) {
    if(!twoHandGuard(w))return 0;
    const uint8_t stance=equipmentHandRule(w->id)->two_hand_stance;
    return stance==10 || stance==12 || stance==13?stance:0;
}
// The right weapon can be held in both hands by the stance switch: the melee weapons above and crossbows.
inline bool twoHandStance(const combat_source::Equipment* e) {
    const auto* l=e?bow_source::launcher(e->id):nullptr;
    return twoHandGuard(e) || (l && !l->bow);
}
// The launcher ready to fire, in the right hand or else in the left one, and the attack rating of its shot.
struct HeldLauncher {const bow_source::Launcher* launcher=nullptr;uint32_t item=0;bool left=false;};
inline HeldLauncher heldLauncher(const ProgressionState& state) {
    if(const auto* l=rangedWeapon(state.weapon()))return {l,state.weapon(),false};
    if(const auto* l=rangedWeapon(state.shield()))return {l,state.shield(),true};
    return {};
}
// The animated model of a weapon that bends (bow, crossbow, whip): chars/c0000/we_<model>.dsa. 0: a rigid weapon,
// whose mesh is in c0000 or in its class pack.
inline uint16_t weaponRigModel(uint32_t item) {
    const auto* e=supportedEquipment(item);
    return e && (e->motion==combat_source::kWhipMotion || bow_source::launcher(e->id))?e->model:uint16_t(0);
}
inline LeftHandRules leftHandRules(uint32_t item) {
    const auto* e=supportedEquipment(item);
    if(!leftHandWeapon(e))return {};
    return {true,e->can_guard,equipmentHandRule(item)->parry};
}
// ESD chr/c0000 1:55 plays 5000 + GetEquipWeaponCategory(2): one-handed, the RIGHT active weapon's
// wepmotionOneHandId (DSR 0x3571B0, KB gameplay_semantics 65; Fists for an empty right hand). The
// source clip of that offset from the left weapon's rows, 0 without one (left-hand-unsupported).
inline uint32_t leftAttackClip(uint32_t left,uint32_t right) {
    const auto* weapon=supportedEquipment(left);
    if(!leftHandWeapon(weapon))return 0;
    const auto* rule=right?equipmentHandRule(right):nullptr;
    if(right && !rule)return 0;
    const uint32_t logical=5000u+(rule?rule->one_hand_motion:combat_source::kUnarmedOneHandMotion);
    for(const auto& m:combat_source::playerMotions(weapon))if(m.logical_clip==logical)return m.clip;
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
        else if(i<8){const auto* a=supportedArmor(id);if(a)weight+=a->weight;}
        else {const auto* r=loadout_source::ring(id);if(r)weight+=r->weight;}
    }
    return weight;
}
// Calls f(effect) for the source effect of every worn armor piece and ring, in slot order.
// hp_fraction: current HP share, for the effects that work only at low HP.
template<typename F>
inline void forEachWornEffect(const ProgressionState& state,float hp_fraction,F&& f) {
    for(unsigned i=4;i<10;++i) {
        const uint32_t id=state.equipped(EquipmentSlot(i));
        uint8_t worn=0;
        if(i<8) {if(const auto* a=id?supportedArmor(id):nullptr)worn=a->worn;}
        else if(const auto* r=loadout_source::ring(id))worn=r->worn;
        if(!worn)continue;
        const auto& effect=loadout_source::kEffects[worn];
        if(effect.condition<0 || hp_fraction*100.f<=effect.condition)f(effect);
    }
}
inline float equippedMaxLoad(const ProgressionState& state) {
    float value=state.stats().maxEquipLoad();
    forEachWornEffect(state,1.f,[&](const loadout_source::Effect& e){value*=e.load;});
    return value;
}
inline float applyEquippedHealthRates(const ProgressionState& state,float value) {
    forEachWornEffect(state,1.f,[&](const loadout_source::Effect& e){value*=e.hp;});
    if(state.flag(bonfire_source::kCurseFlag))value*=ailment_source::kHalfLife;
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
    forEachWornEffect(state,1.f,[&](const loadout_source::Effect& e){value*=e.stamina;});
    return value;
}
// A chest piece of a loud material, and the rings that make no sound (native armor scalar 0x622630, effect cut 0x402FB0).
inline float equippedNoise(const ProgressionState& state) {
    float value=1;
    if(const auto* chest=supportedArmor(state.equipped(EquipmentSlot::Chest)))
        for(uint32_t id:hearing_source::kLoudArmorPieces)if(id==chest->id)value*=hearing_source::kLoudArmor;
    unsigned cut=0;
    for(const auto& ring:hearing_source::kQuietRings)
        if(state.equipped(EquipmentSlot::Ring1)==ring.ring || state.equipped(EquipmentSlot::Ring2)==ring.ring)cut=std::max<unsigned>(cut,ring.cut);
    return value*(1-float(std::min(cut,100u))*.01f);
}
// Enemies see a wearer of the Ring of Fog from this share of their eye distance: the greatest cut counts (native 0x402EF0).
inline float equippedSight(const ProgressionState& state) {
    unsigned cut=0;
    for(const auto slot:{EquipmentSlot::Ring1,EquipmentSlot::Ring2})
        if(const auto* ring=loadout_source::ring(state.equipped(slot)))cut=std::max<unsigned>(cut,ring->sight);
    return 1-float(std::min(cut,100u))*.01f;
}
inline bool wearsRing(const ProgressionState& state,uint32_t ring) {
    return state.equipped(EquipmentSlot::Ring1)==ring || state.equipped(EquipmentSlot::Ring2)==ring;
}
// Range factor of a shot: the launcher's (weapon bowDistRate + 100) / 100 plus the Hawk Ring's bowDistRate / 100
// (native 0x402D80, 0x4296C0, 0x2E05E0: Bullet.dist x that sum).
inline float equippedBowRange(const ProgressionState& state,float launcher_range) {
    return launcher_range+(wearsRing(state,loadout_source::kBowRangeRing)?loadout_source::kBowRangeRate:0.f);
}
// Every blow of a backstab or a riposte with the Hornet Ring (loadout_source::kCriticalRate).
inline float equippedCriticalRate(const ProgressionState& state) {
    return wearsRing(state,loadout_source::kCriticalRing)?loadout_source::kCriticalRate:1.f;
}
// Souls of a kill (SpEffectParam soulRate of the worn pieces).
inline float equippedSoulRate(const ProgressionState& state) {
    float value=1;
    forEachWornEffect(state,1.f,[&](const loadout_source::Effect& e){value*=e.souls;});
    return value;
}
// Attunement slots the worn pieces add to CharacterStats::attunementSlots.
inline unsigned equippedAttunementSlots(const ProgressionState& state) {
    int value=0;
    forEachWornEffect(state,1.f,[&](const loadout_source::Effect& e){value+=e.slots;});
    return unsigned(std::max(0,value));
}
// Attack rate of a spell the worn pieces give (which flag names pyromancies is unknown: they get none).
inline float equippedSpellRate(const ProgressionState& state,uint8_t school,float hp_fraction) {
    float value=1;
    if(school==magic_source::kSorcery || school==magic_source::kMiracle)
        forEachWornEffect(state,hp_fraction,[&](const loadout_source::Effect& e){value*=school==magic_source::kMiracle?e.miracle:e.sorcery;});
    return value;
}
// Stamina per second added to the base recovery: native 0x35F640 adds the sum of staminaRecoverChangeSpeed
// of every active effect (worn pieces and the residents of the held weapons).
inline float equippedStaminaRecovery(const ProgressionState& state) {
    float value=0;
    forEachWornEffect(state,1.f,[&](const loadout_source::Effect& e){value+=e.regen;});
    const uint32_t held[2]={state.weapon(),state.shield()};
    for(unsigned hand=0;hand<2;++hand)if(const auto* w=supportedEquipment(held[hand]))
        if(!hand || held[1]!=held[0])value+=w->stamina_recovery;
    return value;
}
// What the attacker adds to a weapon's rating: humanity for the weapons that scale with it, and the
// worn attack rates. Taken when the swing starts. wear: the state of the weapon itself (durability.h), which its rating
// and its stamina attack are multiplied by (native 0x35E730, 0x35E8F0).
struct AttackModifiers { unsigned humanity=0; float rate=1,wear=1; };
inline AttackModifiers attackModifiers(const ProgressionState& state,float hp_fraction,uint32_t weapon) {
    AttackModifiers m;m.humanity=state.humanity();m.wear=state.wearFactor(ItemKind::Weapon,weapon);
    forEachWornEffect(state,hp_fraction,[&](const loadout_source::Effect& e){m.rate*=e.attack;});
    return m;
}
inline unsigned equippedWeightClass(const ProgressionState& state) {
    return equipmentWeightClass(equippedWeight(state),equippedMaxLoad(state));
}
// The class of the rolls and the backstep: kNimbleRolls, MoveParam row 16, for a light wearer of the Dark Wood Grain Ring
// (native 0x2DFF10, its class 0). Walks and runs of row 16 are those of class 1.
constexpr unsigned kNimbleRollClass=5,kOverloadedClass=4;
inline unsigned equippedRollClass(const ProgressionState& state) {
    const unsigned weight=equippedWeightClass(state);
    return weight==1 && wearsRing(state,loadout_source::kNimbleRing)?kNimbleRollClass:weight;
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
    settings->native_stamina=true;settings->native_regen=combat_source::kNativeStaminaRegen+equippedStaminaRecovery(state);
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
    for(unsigned i=0;i<4;++i) {const int bit=creation_source::armorBit(protectorBase(state.equipped(EquipmentSlot(i+4))));if(bit>=0)mask|=1ull<<bit;}
    return mask;
}
// Which body meshes the worn armor replaces and hides, for playerAppearanceMask and armorPackMask.
inline WornArmor equippedArmor(const ProgressionState& state) {
    uint32_t armor[4];for(unsigned i=0;i<4;++i)armor[i]=state.equipped(EquipmentSlot(i+4));
    return wornArmor(armor,4);
}
// The mesh-only shield pack (wp_a48): the shields whose mesh is not baked into c0000. Their clips
// stay in c0000, so the pack adds no clip to the player's view.
constexpr uint8_t kShieldPackGroup=48,kGreatshieldPackGroup=47;
// The Skull Lantern (EquipParamWeapon.lanternWep), held like a small shield: it lights while it is raised, as TAE flag
// 85 of the guard clips tells ChrLanternSlot (RVA 0x32E076, 0x3BB8F0), from c0000's dummy 201 on L_Weapon.
constexpr uint32_t kSkullLantern=1396000;
constexpr float kLanternDummy[3]={.7352068f,1.3377775f,-.1152993f};
inline bool lanternRaised(uint32_t left,bool guarding) { return guarding && weaponBase(left)==kSkullLantern; }
// Display mask of the class pack of `group` (wp_aNN.dsa, its own material bits, Equipment.pack_bit)
// for the equipped right weapon and left item: the bits of the items whose mesh that pack holds, with
// the enable bit; 0 when it holds neither (draw nothing from it). Items baked into c0000
// (kNoPackBit) never set a pack bit; pack items never set a c0000 bit (equipmentDisplayMask).
// Catalysts have no Equipment row: their meshes and the spell cast clips live in the catalyst pack
// wp_a41 (magic_source::kCatalystPackGroup). The mesh sits on R_Weapon; a catalyst in the left hand
// draws it on the left-hand skin (leftWeaponPackMask), like a right-hand weapon held there.
inline uint8_t catalystPackBit(uint32_t item) {
    const auto* c=magic_source::catalyst(item);
    return c && c->pack_bit<64?c->pack_bit:combat_source::kNoPackBit;
}
inline uint64_t packDisplayMask(uint8_t group,uint32_t right,uint32_t left) {
    if(!group)return 0;
    if(group==magic_source::kCatalystPackGroup) {
        const uint8_t bit=catalystPackBit(right);
        return bit<64?(1ull<<bit)|kCharacterMaskEnabled:0;
    }
    uint64_t mask=0;
    const auto* w=supportedEquipment(right);const auto* s=supportedEquipment(left);
    if(w && !w->left && w->pack_group==group && w->pack_bit<64)mask|=1ull<<w->pack_bit;
    if(s && s->left && s->pack_group==group && s->pack_bit<64)mask|=1ull<<s->pack_bit;
    return mask?mask|kCharacterMaskEnabled:0;
}
// The pack bit of a right-hand weapon held in the left hand (task 9): drawn by its own pack draw with
// the left-hand skin, never by packDisplayMask's right-hand draw.
inline uint64_t leftWeaponPackMask(uint8_t group,uint32_t left) {
    if(group && group==magic_source::kCatalystPackGroup) {
        const uint8_t bit=catalystPackBit(left);
        return bit<64?(1ull<<bit)|kCharacterMaskEnabled:0;
    }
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
    float element[3]={0,0,0};   // magic, fire, lightning, before the target's defense
    float total() const { return source_physical+element[0]+element[1]+element[2]; }  // the menus' rating
};
// The clip a weapon plays for a logical one (3000, 4300, ... of its motion group), 0 without it.
inline uint32_t equippedMotionClip(uint32_t weapon,uint32_t logical) {
    for(const auto& m:combat_source::playerMotions(supportedEquipment(weapon)))if(m.logical_clip==logical)return m.clip;
    return 0;
}
// The strength a hand mode gives and whether the character meets every requirement of a weapon.
inline unsigned effectiveStrength(const CharacterStats& stats,bool two_hand) {
    return two_hand?unsigned(stats.get(Attribute::Strength)*moveset_source::kTwoHandStrength):stats.get(Attribute::Strength);
}
inline bool meetsRequirements(const combat_source::Equipment& w,const CharacterStats& stats,bool two_hand) {
    return effectiveStrength(stats,two_hand)>=w.required_strength && stats.get(Attribute::Dexterity)>=w.required_dexterity &&
           stats.get(Attribute::Intelligence)>=w.required_intelligence && stats.get(Attribute::Faith)>=w.required_faith;
}
// Humanity factor of a weapon that scales with it (isLuckCorrect), native 0x2D9350: it multiplies all
// four channels.
inline float humanityFactor(unsigned humanity) {
    const float h=float(std::min(99u,humanity));
    return h<1?1.f:h<3?1.05f+(h-1)*.025f:h<10?1.1f+(h-3)*.015714284f:1.21f;
}
// Attack rating per channel: physical, magic, fire, lightning (native 0x2D81B0). Physical scales with
// strength and dexterity, the three elements with intelligence and faith; an unmet requirement caps
// its group at the lower factor.
struct WeaponRating { float channel[4]={0,0,0,0}; };
inline WeaponRating weaponRating(const combat_source::Equipment& w,const CharacterStats& stats,bool two_hand,
                                 const AttackModifiers& modifiers={}) {
    const unsigned strength=effectiveStrength(stats,two_hand);
    auto factor=[&](unsigned required,unsigned actual,float scaling) {
        return requirementFactor(required,actual,1+scaling*weaponScaling(w,actual)/100,
                                 moveset_source::kRequirementLimit,moveset_source::kRequirementTarget);
    };
    const float common=(w.humanity?humanityFactor(modifiers.humanity):1.f)*modifiers.rate*modifiers.wear;
    WeaponRating r;
    r.channel[0]=w.physical*combineRequirementFactors(factor(w.required_strength,strength,w.strength_scaling),
        factor(w.required_dexterity,stats.get(Attribute::Dexterity),w.dexterity_scaling))*common;
    if(w.element[0]>0 || w.element[1]>0 || w.element[2]>0) {
        const float mental=combineRequirementFactors(
            factor(w.required_intelligence,stats.get(Attribute::Intelligence),w.magic_scaling),
            factor(w.required_faith,stats.get(Attribute::Faith),w.faith_scaling));
        for(unsigned i=0;i<3;++i)r.channel[i+1]=w.element[i]*mental*common;
    }
    return r;
}
inline uint32_t equippedKnightAttackClip(uint32_t weapon,bool heavy,uint32_t current,bool chain,bool two_hand=false) {
    uint32_t previous=0;
    const auto motions=combat_source::playerMotions(supportedEquipment(weapon));
    for(const auto& m:motions)
        if(m.clip==current && m.logical_clip<5000 && (m.logical_clip>=4000)==two_hand){previous=m.logical_clip;break;}
    uint32_t logical=heavy ? (two_hand?4300u:3300u) : (two_hand?4000u:3000u);
    if(chain) {
        if(two_hand) {
            if(!heavy && (previous==4000 || previous==4002 || previous==4300 || previous==4301))logical=4001;
            else if(!heavy && (previous==4001 || previous==4310))logical=4002;
            else if(heavy && previous==4300)logical=4310;
            else if(heavy && (previous==4000 || previous==4001 || previous==4002))logical=4301;
        } else if(!heavy && (previous==3000 || previous==3002))logical=3001;
        else if(!heavy && previous==3001)logical=3002;
        else if(heavy)for(const auto& motion:motions)
            if(motion.logical_clip==3300 && motion.clip==current)logical=3301;
    }
    for(const auto& motion:motions)
        if(motion.logical_clip==logical)return motion.clip;
    return 0;
}
// hit: which attack behaviour of the clip (kPlayerMotions hit; 0 = the first or only one, 1 = the second
// of a two-behaviour heavy, task 10b). Every caller that passes no hit gets the row it always got.
inline EquippedAttack equippedKnightAttack(uint32_t weapon,uint32_t clip,const CharacterStats& stats={},bool two_hand=false,
                                           uint8_t hit=0,const AttackModifiers& modifiers={}) {
    const auto* w=supportedEquipment(weapon);
    // Lights share family 23; Broadsword heavies resolve family 53 and its full import.
    // Each weapon retains its own BehaviorParam/AtkParam. No sword attack for a bow.
    if(!supportedMelee(w))return {};
    for(const auto& m:combat_source::playerMotions(w))if(m.clip==clip && m.hit==hit) {
        // Left-hand rows (logical 5000+, task 9): one-handed only, never a right-hand clip.
        if(m.logical_clip>=5000 ? two_hand : (m.logical_clip>=4000)!=two_hand)return {};
        const auto rating=weaponRating(*w,stats,two_hand,modifiers);
        const float raw=rating.channel[0]*m.physical_correction/100+m.physical_add;
        // Every AtkParam_Pc row has one correction for its four channels (checked by the generator).
        return {true,raw,float(m.stamina),m.behavior,m.attack,raw,m.attribute,
                w->base_stamina*modifiers.wear*m.stamina_correction/100,m.unblockable,
                w->base_poise*m.poise_correction/100,m.damage_level,
                {rating.channel[1]*m.physical_correction/100,rating.channel[2]*m.physical_correction/100,
                 rating.channel[3]*m.physical_correction/100}};
    }
    return {};
}
// The kPlayerMotions row of one hit of a weapon's clip (hit 1 exists only on a two-behaviour clip).
inline const combat_source::PlayerMotion* playerMotionRow(uint32_t weapon,uint32_t clip,uint8_t hit) {
    for(const auto& m:combat_source::playerMotions(supportedEquipment(weapon)))if(m.clip==clip && m.hit==hit)return &m;
    return nullptr;
}
// TAE2 InvokeBulletBehavior of a player clip: Drake Sword a58_4300 (and its full imports
// 4301/4310) launches Bullet 1000 from c0000 dummy 1 at 1.233 s.
inline const combat_source::PlayerBullet* playerBullet(uint32_t weapon,uint32_t clip) {
    for(const auto& b:combat_source::kPlayerBullets)if(b.weapon==weaponBase(weapon) && b.clip==clip)return &b;
    return nullptr;
}
// The bullet's AtkParam_Pc on the weapon's attack rating.
inline EquippedAttack equippedKnightBullet(uint32_t weapon,uint32_t clip,const CharacterStats& stats={},bool two_hand=false,
                                           const AttackModifiers& modifiers={}) {
    const auto* w=supportedEquipment(weapon);
    const auto* b=playerBullet(weapon,clip);
    if(!supportedMelee(w) || !b || (b->logical_clip>=4000)!=two_hand)return {};
    const auto rating=weaponRating(*w,stats,two_hand,modifiers);
    const float raw=rating.channel[0]*b->physical_correction/100+b->physical_add;
    return {true,raw,0,b->behavior,b->attack,raw,b->attribute,
            w->base_stamina*modifiers.wear*b->stamina_correction/100,b->unblockable,
            w->base_poise*b->poise_correction/100,b->damage_level,
            {rating.channel[1]*b->physical_correction/100,rating.channel[2]*b->physical_correction/100,
             rating.channel[3]*b->physical_correction/100}};
}
// The bow with an arrow or the crossbow with a bolt: the ammunition's damage joins the weapon's before its scaling.
// Both the HUD and the emitted shot use this rating; later damage modifiers remain separate.
inline EquippedAttack equippedKnightArrow(uint32_t weapon,uint32_t ammo,const CharacterStats& stats={},
                                          const AttackModifiers& modifiers={},bool two_hand=true) {
    const auto* w=supportedEquipment(weapon);
    const auto* arrow=bow_source::ammo(ammo);
    const auto* l=bow_source::launcher(weaponBase(weapon));
    if(!w || !l || !arrow || arrow->kind!=l->ammo)return {};
    auto shot=*w;shot.physical+=arrow->physical;
    for(unsigned i=0;i<3;++i)shot.element[i]+=arrow->element[i];
    const auto rating=weaponRating(shot,stats,two_hand,modifiers);
    const float raw=rating.channel[0]*arrow->correction/100;
    return {true,raw,l->stance[0].stamina,arrow->behavior,arrow->attack,raw,
            arrow->attribute,w->base_stamina*modifiers.wear+arrow->stamina,arrow->unblockable,
            w->base_poise+arrow->poise,arrow->damage_level,
            {rating.channel[1]*arrow->correction/100,rating.channel[2]*arrow->correction/100,
             rating.channel[3]*arrow->correction/100}};
}
// wear: the state of what guards scales the damage it keeps away (native 0x35EDF0), not its stability.
inline void applyKnightGuard(uint32_t shield,CombatSettings* settings,const CharacterStats& stats={},bool two_hand=false,float wear=1) {
    if(!settings)return;
    const auto* s=supportedEquipment(shield);
    // One-handed, a left weapon guards like a shield with its own enableGuard and guard rows.
    if(s && !(two_hand ? twoHandGuard(s) : leftHandItem(s) && s->can_guard))s=nullptr;
    settings->physical_guard_fraction=s ? s->block*wear/100 : 0;
    settings->block_stamina_per_damage=s ? 1-s->stability/100 : 1;
    settings->source_guard_level=s ? s->guard_level : 0;
    settings->source_guard_motion=s ? s->guard_motion : 0;
    settings->source_guard_weapon_motion=s ? s->motion : 0;
    settings->source_guard_two_handed=two_hand;
    settings->source_guard_requirements_met=s &&
        (two_hand?unsigned(stats.get(Attribute::Strength)*moveset_source::kTwoHandStrength):stats.get(Attribute::Strength))>=s->required_strength && stats.get(Attribute::Dexterity)>=s->required_dexterity;
    for(unsigned i=0;i<4;++i)settings->source_guard[i]=s ? s->guard[i]*wear/100 : 0;
}
inline void applyKnightArmor(const ProgressionState& state,CombatSettings* settings,float hp_fraction=1.f) {
    if(!settings)return;
    settings->poise_max=0;
    float recovery_scale=1;
    float natural[4];
    for(unsigned i=0;i<4;++i)natural[i]=state.stats().naturalDefense(i,state.humanity());
    for(unsigned i=0;i<7;++i)settings->source_defense[i]=natural[i<4?0:i-3];
    for(unsigned slot=4;slot<8;++slot)
        if(const auto* armor=supportedArmor(state.equipped(EquipmentSlot(slot)))) {
            // The state of a piece scales its defences and its poise (native 0x35A380, 0x360290).
            const float wear=state.wearFactor(ItemKind::Protector,state.equipped(EquipmentSlot(slot)));
            for(unsigned i=0;i<7;++i)settings->source_defense[i]+=armor->defense[i]*wear;
            settings->poise_max+=armor->poise*wear;
            recovery_scale*=1+armor->recovery;
        }
    // Resident SpEffect of each held weapon (Drake Sword 6810: +15 magic/fire defense),
    // added before the ring rates.
    const uint32_t held[2]={state.weapon(),state.shield()};
    for(unsigned hand=0;hand<2;++hand)if(const auto* w=supportedEquipment(held[hand]))if(!hand || held[1]!=held[0])
        for(unsigned i=0;i<7;++i)settings->source_defense[i]+=w->resident_defense[i];
    settings->damage_taken=1;
    forEachWornEffect(state,hp_fraction,[&](const loadout_source::Effect& e) {
        for(unsigned i=0;i<7;++i)settings->source_defense[i]+=e.defense_add[i<4?0:i-3];
        settings->poise_max+=e.poise;settings->damage_taken*=e.taken;
    });
    forEachWornEffect(state,hp_fraction,[&](const loadout_source::Effect& e) {
        for(unsigned i=0;i<7;++i)settings->source_defense[i]*=e.defense[i<4?0:i-3];
    });
    settings->poise_recovery=combat_source::kPoiseRecoverySeconds*recovery_scale;
}
// The timed effect of a good or a spell (PlayerEffects::activeEffect) over the settings of the worn
// equipment: call it after applyKnightResources and applyKnightArmor. Of two cuts of the sight or the noise only the greater
// counts (native 0x402EF0, 0x402FB0); every row of effect_source that cuts the noise takes all of it.
inline void applyPlayerBuff(const effect_source::Effect* effect,CombatSettings* settings) {
    if(!settings)return;
    for(unsigned i=0;i<4;++i)settings->channel_taken[i]=effect?effect->cut[i]:1.f;
    if(!effect)return;
    settings->native_regen+=effect->stamina;
    settings->sight=std::min(settings->sight,1-float(effect->sight)*.01f);
    if(effect->hearing)settings->noise=std::min(settings->noise,1-float(effect->hearing)*.01f);
}
// Magic Shield on the shield that guards (after applyKnightGuard): it lets through that share of the magic it let through,
// and its stability grows by the factor. The exact native formula is unread (0x35EDF0 is protected): HYPOTHESIS.
inline void applyWard(const effect_source::Effect* ward,CombatSettings* settings) {
    if(!ward || !settings || settings->physical_guard_fraction<=0)return;
    settings->source_guard[1]=1-(1-settings->source_guard[1])*ward->cut[1];
    settings->block_stamina_per_damage=std::max(0.f,1-(1-settings->block_stamina_per_damage)*ward->stability);
}
inline float sourcePlayerDamage(float physical,unsigned attribute,uint32_t entity,float fallback) {
    const auto* npc=sourceNpcVariant(entity);
    return npc ? damageAfterDefense(physical,npc->defense[physicalDefenseIndex(attribute)]) : fallback;
}
// How far the blow slides whom it moves and the way it kills (hit_reactions.h).
inline void describeImpact(uint32_t attack,uint8_t attribute,HitInfo* h) {
    const auto impact=npcImpact(attack);
    h->push=float(impact.push_cm)*.01f;h->physical=attribute;h->fire=impact.fire;
}
// The numbers a blow and a guard are held against each other with (native 0x329280): the blow bounces off when it is not
// the stronger one. `state`: the wear of the weapon or shield, which takes 5 off a worn one and 10 off a broken one. The
// strength bonus above EquipParamWeapon.overStrength needs more strength than there is (99 in every row that matters).
inline int repelWear(durability::State state) { return state==durability::State::Intact?0:state==durability::State::Worn?5:10; }
inline const impact_source::Weapon* repelWeapon(uint32_t weapon) {
    for(const auto& w:impact_source::kWeapons)if(w.family==weapon/1000)return &w;
    return nullptr;
}
inline int playerBlowStrength(uint32_t weapon,uint32_t attack,durability::State state) {
    const auto* w=repelWeapon(weapon);
    return w?std::max(0,int(w->attack)*int(playerImpact(attack).strength)/100-repelWear(state)):0;
}
inline int playerGuardStrength(uint32_t shield,bool requirements_met,durability::State state) {
    const auto* w=requirements_met?repelWeapon(shield):nullptr;
    return w?std::max(0,int(w->guard)-repelWear(state)):0;
}
// The bounce of a weapon in the hands of the player (a##_3200 one-handed, _4200 in both, _5200 in the left hand): the
// motion groups share three sets of clips. 0: a bow or a shield that strikes.
inline uint32_t bounceClip(uint32_t weapon,bool two_hand,bool left_hand) {
    const auto* w=supportedEquipment(weapon);
    if(!w || w->motion==44 || w->motion==46 || w->motion>=47)return 0;
    const uint32_t set=w->motion==25 || w->motion==26 || w->motion==32 || w->motion==35?25:w->motion==36 || w->motion==38?36:23;
    return set*10000+(left_hand?5200:two_hand?4200:3200);
}
constexpr float kBounceStamina=20;
inline HitInfo sourceNpcHit(uint32_t attack,Vec3 from,float scale=kNpcPhysicalScale,const CombatSettings* defense=nullptr,uint32_t entity=0) {
    HitInfo h;h.from=from;
    const auto* row=sourceNpcAttack(attack,entity);
    if(!row)return h;
    const auto owned=ownedAttack(*row,entity);const auto* a=&owned;
    const float raw[4]={a->physical,a->magic,a->fire,a->lightning};
    h.blocked_damage=0;
    for(unsigned i=0;i<4;++i) {
        const unsigned index=i==0 ? physicalDefenseIndex(a->attribute) : i+3;
        const float damage=(defense ? damageAfterDefense(raw[i],defense->source_defense[index])*defense->damage_taken*defense->channel_taken[i] : raw[i])*scale;
        h.damage+=damage;
        h.blocked_damage+=damage*(1-(defense ? defense->source_guard[i] : 0));
    }
    h.unblockable=a->unblockable;h.undodged=a->undodged;
    h.source_damage_level=int8_t(a->damage_level);
    describeImpact(a->id,a->attribute,&h);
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
        const float damage=(defense ? damageAfterDefense(raw[i],defense->source_defense[index])*defense->damage_taken*defense->channel_taken[i] : raw[i])*scale;
        h.damage+=damage;
        h.blocked_damage+=damage*(1-(defense ? defense->source_guard[i] : 0));
    }
    h.unblockable=a.unblockable;h.undodged=a.undodged;
    h.source_damage_level=int8_t(a.damage_level);
    describeImpact(a.id,a.attribute,&h);
    h.stamina_damage=a.stamina;h.poise_damage=a.poise;
    if(defense && defense->native_stamina)h.guard_action=int8_t(sourceGuardAction(a.damage_level,defense->source_guard_level));
    return h;
}
} // namespace ds::gameplay
