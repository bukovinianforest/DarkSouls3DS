#include "event_vm.h"
#include <cstdlib>
#include <new>
namespace ds::gameplay::events {
namespace {
constexpr uint32_t kConditionCategories=1000;    // below: the instruction adds one condition to a group
constexpr float kDone=1e-5f;                     // sums of 1/30 s against a whole number of frames
bool condition(const dsf::EventInstruction& i) { return i.category<kConditionCategories; }
uint16_t latchBit(int g) { return uint16_t(1u<<(g>0?g-1:7-g)); }
bool offlineState(int state) { return state==0 || state==3; }  // 0x7E2880: host, exactly one player
}
bool compare(int type,float l,float r) {
    switch(type) {
    case 0:return l==r;
    case 1:return l!=r;
    case 2:return l>r;
    case 3:return l<r;
    case 4:return l>=r;
    case 5:return l<=r;
    default:return false;
    }
}
bool EventMachine::init(const EventData& data,EventWorld& world) {
    shutdown();
    data_=&data;world_=&world;
    uint32_t total=0;
    for(const auto& s:data.starts)total+=data.events[s.row].conditions;
    if(!data.starts.count)return true;
    instances_=new(std::nothrow) Instance[data.starts.count];
    conditions_=static_cast<Condition*>(std::malloc(sizeof(Condition)*(total?total:1)));
    if(!instances_ || !conditions_){shutdown();return false;}
    count_=data.starts.count;bytes_=count_*sizeof(Instance)+total*sizeof(Condition);
    uint32_t at=0;
    for(uint32_t i=0;i<count_;++i) {
        instances_[i].first=at;instances_[i].capacity=data.events[data.starts[i].row].conditions;at+=instances_[i].capacity;
        judge(i);
    }
    return true;
}
void EventMachine::shutdown() {
    delete[] instances_;std::free(conditions_);
    instances_=nullptr;conditions_=nullptr;count_=refused_=bytes_=0;data_=nullptr;world_=nullptr;
}
void EventMachine::fetch(uint32_t start,uint32_t line,Call* out) const {
    const auto& s=data_->starts[start];const auto& e=data_->events[s.row];
    const auto& i=data_->instructions[e.first+line];
    Call& c=*out;
    c.category=i.category;c.index=i.index;c.size=i.size;c.event=e.id;c.slot=s.slot;
    c.bytes=data_->arguments.rows+i.arguments;
    if(!i.parameters)return;
    std::memcpy(c.own,c.bytes,i.size);
    c.bytes=c.own;
    for(uint32_t k=0;k<i.parameters;++k) {
        const auto& p=data_->parameters[i.first_parameter+k];
        for(uint32_t b=0;b<p.size;++b)c.own[p.write+b]=p.read+b<s.size?data_->arguments[s.arguments+p.read+b]:0;
    }
}
// A condition this port cannot answer counts as false. That only delays an OR group another condition can fulfil; any
// other one would hold the event for ever after its first actions, so such an event does not start.
void EventMachine::judge(uint32_t start) {
    Instance& in=instances_[start];
    const auto& e=row(in);
    for(uint32_t n=0;n<e.count;++n) {
        Call c;fetch(start,n,&c);
        const bool has=support(c.category,c.index)!=Support::None;
        const bool known=has && (support(c.category,c.index)!=Support::Test || world_->knows(c));
        if(known)continue;
        if(c.category<kConditionCategories && c.s8(0)<0) {
            bool other=false;
            for(uint32_t k=0;k<e.count && !other;++k) {
                Call o;fetch(start,k,&o);
                other=k!=n && o.category<kConditionCategories && o.s8(0)==c.s8(0) && support(o.category,o.index)!=Support::None &&
                    (support(o.category,o.index)!=Support::Test || world_->knows(o));
            }
            if(other){if(in.verdict==Verdict::Runs){in.verdict=Verdict::Partial;in.blocker=uint16_t(n);}continue;}
        }
        in.blocker=uint16_t(n);
        if(data_->starts[start].initial){in.verdict=Verdict::Partial;continue;}
        in.verdict=has?Verdict::NoEntity:Verdict::NoInstruction;
        return;
    }
}
uint32_t EventMachine::running() const {
    uint32_t n=0;
    for(uint32_t i=0;i<count_;++i)n+=alive(i);
    return n;
}
void EventMachine::start() {
    for(uint32_t i=0;i<count_;++i)if(data_->starts[i].initial)run(data_->starts[i].slot,row(instances_[i]).id,nullptr,0);
    for(uint32_t i=0;i<count_;++i)if(instances_[i].state==State::Pending && row(instances_[i]).id==50) {
        instances_[i].state=State::Running;step(instances_[i],0);
    }
}
void EventMachine::update(float dt) {
    for(uint32_t i=0;i<count_;++i)if(instances_[i].state==State::Pending)instances_[i].state=State::Running;
    uint32_t now=world_->flagRevision();
    for(uint32_t i=0;i<count_;++i) {
        Instance& in=instances_[i];
        if(in.state!=State::Running || (now && in.settled && !in.live && in.seen==now))continue;
        step(in,dt);now=world_->flagRevision();
    }
}
void EventMachine::rest() {
    for(uint32_t i=0;i<count_;++i) {
        Instance& in=instances_[i];
        if(!in.started || !row(in).rest)continue;
        in.line=0;in.latched=0;in.conditions=0;in.settled=false;
        in.state=row(in).rest==1?State::Pending:State::Idle;
        if(in.state==State::Idle)in.started=false;
    }
}
void EventMachine::reset() {
    for(uint32_t i=0;i<count_;++i) {
        Instance& in=instances_[i];
        in.line=0;in.latched=0;in.conditions=0;in.settled=in.started=in.asked=false;in.state=State::Idle;
    }
    refused_=0;
}
void EventMachine::run(int32_t slot,uint32_t event,const uint8_t* args,uint32_t size) {
    int found=-1;
    for(uint32_t i=0;i<count_;++i) {
        const auto& s=data_->starts[i];
        if(s.slot!=slot || data_->events[s.row].id!=event)continue;
        if(alive(i))return;                      // 0x7C69A0: the same id and slot already runs
        if(found<0 && s.size==size && (!size || !std::memcmp(data_->arguments.rows+s.arguments,args,size)))found=int(i);
    }
    if(found<0)return;                           // the script names an event it does not define
    Instance& in=instances_[found];
    if(!runnable(in)){refused_+=!in.asked;in.asked=true;return;}
    in.line=0;in.latched=0;in.conditions=0;in.settled=false;in.started=in.asked=true;in.state=State::Pending;
}
bool EventMachine::group(const Instance& in,int g,const Condition* before) const {
    bool any=false,all=true,one=false;
    for(const Condition* c=conditions_+in.first;c!=conditions_+in.first+in.conditions && c!=before;++c)
        if(c->group==g){any=true;all=all && c->value;one=one || c->value;}
    return !any || (g>=0?all:one);
}
bool EventMachine::evaluate(Instance& in,Condition& c,float dt) {
    const Ask ask=Ask(c.ask);
    if(ask==Ask::Timer){c.of.value-=dt;c.value=c.of.value<=kDone;return true;}
    // Native 0x7D35F0: a button is only looked at while the conditions before it let its group through. The others only
    // read the game, and once those before them have decided the group their value is not asked for either. Hearing of
    // an object action is not only reading: it marks the action as heard.
    bool armed=true;
    for(const Condition* k=conditions_+in.first;k!=&c && armed;++k)if(k->group==c.group)armed=c.group>=0?k->value:!k->value;
    if(!armed && !c.hears){c.value=false;return false;}
    if(ask==Ask::Group){c.value=group(in,c.of.compare)==bool(c.wanted);return false;}
    if(ask==Ask::Flag){c.value=world_->flag(c.of.id)==bool(c.wanted);return false;}
    if(ask==Ask::Short)if(const Answer said=world_->answer(c.of);said!=Answer::Ask){c.value=said==Answer::Yes;return true;}
    Call i;fetch(uint32_t(&in-instances_),c.line,&i);
    switch(i.kind()) {
    case kind(3,1):c.value=flagRange(i,i.u8(1),i.u8(2),i.i32(4),i.i32(8));return false;
    case kind(3,6):c.value=offlineState(i.s8(1));return false;
    case kind(3,10): {
        uint32_t n=0;
        const uint32_t first=flagId(i,i.u8(1),i.i32(4)),last=flagId(i,i.u8(1),i.i32(8));
        for(uint32_t f=first;f<=last && last-first<4096;++f)n+=world_->flag(f);
        c.value=compare(i.s8(12),float(n),float(i.i32(16)));return false;
    }
    default:break;
    }
    c.value=c.known && world_->test(i);
    return c.known && ask!=Ask::Counted;
}
void EventMachine::latch(Instance& in) {
    for(uint32_t k=0;k<in.conditions;++k) {
        const int g=conditions_[in.first+k].group;
        if(g && group(in,g))in.latched|=latchBit(g);
    }
}
void EventMachine::addCondition(Instance& in,int g,float seconds) {
    if(in.conditions==in.capacity)return;        // the converter counted every line that can add one
    Condition& c=conditions_[in.first+in.conditions];
    Call i;fetch(uint32_t(&in-instances_),in.line,&i);
    c.line=in.line;c.group=int8_t(g);c.value=c.live=false;c.of=Question();
    c.known=support(i.category,i.index)==Support::Test && world_->knows(i);
    c.wanted=i.u8(1)!=0;c.hears=i.kind()==kind(5,2);
    Ask ask=Ask::World;
    if(i.category==1 || i.category>=kConditionCategories){ask=Ask::Timer;c.of.value=seconds;}
    else if(i.kind()==kind(0,0)){ask=Ask::Group;c.of.compare=i.s8(2);}
    else if(i.kind()==kind(3,0)){ask=Ask::Flag;c.of.id=flagId(i,i.u8(2),i.i32(4));}
    else if(c.known)ask=world_->counted(i)?Ask::Counted:world_->resolve(i,&c.of)?Ask::Short:Ask::World;
    c.ask=uint8_t(ask);
    ++in.conditions;
    evaluate(in,c,0);
}
void EventMachine::end(Instance& in) {
    const auto& s=data_->starts[uint32_t(&in-instances_)];
    in.state=State::Ended;in.conditions=0;
    if(row(in).id>98 && s.slot>=0)world_->setFlag(row(in).id+uint32_t(s.slot),true);
}
void EventMachine::restart(Instance& in) {
    const auto& s=data_->starts[uint32_t(&in-instances_)];
    if(row(in).id>98 && s.slot>=0)world_->setFlag(row(in).id+uint32_t(s.slot),true);
    in.line=0;in.latched=0;in.conditions=0;in.settled=false;
}
void EventMachine::step(Instance& in,float dt) {
    // Nothing changed in the step before and no flag has since: only a live condition can say something new, and until
    // one does the others, which hear of the world through it, stay as they are.
    const uint32_t now=world_->flagRevision();
    bool changed=!in.settled,all=changed || !now || in.seen!=now,live=false;
    in.seen=0;
    for(uint32_t k=0;k<in.conditions;++k) {
        Condition& c=conditions_[in.first+k];
        if(!all && !c.live)continue;
        const bool before=c.value;
        c.live=evaluate(in,c,dt);
        live|=bool(c.live);
        if(bool(c.value)!=before)changed=all=true;
    }
    if(!changed){in.seen=now;in.live=live;return;}
    in.settled=false;
    latch(in);
    const auto& e=row(in);
    for(int n=0;n<kMaxStepLines;++n) {
        bool waits=false;
        for(uint32_t k=0;k<in.conditions && !waits;++k)waits=conditions_[in.first+k].group==0;
        if(waits) {
            if(!group(in,0)){in.settled=n==0;return;}
            latch(in);in.conditions=0;
        }
        if(in.line>=e.count){end(in);return;}
        Call c;fetch(uint32_t(&in-instances_),in.line,&c);
        if(!execute(in,c))return;
        ++in.line;
    }
}
uint32_t EventMachine::flagId(const Call& c,uint8_t type,int32_t flag) const {
    return uint32_t(flag)+(type?c.event:0u)+(type==2?uint32_t(c.slot):0u);
}
bool EventMachine::flagRange(const Call& c,uint8_t state,uint8_t type,int32_t first,int32_t last) const {
    const uint32_t a=flagId(c,type,first),b=flagId(c,type,last);
    if(b<a || b-a>4096)return false;
    bool all=true,any=false;
    for(uint32_t f=a;f<=b;++f){const bool on=world_->flag(f);all=all && on;any=any || on;}
    return state==0?all:state==1?!any:state==2?any:!all;          // 0x7E2160
}
bool EventMachine::execute(Instance& in,const Call& c) {
    if(condition(data_->instructions[row(in).first+in.line])) {
        addCondition(in,c.s8(0),c.kind()==kind(1,0)?c.f32(4):c.kind()==kind(1,1)?float(c.i32(4))*kFrame:0);
        return true;
    }
    const auto skip=[&](bool when) { if(when)in.line=uint16_t(in.line+c.u8(0));return true; };
    const auto leaveIf=[&](bool when) { return when?leave(in,c.u8(0)):true; };
    const bool state=c.u8(1)!=0;
    switch(c.kind()) {
    case kind(1000,1):return skip(group(in,c.s8(2))==state);
    case kind(1000,2):return leaveIf(group(in,c.s8(2))==state);
    case kind(1000,3):return skip(true);
    case kind(1000,4):return leave(in,c.u8(0));
    case kind(1000,5):return skip(compare(c.s8(1),float(c.i32(4)),float(c.i32(8))));
    case kind(1000,6):return leaveIf(compare(c.s8(1),float(c.i32(4)),float(c.i32(8))));
    case kind(1000,7):return skip(((in.latched&latchBit(c.s8(2)))!=0)==state);
    case kind(1000,8):return leaveIf(((in.latched&latchBit(c.s8(2)))!=0)==state);
    case kind(1001,0):addCondition(in,0,c.f32(0));return true;
    case kind(1001,1):addCondition(in,0,float(c.i32(0))*kFrame);return true;
    case kind(1001,2):addCondition(in,0,c.f32(0)+(c.f32(4)-c.f32(0))*float(world_->random()&0xffff)*(1.f/65536));return true;
    case kind(1003,1):return skip(world_->flag(flagId(c,c.u8(2),c.i32(4)))==state);
    case kind(1003,2):return leaveIf(world_->flag(flagId(c,c.u8(2),c.i32(4)))==state);
    case kind(1003,3):return skip(flagRange(c,c.u8(1),c.u8(2),c.i32(4),c.i32(8)));
    case kind(1003,4):return leaveIf(flagRange(c,c.u8(1),c.u8(2),c.i32(4),c.i32(8)));
    case kind(1003,5):return skip(offlineState(c.s8(1)));
    case kind(1003,6):return leaveIf(offlineState(c.s8(1)));
    case kind(1003,7):return skip(world_->test(c));
    case kind(1005,1):return skip(world_->act(c)>0);
    case kind(1005,2):return leaveIf(world_->act(c)>0);
    case kind(2000,0):run(c.i32(0),uint32_t(c.i32(4)),c.bytes+8,c.size>8?uint32_t(c.size-8):0);return true;
    case kind(2003,2):world_->setFlag(uint32_t(c.i32(0)),c.u8(4)!=0);return true;
    case kind(2003,8):
        for(uint32_t i=0;i<count_;++i)
            if(alive(i) && row(instances_[i]).id==uint32_t(c.i32(0)) && data_->starts[i].slot==c.i32(4)) {
                Instance& other=instances_[i];
                if(c.u8(8)==1)restart(other);else end(other);
                if(&other==&in)return false;
            }
        return true;
    case kind(2003,17): {
        const uint32_t first=uint32_t(c.i32(0)),last=uint32_t(c.i32(4));
        if(last>=first)world_->setFlag(first+world_->random()%(last-first+1),c.u8(8)!=0);
        return true;
    }
    case kind(2003,22):
        for(uint32_t f=uint32_t(c.i32(0));f<=uint32_t(c.i32(4)) && f-uint32_t(c.i32(0))<4096;++f)world_->setFlag(f,c.u8(8)!=0);
        return true;
    default:break;
    }
    if(support(c.category,c.index)==Support::Act)addWait(in,world_->act(c));
    return true;
}
} // namespace ds::gameplay::events
