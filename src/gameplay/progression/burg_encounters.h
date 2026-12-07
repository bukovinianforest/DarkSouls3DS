#pragma once
#include "burg_encounter_tables.h"
#include "progression_state.h"
namespace ds::gameplay {
// DSA INST.reserved carries the existing known-display-mask tag in bit 31.
// Compare the encoded mask, not the raw NpcParam bits.
inline bool burgInstanceMatches(const burg_encounter::Npc& npc,const char* model,int32_t entity,uint32_t encoded_mask) {
    return model && !std::strcmp(model,npc.model) && entity==npc.entity && encoded_mask==(npc.mask|0x80000000u);
}
// Reviewed Parish placements (courtyard garrison and church slice) keep source pursuit distances.
inline const burg_encounter::Npc* parishGarrisonByPart(const char* part) {
    const auto* npc=burg_encounter::byPart(part);
    if(npc)for(uint32_t key:burg_encounter::kParishKeys)if(key==npc->key)return npc;
    if(npc)for(uint32_t key:burg_encounter::kChurchKeys)if(key==npc->key)return npc;
    return nullptr;
}
inline bool burgNpcSelected(const burg_encounter::Npc& npc,unsigned models,int encounter) {
    const unsigned bit=!std::strcmp(npc.model,"c2540")?1u:2u;
    if(!(models&bit))return false;
    if(encounter==1)return !std::strcmp(npc.part,"c2540_0001");
    if(encounter==2)return !std::strcmp(npc.part,"c2540_0001") ||
        !std::strcmp(npc.part,"c2540_0002") || !std::strcmp(npc.part,"c2540_0010");
    if(encounter==3)return !std::strcmp(npc.part,"c2540_0000");
    return encounter==0;
}
inline ProgressionState::LotResult collectBurgTreasure(unsigned index,ProgressionState& state) {
    using Result=ProgressionState::LotResult;
    if(state.currentMap()!=1001 || index>=sizeof(burg_encounter::kTreasures)/sizeof(burg_encounter::kTreasures[0]))return Result::UnknownLot;
    const auto& t=burg_encounter::kTreasures[index];
    if(state.flag(t.flag))return Result::AlreadyAwarded;
    ProgressionState next=state;
    if(!next.add(inventoryKey(ItemKind(t.category),t.item),t.count)||!next.setFlag(t.flag))return Result::Capacity;
    state=next;return Result::Awarded;
}
}
