#pragma once
#include "merchant_profile.h"
#include "merchant_transaction.h"

namespace ds::gameplay {
// One bounded menu/receipt owner for source-specific merchant profiles.
class Merchant {
public:
    enum class Stage:uint8_t { Closed,Talk,Menu,Shop,Confirm };
    using Purchase=MerchantTransaction::Result;
    explicit Merchant(const MerchantProfile& profile):profile_(&profile){}
    const MerchantProfile& profile()const{return *profile_;}
    bool bind(const MerchantProfile& profile) {
        if(active() || !profile.items || !profile.item_count)return false;
        profile_=&profile;return true;
    }
    Stage stage()const{return stage_;}
    bool active()const{return stage_!=Stage::Closed;}
    uint16_t state()const{return state_;}
    uint16_t line()const{return line_;}
    // A redraw consumes no new line. Failed playback also consumes the receipt,
    // so missing audio cannot restart/retry on each UI redraw.
    bool takeLineChange() {
        if(published_line_==line_revision_)return false;
        published_line_=line_revision_;return true;
    }
    // DualScreenUI already assigns a monotonic serial. Keep its last accepted
    // receipt across close/reopen, including wrap, to reject delayed delivery.
    bool acceptInput(uint32_t serial) {
        const uint32_t delta=serial-input_serial_;
        if(have_input_ && (!delta || delta>=0x80000000u))return false;
        input_serial_=serial;have_input_=true;return true;
    }
    unsigned page()const{return page_;}
    unsigned selected()const{return selected_;}
    unsigned amount()const{return amount_;}
    unsigned itemCount()const{return profile_->item_count;}
    const MerchantShopItem* item(unsigned index)const {
        return index<itemCount()?&profile_->items[index]:nullptr;
    }
    bool available(const ProgressionState& p)const {
        return p.currentMap()==profile_->map && !p.flag(profile_->hostile_flag) && !p.flag(profile_->dead_flag);
    }
    bool open(const ProgressionState& p) {
        if(active() || !available(p))return false;
        const auto state=select(profile_->greeting,profile_->greeting_count,p);
        if(!state)return false;
        close();stage_=Stage::Talk;state_=state;++line_revision_;return true;
    }
    void close(){if(active())++line_revision_;stage_=Stage::Closed;state_=line_=0;page_=selected_=0;amount_=1;purchased_=false;}
    bool advance(ProgressionState& p,unsigned count) {
        if(!available(p)){close();return false;}
        if(stage_!=Stage::Talk || !count || line_>=count)return false;
        if(line_+1<count){++line_;++line_revision_;return true;}
        const MerchantDialogueEnd* end=nullptr;
        for(unsigned i=0;i<profile_->ending_count;++i)if(profile_->endings[i].state==state_)end=&profile_->endings[i];
        if(!end)return false;
        ProgressionState next=p;
        for(const auto& flag:end->changes)if(flag.id && !next.setFlag(flag.id,flag.enabled))return false;
        p=next;
        if(end->close)close();else{stage_=Stage::Menu;state_=line_=0;++line_revision_;}
        return true;
    }
    bool choose(unsigned slot,const ProgressionState& p) {
        if(!available(p)){close();return false;}
        if(stage_==Stage::Menu && slot==1) {
            const auto state=select(profile_->talk,profile_->talk_count,p);
            if(!state)return false;
            stage_=Stage::Talk;state_=state;line_=0;++line_revision_;return true;
        }
        return chooseCommon(slot);
    }
    void page(int delta) {
        if(stage_!=Stage::Shop)return;
        const int pages=int((itemCount()+2)/3);
        page_=unsigned((int(page_)+delta%pages+pages)%pages);
    }
    bool leave(const ProgressionState& p) {
        if(!available(p)){close();return false;}
        if(stage_!=Stage::Menu)return false;
        const auto state=purchased_?select(profile_->paid_leave,profile_->paid_leave_count,p):
                                    select(profile_->unpaid_leave,profile_->unpaid_leave_count,p);
        if(!state)return false;
        stage_=Stage::Talk;state_=state;line_=0;++line_revision_;return true;
    }
    void back() {
        if(stage_==Stage::Confirm)stage_=Stage::Shop;
        else if(stage_==Stage::Shop)stage_=Stage::Menu;
        else close();
    }
    void adjust(int delta) {
        if(stage_!=Stage::Confirm)return;
        const unsigned maximum=purchaseLimit(selected_);
        if(delta>0 && amount_<maximum)++amount_;
        if(delta<0 && amount_>1)--amount_;
    }
    Purchase confirm(ProgressionState& p) {
        if(stage_!=Stage::Confirm)return Purchase::Invalid;
        if(!available(p)){close();return Purchase::Invalid;}
        const auto result=buy(selected_,p,amount_);
        stage_=Stage::Shop; // Consume this confirm receipt even on failure.
        if(result==Purchase::Bought)purchased_=true;
        return result;
    }
    unsigned remaining(unsigned index,const ProgressionState& p)const {
        return item(index)?MerchantTransaction::remaining(*item(index),p):0;
    }
    unsigned maximumOwned(unsigned index)const {
        return !item(index)?0:profile_->maximum_owned?profile_->maximum_owned[index]:
               profile_->items[index].category==3?99u:UINT32_MAX;
    }
    unsigned purchaseLimit(unsigned index)const {
        if(!item(index))return 0;
        const auto maximum=maximumOwned(index);
        return item(index)->category!=3?1:maximum<99?maximum:99;
    }
    Purchase buy(unsigned index,ProgressionState& p,unsigned amount=1)const {
        if(!item(index) || !available(p))return Purchase::Invalid;
        return MerchantTransaction::buy(*item(index),p,amount,maximumOwned(index));
    }
protected:
    bool chooseCommon(unsigned slot) {
        if(stage_==Stage::Menu) {
            if(slot==0){stage_=Stage::Shop;page_=0;return true;}
            if(slot==2){close();return true;}
        } else if(stage_==Stage::Shop && slot<3 && page_*3+slot<itemCount()) {
            selected_=page_*3+slot;amount_=1;stage_=Stage::Confirm;return true;
        } else if(stage_==Stage::Confirm && slot==1){stage_=Stage::Shop;return true;}
        return false;
    }
    // Compatibility for the former female-only choose(slot) API: its Talk rule
    // is unconditional. Conditional profiles must supply current progression.
    bool chooseUnconditional(unsigned slot) {
        if(stage_==Stage::Menu && slot==1) {
            if(profile_->talk_count!=1)return false;
            for(const auto& flag:profile_->talk[0].conditions)if(flag.id)return false;
            stage_=Stage::Talk;state_=profile_->talk[0].state;line_=0;++line_revision_;return true;
        }
        return chooseCommon(slot);
    }
private:
    static uint16_t select(const MerchantDialogueRule* rules,unsigned count,const ProgressionState& p) {
        for(unsigned i=0;i<count;++i) {
            bool match=true;
            for(const auto& flag:rules[i].conditions)if(flag.id && p.flag(flag.id)!=flag.enabled)match=false;
            if(match)return rules[i].state;
        }
        return 0;
    }
    const MerchantProfile* profile_;
    Stage stage_=Stage::Closed;
    uint16_t state_=0,line_=0;
    unsigned page_=0,selected_=0,amount_=1;
    bool purchased_=false,have_input_=false;
    uint32_t line_revision_=0,published_line_=0;
    uint32_t input_serial_=0;
};
}
