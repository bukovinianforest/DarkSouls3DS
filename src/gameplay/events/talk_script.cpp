#include "talk_script.h"
#include <cstdio>
#include <cstdlib>
#include "engine/core/crc32.h"
namespace ds::gameplay::events {
namespace {
constexpr uint32_t kMaxFile=256u<<10,kMaxSections=16;
constexpr unsigned kMaxTransitions=8;                   // of one step
template<class T> bool section(const uint8_t* file,const dsf::FileHeader& h,uint32_t type,Table<T>* out) {
    const auto* table=reinterpret_cast<const dsf::SectionEntry*>(file+h.section_table_offset);
    for(uint32_t i=0;i<h.section_count;++i) {
        const auto& s=table[i];
        if(s.type!=type)continue;
        if(s.offset%4 || uint64_t(s.count)*sizeof(T)!=s.size || uint64_t(s.offset)+s.size>h.meta_end)return false;
        out->rows=reinterpret_cast<const T*>(file+s.offset);out->count=s.count;
        return true;
    }
    return false;
}
template<class T,class Id> const T* find(const Table<T>& t,Id T::*key,Id id) {
    uint32_t lo=0,hi=t.count;
    while(lo<hi){const uint32_t mid=(lo+hi)/2;if(t[mid].*key<id)lo=mid+1;else hi=mid;}
    return lo<t.count && t[lo].*key==id?&t[lo]:nullptr;
}
bool holds(uint32_t first,uint32_t n,uint32_t all) { return first<=all && n<=all-first; }
// What a script calls the player's status (native 0x4D7370), in GetStatus, ComparePlayerStatus and ChangePlayerStats.
enum Status : int { kSouls=8, kHumanity=10, kCovenant=11, kSex=12, kDevotion=15, kFirstDevotion=17, kLastDevotion=23, kKnownCovenant=31 };
constexpr unsigned kNoCovenant=0;
// The covenant whose points a status counts.
unsigned devoted(int status,const ProgressionState& s) {
    return status==kDevotion?s.covenant():status>=kFirstDevotion && status<=kLastDevotion?
        unsigned(status-kFirstDevotion)+ProgressionState::kFirstDevoted:kNoCovenant;
}
int statusOf(int status,const ProgressionState& s) {
    constexpr Attribute attributes[]={Attribute::Vitality,Attribute::Attunement,Attribute::Endurance,Attribute::Strength,
                                      Attribute::Dexterity,Attribute::Intelligence,Attribute::Faith};
    if(status>=0 && status<7)return s.stats().get(attributes[status]);
    if(status==kSouls)return int(s.souls());
    if(status==kHumanity)return int(s.humanity());
    if(status==kCovenant)return int(s.covenant());
    if(status==kSex)return 1;                           // every class of the port is a man (CharaInitParam.npcPlayerSex)
    if(status==16)return int(ProgressionState::devotionRank(s.devotion(s.covenant())));
    if(status>=24 && status<=30)return int(ProgressionState::devotionRank(s.devotion(unsigned(status-24)+ProgressionState::kFirstDevoted)));
    return int(s.devotion(devoted(status,s)));          // 13 and 14 count what only online play gives
}
bool compares(double a,int how,double b) {              // native 0x4DA7F0
    switch(how){case 0:return a==b;case 1:return a<b;case 2:return a>b;case 3:return a<=b;case 4:return a>=b;case 5:return a!=b;default:return false;}
}
int combined(int a,int how,int b) {                     // native 0x4DDFD0
    switch(how){case 0:return a+b;case 1:return a-b;case 2:return a*b;case 3:return b?a/b:a;case 4:return b?a%b:a;case 5:return b;default:return 0;}
}
bool equipped(int kind,uint32_t id,const ProgressionState& s) {      // 0 weapon, 1 armour, 2 ring
    using Slot=EquipmentSlot;
    const auto in=[&](Slot first,Slot last) {
        for(unsigned i=unsigned(first);i<=unsigned(last);++i)if(s.equipped(Slot(i))==id)return true;
        return false;
    };
    return id && (kind==0?in(Slot::RightHand1,Slot::LeftHand2):kind==1?in(Slot::Head,Slot::Legs):kind==2 && in(Slot::Ring1,Slot::Ring2));
}
// Most tests are a row of "and"s: what the player does, flags, then where they stand. Marks the operators after which a
// false answer is the answer of the whole test, because only "and"s are left to join it. Every test has words of its own.
constexpr uint16_t kFinal=0x100;
void markFinal(uint16_t* code,unsigned size) {
    uint16_t* last[64];                                 // the operators that leave one value
    unsigned depth=0,n=0;
    for(unsigned i=0;i<size;++i) {
        const unsigned kind=code[i]>>12,operand=code[i]&0xFFF;
        if(kind!=dsf::kTalkOperator){depth+=kind==dsf::kTalkCall?1-(operand>>8):1;continue;}
        depth-=operand!=dsf::kTalkNot;
        if(depth==1){if(n==64)return;last[n++]=code+i;}
    }
    for(bool final=true;final && n;) {
        uint16_t& word=*last[--n];
        final=(word&0xFFF)==dsf::kTalkAnd;
        word|=kFinal;
    }
}
uint32_t price(double base,double times,const ProgressionState& s) { return uint32_t(double(s.stats().level)*base*times); }
// The arguments a command reads; the file may carry more.
constexpr uint8_t kArguments[dsf::kTalkOpCount]={2,1,1,0,3,0,0,0,2,0,0,2,1,2,0,0,3,3,0,3,0,2,2,2,0};
}
LoadError TalkData::load(const char* path) {
    unload();
    FILE* f=path?std::fopen(path,"rb"):nullptr;
    if(!f)return LoadError::FileNotFound;
    std::fseek(f,0,SEEK_END);const long size=std::ftell(f);std::fseek(f,0,SEEK_SET);
    LoadError e=LoadError::None;
    if(size<long(sizeof(dsf::FileHeader)) || size>long(kMaxFile))e=LoadError::Truncated;
    else if(!(file_=static_cast<uint8_t*>(std::malloc(size_t(size)))))e=LoadError::OutOfMemory;
    else if(std::fread(file_,1,size_t(size),f)!=size_t(size))e=LoadError::ReadFailed;
    std::fclose(f);
    if(e==LoadError::None)e=bind(uint32_t(size));
    if(e!=LoadError::None)unload();
    return e;
}
void TalkData::unload() {
    std::free(file_);file_=nullptr;bytes_=0;
    scripts={};states={};commands={};arguments={};transitions={};code={};constants={};lines={};texts={};text={};stock={};
}
LoadError TalkData::bind(uint32_t size) {
    const auto& h=*reinterpret_cast<const dsf::FileHeader*>(file_);
    if(h.magic!=dsf::kTalkMagic)return LoadError::BadMagic;
    if(h.version!=dsf::kTalkVersion)return LoadError::BadVersion;
    if(h.file_size!=size || h.header_size!=sizeof(h) || h.section_table_offset!=sizeof(h) || h.meta_end>size)return LoadError::Truncated;
    if(h.section_count>kMaxSections || sizeof(h)+h.section_count*sizeof(dsf::SectionEntry)>h.meta_end)return LoadError::BadSectionTable;
    if(crc32(file_+sizeof(h),h.meta_end-sizeof(h))!=h.meta_crc32)return LoadError::CrcMismatch;
    if(!section(file_,h,dsf::kSecTalkScripts,&scripts) || !section(file_,h,dsf::kSecTalkStates,&states) ||
       !section(file_,h,dsf::kSecTalkCommands,&commands) || !section(file_,h,dsf::kSecTalkArguments,&arguments) ||
       !section(file_,h,dsf::kSecTalkTransitions,&transitions) || !section(file_,h,dsf::kSecTalkCode,&code) ||
       !section(file_,h,dsf::kSecTalkConstants,&constants) || !section(file_,h,dsf::kSecTalkLines,&lines) ||
       !section(file_,h,dsf::kSecTalkTexts,&texts) || !section(file_,h,dsf::kSecTalkTextData,&text) ||
       !section(file_,h,dsf::kSecTalkShop,&stock))return LoadError::MissingSection;
    bool ok=text.count && !text[text.count-1];
    for(uint32_t i=0;ok && i<scripts.count;++i) {
        const auto& s=scripts[i];
        ok=s.states && holds(s.first_state,s.states,states.count) && s.start>=s.first_state && s.start<s.first_state+s.states &&
            (!i || scripts[i-1].id<s.id);
        // A transition stays inside its script.
        for(uint32_t k=s.first_state;ok && k<uint32_t(s.first_state)+s.states;++k) {
            const auto& state=states[k];
            ok=holds(state.first_command,uint32_t(state.enter)+state.exit,commands.count) && holds(state.first_transition,state.transitions,transitions.count);
            for(uint32_t t=0;ok && t<state.transitions;++t) {
                const auto next=transitions[state.first_transition+t].next;
                ok=next>=s.first_state && next<s.first_state+s.states;
            }
        }
    }
    for(const auto& c:commands)
        ok=ok && c.op<dsf::kTalkOpCount && c.arguments>=kArguments[c.op] && c.arguments<=dsf::kTalkMaxArguments && holds(c.first,c.arguments,arguments.count);
    for(uint32_t i=0;ok && i<transitions.count;++i) {
        const auto& t=transitions[i];
        ok=holds(t.code,t.code_size,code.count);
        // The stack never runs dry or over, and one value is left.
        uint32_t depth=0;
        for(uint32_t k=0;ok && k<t.code_size;++k) {
            const uint32_t word=code[t.code+k],kind=word>>12,operand=word&0xFFF;
            if(kind==dsf::kTalkConstant || kind==dsf::kTalkThousandths){ok=operand<constants.count;++depth;}
            else if(kind==dsf::kTalkCall){const uint32_t n=operand>>8;ok=(operand&0xFF)<dsf::kTalkFunctionCount && n<=depth;depth+=1-n;}
            else if(kind==dsf::kTalkOperator){const uint32_t n=operand==dsf::kTalkNot?1:2;ok=operand<dsf::kTalkOperatorCount && n<=depth;depth+=1-n;}
            else ok=false;
            ok=ok && depth<=dsf::kTalkStack;
        }
        ok=ok && depth==(t.code_size?1u:0u);
        if(ok)markFinal(const_cast<uint16_t*>(code.rows)+t.code,t.code_size);
    }
    for(uint32_t i=0;ok && i<lines.count;++i)ok=lines[i].text<text.count && (!i || lines[i-1].row<lines[i].row);
    for(uint32_t i=0;ok && i<texts.count;++i)ok=texts[i].offset<text.count && (!i || texts[i-1].id<texts[i].id);
    for(uint32_t i=0;ok && i<stock.count;++i)ok=stock[i].key && stock[i].quantity>=-1 && (!i || stock[i-1].row<stock[i].row);
    if(!ok)return LoadError::BadReference;
    bytes_=size;
    return LoadError::None;
}
int TalkData::script(uint32_t talk) const {
    const auto* s=find(scripts,&dsf::TalkScript::id,talk);
    return s?int(s-scripts.rows):-1;
}
const dsf::TalkLine* TalkData::line(uint32_t row) const { return find(lines,&dsf::TalkLine::row,row); }
const char* TalkData::message(int32_t id) const {
    const auto* t=find(texts,&dsf::TalkText::id,id);
    return t?text.rows+t->offset:"";
}
Table<dsf::TalkShopRow> TalkData::shop(int32_t first,int32_t last) const {
    Table<dsf::TalkShopRow> out;
    for(const auto& r:stock)if(int64_t(r.row)>=first && int64_t(r.row)<=last){if(!out.count)out.rows=&r;++out.count;}
    return out;
}

bool TalkMachine::bind(const TalkData& data,uint32_t talk) {
    *this=TalkMachine();
    row_=data.script(talk);
    if(row_<0)return false;
    data_=&data;state_=data.scripts[row_].start;
    return true;
}
void TalkMachine::nextLine() {
    if(!line_)return;
    // The rows of one conversation follow each other without a gap (dialogue_data.conversation_rows).
    const uint32_t next=line_->row+1;
    ++line_;++line_serial_;
    if(line_==data_->lines.end() || line_->row!=next)line_=nullptr;
}
void TalkMachine::closeWindow() {
    if(window_==Window::List)closeList(0);
    else if(window_==Window::Dialog){window_=Window::None;dialog_result_=0;}
    else window_=Window::None;
}
TalkMachine::Gift TalkMachine::takeGift(uint32_t* key,uint32_t* count) {
    const Gift g=gift_;gift_=Gift::None;*key=gift_key_;*count=gift_count_;
    return g;
}
void TalkMachine::change(int32_t type,int32_t id,int32_t count,ProgressionState& state) {
    if(type<0 || type>3 || id<=0 || !count)return;
    const uint32_t key=inventoryKey(ItemKind(type),uint32_t(id));
    if(count<0){state.consume(key,amount_?amount_:uint32_t(-count));return;}
    gift_=state.add(key,uint32_t(count))?Gift::Given:Gift::NoRoom;
    gift_key_=key;gift_count_=uint32_t(count);
}
void TalkMachine::changeStatus(int32_t status,int32_t how,int32_t value,ProgressionState& s) {
    const int n=combined(statusOf(status,s),how,amount_?int(amount_):value);
    if(status==kHumanity){if(n>=0 && uint32_t(n)<s.humanity())s.loseHumanity(s.humanity()-uint32_t(n));}
    else if(status==kCovenant)s.joinCovenant(unsigned(n));
    else if(status==kKnownCovenant)s.learnCovenant(unsigned(n));
    else if(const unsigned c=devoted(status,s)) {
        ranked_=uint8_t(c);points_before_=uint8_t(s.devotion(c));
        s.setDevotion(c,n<0?0:unsigned(n));
    }
}
// Native 0x4DA920 case 17: the offering of each covenant's question, and how many the player may give.
unsigned TalkMachine::dialogLimit(const ProgressionState& s) const {
    struct Offering { int32_t text; uint16_t goods; uint8_t covenant; };
    constexpr Offering offerings[]={{10020200,375,3},{10020201,0,4},{10020202,1110,5},{10020203,109,6},{10020204,374,8},{10020205,0,0}};
    if(window_!=Window::Dialog || dialog_kind_!=3)return 0;
    for(const auto& o:offerings)if(o.text==dialog_text_) {
        const unsigned held=o.goods?s.quantity(o.goods):s.humanity(),points=s.devotion(o.covenant);
        const unsigned room=o.covenant?(points<100?100-points:1):99;
        return held<1?1:held<room?held:room;
    }
    return 0;
}
void TalkMachine::run(const dsf::TalkCommand& c,const Game& game) {
    const int32_t* a=data_->arguments.rows+c.first;
    switch(c.op) {
        case dsf::kTalkSetFlag:
            if(a[0]>0 && game.flag(uint32_t(a[0]))!=(a[1]!=0)){game.setFlag(uint32_t(a[0]),a[1]!=0);flags_changed_=true;}
            break;
        case dsf::kTalkToPlayer:line_=data_->line(uint32_t(a[0]));++line_serial_;break;
        case dsf::kTalkOneLineHelp:help_=a[0];break;
        case dsf::kTalkForceEnd:skipLines();quiet_=kQuietSeconds;break;
        case dsf::kTalkAddList:
            if(entry_count_<kMaxEntries && (a[2]<0 || game.flag(uint32_t(a[2]))))entries_[entry_count_++]={int16_t(a[0]),a[1]};
            break;
        case dsf::kTalkClearList:entry_count_=0;break;
        case dsf::kTalkShowList:show(Window::List);list_result_=-1;break;
        case dsf::kTalkCloseList:if(window_==Window::List)window_=Window::None;break;
        case dsf::kTalkOpenDialog:show(Window::Dialog);dialog_kind_=uint8_t(a[0]);dialog_text_=a[1];dialog_result_=-1;amount_=0;break;
        case dsf::kTalkCloseDialog:if(window_==Window::Dialog)window_=Window::None;break;
        case dsf::kTalkCloseMenu:if(window_!=Window::Dialog)window_=Window::None;break;
        case dsf::kTalkRegularShop:show(Window::Shop);argument_[0]=a[0];argument_[1]=a[1];used_=false;break;
        case dsf::kTalkEnhanceShop:show(Window::Enhance);argument_[0]=a[0];used_=false;break;
        case dsf::kTalkCombineMenuFlag:
            if(const int32_t n=a[1]-kFirstMenuFlag;n>=0 && n<32) {
                if(game.flag(uint32_t(a[0])))menu_flags_|=1u<<n;else menu_flags_&=~(1u<<n);
            }
            break;
        case dsf::kTalkChangeShop:show(Window::Change);used_=false;break;
        case dsf::kTalkRepairShop:show(Window::Repair);used_=false;break;
        case dsf::kTalkGiveGoods:
        case dsf::kTalkChangeQuantity:change(a[0],a[1],a[2],game.state);break;
        case dsf::kTalkForgive:attacked_=false;break;
        case dsf::kTalkChangeStatus:changeStatus(a[0],a[1],a[2],game.state);flags_changed_=true;break;
        case dsf::kTalkBreakCovenant:game.state.betrayCovenant();flags_changed_=true;break;
        case dsf::kTalkReplaceGoods:
            if(const uint32_t n=a[0]>0 && a[1]>0?game.state.quantity(uint32_t(a[0])):0) {
                game.state.consume(uint32_t(a[0]),n);game.state.add(uint32_t(a[1]),n);flags_changed_=true;
            }
            break;
        case dsf::kTalkPriceTag:price_tag_=price(a[0],a[1],game.state);break;
        case dsf::kTalkPayPrice:game.state.spendSouls(price(a[0],a[1],game.state));flags_changed_=true;break;
        case dsf::kTalkSellShop:show(Window::Sell);used_=false;break;
        default:break;
    }
}
void TalkMachine::enter(unsigned state,const Game& game) {
    if(started_) {
        const auto& old=data_->states[state_];
        for(unsigned i=0;i<old.exit;++i)run(data_->commands[old.first_command+old.enter+i],game);
    }
    started_=true;state_=uint16_t(state);
    const auto& s=data_->states[state_];
    for(unsigned i=0;i<s.enter;++i)run(data_->commands[s.first_command+i],game);
}
double TalkMachine::call(unsigned function,const double* a,unsigned n,const TalkView& v,const Game& game) const {
    const auto id=[&](unsigned i) { return i<n && a[i]>0?uint32_t(a[i]):0u; };
    switch(function) {
        case dsf::kTalkDistance:return double(v.distance);
        case dsf::kTalkAngle:return double(v.angle);
        case dsf::kTalkHeight:return double(v.height);
        case dsf::kTalkSelfDead:return v.dead;
        case dsf::kTalkSelfDisabled:return v.disabled;
        case dsf::kTalkFlag:return id(0) && game.flag(id(0));
        case dsf::kTalkDialogResult:return dialog_result_;
        case dsf::kTalkDialogOpen:return window_==Window::Dialog;
        case dsf::kTalkMenuOpen:           // the menu numbers of the shops; what the port has no menu for closes at once
            return id(0)==11?window_==Window::Shop:id(0)==12?window_==Window::Repair:id(0)==64?window_==Window::Sell:
                id(0)==13 && (window_==Window::Enhance || window_==Window::Change);
        case dsf::kTalkEnded:return !line_;
        case dsf::kTalkAttacked:return attacked_;
        case dsf::kTalkHelpShown:return help_>0;
        case dsf::kTalkListResult:return list_result_;
        case dsf::kTalkPlayerDead:return v.player_dead;
        case dsf::kTalkPressed:return v.talk;
        case dsf::kTalkMayTalk:return quiet_<=0;
        case dsf::kTalkHasItem:return n>1 && a[0]>=0 && a[0]<=3 && id(1) && game.state.has(inventoryKey(ItemKind(unsigned(a[0])),id(1)));
        case dsf::kTalkPlayerAttacks:return v.player_attacks;
        case dsf::kTalkPlayerMoves:return v.player_moves;
        case dsf::kTalkMenuUsed:return used_;
        case dsf::kTalkSelfHealth:return double(v.health);
        case dsf::kTalkOtherTalks:return v.other_talks;
        case dsf::kTalkCompareStatus:return n>2 && compares(statusOf(int(a[0]),game.state),int(a[1]),a[2]);
        case dsf::kTalkStatus:return n?statusOf(int(a[0]),game.state):0;
        case dsf::kTalkRankReached: {      // the last offering took the points of this status past a[1]
            const unsigned c=n>1?devoted(int(a[0]),game.state):kNoCovenant;
            return c && c==ranked_ && points_before_<a[1] && game.state.devotion(c)>=a[1];
        }
        case dsf::kTalkComparePrice:return n>2 && compares(price(a[0],a[1],game.state),int(a[2]),game.state.souls());
        case dsf::kTalkPlayerForm:return game.state.human()?0:8;                    // chrType: human, hollow
        case dsf::kTalkEquipped:return n>1 && equipped(int(a[0]),id(1),game.state);
        case dsf::kTalkCompareGoods:return n>3 && a[0]>=0 && a[0]<=3 && compares(id(1)?game.state.quantity(inventoryKey(ItemKind(unsigned(a[0])),id(1))):0,int(a[2]),a[3]);
        case dsf::kTalkPlayerHealth:return double(v.player_health);
        case dsf::kTalkSideAngle: {        // from an axis turned that far to either side
            const double side=n?(a[0]<0?-a[0]:a[0]):0,angle=double(v.angle);
            return angle>side?angle-side:side-angle;
        }
        default:return 0;
    }
}
bool TalkMachine::test(const dsf::TalkTransition& t,const TalkView& view,const Game& game) const {
    if(!t.code_size)return true;
    double stack[dsf::kTalkStack];
    unsigned n=0;
    for(unsigned i=0;i<t.code_size;++i) {
        const unsigned word=data_->code[t.code+i],kind=word>>12,operand=word&0xFFF;
        if(kind==dsf::kTalkConstant)stack[n++]=data_->constants[operand];
        else if(kind==dsf::kTalkThousandths)stack[n++]=data_->constants[operand]*.001;
        else if(kind==dsf::kTalkCall) {
            const unsigned count=operand>>8;n-=count;
            stack[n]=call(operand&0xFF,stack+n,count,view,game);++n;
        } else {
            const unsigned op=operand&~unsigned(kFinal);
            const double b=stack[n-1];
            if(op!=dsf::kTalkNot)--n;
            double& a=stack[n-1];
            switch(op) {
                case dsf::kTalkNot:a=a==0;break;
                case dsf::kTalkEqual:a=a==b;break;
                case dsf::kTalkNotEqual:a=a!=b;break;
                case dsf::kTalkLess:a=a<b;break;
                case dsf::kTalkLessEqual:a=a<=b;break;
                case dsf::kTalkGreater:a=a>b;break;
                case dsf::kTalkGreaterEqual:a=a>=b;break;
                case dsf::kTalkAnd:a=a!=0 && b!=0;break;
                case dsf::kTalkOr:a=a!=0 || b!=0;break;
                default:a+=b;break;
            }
            if(operand&kFinal && a==0)return false;
        }
    }
    return stack[0]!=0;
}
void TalkMachine::step(const TalkView& view,ProgressionState& state,float dt,FlagStore* flags) {
    if(!bound())return;
    const Game game{state,flags};
    attacked_|=view.attacked;
    quiet_=quiet_>dt?quiet_-dt:0;
    if(!started_)enter(state_,game);
    TalkView v=view;
    for(unsigned moves=0;moves<kMaxTransitions;++moves) {
        const auto& s=data_->states[state_];
        unsigned i=0;
        while(i<s.transitions && !test(data_->transitions[s.first_transition+i],v,game))++i;
        if(i==s.transitions)return;
        enter(data_->transitions[s.first_transition+i].next,game);
        v.talk=false;                                   // one press answers one state
    }
}
} // namespace ds::gameplay::events
