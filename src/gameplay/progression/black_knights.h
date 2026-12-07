#pragma once
#include "optional_encounter_tables.h"
#include "asylum_return_source_tables.h"

namespace ds::gameplay::black_knights {
static_assert(sizeof(asylum_return_source::kNpcs)/sizeof(asylum_return_source::kNpcs[0])==2,
              "return roster requires a new capacity/resource review");
// Metadata for the existing actor/AI/loot owners. Models and Lua are shared;
// each source placement owns its independent permanent death and reward roll.
struct Entry {
    uint32_t map;
    uint32_t key;
    uint32_t defeat_flag;
    float home[3];
};
inline constexpr Entry kEntries[]={
    {1001,optional_encounter::kBlackKnight,optional_encounter::kBlackKnightDefeated,
        {optional_encounter::kBlackKnightHome[0],optional_encounter::kBlackKnightHome[1],optional_encounter::kBlackKnightHome[2]}},
    {1801,asylum_return_source::kDeaths[0].entity,asylum_return_source::kDeaths[0].flag,
        {asylum_return_source::kDeaths[0].home[0],asylum_return_source::kDeaths[0].home[1],asylum_return_source::kDeaths[0].home[2]}},
    {1801,asylum_return_source::kDeaths[1].entity,asylum_return_source::kDeaths[1].flag,
        {asylum_return_source::kDeaths[1].home[0],asylum_return_source::kDeaths[1].home[1],asylum_return_source::kDeaths[1].home[2]}}
};
inline const Entry* byKey(uint32_t key) {
    for(const auto& e:kEntries)if(e.key==key)return &e;
    return nullptr;
}
inline const burg_encounter::Npc* profile(uint32_t key) {
    if(const auto* n=optional_encounter::byKey(key))return n;
    return asylum_return_source::byKey(key);
}
inline const burg_encounter::Npc* byPart(uint32_t map,const char* part) {
    if(part)for(const auto& e:kEntries)if(e.map==map) {
        const auto* n=profile(e.key);if(n && !std::strcmp(n->part,part))return n;
    }
    return nullptr;
}
} // namespace ds::gameplay::black_knights
