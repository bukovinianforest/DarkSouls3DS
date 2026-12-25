#pragma once
// Characters that speak by their own talk scripts (gameplay/events/talk_script.h) on a map with a hand-written module.
// dsconv.gameplay.talkers converts the same list. MSB entity and talk id; the game's NpcParam gives them no name.
#include <cstdint>
#include <cstring>
namespace ds::gameplay::map_speakers {
struct Speaker { uint16_t map;const char* model;uint32_t entity,talk;const char* name; };
inline constexpr Speaker kSpeakers[]={
    {1001,"c2640",6190,101619,"Andre of Astora"},   // m10_01 c2640_0000, the smith under the church
};
inline const Speaker* byModel(unsigned map,const char* model) {
    for(const auto& s:kSpeakers)if(s.map==map && !std::strcmp(s.model,model))return &s;
    return nullptr;
}
} // namespace ds::gameplay::map_speakers
