#pragma once
#include "leveling_source_tables.h"
#include "creation_source_tables.h"
#include <cmath>
#include <algorithm>
namespace ds::gameplay {
enum class Attribute : uint8_t { Vitality, Attunement, Endurance, Strength, Dexterity, Resistance, Intelligence, Faith, Count };
struct CharacterStats {
    uint8_t values[8]{14,10,10,11,11,10,9,11};
    uint16_t level=leveling_source::kInitialLevel;
    unsigned sum() const {unsigned n=0;for(auto v:values)n+=v;return n;}
    bool valid(uint16_t source_class=3001) const {
        const auto* p=creation_source::profile(source_class);if(!p)return false;
        unsigned gains=0;
        for(unsigned i=0;i<8;++i){if(values[i]<p->stats[i] || values[i]>99)return false;gains+=values[i]-p->stats[i];}
        return level==p->level+gains && level<=creation_source::maxLevel(source_class);
    }
    uint8_t get(Attribute a) const {const auto i=unsigned(a);return i<8?values[i]:0;}
    unsigned sourceHp() const {return leveling_source::kHp[get(Attribute::Vitality)];}
    float maxHealth() const {return float(sourceHp())*(100.f/659.f);}
    unsigned maxStamina() const {return leveling_source::kStamina[get(Attribute::Endurance)];}
    float maxEquipLoad() const {return leveling_source::kEquipBase+leveling_source::kEquipPerEnd*get(Attribute::Endurance);}
    float strengthScaling() const {return leveling_source::kScaling[get(Attribute::Strength)];}
    float dexterityScaling() const {return leveling_source::kScaling[get(Attribute::Dexterity)];}
    // Native actor layout: VIT, ATT, END, STR, DEX, INT, FTH, humanity, unused luck, RES.
    // 2dad50 weights -> graph 102 -> 2da2a0 round-to-nearest (positive values).
    float naturalDefense(unsigned channel=0,unsigned humanity=0) const {
        using namespace leveling_source;
        if(channel>=4)return 0;
        const unsigned order[]={0,1,2,3,4,6,7};
        const float* weights=kDefenseWeights+channel*10;
        float x=0;
        for(unsigned i=0;i<7;++i)x+=float(values[order[i]])*weights[i];
        x+=float(std::min(99u,humanity))*weights[7];
        x+=float(values[5])*weights[9];
        x=std::min(x,kDefenseCaps[4]);
        if(x<=kDefenseCaps[0])return float(unsigned(kDefenseGrowth[0]+.5f));
        unsigned i=0;while(i<3 && x>kDefenseCaps[i+1])++i;
        const float width=kDefenseCaps[i+1]-kDefenseCaps[i],delta=x-kDefenseCaps[i];
        const float power=kDefensePower[i];
        const float t=power>=0?std::pow(delta/width,power):1.f-std::pow((width-delta)/width,-power);
        const float growth=std::clamp(kDefenseGrowth[i]+(kDefenseGrowth[i+1]-kDefenseGrowth[i])*t,kDefenseGrowth[i],kDefenseGrowth[i+1]);
        return float(unsigned(growth+.5f));
    }
    unsigned attunementSlots() const {
        // Native 2ddf90 thresholds; spell use itself is not supported by this port.
        constexpr unsigned levels[]={10,12,14,16,19,23,28,34,41,50};
        unsigned slots=0;for(auto n:levels)slots+=get(Attribute::Attunement)>=n;return slots;
    }
    bool operator==(const CharacterStats& rhs) const {if(level!=rhs.level)return false;for(unsigned i=0;i<8;++i)if(values[i]!=rhs.values[i])return false;return true;}
    bool operator!=(const CharacterStats& rhs) const {return !(*this==rhs);}
};
}
