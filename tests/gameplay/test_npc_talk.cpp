// Talk scripts (gameplay/events/talk_script.h), the lists of a smith (progression/equipment_improvement.h) and the
// windows both open (runtime/npc_talk.h): a small smith written here, then, for a converted bundle, the real one.
//   npc_talk_tests <scratch dir> [<maps/m10_01_00_00/talk.dtk>]
#include "engine/core/crc32.h"
#include "gameplay/progression/map_speakers.h"
#include "runtime/npc_talk.h"
#include "ui/ui_gameplay_adapter.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;using namespace ds::gameplay::events;
using Window=TalkMachine::Window;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
constexpr float kDt=1.f/30.f;

// talk.dtk in memory: states in order, each with its commands and transitions.
struct Script {
    using Code=std::vector<uint16_t>;
    std::vector<dsf::TalkState> states;std::vector<dsf::TalkCommand> commands;std::vector<int32_t> arguments,constants;
    std::vector<dsf::TalkTransition> transitions;Code code;
    std::vector<dsf::TalkLine> lines;std::vector<dsf::TalkText> texts;std::vector<dsf::TalkShopRow> shop;std::string text{'\0'};
    uint32_t id=7;
    Script& state() {
        dsf::TalkState s{};s.id=uint16_t(states.size());s.first_command=uint16_t(commands.size());s.first_transition=uint16_t(transitions.size());
        states.push_back(s);return *this;
    }
    Script& run(uint8_t op,std::vector<int32_t> a={}) {
        commands.push_back({op,uint8_t(a.size()),uint16_t(arguments.size())});
        arguments.insert(arguments.end(),a.begin(),a.end());++states.back().enter;return *this;
    }
    Script& to(int next,const Code& c={}) {
        transitions.push_back({uint16_t(next),uint16_t(c.size()),uint32_t(code.size())});
        code.insert(code.end(),c.begin(),c.end());++states.back().transitions;return *this;
    }
    uint16_t number(int32_t v,bool thousandths=false) {
        constants.push_back(v);
        return uint16_t((thousandths?dsf::kTalkThousandths:dsf::kTalkConstant)<<12|(constants.size()-1));
    }
    // f(arguments) <op> value
    Code is(uint8_t f,uint8_t op,int32_t value,std::vector<int32_t> a={}) {
        Code c;for(int32_t v:a)c.push_back(number(v));
        c.push_back(uint16_t(dsf::kTalkCall<<12|a.size()<<8|f));c.push_back(number(value));
        c.push_back(uint16_t(dsf::kTalkOperator<<12|op));return c;
    }
    static Code both(Code a,const Code& b) { a.insert(a.end(),b.begin(),b.end());a.push_back(uint16_t(dsf::kTalkOperator<<12|dsf::kTalkAnd));return a; }
    uint32_t put(const char* s) { const uint32_t at=uint32_t(text.size());text+=s;text.push_back('\0');return at; }
    std::vector<uint8_t> build() const {
        using namespace dsf;
        const TalkScript script{id,0,uint16_t(states.size()),0,0};
        std::vector<SectionEntry> table;std::vector<uint8_t> body;
        constexpr uint32_t kSections=11;const uint32_t base=uint32_t(sizeof(FileHeader)+kSections*sizeof(SectionEntry));
        const auto add=[&](uint32_t type,const void* p,size_t bytes,size_t count) {
            while(body.size()%4)body.push_back(0);
            SectionEntry s{};s.type=type;s.offset=base+uint32_t(body.size());s.size=uint32_t(bytes);s.count=uint32_t(count);table.push_back(s);
            if(bytes)body.insert(body.end(),static_cast<const uint8_t*>(p),static_cast<const uint8_t*>(p)+bytes);
        };
        const auto rows=[&](uint32_t type,const auto& v) { add(type,v.data(),v.size()*sizeof(v[0]),v.size()); };
        add(kSecTalkScripts,&script,sizeof(script),1);rows(kSecTalkStates,states);rows(kSecTalkCommands,commands);
        rows(kSecTalkArguments,arguments);rows(kSecTalkTransitions,transitions);rows(kSecTalkCode,code);rows(kSecTalkConstants,constants);
        rows(kSecTalkLines,lines);rows(kSecTalkTexts,texts);add(kSecTalkTextData,text.data(),text.size(),text.size());rows(kSecTalkShop,shop);
        std::vector<uint8_t> out(base);out.insert(out.end(),body.begin(),body.end());
        std::memcpy(out.data()+sizeof(FileHeader),table.data(),table.size()*sizeof(SectionEntry));
        FileHeader h{};h.magic=kTalkMagic;h.version=kTalkVersion;h.header_size=sizeof(h);h.file_size=h.meta_end=uint32_t(out.size());
        h.section_table_offset=sizeof(h);h.section_count=kSections;h.meta_crc32=crc32(out.data()+sizeof(h),out.size()-sizeof(h));
        std::memcpy(out.data(),&h,sizeof(h));
        return out;
    }
    std::string store(const std::string& dir) const { return write(dir,build()); }
    static std::string write(const std::string& dir,const std::vector<uint8_t>& bytes) {
        const std::string path=dir+"/talk.dtk";
        if(FILE* f=std::fopen(path.c_str(),"wb")){std::fwrite(bytes.data(),1,bytes.size(),f);std::fclose(f);}
        return path;
    }
};
using namespace dsf;
constexpr uint32_t kSword=0x10000000u|200000;       // a sword the game's tables can reinforce with shards
constexpr uint32_t kShard=1000,kSouls=100000;
static Script smith() {
    Script s;
    const auto near=[&] { return s.is(kTalkDistance,kTalkLessEqual,2); };
    const auto far=[&] { return s.is(kTalkDistance,kTalkGreater,5); };
    s.state().to(1,Script::both(s.is(kTalkPressed,kTalkEqual,1),near()))                                    // 0 idle
        .to(2,Script::both(s.is(kTalkHelpShown,kTalkEqual,0),Script::both(near(),s.is(kTalkMayTalk,kTalkEqual,1))))
        .to(3,Script::both(s.is(kTalkHelpShown,kTalkEqual,1),s.is(kTalkDistance,kTalkGreater,2)));
    s.state().run(kTalkToPlayer,{100}).run(kTalkOneLineHelp,{-1}).to(4,s.is(kTalkEnded,kTalkEqual,1)).to(5,far()); // 1 greets
    s.state().run(kTalkOneLineHelp,{10}).to(0);                                                              // 2
    s.state().run(kTalkOneLineHelp,{-1}).to(0);                                                              // 3
    s.state().run(kTalkClearList).run(kTalkAddList,{1,1,-1}).run(kTalkAddList,{2,2,-1}).run(kTalkAddList,{3,3,900})
        .run(kTalkAddList,{4,4,-1}).run(kTalkShowList)                                                      // 4 the list
        .to(6,s.is(kTalkListResult,kTalkEqual,1)).to(7,s.is(kTalkListResult,kTalkEqual,2)).to(8,s.is(kTalkListResult,kTalkEqual,4))
        .to(5,s.is(kTalkListResult,kTalkEqual,0)).to(5,far());
    s.state().run(kTalkForceEnd,{0}).run(kTalkCloseList).run(kTalkCloseMenu).run(kTalkCloseDialog).to(0);     // 5 leaves
    s.state().run(kTalkRegularShop,{1400,1402}).to(4,s.is(kTalkMenuOpen,kTalkEqual,0,{11})).to(5,far());      // 6
    s.state().run(kTalkEnhanceShop,{0}).to(4,s.is(kTalkMenuOpen,kTalkEqual,0,{13})).to(5,far());              // 7
    s.state().run(kTalkOpenDialog,{8,5,1}).to(9,s.is(kTalkDialogResult,kTalkEqual,1)).to(4,s.is(kTalkDialogResult,kTalkEqual,2)); // 8
    s.state().run(kTalkSetFlag,{350,1}).run(kTalkGiveGoods,{3,int32_t(kShard),2}).to(4);                      // 9 takes an ember
    s.lines={{100,29000,s.put("First line.")},{101,-1,s.put("Second line.")}};
    const char* names[]={"Purchase","Reinforce","Hidden","Give","Give the ember?"};
    for(int i=0;i<5;++i)s.texts.push_back({i+1,s.put(names[i])});
    s.shop={{1400,kShard,800,0,0,-1,0,0},{1401,kSword,3000,11607000,0,1,0,0},{1402,0x40000000u|2600,2000,0,0,1,0,0}};
    s.shop[2].key=2600;s.shop[2].flag=11607010;
    return s;
}
struct Rig {
    runtime::NpcTalk talk;ProgressionState state;ui::DualScreenUI ui;TalkView view[runtime::NpcTalk::kMaxSpeakers];
    explicit Rig(const std::string& path,uint32_t id=7) {
        CHECK(talk.load(path.c_str())==LoadError::None);CHECK(talk.add(id,3,"Smith"));
        CHECK(ui.initialize());
        view[0].distance=20;view[0].angle=0;
    }
    void run(int frames=1) { while(frames--)talk.update(view,state,ui,kDt); }
    void press() { CHECK(talk.offered()>=0);talk.talkTo(talk.offered());run(); }
    void act(ui::UIActionType t,int slot=0) { ui::UIAction a;a.type=t;a.slot=uint8_t(slot);talk.action(a,state,ui); }
    const ui::ServiceSnapshot& list() const { return ui.model().service; }
    const ui::DialogueSnapshot& said() const { return ui.model().dialogue; }
    Window window() const { return talk.machine(0).window(); }
};
using Act=ui::UIActionType;

