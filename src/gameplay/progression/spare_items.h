// What the player can part with: held, not worn, worth something (EquipParam*.sellValue). Frampt's list and what can be
// left in the crow's nest.
#pragma once
#include "item_catalog.h"
#include "progression_state.h"
namespace ds::gameplay {
struct SpareItem { uint32_t key=0,count=0,price=0; };
// The rows from `first` on, as many as fit. Returns how many there are.
inline unsigned spareItems(const ProgressionState& s,unsigned first,SpareItem* out,unsigned capacity) {
    unsigned total=0;
    for(unsigned i=0;i<s.stackCount();++i) {
        const uint32_t key=s.stackKey(i),kind=key>>28,id=key&0x0FFFFFFFu;
        const uint32_t price=item_catalog::sellPrice(key);
        if(!price)continue;
        uint32_t count=s.quantity(key);
        if(kind) {
            const unsigned from=kind==1?0:kind==2?4:8,to=kind==1?4:kind==2?8:10;
            for(unsigned slot=from;slot<to && count;++slot)if(s.equipped(EquipmentSlot(slot))==id)--count;
        }
        if(!count)continue;
        if(total>=first && total-first<capacity)out[total-first]={key,count,price};
        ++total;
    }
    return total;
}
} // namespace ds::gameplay
