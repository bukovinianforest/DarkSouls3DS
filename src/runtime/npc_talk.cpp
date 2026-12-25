#include "npc_talk.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "gameplay/progression/item_catalog.h"
#include "gameplay/progression/merchant_transaction.h"
#include "ui/ui_catalog.h"
#include "ui/ui_gameplay_adapter.h"
namespace ds::runtime {
using namespace gameplay;
using namespace gameplay::events;
using Window=TalkMachine::Window;
namespace {
void copy(char* out,size_t size,const char* text) { std::snprintf(out,size,"%s",text?text:""); }
ui::ItemRef itemOf(uint8_t category,uint32_t id) {
    constexpr ui::ItemSpace spaces[]={ui::ItemSpace::Weapon,ui::ItemSpace::Armor,ui::ItemSpace::Ring,ui::ItemSpace::Goods};
    return category<4?ui::ItemRef{spaces[category],id}:ui::ItemRef();
}
void nameOf(uint8_t category,uint32_t id,char* out,size_t size) {
    if(!item_catalog::name(inventoryKey(ItemKind(category),id),out,size))std::snprintf(out,size,"Item %lu",(unsigned long)id);
}
// A text names the souls asked for where the original writes this.
constexpr char kPriceTag[]="<?evntAcquittalPrice?>";
// How long a remark stays: a voice of the original speaks about 14 letters a second.
float remarkSeconds(const char* text) { return 1.5f+float(std::strlen(text))/14.f; }
}
void NpcTalk::reset() {
    data_.unload();flags_=nullptr;
    for(auto& s:speakers_)s=Speaker();
    count_=0;owner_=pressed_=-1;remark_=0;window_serial_=voice_=0;amount_=1;notice_="";
    stale_=changed_=improved_=voice_changed_=buying_=false;
    list_=shop_=ListCursor();improve_=ImproveMenu();view_=TalkView();
}
bool NpcTalk::add(uint32_t talk,int actor,const char* name) {
    if(count_>=kMaxSpeakers || !speakers_[count_].machine.bind(data_,talk))return false;
    speakers_[count_].actor=actor;speakers_[count_].name=name;++count_;
    return true;
}
void NpcTalk::restart(ui::DualScreenUI* ui) {
    if(ui)close(*ui);
    owner_=pressed_=-1;remark_=0;
    for(unsigned i=0;i<count_;++i) {
        auto& m=speakers_[i].machine;
        m.bind(data_,m.talk());speakers_[i].line_serial=0;
    }
}
int NpcTalk::offered() const {
    if(owner_<0)for(unsigned i=0;i<count_;++i)if(speakers_[i].machine.helpShown() && !speakers_[i].machine.engaged())return int(i);
    return -1;
}
void NpcTalk::update(TalkView* views,ProgressionState& state,ui::DualScreenUI& ui,float dt) {
    for(unsigned i=0;i<count_;++i) {
        auto& s=speakers_[i];TalkView& v=views[i];
        const bool pressed=pressed_==int(i);
        v.talk=pressed;v.other_talks=owner_>=0 && owner_!=int(i);
        // Those too far to talk with take turns: their scripts only watch flags and distances meanwhile.
        const bool far=owner_!=int(i) && v.distance>kNear && !v.attacked && !s.machine.engaged();
        if(far && (turn_+i)%kTurns)continue;
        const float passed=far?dt*float(kTurns):dt;
        s.machine.step(v,state,passed,flags_);
        if(owner_<0 && s.machine.engaged() && (pressed || s.machine.window()!=Window::None)) {
            owner_=int(i);window_serial_=0;list_=ListCursor();remark_=0;
            s.line_serial=s.machine.line()?s.machine.lineSerial()-1:s.machine.lineSerial();
        }
        if(owner_==int(i))view_=v;
        else if(s.line_serial!=s.machine.lineSerial()) {        // a remark: heard, not shown, and it ends by itself
            s.line_serial=s.machine.lineSerial();
            const auto* line=s.machine.line();
            if(owner_<0)speak(line && line->voice>0?uint32_t(line->voice):0);
            remark_=line?remarkSeconds(data_.say(*line)):0;
        } else if(s.machine.line() && remark_>0 && (remark_-=passed)<=0)s.machine.nextLine();
    }
    pressed_=-1;++turn_;
    settle(state,ui);
}
// After a step or an answer: who speaks, which window is open.
void NpcTalk::settle(ProgressionState& state,ui::DualScreenUI& ui) {
    for(unsigned i=0;i<count_;++i) {
        auto& m=speakers_[i].machine;uint32_t key=0,count=0;
        if(m.flagsChanged()){changed_=true;handOverEmbers(state);}
        const auto gift=m.takeGift(&key,&count);
        if(gift==TalkMachine::Gift::None)continue;
        changed_=true;
        if(gift==TalkMachine::Gift::NoRoom)ui.postMessage("Inventory full",3,true);
        else {
            const uint32_t kind=key>>28;
            ui.postItemNotice(kind?itemOf(uint8_t(kind-1),key&0x0FFFFFFFu):itemOf(3,key),uint16_t(count),4);
        }
    }
    if(owner_<0)return;
    auto& s=speakers_[owner_];auto& m=s.machine;
    if(!m.engaged()){close(ui);return;}
    if(window_serial_!=m.windowSerial()) {
        window_serial_=m.windowSerial();stale_=true;
        buying_=false;notice_="";amount_=1;improve_.close();shop_=ListCursor();
        if(m.window()==Window::Enhance)improve_.open(m.enhancesArmor()?ImproveList::Armor:ImproveList::Weapons);
        if(m.window()==Window::Change)improve_.open(ImproveList::Modify,m.menuFlags());
        if(m.window()==Window::Repair)improve_.open(ImproveList::Repair);
    }
    if(s.line_serial!=m.lineSerial()) {
        s.line_serial=m.lineSerial();stale_=true;
        speak(m.line() && m.line()->voice>0?uint32_t(m.line()->voice):0);
    }
    if(stale_)show(state,ui);
}
void NpcTalk::close(ui::DualScreenUI& ui) {
    if(owner_<0)return;
    auto& m=speakers_[owner_].machine;
    m.closeWindow();m.skipLines();speakers_[owner_].line_serial=m.lineSerial();
    owner_=-1;stale_=buying_=false;improve_.close();speak(0);
    ui.setDialogue({});ui.setService({});
}
NpcTalk::Goods NpcTalk::goods(const dsf::TalkShopRow& r) const {
    Goods g;
    g.row=r.row;g.price=r.price;g.flag=r.flag;g.trade=r.trade;g.trade_count=r.trade_count;g.quantity=r.quantity;
    g.category=r.key>>28?uint8_t((r.key>>28)-1):3;g.item=r.key&0x0FFFFFFFu;
    return g;
}
unsigned NpcTalk::shopRows(const ProgressionState& s,unsigned first,Goods* out,unsigned capacity) const {
    const auto& m=speakers_[owner_].machine;
    unsigned total=0;
    for(const auto& r:data_.shop(m.shopFirst(),m.shopLast())) {
        const Goods g=goods(r);
        if(!MerchantTransaction::remaining(g,s))continue;
        if(total>=first && total-first<capacity)out[total-first]=g;
        ++total;
    }
    return total;
}
// How many at once: equipment one by one, the rest up to the stock, the souls and a stack of 99.
unsigned NpcTalk::purchaseLimit(const Goods& g,const ProgressionState& s) const {
    const auto* row=item_catalog::find(inventoryKey(ItemKind(g.category),g.item));
    if(g.trade || (g.category!=3 && !(row && row->category==dsf::kItemAmmo)))return 1;
    unsigned n=MerchantTransaction::remaining(g,s);
    if(g.price && s.souls()/g.price<n)n=s.souls()/g.price;
    return n<1?1:n>99?99:n;
}
void NpcTalk::buy(ProgressionState& s) {
    Goods g;
    buying_=false;stale_=true;
    if(shopRows(s,shop_.index,&g,1)<=shop_.index)return;
    if(g.trade && s.quantity(g.trade)<g.trade_count){notice_="Not enough material";return;}
    const auto result=MerchantTransaction::buy(g,s,amount_,g.category==3?99u:UINT32_MAX);
    using Result=MerchantTransaction::Result;
    notice_=result==Result::Bought?"":result==Result::NoSouls?"Not enough souls":result==Result::SoldOut?"Sold out":"Inventory full";
    if(result!=Result::Bought)return;
    if(g.trade)s.consume(g.trade,g.trade_count);
    speakers_[owner_].machine.used();changed_=true;
    const unsigned total=shopRows(s,0,nullptr,0);
    if(shop_.index>=total)shop_.index=total?total-1:0;
}
unsigned NpcTalk::spareRows(const ProgressionState& s,unsigned first,Spare* out,unsigned capacity) const {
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
void NpcTalk::sell(ProgressionState& s) {
    Spare g;
    buying_=false;stale_=true;
    if(spareRows(s,shop_.index,&g,1)<=shop_.index || amount_>g.count || !s.consume(g.key,amount_))return;
    s.addSouls(uint32_t(std::min<uint64_t>(uint64_t(g.price)*amount_,ProgressionState::kMaxSouls)));
    speakers_[owner_].machine.used();changed_=true;
    const unsigned total=spareRows(s,0,nullptr,0);
    if(shop_.index>=total)shop_.index=total?total-1:0;
}
unsigned NpcTalk::amountLimit(const ProgressionState& s) const {
    const auto& m=speakers_[owner_].machine;
    if(m.window()==Window::Dialog)return m.dialogLimit(s);
    if(m.window()==Window::Shop && buying_){Goods g;return shopRows(s,shop_.index,&g,1)>shop_.index?purchaseLimit(g,s):1;}
    if(m.window()==Window::Sell && buying_){Spare g;return spareRows(s,shop_.index,&g,1)>shop_.index?unsigned(std::min<uint32_t>(g.count,99)):1;}
    return 0;
}
bool NpcTalk::action(const ui::UIAction& a,ProgressionState& state,ui::DualScreenUI& ui) {
    using Type=ui::UIActionType;
    const bool list=a.type==Type::ServiceMove || a.type==Type::ServicePick || a.type==Type::ServiceBack;
    const bool dialogue=a.type==Type::DialogueAdvance || a.type==Type::DialogueChoice || a.type==Type::DialogueCancel ||
        a.type==Type::DialogueLess || a.type==Type::DialogueMore;
    if(owner_<0 || (!list && !dialogue))return false;
    auto& m=speakers_[owner_].machine;
    const Window window=m.window();
    const bool yes=a.type==Type::DialogueChoice && a.slot==0;
    stale_=true;
    if(dialogue) {
        if(m.line() && window==Window::None) {
            if(a.type==Type::DialogueCancel)m.skipLines();else m.nextLine();
        } else if(const unsigned limit=amountLimit(state);limit && a.type==Type::DialogueMore) {
            amount_=amount_<limit?amount_+1:1;
        } else if(limit && a.type==Type::DialogueLess) {
            amount_=amount_>1?amount_-1:limit;
        } else if(window==Window::Dialog) {
            if(a.type==Type::DialogueCancel)m.closeWindow();else m.answerDialog(!m.dialogAsks() || yes,limit?amount_:0);
        } else if((window==Window::Shop || window==Window::Sell) && buying_) {
            if(!yes)buying_=false;
            else if(window==Window::Shop)buy(state);
            else sell(state);
        } else if(improve_.active() && improve_.asking()) {
            if(improve_.answer(yes,state)){m.used();improved_=changed_=true;}
        } else m.closeWindow();
    } else {
        const int page=ui::ServiceSnapshot::kRows;
        const int rows=a.type!=Type::ServiceMove?0:a.slot==ui::kServiceUp?-1:a.slot==ui::kServiceDown?1:a.slot==ui::kServicePageUp?-page:page;
        const auto& shown=ui.model().service;
        // A tap on another row selects it first, as in the other menus.
        const bool select=a.type==Type::ServicePick && a.slot!=shown.cursor,pick=a.type==Type::ServicePick && !select;
        const unsigned row=shown.first+a.slot;
        if(a.type==Type::ServiceBack)m.closeWindow();
        else if(window==Window::List) {
            if(select)list_.index=row;
            else if(pick)m.pickEntry(list_.index);
            else list_.move(rows,m.entryCount());
        } else if(window==Window::Shop || window==Window::Sell) {
            const unsigned total=window==Window::Shop?shopRows(state,0,nullptr,0):spareRows(state,0,nullptr,0);
            notice_="";
            if(select)shop_.index=row;
            else if(pick){amount_=1;buying_=total>shop_.index;}
            else shop_.move(rows,total);
        } else if(improve_.active()) {
            if(select)improve_.setCursor(row);
            else if(pick)improve_.pick(state);
            else improve_.move(rows,state);
        }
    }
    // The script answers at once: no frame shows the world between two of its windows.
    view_.talk=view_.attacked=false;
    m.step(view_,state,0,flags_);
    settle(state,ui);
    return true;
}
ui::ServiceSnapshot NpcTalk::listWindow(const TalkMachine& m,const char* name) const {
    ui::ServiceSnapshot s=ui::serviceWindow(name,list_.index,m.entryCount());
    for(unsigned r=0;r<s.rows;++r)copy(s.row[r].text,sizeof(s.row[r].text),data_.message(m.entry(s.first+r).text));
    return s;
}
ui::ServiceSnapshot NpcTalk::shopWindow(const ProgressionState& state,const char* name) const {
    ui::ServiceSnapshot s=ui::serviceWindow(name,shop_.index,shopRows(state,0,nullptr,0));
    std::snprintf(s.status,sizeof(s.status),"Souls %lu",(unsigned long)state.souls());
    copy(s.empty,sizeof(s.empty),"Nothing left");copy(s.pick,sizeof(s.pick),"Buy");
    Goods g[ui::ServiceSnapshot::kRows];
    shopRows(state,s.first,g,s.rows);
    for(unsigned r=0;r<s.rows;++r) {
        auto& row=s.row[r];
        row.item=itemOf(g[r].category,g[r].item);
        std::snprintf(row.value,sizeof(row.value),"%lu",(unsigned long)g[r].price);
        row.dim=g[r].price>state.souls() || (g[r].trade && state.quantity(g[r].trade)<g[r].trade_count);
        if(r!=s.cursor)continue;
        const unsigned left=MerchantTransaction::remaining(g[r],state);
        const uint32_t held=state.quantity(ItemKind(g[r].category),g[r].item);
        int n=std::snprintf(s.detail,sizeof(s.detail),"Held %lu",(unsigned long)held);
        if(left!=UINT32_MAX)n+=std::snprintf(s.detail+n,sizeof(s.detail)-size_t(n),"   Stock %u",left);
        const char* more=notice_[0]?notice_:ui::itemDescription(&ui::gameItemCatalog(),row.item);
        std::snprintf(s.detail+n,sizeof(s.detail)-size_t(n),"\n%s",more?more:"");
    }
    return s;
}
ui::ServiceSnapshot NpcTalk::sellWindow(const ProgressionState& state,const char* name) const {
    ui::ServiceSnapshot s=ui::serviceWindow(name,shop_.index,spareRows(state,0,nullptr,0));
    std::snprintf(s.status,sizeof(s.status),"Souls %lu",(unsigned long)state.souls());
    copy(s.empty,sizeof(s.empty),"Nothing to sell");copy(s.pick,sizeof(s.pick),"Sell");
    Spare g[ui::ServiceSnapshot::kRows];
    spareRows(state,s.first,g,s.rows);
    for(unsigned r=0;r<s.rows;++r) {
        auto& row=s.row[r];
        row.item=itemOf(g[r].key>>28?uint8_t((g[r].key>>28)-1):3,g[r].key&0x0FFFFFFFu);
        std::snprintf(row.value,sizeof(row.value),"%lu",(unsigned long)g[r].price);
        if(r!=s.cursor)continue;
        const char* more=ui::itemDescription(&ui::gameItemCatalog(),row.item);
        std::snprintf(s.detail,sizeof(s.detail),"Held %lu\n%s",(unsigned long)g[r].count,more?more:"");
    }
    return s;
}
ui::DialogueSnapshot NpcTalk::saleWindow(const ProgressionState& state) const {
    ui::DialogueSnapshot d;Spare g;
    if(spareRows(state,shop_.index,&g,1)<=shop_.index)return d;
    char name[56];nameOf(g.key>>28?uint8_t((g.key>>28)-1):3,g.key&0x0FFFFFFFu,name,sizeof(name));
    d.active=true;copy(d.speaker,sizeof(d.speaker),"Sale");
    std::snprintf(d.text,sizeof(d.text),"%s x%u\nPrice: %llu   Souls: %lu",name,amount_,
        (unsigned long long)(uint64_t(g.price)*amount_),(unsigned long)state.souls());
    d.vertical_choices=true;d.quantity_controls=g.count>1;
    d.choice_count=2;copy(d.choices[0],sizeof(d.choices[0]),"Yes");copy(d.choices[1],sizeof(d.choices[1]),"No");
    return d;
}
ui::DialogueSnapshot NpcTalk::purchaseWindow(const ProgressionState& state) const {
    ui::DialogueSnapshot d;Goods g;
    if(shopRows(state,shop_.index,&g,1)<=shop_.index)return d;
    char name[56];nameOf(g.category,g.item,name,sizeof(name));
    d.active=true;copy(d.speaker,sizeof(d.speaker),"Purchase");
    const uint64_t total=uint64_t(g.price)*amount_;
    int n=std::snprintf(d.text,sizeof(d.text),"%s x%u\nCost: %llu   Souls: %lu",name,amount_,(unsigned long long)total,(unsigned long)state.souls());
    if(g.trade) {
        nameOf(3,g.trade,name,sizeof(name));
        std::snprintf(d.text+n,sizeof(d.text)-size_t(n),"\n%s %u/%lu",name,unsigned(g.trade_count),(unsigned long)state.quantity(g.trade));
    }
    d.vertical_choices=true;d.quantity_controls=purchaseLimit(g,state)>1;
    d.choice_count=2;copy(d.choices[0],sizeof(d.choices[0]),"Yes");copy(d.choices[1],sizeof(d.choices[1]),"No");
    return d;
}
void NpcTalk::show(const ProgressionState& state,ui::DualScreenUI& ui) {
    const auto& s=speakers_[owner_];const auto& m=s.machine;
    ui::DialogueSnapshot d;ui::ServiceSnapshot list;
    stale_=false;
    switch(m.window()) {
        case Window::None:
            if(m.line()){d.active=true;copy(d.speaker,sizeof(d.speaker),s.name);copy(d.text,sizeof(d.text),data_.say(*m.line()));}
            break;
        case Window::List:list=listWindow(m,s.name);break;
        case Window::Shop:list=shopWindow(state,s.name);if(buying_)d=purchaseWindow(state);break;
        case Window::Sell:list=sellWindow(state,s.name);if(buying_)d=saleWindow(state);break;
        case Window::Enhance:
        case Window::Repair:
        case Window::Change:list=ui::improveService(improve_,state);d=ui::improveDialogue(improve_,state);break;
        case Window::Dialog:
            d.active=true;copy(d.speaker,sizeof(d.speaker),s.name);
            if(const char* text=data_.message(m.dialogText());const char* tag=std::strstr(text,kPriceTag))
                std::snprintf(d.text,sizeof(d.text),"%.*s%lu%s",int(tag-text),text,(unsigned long)m.priceTag(),tag+sizeof(kPriceTag)-1);
            else if(const unsigned limit=amountLimit(state))std::snprintf(d.text,sizeof(d.text),"%s\n%u of %u",text,amount_,limit);
            else copy(d.text,sizeof(d.text),text);
            d.quantity_controls=amountLimit(state)>1;d.vertical_choices=d.quantity_controls;
            if(m.dialogAsks()){d.choice_count=2;copy(d.choices[0],sizeof(d.choices[0]),"Yes");copy(d.choices[1],sizeof(d.choices[1]),"No");}
            break;
    }
    ui.setDialogue(d);ui.setService(list);
}
} // namespace ds::runtime