static void refuses(const std::string& dir) {
    const Script good=smith();TalkData data;
    CHECK(data.load(good.store(dir).c_str())==LoadError::None && data.script(7)==0 && data.script(8)<0);
    CHECK(data.line(100) && !std::strcmp(data.say(*data.line(100)),"First line.") && !data.line(99));
    CHECK(!std::strcmp(data.message(1),"Purchase") && !*data.message(77));
    CHECK(data.shop(1400,1401).count==2 && data.shop(1500,1600).count==0);
    auto bytes=good.build();bytes[bytes.size()/2]^=1;
    CHECK(data.load(Script::write(dir,bytes).c_str())==LoadError::CrcMismatch && !data.loaded());
    bytes=good.build();bytes.resize(bytes.size()-4);
    CHECK(data.load(Script::write(dir,bytes).c_str())==LoadError::Truncated);
    const auto broken=[&](auto change) { Script s=good;change(s);return data.load(s.store(dir).c_str())==LoadError::BadReference && !data.loaded(); };
    CHECK(broken([](Script& s){s.transitions[0].next=200;}));                      // out of the script
    CHECK(broken([](Script& s){s.transitions[0].code_size=1;s.code[s.transitions[0].code]=kTalkOperator<<12|kTalkAnd;}));  // an empty stack
    CHECK(broken([](Script& s){s.code[s.transitions[0].code]=uint16_t(kTalkCall<<12|kTalkFunctionCount);}));
    CHECK(broken([](Script& s){--s.transitions[0].code_size;}));                   // two values left
    CHECK(broken([](Script& s){s.commands[0].op=kTalkOpCount;}));
    CHECK(broken([](Script& s){s.commands[0].arguments=0;}));
    CHECK(broken([](Script& s){std::swap(s.lines[0],s.lines[1]);}));
    CHECK(broken([](Script& s){s.text.back()='x';}));
}
// A test may stop at its first false part: its answer stays that of the whole expression.
static void expressions(const std::string& dir) {
    uint32_t seed=2463534242u;unsigned yes=0;
    const auto rnd=[&](uint32_t n) { seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed%n; };
    const auto word=[](unsigned kind,unsigned operand) { return uint16_t(kind<<12|operand); };
    for(int round=0;round<600;++round) {
        Script s;Script::Code code;std::vector<double> stack;TalkView view;
        view.distance=float(rnd(3));view.player_moves=rnd(2);
        for(const size_t enough=1+rnd(40);code.size()<enough || stack.size()>1;) {
            const uint32_t pick=rnd(8);
            if(stack.size()>1 && (pick>3 || code.size()>=enough || stack.size()>5)) {
                const double b=stack.back();stack.pop_back();double& a=stack.back();
                const uint32_t op=rnd(12);
                if(op<6){code.push_back(word(kTalkOperator,kTalkAnd));a=a!=0 && b!=0;}
                else if(op<8){code.push_back(word(kTalkOperator,kTalkOr));a=a!=0 || b!=0;}
                else if(op<10){code.push_back(word(kTalkOperator,kTalkEqual));a=a==b;}
                else if(op<11){code.push_back(word(kTalkOperator,kTalkLess));a=a<b;}
                else {code.push_back(word(kTalkOperator,kTalkAdd));a+=b;}
            } else if(!stack.empty() && pick==3){code.push_back(word(kTalkOperator,kTalkNot));stack.back()=stack.back()==0;}
            else if(pick==2){code.push_back(word(kTalkCall,kTalkDistance));stack.push_back(view.distance);}
            else if(pick==1){code.push_back(word(kTalkCall,kTalkPlayerMoves));stack.push_back(view.player_moves);}
            else {const int32_t v=int32_t(rnd(4)?1:rnd(3));code.push_back(s.number(v));stack.push_back(v);}
        }
        s.state().to(1,code);s.state();
        TalkData data;TalkMachine m;ProgressionState state;
        CHECK(data.load(s.store(dir).c_str())==LoadError::None && m.bind(data,7));
        m.step(view,state,kDt);
        CHECK(m.state()==(stack[0]!=0?1u:0u));yes+=stack[0]!=0;
    }
    CHECK(yes>150 && yes<450);
}
static void conversation(const std::string& dir) {
    Rig r(smith().store(dir));
    uint32_t voice=1;
    r.run(3);CHECK(r.talk.offered()<0 && !r.talk.active() && !r.ui.dialogueActive());
    r.view[0].distance=1.5f;r.run(2);CHECK(r.talk.offered()==0);
    r.view[0].distance=3;r.run(2);CHECK(r.talk.offered()<0);
    r.view[0].distance=1.5f;r.run(2);r.press();
    CHECK(r.talk.active() && r.said().active && !std::strcmp(r.said().text,"First line."));
    CHECK(r.talk.takeVoice(&voice) && voice==29000 && !r.talk.takeVoice(&voice));
    r.act(Act::DialogueAdvance);CHECK(!std::strcmp(r.said().text,"Second line.") && r.talk.takeVoice(&voice) && !voice);
    r.act(Act::DialogueAdvance);
    CHECK(r.window()==Window::List && !r.said().active && r.list().active && r.list().rows==3);     // the hidden one needs its flag
    CHECK(!std::strcmp(r.list().row[0].text,"Purchase") && !std::strcmp(r.list().row[2].text,"Give"));
    // The list can be left, and the smith is quiet for a moment.
    r.act(Act::ServiceBack);CHECK(!r.talk.active() && !r.list().active && !r.ui.dialogueActive());
    r.run();CHECK(r.talk.offered()<0);r.run(20);CHECK(r.talk.offered()==0);
    // Walking away ends it from any window.
    r.press();r.view[0].distance=6;r.run(2);CHECK(!r.talk.active() && !r.ui.dialogueActive());
    r.view[0].distance=1;r.run(20);r.press();r.act(Act::DialogueCancel);CHECK(r.window()==Window::List);
    r.view[0].distance=6;r.run(2);CHECK(!r.talk.active() && !r.ui.dialogueActive());
    r.view[0].distance=1;r.run(20);r.press();r.talk.close(r.ui);CHECK(!r.talk.active() && !r.ui.dialogueActive());
}
static void shop(const std::string& dir) {
    Rig r(smith().store(dir));
    r.view[0].distance=1;r.run(3);r.press();r.act(Act::DialogueCancel);
    r.act(Act::ServicePick,0);CHECK(r.window()==Window::Shop && r.list().active && r.list().rows==3);
    r.act(Act::ServicePick,0);CHECK(r.said().active);                             // how many
    r.act(Act::DialogueChoice,0);CHECK(r.state.quantity(kShard)==0 && !r.talk.takeChange());   // no souls
    r.state.addSouls(10000);
    r.act(Act::ServicePick,0);r.act(Act::DialogueMore);r.act(Act::DialogueMore);r.act(Act::DialogueChoice,0);
    CHECK(r.state.quantity(kShard)==3 && r.state.souls()==7600 && r.talk.takeChange());
    r.act(Act::ServiceMove,ui::kServiceDown);r.act(Act::ServicePick,1);r.act(Act::DialogueChoice,0);
    CHECK(r.state.has(kSword) && r.state.souls()==4600 && r.list().rows==2);       // one of a kind: gone from the list
    r.act(Act::ServiceBack);CHECK(r.window()==Window::List);
}
static void reinforce(const std::string& dir) {
    Rig r(smith().store(dir));
    r.view[0].distance=1;r.run(3);r.press();r.act(Act::DialogueCancel);
    r.state.add(kSword,1);
    UpgradeOption options[kMaxUpgradeOptions];
    CHECK(upgradeOptions(EquipmentKind::Weapon,kSword&0xFFFFFFF,options,kMaxUpgradeOptions)>0);
    const auto cost=options[0];
    CHECK(cost.step==UpgradeStep::Reinforce && cost.next_id==200001);
    r.act(Act::ServiceMove,ui::kServiceDown);r.act(Act::ServicePick,1);
    CHECK(r.window()==Window::Enhance && r.list().active && r.list().rows>=1);
    unsigned at=0;ImproveRow row;
    while(improveRows(r.state,ImproveList::Weapons,0,at,&row,1)>at && row.key!=kSword)++at;
    CHECK(row.key==kSword);
    for(unsigned i=0;i<at;++i)r.act(Act::ServiceMove,ui::kServiceDown);
    r.act(Act::ServicePick,r.list().cursor);CHECK(!r.said().active);               // nothing to pay with
    r.state.addSouls(kSouls);r.state.add(kShard,9);
    const auto souls=r.state.souls(),shards=r.state.quantity(kShard);
    r.act(Act::ServicePick,r.list().cursor);CHECK(r.said().active);
    r.act(Act::DialogueChoice,1);CHECK(r.state.has(kSword) && r.state.souls()==souls && !r.talk.takeImproved());
    r.act(Act::ServicePick,r.list().cursor);r.act(Act::DialogueChoice,0);
    CHECK(!r.state.has(kSword) && r.state.has(kSword+1) && r.state.souls()<souls && r.state.quantity(kShard)<shards);
    CHECK(r.talk.takeImproved() && r.talk.takeChange());
    r.act(Act::ServicePick,r.list().cursor);CHECK(r.said().active);                // the cursor stays on it: +2
    r.act(Act::DialogueChoice,0);CHECK(r.state.has(kSword+2));
    r.act(Act::ServiceBack);CHECK(r.window()==Window::List);
}
static void embers(const std::string& dir) {
    Rig r(smith().store(dir));
    r.state.add(800,1);
    r.view[0].distance=1;r.run(3);r.press();r.act(Act::DialogueCancel);
    r.act(Act::ServicePick,2);r.act(Act::ServicePick,2);CHECK(r.window()==Window::Dialog && r.said().active);
    r.act(Act::DialogueChoice,1);CHECK(r.window()==Window::List && r.state.quantity(800)==1);
    r.act(Act::ServicePick,2);r.act(Act::ServicePick,2);r.act(Act::DialogueChoice,0);
    CHECK(r.state.flag(350) && !r.state.quantity(800) && r.state.quantity(kShard)==2 && r.window()==Window::List);
}
// Andre as the game wrote him.
static void smithOfTheGame(const char* path) {
    const auto& andre=map_speakers::kSpeakers[0];
    Rig r(path,andre.talk);
    uint32_t voice=0;
    r.view[0].distance=1.5f;r.run(3);CHECK(r.talk.offered()==0);
    r.press();CHECK(r.said().active && r.said().text[0] && r.talk.takeVoice(&voice) && voice);
    int spoken=0;
    while(r.said().active && spoken<40){r.act(Act::DialogueAdvance);++spoken;}
    CHECK(spoken>1 && r.window()==Window::List && r.state.flag(71010000));
    const unsigned entries=r.list().rows;CHECK(entries>=6);
    for(unsigned i=0;i<entries;++i)CHECK(r.list().row[i].text[0]);
    const auto choose=[&](int index) {
        const auto& m=r.talk.machine(0);
        for(unsigned i=0;i<m.entryCount();++i)if(m.entry(i).index==index) {
            r.act(Act::ServiceMove,ui::kServicePageUp);
            while(r.list().first+r.list().cursor<i)r.act(Act::ServiceMove,ui::kServiceDown);
            r.act(Act::ServicePick,r.list().cursor);return true;
        }
        return false;
    };
    r.state.addSouls(200000);
    CHECK(choose(5) && r.window()==Window::Shop && r.list().rows>4);                // purchase
    r.act(Act::ServicePick,0);r.act(Act::DialogueChoice,0);CHECK(r.talk.takeChange());
    r.act(Act::ServiceBack);
    for(int i=0;i<40 && r.window()!=Window::List;++i){if(r.said().active)r.act(Act::DialogueAdvance);r.run();}
    CHECK(r.window()==Window::List);
    r.state.add(kSword,1);r.state.add(kShard,20);
    CHECK(choose(2) && r.window()==Window::Enhance && !r.talk.machine(0).enhancesArmor());
    r.act(Act::ServiceBack);for(int i=0;i<40 && r.window()!=Window::List;++i){if(r.said().active)r.act(Act::DialogueAdvance);r.run();}
    CHECK(choose(3) && r.window()==Window::Enhance && r.talk.machine(0).enhancesArmor());
    r.act(Act::ServiceBack);for(int i=0;i<40 && r.window()!=Window::List;++i){if(r.said().active)r.act(Act::DialogueAdvance);r.run();}
    CHECK(choose(1) && r.window()==Window::Dialog && r.said().text[0]);             // modify: he has no ember yet
    const uint32_t before=r.talk.machine(0).menuFlags();
    r.act(Act::ServiceBack);for(int i=0;i<40 && r.window()!=Window::List;++i){if(r.said().active)r.act(Act::DialogueAdvance);r.run();}
    r.act(Act::ServiceBack);
    for(int i=0;i<200 && r.talk.active();++i){if(r.said().active)r.act(Act::DialogueAdvance);r.run();}
    CHECK(!r.talk.active() && !r.ui.dialogueActive());
    // The large ember: he asks for it, keeps it and opens the next category.
    r.state.add(800,1);r.run(60);r.press();
    bool asked=false;
    for(int i=0;i<200 && r.window()!=Window::List;++i) {
        if(r.window()==Window::Dialog){asked=true;r.act(Act::DialogueChoice,0);}
        else if(r.said().active)r.act(Act::DialogueAdvance);
        r.run();
    }
    CHECK(asked && r.state.flag(350) && !r.state.quantity(800) && r.window()==Window::List);
    CHECK(choose(1) && r.window()==Window::Change);
    CHECK(r.talk.machine(0).menuFlags()!=before);
    std::printf("Andre: %u list entries, menu flags %lx -> %lx\n",entries,(unsigned long)before,(unsigned long)r.talk.machine(0).menuFlags());
}
// A covenant's keeper: takes offerings (goods 375, covenant 3), names a price, and knows who broke the pledge.
static void covenant(const std::string& dir) {
    using namespace dsf;
    constexpr int kSet=5,kAdd=0;constexpr int kPresent=11,kDevotionOfThird=17;
    Script s;
    const auto always=[&]{return s.is(kTalkHelpShown,kTalkEqual,0);};
    s.state().run(kTalkChangeStatus,{kPresent,kSet,3}).run(kTalkPriceTag,{100,2}).to(1,always());              // 0 the pledge
    s.state().run(kTalkOpenDialog,{3,10020200,1}).to(2,s.is(kTalkDialogResult,kTalkEqual,1));                   // 1 how many
    s.state().run(kTalkChangeQuantity,{3,375,-1}).run(kTalkChangeStatus,{kDevotionOfThird,kAdd,1})
        .to(3,s.is(kTalkRankReached,kTalkEqual,1,{kDevotionOfThird,10})).to(4,always());                         // 2 gives them
    s.state();                                                                                                  // 3 a new rank
    s.state().run(kTalkBreakCovenant).run(kTalkPayPrice,{100,2});                                               // 4 breaks it
    s.lines={{100,-1,s.put("Line.")}};
    TalkData data;CHECK(data.load(s.store(dir).c_str())==LoadError::None);
    const auto talkTo=[&](ProgressionState& state,unsigned give,unsigned limit) {
        TalkMachine m;CHECK(m.bind(data,7));TalkView v;
        for(int i=0;i<4 && m.window()!=Window::Dialog;++i)m.step(v,state,kDt);
        CHECK(m.window()==Window::Dialog && m.dialogAsks() && m.dialogLimit(state)==limit && m.priceTag()==state.stats().level*200);
        m.answerDialog(true,give);
        for(int i=0;i<4;++i)m.step(v,state,kDt);
        return m.state();
    };
    ProgressionState state;CHECK(state.initializeKnightEquipment());
    CHECK(state.add(375,30) && !state.covenant() && !state.covenantKnown(3));
    CHECK(talkTo(state,12,30)==3);                                   // 12 points: past the first rank's 10
    CHECK(state.covenant()==3 && state.covenantKnown(3) && state.devotion(3)==12 && state.quantity(375)==18);
    CHECK(ProgressionState::devotionRank(9)==0 && ProgressionState::devotionRank(10)==1 && ProgressionState::devotionRank(30)==2 &&
          ProgressionState::devotionRank(80)==3);
    const uint32_t price=state.stats().level*200;state.addSouls(price+7);
    CHECK(talkTo(state,2,18)==4);                                    // no new rank: the pledge is broken and paid for
    CHECK(state.devotion(3)==7 && state.covenant()==3 && state.souls()==7 && state.quantity(375)==16);
    CHECK(state.setDevotion(3,250) && state.devotion(3)==100 && !state.setDevotion(2,5) && !state.joinCovenant(10));
    // All of it is in the save.
    CHECK(state.joinCovenant(8) && state.setDevotion(8,31));
    AsylumSaveData save,back;save.progression=state.snapshot();
    std::vector<uint8_t> bytes(40000);const uint32_t size=AsylumSaveCodec::encode(save,bytes.data(),uint32_t(bytes.size()));
    CHECK(size>0 && AsylumSaveCodec::decode(bytes.data(),size,&back));
    ProgressionState loaded;CHECK(loaded.restore(back.progression));
    CHECK(loaded.covenant()==8 && loaded.covenantKnown(3) && loaded.covenantKnown(8) && !loaded.covenantKnown(9) &&
          loaded.devotion(3)==100 && loaded.devotion(8)==31 && loaded.quantity(375)==16);
}
int main(int argc,char** argv) {
    if(argc<2){std::fprintf(stderr,"npc_talk_tests <scratch dir> [talk.dtk]\n");return 2;}
    const std::string dir=argv[1];
    refuses(dir);expressions(dir);conversation(dir);shop(dir);reinforce(dir);embers(dir);covenant(dir);
    if(argc>2)smithOfTheGame(argv[2]);
    std::printf("npc talk: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
