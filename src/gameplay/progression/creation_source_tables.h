#pragma once
#include <cstdint>
// CharaInitParam 3000..3003; validated by dsconv.gameplay.character_creation.source_rows.
namespace ds::gameplay::creation_source {
struct Profile { uint16_t id, level; uint8_t stats[8]; uint32_t weapon,shield,armor[4]; const char* name; uint8_t armor_bit; uint32_t extra_good; };
inline constexpr Profile kProfiles[] = {
    {3001,5,{14,10,10,11,11,10,9,11},202000,1452000,{390000,391000,392000,393000},"Knight",0,0},
    {3000,4,{11,8,12,13,13,11,9,9},201000,1450000,{210000,211000,212000,213000},"Warrior",32,0},
    {3002,3,{10,11,10,10,14,12,11,8},400000,1408000,{360000,361000,362000,363000},"Wanderer",43,0},
    {3003,5,{9,11,9,9,15,10,12,11},103000,1404000,{300000,301000,302000,303000},"Thief",47,2100},
};
inline constexpr unsigned kProfileCount=sizeof(kProfiles)/sizeof(kProfiles[0]);
inline const Profile* profile(uint16_t id) { for(const auto& p:kProfiles)if(p.id==id)return &p;return nullptr; }
inline unsigned maxLevel(uint16_t id) { const auto* p=profile(id);if(!p)return 0;unsigned n=p->level;for(auto v:p->stats)n+=99-v;return n; }
inline int armorBit(uint32_t id) {
    for(const auto& p:kProfiles)for(unsigned i=0;i<4;++i)if(p.armor[i]==id)return int(p.armor_bit+i);
    return -1;
}
}
