#pragma once
#include "progression_state.h"
#include "firelink_source_tables.h"
#include "world_maps.h"
#include "neutral_npc_state.h"
namespace ds::gameplay {
// Bounded adapter for the initial ESD branches. No native quest/shop interpreter.
// ODLG keys namespace source state by NPC index; logs retain the original state.
class FirelinkEvents {
public:
    int npc() const { return npc_; }
    bool talking() const { return npc_>=0; }
    uint16_t state() const { return state_; }
    uint16_t line() const { return line_; }
    uint16_t bankState() const { return uint16_t(npc_*256+state_); }
    void cancel() { npc_=-1;state_=line_=0; }
    bool interact(int npc,ProgressionState& p) {
        if(talking() || npc<0 || npc>=3 || p.currentMap()!=world_maps::Firelink)return false;
        if(npc==0 && !NeutralNpcState::canTalk(p))return false;
        uint16_t state=0;
        if(npc==0) {
            if(!p.flag(71100026))state=27;
            else if(!p.flag(71100027))state=31;
            else if(!p.flag(71100028))state=33;
            // Subsequent quest-dependent ESD branches are not implemented yet.
        } else if(npc==1)state=p.flag(71020080)?37:27;
        else {state=185;if(!p.setFlag(71020020))return false;}
        if(!state)return false;
        npc_=npc;state_=state;line_=0;return true;
    }
    bool advance(ProgressionState& p,uint16_t count) {
        if(!talking() || !count || line_>=count)return false;
        if(line_+1<count){++line_;return true;}
        // Atomic ESD transition: canceled/invalid text never completes pending flags.
        ProgressionState next=p;
        if(npc_==0) {
            const uint32_t flag=state_==27?71100026:state_==31?71100027:71100028;
            if(!next.setFlag(flag) || !next.setFlag(11026105))return false;
        } else if(npc_==1 && state_==27 && !next.setFlag(71020080))return false;
        p=next;cancel();return true;
    }
    static ProgressionState::LotResult collect(unsigned index,ProgressionState& p) {
        using Result=ProgressionState::LotResult;
        if(p.currentMap()!=world_maps::Firelink || index>=sizeof(firelink_source::kTreasures)/sizeof(firelink_source::kTreasures[0]))return Result::UnknownLot;
        const auto& t=firelink_source::kTreasures[index];
        if(p.flag(t.flag))return Result::AlreadyAwarded;
        ProgressionState next=p;
        if(!next.add(inventoryKey(ItemKind(t.category),t.item),t.count) || !next.setFlag(t.flag))return Result::Capacity;
        p=next;return Result::Awarded;
    }
private:
    int npc_=-1;
    uint16_t state_=0,line_=0;
};
}
