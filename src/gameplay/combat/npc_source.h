#pragma once
#include "equipment_source_tables.h"
#include "gameplay/progression/parish_gate.h"
#include "gameplay/progression/burg_fire_tables.h"
#include "gameplay/boss/taurus_source_tables.h"
#include "gameplay/boss/bell_gargoyle_source_tables.h"
#include "gameplay/boss/hellkite_battle_source.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "gameplay/progression/firelink_encounter_tables.h"
#include "gameplay/progression/optional_encounter_tables.h"
#include "gameplay/progression/parish_special_tables.h"
#include "gameplay/progression/black_knights.h"
#include "engine/combat/character_volumes.h"
#include "humanoid_combat.h"
#include "gameplay/progression/burg_ambush_source_tables.h"
#include "gameplay/progression/map_encounters.h"
#include "area_strength.h"
namespace ds::gameplay {
inline const burg_encounter::Npc* sourceEncounter(uint32_t key) {
    if(const auto* n=map_encounter::byKey(key))return n;
    if(map_encounter::active())return nullptr;
    if(const auto* n=parish_special::byKey(key))return n;
    if(const auto* n=sourceHumanoidEncounter(key))return n;
    if(const auto* n=burg_encounter::byKey(key))return n;
    if(const auto* n=burg_ambush_source::byKey(key))return n;
    if(const auto* n=firelink_encounter::byKey(key))return n;
    return black_knights::profile(key);
}
// Source GOAL_COMMON_NonspinningAttack plays the boar threat motion before charging.
inline bool parishNoncontactAttack(uint32_t key,const CharacterData& c,int anim) {
    if(key!=1010310 || anim<0 || uint32_t(anim)>=c.anim_count || c.anims[anim].id!=3003)return false;
    const auto& clip=c.anims[anim];
    const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(anim));
    unsigned effects=0;
    for(unsigned i=0;events && i<clip.event_count;++i) {
        const auto& e=events[i];
        if(e.type==1 || e.type==2)return false;
        effects+=e.type==96;
    }
    return effects==2;
}
// The key is the source Entity ID where present, otherwise an explicit map/part
// save key. It never replaces the source Entity ID in placement metadata.
// Tables of bare NpcParam numbers give the profile their area's strength makes of them.
namespace area_strength {
inline constexpr auto kAsylum=raiseAll(combat_source::kNpcVariants);
inline constexpr auto kBurg=raiseAll(burg_encounter::kNpcs);
inline constexpr auto kAmbush=raiseAll(burg_ambush_source::kNpcs);
inline constexpr auto kFirelink=raiseAll(firelink_encounter::kNpcs);
inline constexpr auto kGargoyles=raiseAll(bell_gargoyle_source::kProfiles);
inline constexpr auto kTaurus=raise(taurus_source::kProfile);
template<std::size_t N> inline const combat_source::NpcVariant* find(const std::array<combat_source::NpcVariant,N>& rows,uint32_t key) {
    for(const auto& v:rows)if(v.entity==key)return &v;
    return nullptr;
}
}
inline const combat_source::NpcVariant* sourceNpcVariant(uint32_t key) {
    if(const auto* n=map_encounter::byKey(key))return &n->profile;
    if(map_encounter::active())return nullptr;
    if(key==hellkite_source::kEntity)return &hellkite_source::kBattleProfile;
    if(key==taurus_source::kEntity)return &area_strength::kTaurus;
    if(const auto* v=area_strength::find(area_strength::kGargoyles,key))return v;
    if(const auto* v=area_strength::find(area_strength::kAsylum,key))return v;
    const auto* n=sourceEncounter(key);
    if(!n)return nullptr;
    // Raised by their converters already: the Black Knights, the Balder Knights, Berenike and the boar.
    if(parish_special::byKey(key) || sourceHumanoidEncounter(key))return &n->profile;
    if(const auto* v=area_strength::find(area_strength::kBurg,key))return v;
    if(const auto* v=area_strength::find(area_strength::kAmbush,key))return v;
    if(const auto* v=area_strength::find(area_strength::kFirelink,key))return v;
    return &n->profile;
}
// The same for the attacks of a character of the hand-written maps, or null: nothing.
inline const area_strength::Rates* areaStrength(uint32_t key) {
    const auto* v=map_encounter::active()?nullptr:sourceNpcVariant(key);
    return v?area_strength::byNpc(v->npc):nullptr;
}
// Combat actors whose rooted swings and receiving reactions use their own NpcParam body.
inline const burg_encounter::Npc* sourcePoiseEncounter(uint32_t key) {
    if(const auto* n=map_encounter::byKey(key))return n;
    if(map_encounter::active())return nullptr;
    if(const auto* n=sourceHumanoidEncounter(key))return n;
    if(const auto* n=parish_special::byKey(key))return n;
    return black_knights::profile(key);
}
inline LargeBodyDesc optionalAttackMotionBody(uint32_t key) {
    LargeBodyDesc body;body.radius=.35f;body.height=1.7f;body.step_height=.4f;
    if(const auto* source=sourcePoiseEncounter(key)) {
        body.radius=source->radius;body.height=source->height;
    }
    return body;
}
inline const combat_source::NpcAttack* sourceNpcAttack(uint32_t id,uint32_t entity=0) {
    if(map_encounter::active() || map_encounter::byKey(entity)) {
        if(const auto* a=humanoidAttack(entity,id))return a;
        return map_encounter::attack(id);
    }
    if(id==parish_gate::kCrush.id)return &parish_gate::kCrush;
    if(id==burg_fire::kBurn.id)return &burg_fire::kBurn;
    if(const auto* a=hellkite_source::groundAttack(id))return a;
    if(parish_special::byKey(entity)) {
        for(const auto& a:parish_special::kAttacks)if(a.id==id)return &a;
        return nullptr;
    }
    if(asylum_return_source::byKey(entity)) {
        for(const auto& a:asylum_return_source::kAttacks)if(a.id==id)return &a;
        return nullptr; // Do not fall back to Burg's weaker area-effect variant.
    }
    if(sourceHumanoid(entity))return humanoidAttack(entity,id);
    for(const auto& a:humanoid_source::kAttacks)if(a.id==id)return &a;
    for(const auto& a:taurus_source::kAttacks)if(a.id==id)return &a;
    if(const auto* a=bell_gargoyle_source::attack(id))return a;
    if(const auto* a=combat_source::npcAttack(id))return a;
    for(const auto& a:burg_encounter::kAttacks)if(a.id==id)return &a;
    for(const auto& a:burg_ambush_source::kAttacks)if(a.id==id)return &a;
    for(const auto& a:firelink_encounter::kAttacks)if(a.id==id)return &a;
    for(const auto& a:optional_encounter::kAttacks)if(a.id==id)return &a;
    return nullptr;
}
// Whose attack a bullet of `key` is. The hand-written maps know the bullets of their enemies by the attack alone, unless
// their area makes them stronger.
inline uint32_t bulletOwner(uint32_t key) { return map_encounter::active() || map_encounter::byKey(key) || people::byKey(key) || areaStrength(key)?key:0; }
// The attack as `entity` deals it, by a blow or a bullet: AtkParam_Npc is the same for all of a kind, and the effects its
// NpcParam row wears for good multiply it before the defence (native 0x2D9690, stamina 0x2DA220).
inline combat_source::NpcAttack ownedAttack(combat_source::NpcAttack a,uint32_t entity) {
    if(const auto* r=map_encounter::rates(entity)) {
        a.physical*=r->attack[0];a.magic*=r->attack[1];a.fire*=r->attack[2];a.lightning*=r->attack[3];
        a.stamina*=r->attack_stamina;
    } else if(const auto* r=areaStrength(entity)) {
        a.physical*=r->attack[0];a.magic*=r->attack[1];a.fire*=r->attack[2];a.lightning*=r->attack[3];
        a.stamina*=r->attack_stamina;
    }
    return a;
}
// How much of magic (0), fire (1) or lightning (2) damage a character takes after its defence (native 0x404D10, 0x2D7B60).
inline float elementTaken(uint32_t entity,unsigned element) {
    const auto* r=map_encounter::rates(entity);
    return r?r->taken[element]:1.f;
}
}
