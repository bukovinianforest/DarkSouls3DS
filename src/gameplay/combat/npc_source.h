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
namespace ds::gameplay {
inline const burg_encounter::Npc* sourceEncounter(uint32_t key) {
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
inline const combat_source::NpcVariant* sourceNpcVariant(uint32_t key) {
    if(key==hellkite_source::kEntity)return &hellkite_source::kBattleProfile;
    if(key==taurus_source::kEntity)return &taurus_source::kProfile;
    if(const auto* v=bell_gargoyle_source::profile(key))return v;
    if(const auto* v=combat_source::npcVariant(key))return v;
    if(const auto* n=sourceEncounter(key))return &n->profile;
    return nullptr;
}
// Combat actors whose rooted swings and receiving reactions use their own NpcParam body.
inline const burg_encounter::Npc* sourcePoiseEncounter(uint32_t key) {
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
}
