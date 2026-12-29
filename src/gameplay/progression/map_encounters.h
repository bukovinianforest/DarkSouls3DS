// Enemies of a map without a hand-written module, loaded from the map's encounters.dse (dsm_format.h).
// The rows take the shapes the hand-written maps' tables use, so the source lookups (npc_source.h,
// npc_loot_source.h, npc_projectiles.h, ProgressionState) ask the loaded roster first and then their
// tables. One roster at a time; without one every lookup below is a null test and the hand-written maps
// behave as before. A hand-written map can have one too: its people (runtime/maps/talk_module.h). It names nobody else,
// so every other key still finds the map's own tables.
#pragma once
#include <initializer_list>
#include "burg_encounter_tables.h"
#include "engine/assets/scene_file.h"
#include "world_maps.h"
#include <cstdint>
namespace ds::gameplay::map_encounter {
using Npc = burg_encounter::Npc;
struct Roster {
    uint32_t map=0;                       // world_maps id
    bool whole=false;                     // every enemy of the map; false: only the people of a hand-written one
    const dsf::EncounterNpc* rows=nullptr;      // flags; ascending keys, as npcs
    const Npc* npcs=nullptr;
    uint32_t count=0;
    const combat_source::NpcAttack* attacks=nullptr;  // ascending ids
    uint32_t attack_count=0;
    const dsf::EncounterShot* shots=nullptr;    // ascending bullets
    uint32_t shot_count=0;
    const asylum_source::EnemyLootRow* lots=nullptr;
    const dsf::EncounterLot* lot_rows=nullptr;
    uint32_t lot_count=0;
    const asylum_source::EnemyLootSlot* slots=nullptr;
    uint32_t slot_count=0;
    const dsf::EncounterStance* stances=nullptr;
    uint32_t stance_count=0;
    const dsf::EncounterBoss* bosses=nullptr;   // ascending keys
    uint32_t boss_count=0;
    const dsf::EncounterSpeaker* speakers=nullptr; // ascending keys
    uint32_t speaker_count=0;
    const dsf::EncounterAnchor* anchors=nullptr;   // places that speak
    uint32_t anchor_count=0;
    const dsf::EncounterSpawner* spawners=nullptr;
    uint32_t spawner_count=0;
    const dsf::EncounterMute* mutes=nullptr;       // ascending keys
    uint32_t mute_count=0;
    const dsf::EncounterRates* rates=nullptr;      // ascending NpcParam ids
    uint32_t rate_count=0;
    const dsf::EncounterHeal* heals=nullptr;       // ascending effects
    uint32_t heal_count=0;
    const dsf::EncounterBehavior* behaviors=nullptr; // ascending ids
    uint32_t behavior_count=0;
    void* memory=nullptr,*file=nullptr;
};
inline const Roster* g_active=nullptr;
// Changes with every load and unload: what was looked up under another number does not hold any more.
inline uint32_t g_revision=1;
inline const Roster* loaded() { return g_active; }
// The roster that is the whole map's.
inline const Roster* active() { return g_active && g_active->whole?g_active:nullptr; }

// Index of the row with `value` in its ascending member, or -1.
template<class Row> int find(const Row* rows,uint32_t count,uint32_t Row::*member,uint32_t value) {
    uint32_t lo=0,hi=count;
    while(lo<hi) {
        const uint32_t mid=(lo+hi)/2;
        if(rows[mid].*member<value)lo=mid+1;else hi=mid;
    }
    return lo<count && rows[lo].*member==value?int(lo):-1;
}
inline const Npc* byKey(uint32_t key) {
    const int i=g_active?find(g_active->npcs,g_active->count,&Npc::key,key):-1;
    return i<0?nullptr:&g_active->npcs[i];
}
inline uint32_t flags(uint32_t key) {
    const Npc* n=byKey(key);
    return n?g_active->rows[n-g_active->npcs].flags:0;
}
inline const Npc* byPart(const char* part) {
    for(uint32_t i=0;g_active && part && i<g_active->count;++i)
        if(!std::strcmp(g_active->npcs[i].part,part))return &g_active->npcs[i];
    return nullptr;
}
inline const dsf::EncounterBoss* boss(uint32_t key) {
    const int i=g_active?find(g_active->bosses,g_active->boss_count,&dsf::EncounterBoss::key,key):-1;
    return i<0?nullptr:&g_active->bosses[i];
}
inline const dsf::EncounterSpeaker* speaker(uint32_t key) {
    const int i=g_active?find(g_active->speakers,g_active->speaker_count,&dsf::EncounterSpeaker::key,key):-1;
    return i<0?nullptr:&g_active->speakers[i];
}
// The row has an actor: enabled at the start, or one an event of the map can make appear (loaded out of sight).
inline bool placed(uint32_t flags) { return !(flags&dsf::kEncounterHidden) || (flags&dsf::kEncounterEvented); }
// A placed enemy of the roster uses the model; a boss is not one of them (runtime/source_boss.h).
inline bool usesModel(const char* model) {
    for(uint32_t i=0;g_active && model && i<g_active->count;++i)
        if(placed(g_active->rows[i].flags) && !(g_active->rows[i].flags&dsf::kEncounterBoss) && !std::strcmp(g_active->npcs[i].model,model))return true;
    return false;
}
// On a hand-written map: it comes with the roster's people. Its own soldiers' models stay that map's, also when the roster
// places one more of them (EMEVD 11015250, 11010120, 11015110).
inline bool visitsModel(const char* model) {
    if(!g_active || g_active->whole || !usesModel(model))return false;
    for(const char* own:{"c2500","c2540","c2550"})if(!std::strcmp(model,own))return false;
    return true;
}
// A boss of the roster uses it.
inline bool usesBossModel(const char* model) {
    for(uint32_t i=0;g_active && model && i<g_active->count;++i)
        if((g_active->rows[i].flags&dsf::kEncounterBoss) && !std::strcmp(g_active->npcs[i].model,model))return true;
    return false;
}
inline const combat_source::NpcAttack* attack(uint32_t id) {
    const int i=g_active?find(g_active->attacks,g_active->attack_count,&combat_source::NpcAttack::id,id):-1;
    return i<0?nullptr:&g_active->attacks[i];
}
// What a character's standing effects multiply, or null: nothing.
inline const dsf::EncounterRates* rates(uint32_t key) {
    const Npc* n=byKey(key);
    const int i=n?find(g_active->rates,g_active->rate_count,&dsf::EncounterRates::npc,n->profile.npc):-1;
    return i<0?nullptr:&g_active->rates[i];
}
inline const dsf::EncounterShot* shot(uint32_t bullet) {
    const int i=g_active?find(g_active->shots,g_active->shot_count,&dsf::EncounterShot::bullet,bullet):-1;
    return i<0?nullptr:&g_active->shots[i];
}
// The animation sets of an enemy (consecutive rows), or null: it has the NpcParam one only.
inline const dsf::EncounterStance* stances(uint32_t key,uint32_t* count) {
    *count=0;
    const int i=g_active?find(g_active->stances,g_active->stance_count,&dsf::EncounterStance::key,key):-1;
    if(i<0)return nullptr;
    while(uint32_t(i)+*count<g_active->stance_count && g_active->stances[uint32_t(i)+*count].key==key)++*count;
    return &g_active->stances[i];
}
constexpr uint32_t kMaxSpawners=8;
// The group of attacks that end when a script gives this effect to a boss, or -1.
inline int mutedGroup(uint32_t key,uint32_t effect) {
    for(uint32_t i=0;g_active && i<g_active->mute_count;++i)
        if(g_active->mutes[i].key==key && g_active->mutes[i].effect==effect)return int(g_active->mutes[i].group);
    return -1;
}
// The row of an effect that mends whoever has it, or null.
inline const dsf::EncounterHeal* heal(uint32_t effect) {
    const int i=g_active?find(g_active->heals,g_active->heal_count,&dsf::EncounterHeal::effect,effect):-1;
    return i<0?nullptr:&g_active->heals[i];
}
// What a script hurts with, or null.
inline const dsf::EncounterBehavior* behavior(uint32_t id) {
    const int i=g_active?find(g_active->behaviors,g_active->behavior_count,&dsf::EncounterBehavior::id,id):-1;
    return i<0?nullptr:&g_active->behaviors[i];
}
inline const dsf::EncounterLot* lot(uint32_t id) {
    for(uint32_t i=0;g_active && i<g_active->lot_count;++i)if(g_active->lot_rows[i].lot==id)return &g_active->lot_rows[i];
    return nullptr;
}

// The key can name a roster enemy of some map, whether or not that map is loaded: an MSB entity id
// (area, block, four digits), an NPC id, or the converter's part key (save_key in burg_encounters.py).
// A save made on another map holds such keys; only the loaded roster knows their rows.
inline bool savedKey(uint32_t key) {
    if(key>=0x40000000u && key<0x60000000u)return true;
    if(key>=6000 && key<7000)return true;
    const uint32_t map=key/100000*100+key/10000%10;
    return key>=1000000 && key<2000000 && world_maps::name(map) &&
        (!world_maps::hasModule(map) || world_maps::hasZone(map) || map==world_maps::Firelink || map==world_maps::Asylum); // Firelink: its
                                                      // graveyard's dead; the Asylum: those of the second visit
}

// Reads and checks the file and makes its rows the active roster. FileNotFound: the map has none; every
// error leaves no roster active. `map`: world_maps id.
LoadError load(const char* path,uint32_t map);
void unload();
} // namespace ds::gameplay::map_encounter
