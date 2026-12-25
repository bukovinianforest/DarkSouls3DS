// Every item and item lot of the game, loaded from items/catalog.dsi (dsm_format.h); captions and pictures are read one
// at a time from items/details.dsi. The hand-written tables keep serving their maps; whatever they do not know comes
// from here. Without the files every lookup below is a null test.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include "engine/assets/scene_file.h"
namespace ds::gameplay::item_catalog {
struct Catalog {
    const dsf::ItemRow* rows=nullptr;           // ascending keys
    uint32_t count=0;
    const char* names=nullptr;
    const dsf::ItemLot* lots=nullptr;           // ascending ids
    uint32_t lot_count=0;
    const dsf::ItemLotSlot* slots=nullptr;
    const dsf::ItemPrice* prices=nullptr;       // ascending keys
    uint32_t price_count=0;
    void* file=nullptr;
    // One record of items/details.dsi: function pointers, so that a reader of the rows needs no file code.
    bool (*read_caption)(uint32_t row,char* out)=nullptr;   // dsf::kItemCaptionBytes
    bool (*read_icon)(uint32_t icon,uint8_t* texels)=nullptr;
};
inline const Catalog* g_active=nullptr;
inline const Catalog* active() { return g_active; }

constexpr uint32_t kWeaponKey=1u<<28,kArmorKey=2u<<28,kKindMask=0xF0000000u;
// Improved equipment: weapon id + 100 * path + level, armour id + level. Its row is the unimproved item's.
inline uint32_t improvement(uint32_t key) {
    const uint32_t kind=key&kKindMask;
    return kind==kWeaponKey || kind==kArmorKey ? (key&~kKindMask)%1000 : 0;
}
inline const dsf::ItemRow* exact(uint32_t key) {
    uint32_t lo=0,hi=g_active?g_active->count:0;
    while(lo<hi) {
        const uint32_t mid=(lo+hi)/2;
        if(g_active->rows[mid].key<key)lo=mid+1;else hi=mid;
    }
    return g_active && lo<g_active->count && g_active->rows[lo].key==key ? &g_active->rows[lo] : nullptr;
}
inline const dsf::ItemRow* find(uint32_t key) {
    const auto* row=exact(key);
    const uint32_t improved=row?0:improvement(key);
    return improved?exact(key-improved):row;
}
// The souls Frampt gives for one, 0: he does not take it.
inline uint32_t sellPrice(uint32_t key) {
    const auto priced=[](uint32_t k)->const dsf::ItemPrice* {
        uint32_t lo=0,hi=g_active?g_active->price_count:0;
        while(lo<hi) {
            const uint32_t mid=(lo+hi)/2;
            if(g_active->prices[mid].key<k)lo=mid+1;else hi=mid;
        }
        return g_active && lo<g_active->price_count && g_active->prices[lo].key==k ? &g_active->prices[lo] : nullptr;
    };
    const uint32_t level=improvement(key)%100;          // a level keeps the price of its path
    const auto* p=priced(key-level);
    if(!p)p=priced(key-improvement(key));
    return p ? p->souls : 0;
}
inline const dsf::ItemLot* lot(uint32_t id) {
    uint32_t lo=0,hi=g_active?g_active->lot_count:0;
    while(lo<hi) {
        const uint32_t mid=(lo+hi)/2;
        if(g_active->lots[mid].id<id)lo=mid+1;else hi=mid;
    }
    return g_active && lo<g_active->lot_count && g_active->lots[lo].id==id ? &g_active->lots[lo] : nullptr;
}
inline const dsf::ItemLotSlot& slot(const dsf::ItemLot& lot,unsigned i) { return g_active->slots[lot.first+i]; }

// EquipParamWeapon rows of one weapon, 100 apart (ReinforceParamWeapon paths).
constexpr const char* kPaths[]={"","Crystal ","Lightning ","Raw ","Magic ","Enchanted ","Divine ","Occult ","Fire ","Chaos "};
// The item's name with its path and level; false and an empty string when the catalogue does not know it.
inline bool name(uint32_t key,char* out,size_t capacity) {
    if(!capacity)return false;
    out[0]=0;
    const auto* row=find(key);
    if(!row)return false;
    const char* base=g_active->names+row->name;
    const uint32_t improved=key-row->key,path=improved/100,level=improved%100;
    if(level)std::snprintf(out,capacity,"%s%s +%lu",path<10?kPaths[path]:"",base,(unsigned long)level);
    else std::snprintf(out,capacity,"%s%s",path<10?kPaths[path]:"",base);
    return true;
}
inline bool caption(const dsf::ItemRow& row,char (&out)[dsf::kItemCaptionBytes]) {
    out[0]=0;
    return g_active && g_active->read_caption && g_active->read_caption(uint32_t(&row-g_active->rows),out) && out[0];
}
constexpr uint32_t kIconBytes=dsf::kItemIconSize*dsf::kItemIconSize*2;
inline bool icon(uint32_t index,uint8_t* texels) {  // kIconBytes, RGBA4 tiled
    return g_active && g_active->read_icon && g_active->read_icon(index,texels);
}

// `directory`: <data>/items. A missing or damaged details file only leaves the menus without captions and pictures.
LoadError load(const char* directory);
void unload();
} // namespace ds::gameplay::item_catalog
