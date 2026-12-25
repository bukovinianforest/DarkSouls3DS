#pragma once
#include "list_cursor.h"
#include "progression_state.h"
#include "../combat/equipment_resolve.h"

// The lists of held equipment that a bonfire with a smithbox and a smith offer, and one player walking such a list.
namespace ds::gameplay {
// Reinforcement adds a level; Modify is what a smith's embers open (the next five levels, another path) and the way back;
// Repair makes a worn piece whole for souls (durability.h).
enum class ImproveList : uint8_t { Weapons, Armor, Modify, Repair };

// The menu flag (331..347, set by the talk scripts) an ember category opens: native table 0x1ACE440.
constexpr uint32_t kFirstImproveFlag=331,kResetImproveFlag=346;
inline uint32_t improveFlag(const UpgradeOption& o) {
    if(o.step==UpgradeStep::Reset)return kResetImproveFlag;
    constexpr uint8_t categories[]={1,2,5,10,15,20,21,22,25,26,30,35,36,40,45};
    for(unsigned i=0;i<sizeof(categories);++i)if(categories[i]==o.category)return kFirstImproveFlag+i;
    return 0;
}
// Common event 350: an ember leaves the player once its smith has it (the flag his talk script sets).
inline bool handOverEmbers(ProgressionState& state) {
    struct Ember { uint16_t goods,flag; };
    constexpr Ember embers[]={{800,350},{801,351},{802,352},{806,356},{807,357},{808,358},{809,359},{810,360},{812,362},{813,363}};
    bool any=false;
    for(const auto& e:embers)if(state.flag(e.flag) && state.quantity(e.goods))any|=state.consume(e.goods);
    return any;
}
struct ImproveRow {
    uint32_t key=0;           // inventoryKey of the piece
    UpgradeOption option;
    uint32_t id() const { return key&0x0FFFFFFFu; }
    uint32_t nextKey() const { return (key&0xF0000000u)|option.next_id; }
};
// Every row of a list in inventory order, an item once for each thing that can be made of it. Copies the rows
// from `first` on and returns how many there are. `menu_flags`: bit n is menu flag kFirstImproveFlag + n (Modify only).
inline unsigned improveRows(const ProgressionState& state,ImproveList list,uint32_t menu_flags,unsigned first,ImproveRow* out,unsigned capacity) {
    unsigned total=0;
    for(unsigned i=0;i<state.stackCount();++i) {
        const uint32_t key=state.stackKey(i),kind=key>>28,id=key&0x0FFFFFFFu;
        if(list==ImproveList::Repair) {
            const int32_t price=kind==1 || kind==2?state.repairPrice(ItemKind(kind-1),id):0;
            if(!price)continue;
            if(total>=first && total-first<capacity && out) {
                out[total-first]={key,UpgradeOption()};
                out[total-first].option.next_id=id;out[total-first].option.cost.souls=uint32_t(price);
            }
            ++total;continue;
        }
        if(kind!=(list==ImproveList::Armor?2u:1u))continue;
        const bool weapon=kind==1;
        if(weapon?!supportedEquipment(id):!supportedArmor(id))continue;    // the port cannot use it yet
        UpgradeOption options[kMaxUpgradeOptions];
        const unsigned n=upgradeOptions(weapon?EquipmentKind::Weapon:EquipmentKind::Protector,id,options,kMaxUpgradeOptions);
        for(unsigned o=0;o<n && o<kMaxUpgradeOptions;++o) {
            if((options[o].step==UpgradeStep::Reinforce)!=(list!=ImproveList::Modify))continue;
            if(list==ImproveList::Modify) {
                const uint32_t flag=improveFlag(options[o]);
                if(!flag || !(menu_flags>>(flag-kFirstImproveFlag)&1u))continue;
            }
            if(total>=first && total-first<capacity && out)out[total-first]={key,options[o]};
            ++total;
        }
    }
    return total;
}

// One open list: the cursor, the question before anything is spent, and what came of it.
class ImproveMenu {
public:
    using Result=ProgressionState::ImproveResult;
    void open(ImproveList list,uint32_t menu_flags=0) { *this=ImproveMenu();active_=true;list_=list;flags_=menu_flags; }
    void close() { active_=asking_=false; }
    bool active() const { return active_; }
    bool asking() const { return asking_; }
    ImproveList list() const { return list_; }
    unsigned cursor() const { return cursor_.index; }
    unsigned rows(const ProgressionState& s,unsigned first,ImproveRow* out,unsigned capacity) const {
        return improveRows(s,list_,flags_,first,out,capacity);
    }
    bool selected(const ProgressionState& s,ImproveRow* row) const { return rows(s,cursor_.index,row,1)>cursor_.index; }
    void move(int n,const ProgressionState& s) { cursor_.move(n,rows(s,0,nullptr,0));result_=Result::Unknown; }
    void setCursor(unsigned index) { cursor_.index=index;result_=Result::Unknown; }
    // Asks when the selected piece can be paid for, otherwise says why not.
    void pick(const ProgressionState& s) {
        ImproveRow row;
        result_=!selected(s,&row)?Result::Unknown:list_==ImproveList::Repair?canRepair(s,row):s.canImprove(row.key,row.option.next_id);
        asking_=result_==Result::Ready;
    }
    // The answer to the question; true when something was improved.
    bool answer(bool yes,ProgressionState& s) {
        ImproveRow row;
        if(!asking_)return false;
        asking_=false;result_=Result::Unknown;
        if(!yes || !selected(s,&row))return false;
        if(list_==ImproveList::Repair) {
            if(!s.repair(ItemKind((row.key>>28)-1),row.id()))return false;
            result_=Result::Improved;
            const unsigned left=rows(s,0,nullptr,0);      // the whole piece leaves the list
            if(cursor_.index>=left)cursor_.index=left?left-1:0;
            return true;
        }
        result_=s.improveEquipment(row.key,row.option.next_id);
        if(result_!=Result::Improved)return false;
        // The improved piece takes the end of the inventory when its stack is new: the cursor follows it.
        const unsigned total=rows(s,0,nullptr,0);
        for(unsigned i=0;i<total;++i) {
            ImproveRow at;
            if(rows(s,i,&at,1)>i && at.key==((row.key&0xF0000000u)|row.option.next_id)){cursor_.index=i;return true;}
        }
        if(cursor_.index>=total)cursor_.index=total?total-1:0;
        return true;
    }
    Result result() const { return result_; }
    static Result canRepair(const ProgressionState& s,const ImproveRow& row) {
        return row.option.cost.souls>s.souls()?Result::Souls:Result::Ready;
    }
private:
    bool active_=false,asking_=false;
    ImproveList list_=ImproveList::Weapons;
    Result result_=Result::Unknown;
    uint32_t flags_=0;
    ListCursor cursor_{};
};
} // namespace ds::gameplay
