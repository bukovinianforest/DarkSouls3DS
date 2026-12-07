#pragma once
#include "npc_variant_action.h"
#include "original_ai_data.h"
#include <cstring>

namespace ds::gameplay::crossbow_variant_source {
// c2550 TAE3011 imports only HKX3010. Its local TAE66/233 switches to
// SpEffect5401 (category100, offset10000), mask2. TAE3010 restores5402,
// offset20000/mask3. Both event starts are source float32 0x3e888889.
// Source extraction: dsconv.gameplay.crossbow_variant; data remains owner-local.
constexpr NpcVariantProfile kProfile={{{3011,5401,10000,4,.26666668057441711426f,false},
                                      {3010,5402,20000,8,.26666668057441711426f,true}},1};
inline bool supports(const OriginalBinding* b) {
    if(!b || b->goal!=255002 || b->animation_offset!=20000 ||
       std::strcmp(b->model,"c2550") || std::strcmp(b->map,"m10_01_00_00"))return false;
    return (b->npc==255002 && (!std::strcmp(b->part,"c2550_0008") || !std::strcmp(b->part,"c2550_0009"))) ||
           (b->npc==255042 && (!std::strcmp(b->part,"c2550_0030") || !std::strcmp(b->part,"c2550_0032")));
}
} // namespace ds::gameplay::crossbow_variant_source
