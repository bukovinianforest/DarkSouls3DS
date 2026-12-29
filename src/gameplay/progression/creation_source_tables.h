#pragma once
#include <cstdint>
// CharaInitParam 3000..3009; validated by dsconv.gameplay.character_creation.source_rows.
// armor_bit: the c0000 display bit of armor[0] (armor[i] at armor_bit+i), kPackArmor for an outfit kept in
// armor packs (chars/c0000/ar_<id>.dsa, player_body_source::kPackArmor). armor 0: the slot starts empty
// (the source's bare-head placeholder 900000). catalyst: equip_Subwep_Right (RightHand2); spell:
// equip_Spell_01, given as goods and attuned. The Hunter's second right-hand item is a bow instead of a
// catalyst; arrow, arrow_count: equip_Arrow, arrowNum.
namespace ds::gameplay::creation_source {
inline constexpr uint8_t kPackArmor = 255;
struct Profile { uint16_t id, level; uint8_t stats[8]; uint32_t weapon,shield,armor[4]; const char* name; uint8_t armor_bit; uint32_t extra_good, catalyst, spell, arrow; uint16_t arrow_count; };
inline constexpr Profile kProfiles[] = {
    {3001,5,{14,10,10,11,11,10,9,11},202000,1452000,{390000,391000,392000,393000},"Knight",0,0},
    {3000,4,{11,8,12,13,13,11,9,9},201000,1450000,{210000,211000,212000,213000},"Warrior",32,0},
    {3002,3,{10,11,10,10,14,12,11,8},400000,1408000,{360000,361000,362000,363000},"Wanderer",43,0},
    {3003,5,{9,11,9,9,15,10,12,11},103000,1404000,{300000,301000,302000,303000},"Thief",47,2100},
    {3006,3,{8,15,8,9,11,8,15,8},100000,1403000,{220000,221000,222000,223000},"Sorcerer",kPackArmor,0,1300000,3000},
    {3007,1,{10,12,11,12,9,12,10,8},700000,1406000,{230000,231000,232000,233000},"Pyromancer",kPackArmor,0,1330000,4000},
    {3008,2,{11,11,9,12,8,11,8,14},801000,1400000,{0,311000,312000,313000},"Cleric",kPackArmor,0,1361000,5000},
    {3004,4,{12,8,14,14,9,11,8,10},701000,1462000,{50000,51000,52000,53000},"Bandit",kPackArmor,0},
    {3005,4,{11,9,11,12,14,11,9,9},200000,1402000,{0,241000,242000,243000},"Hunter",kPackArmor,0,1200000,0,2000000,30},
    {3009,6,{11,11,11,11,11,11,11,11},800000,1409000,{0,0,0,0},"Deprived",kPackArmor,0},
};
inline constexpr unsigned kProfileCount=sizeof(kProfiles)/sizeof(kProfiles[0]);
inline const Profile* profile(uint16_t id) { for(const auto& p:kProfiles)if(p.id==id)return &p;return nullptr; }
inline unsigned maxLevel(uint16_t id) { const auto* p=profile(id);if(!p)return 0;unsigned n=p->level;for(auto v:p->stats)n+=99-v;return n; }
inline int armorBit(uint32_t id) {
    if(!id)return -1;
    for(const auto& p:kProfiles)for(unsigned i=0;i<4;++i)if(p.armor_bit!=kPackArmor && p.armor[i]==id)return int(p.armor_bit+i);
    return -1;
}
}
