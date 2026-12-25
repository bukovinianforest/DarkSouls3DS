// The event interpreter (gameplay/events) on small synthetic scripts, 30 updates a second, then, for a converted
// bundle, every map's own script against a world where nothing happens: it must load, start and stay quiet. Last, each of
// them for a minute in a game that keeps changing: what the machine leaves unasked must not change what it does.
//   event_vm_tests <scratch dir> [<data>/maps]
#include "event_script_builder.h"
#include "gameplay/events/event_vm.h"
#include "gameplay/progression/world_maps.h"
#include <map>
#include <set>
using namespace ds;using namespace ds::gameplay;using namespace ds::gameplay::events;
using Args=EventScript::Args;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
constexpr float kDt=1.f/30.f;
struct World final : EventWorld {
    std::set<uint32_t> flags;
    std::set<int> inside,unknown;                   // regions the player is in; entities the map lacks
    std::vector<std::pair<uint32_t,int>> acts;      // kind, first argument
    int button=0;                                   // the prompt text whose button is pressed
    int asked=0;                                    // times the button was looked at
    float wait=0;
    mutable int looked=0;                           // times a flag was looked up
    uint32_t revision=0;                            // 0: this world does not count its changes
    bool flag(uint32_t id) const override { ++looked;return flags.count(id)!=0; }
    void setFlag(uint32_t id,bool on) override { if(on)flags.insert(id);else flags.erase(id);if(revision)++revision; }
    uint32_t flagRevision() const override { return revision; }
    uint32_t random() override { return 0; }
    bool knows(const Call& c) const override { return c.kind()!=kind(4,0) || !unknown.count(c.i32(4)); }
    bool test(const Call& c) override {
        if(c.kind()==kind(3,2))return (inside.count(c.i32(8))!=0)==(c.u8(1)!=0);
        if(c.kind()==kind(3,5)){++asked;return button==c.i32(24);}
        return false;
    }
    float act(const Call& c) override { acts.push_back({c.kind(),c.i32(0)});return c.kind()==kind(2003,18)?wait:0; }
    int count(uint32_t k,int entity) const { int n=0;for(const auto& a:acts)n+=a.first==k && a.second==entity;return n; }
};
static Args ifFlag(int group,int state,int flag,int type=0) { return Args().b(group).b(state).b(type).i(flag); }
static Args ifGroup(int group,int state,int input) { return Args().b(group).b(state).b(input); }
static Args setFlag(int flag,int state) { return Args().i(flag).b(state); }
static Args inRegion(int group,int region) { return Args().b(group).b(1).i(10000).i(region); }
static Args button(int group,int text) { return Args().b(group).i(0).i(5).f(60).h(-1).f(1).i(text).b(-1).b(0); }
struct Rig {
    World world;EventData data;EventMachine vm;
    Rig(const std::string& dir,const EventScript& s) {
        CHECK(data.load(s.store(dir).c_str(),s.map)==LoadError::None);CHECK(vm.init(data,world));vm.start();
    }
    void run(int frames=1) { while(frames--)vm.update(kDt); }
};

static void order(const std::string& dir) {
    // 50 runs while the map loads, 0 in the first update, what they start one update later.
    EventScript s;
    s.event(0).line(2003,2,setFlag(1,1)).line(2000,0,EventScript::run(0,200)).line(2000,0,EventScript::run(0,200)).line(2000,0,EventScript::run(3,200))
     .event(50).line(2003,2,setFlag(2,1)).event(200).line(2003,2,setFlag(3,1));
    s.start(0,0,{},true).start(50,-1,{},true).start(200,0).start(200,3);
    Rig r(dir,s);
    CHECK(r.world.flag(2) && !r.world.flag(1));
    r.run();CHECK(r.world.flag(1) && !r.world.flag(3));
    r.run();CHECK(r.world.flag(3));
    CHECK(r.world.flag(200) && r.world.flag(203));   // an ended event leaves its id plus slot
    CHECK(!r.world.flag(0) && !r.world.flag(49) && !r.world.flag(50));
    CHECK(r.vm.running()==0);
}
static void conditions(const std::string& dir) {
    // (flag 10 and region 7) or flag 11, then a skip by the condition that was true.
    EventScript s;
    s.event(0).line(2000,0,EventScript::run(0,300)).event(300,0)
     .line(3,0,ifFlag(1,1,10)).line(3,2,inRegion(1,7)).line(3,0,ifFlag(2,1,11))
     .line(0,0,ifGroup(-1,1,1)).line(0,0,ifGroup(-1,1,2)).line(0,0,ifGroup(0,1,-1))
     .line(1000,7,ifGroup(1,1,2)).line(2003,2,setFlag(20,1)).line(2003,2,setFlag(21,1));
    s.start(0,0,{},true).start(300);
    {
        Rig r(dir,s);r.run(5);CHECK(!r.world.flag(21));
        r.world.flags.insert(10);r.run(3);CHECK(!r.world.flag(21));
        r.world.inside.insert(7);r.run();CHECK(r.world.flag(20) && r.world.flag(21) && r.world.flag(300));
    }
    Rig r(dir,s);r.run(2);r.world.flags.insert(11);r.run();CHECK(!r.world.flag(20) && r.world.flag(21));
}
// A world that counts the changes of its flags is asked about them once a change, and nothing is missed.
static void revisions(const std::string& dir) {
    EventScript s;
    s.event(0).line(2000,0,EventScript::run(0,300)).event(300,0)
     .line(3,0,ifFlag(1,1,10)).line(3,0,ifFlag(1,0,11)).line(0,0,ifGroup(0,1,1)).line(2003,2,setFlag(20,1))
     .line(3,0,ifFlag(0,0,10)).line(2003,2,setFlag(21,1));
    s.start(0,0,{},true).start(300);
    Rig r(dir,s);r.world.revision=1;
    r.run(4);const int before=r.world.looked;
    r.run(20);CHECK(r.world.looked==before && !r.world.flag(20));
    r.world.setFlag(11,true);r.world.setFlag(10,true);r.run(3);CHECK(!r.world.flag(20));        // 11 blocks it
    r.world.setFlag(11,false);r.run(2);CHECK(r.world.flag(20) && !r.world.flag(21));
    r.world.setFlag(10,false);r.run(2);CHECK(r.world.flag(21) && r.vm.running()==0);
    // Time and the world are asked for each step all the same.
    EventScript w;
    w.event(0).line(2000,0,EventScript::run(0,300)).line(2000,0,EventScript::run(0,301))
     .event(300).line(3,0,ifFlag(1,1,10)).line(3,2,inRegion(1,7)).line(0,0,ifGroup(0,1,1)).line(2003,2,setFlag(20,1))
     .event(301).line(1001,0,Args().f(.5f)).line(2003,2,setFlag(21,1));
    w.start(0,0,{},true).start(300).start(301);
    Rig t(dir,w);t.world.revision=1;
    t.run(5);t.world.inside.insert(7);t.run(5);CHECK(!t.world.flag(20) && !t.world.flag(21));
    t.world.setFlag(10,true);t.world.inside.clear();t.run(3);CHECK(!t.world.flag(20));
    t.world.inside.insert(7);t.run(2);CHECK(t.world.flag(20));
    t.run(15);CHECK(t.world.flag(21));
    // A group asked about above its own conditions hears of a change one update later, though nothing else changed then.
    EventScript g;
    g.event(0).line(2000,0,EventScript::run(0,300))
     .event(300).line(0,0,ifGroup(2,1,1)).line(3,2,inRegion(1,7)).line(0,0,ifGroup(3,1,2)).line(3,2,inRegion(3,8))
     .line(0,0,ifGroup(0,1,3)).line(2003,2,setFlag(20,1));
    g.start(0,0,{},true).start(300);
    Rig q(dir,g);q.world.revision=1;
    q.run(5);q.world.inside={7,8};q.run();CHECK(!q.world.flag(20));
    q.run();CHECK(q.world.flag(20));
}
static void buttons(const std::string& dir) {
    EventScript s;
    s.event(0).line(2000,0,EventScript::run(0,300)).event(300)
     .line(3,0,ifFlag(1,0,30)).line(3,5,button(1,9)).line(0,0,ifGroup(0,1,1)).line(2003,2,setFlag(31,1)).line(1000,4,Args().b(1));
    s.start(0,0,{},true).start(300);
    Rig r(dir,s);r.world.flags.insert(30);r.world.button=9;
    r.run(4);CHECK(!r.world.flag(31));CHECK(!r.world.asked);
    r.world.flags.erase(30);r.run();CHECK(r.world.flag(31) && r.world.asked==1);
    r.world.flags.erase(31);r.world.button=0;r.run(3);CHECK(!r.world.flag(31)); // restarted and waiting again
    r.world.button=9;r.run();CHECK(r.world.flag(31));
}
static void time(const std::string& dir) {
    EventScript s;
    s.event(0).line(2000,0,EventScript::run(0,300)).event(300)
     .line(1001,1,Args().i(10)).line(2003,2,setFlag(40,1)).line(1001,0,Args().f(1)).line(2003,2,setFlag(41,1))
     .line(2003,18,Args().i(5).i(100).b(0).b(1).b(0)).line(2003,2,setFlag(42,1))
     .line(3,0,ifFlag(-1,1,99)).line(1,0,Args().b(-1).f(.5f)).line(0,0,ifGroup(0,1,-1)).line(2003,2,setFlag(43,1));
    s.start(0,0,{},true).start(300);
    Rig r(dir,s);r.world.wait=.2f;r.run(1); // event 0
    r.run(1+9);CHECK(!r.world.flag(40));r.run();CHECK(r.world.flag(40));
    r.run(29);CHECK(!r.world.flag(41));r.run();CHECK(r.world.flag(41) && r.world.count(kind(2003,18),5)==1);
    r.run(5);CHECK(!r.world.flag(42));r.run();CHECK(r.world.flag(42));
    r.run(14);CHECK(!r.world.flag(43));r.run();CHECK(r.world.flag(43));
}
static void parameters(const std::string& dir) {
    // One event started twice with different arguments; relative flags; ends one start from another event.
    EventScript s;
    s.event(0).line(2000,0,EventScript::run(0,300,Args().i(51).i(7))).line(2000,0,EventScript::run(1,300,Args().i(52).i(8)))
     .line(1001,1,Args().i(3)).line(2003,8,Args().i(300).i(1).b(0))
     .event(300).line(3,2,inRegion(0,0)).from(4,8).line(2003,2,setFlag(0,1)).from(0,0);
    s.start(0,0,{},true).start(300,0,Args().i(51).i(7)).start(300,1,Args().i(52).i(8));
    Rig r(dir,s);r.run(3);CHECK(r.vm.alive(1) && r.vm.alive(2));
    r.run(3);CHECK(r.vm.alive(1) && !r.vm.alive(2));
    r.world.inside.insert(8);r.run(2);CHECK(!r.world.flag(52));
    r.world.inside.insert(7);r.run();CHECK(r.world.flag(51) && !r.vm.alive(1));
}
static void rest(const std::string& dir) {
    EventScript s;
    s.event(0).line(2000,0,EventScript::run(0,300)).line(2000,0,EventScript::run(0,301)).line(2000,0,EventScript::run(0,302))
     .event(300,0).line(2004,4,Args().i(300).b(0)).event(301,1).line(2004,4,Args().i(301).b(0)).line(3,0,ifFlag(0,1,60)).line(2004,4,Args().i(1301).b(0))
     .event(302,2).line(3,0,ifFlag(0,1,61)).line(2004,4,Args().i(302).b(0));
    s.start(0,0,{},true).start(300).start(301).start(302);
    Rig r(dir,s);r.run(3);
    CHECK(r.world.count(kind(2004,4),300)==1 && r.world.count(kind(2004,4),301)==1 && r.vm.running()==2);
    r.vm.rest();r.world.flags.insert(61);r.run(2);
    CHECK(r.world.count(kind(2004,4),300)==1 && r.world.count(kind(2004,4),301)==2 && r.world.count(kind(2004,4),302)==0);
    r.world.flags.insert(60);r.run();CHECK(r.world.count(kind(2004,4),1301)==1 && r.vm.running()==0);
    r.vm.rest();r.run();CHECK(r.world.count(kind(2004,4),301)==3);  // an ended one runs again too
}
static void refusals(const std::string& dir) {
    EventScript s;
    s.event(0).line(2004,99,Args().i(1).i(0).i(10000)).line(2003,2,setFlag(70,1))
     .line(2000,0,EventScript::run(0,300)).line(2000,0,EventScript::run(0,301)).line(2000,0,EventScript::run(0,302)).line(2000,0,EventScript::run(0,303))
     .event(300).line(2003,2,setFlag(71,1)).line(2004,99,Args().i(1).i(0).i(10000))
     .event(301).line(2003,2,setFlag(72,1)).line(4,0,Args().b(0).i(666).b(1))
     .event(302).line(4,0,Args().b(-1).i(666).b(1)).line(3,0,ifFlag(-1,1,75)).line(0,0,ifGroup(0,1,-1)).line(2003,2,setFlag(73,1))
     .event(303).line(4,60,Args().b(1).i(5).i(400).b(1))   // no such condition in the game
     .line(0,0,ifGroup(0,1,1)).line(2003,2,setFlag(74,1));
    s.start(0,0,{},true).start(300).start(301).start(302).start(303);
    World probe;probe.unknown.insert(666);
    EventData data;EventMachine vm;
    CHECK(data.load(s.store(dir).c_str(),1000)==LoadError::None && vm.init(data,probe));
    CHECK(vm.verdict(0)==Verdict::Partial && vm.blocker(0)==0);          // the game's own event leaves the line out
    CHECK(vm.verdict(1)==Verdict::NoInstruction && vm.blocker(1)==1);
    CHECK(vm.verdict(2)==Verdict::NoEntity && vm.verdict(3)==Verdict::Partial && vm.verdict(4)==Verdict::NoInstruction);
    vm.start();for(int k=0;k<4;++k)vm.update(kDt);
    CHECK(probe.flag(70) && !probe.flag(71) && !probe.flag(72) && !probe.flag(73) && !probe.flag(74) && vm.refused()==3);
    probe.flags.insert(75);vm.update(kDt);CHECK(probe.flag(73));
}
static void broken(const std::string& dir) {
    EventScript s;s.event(0).line(2003,2,setFlag(1,1));s.start(0,0,{},true);s.flags={11005100,11005101};
    EventData d;const auto good=s.build();const std::string path=dir+"/events.dsq";
    const auto load=[&](std::vector<uint8_t> b,bool crc) {
        auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());
        if(crc && b.size()>sizeof(*h))h->meta_crc32=crc32(b.data()+sizeof(*h),b.size()-sizeof(*h));
        FILE* f=std::fopen(path.c_str(),"wb");if(!b.empty())std::fwrite(b.data(),1,b.size(),f);std::fclose(f);return d.load(path.c_str(),1000);
    };
    CHECK(load(good,false)==LoadError::None && d.events.count==1 && d.flags.count==2 && d.flags[1]==11005101);
    auto twice=s;twice.flags={5,5};CHECK(load(twice.build(),false)==LoadError::BadReference);
    CHECK(d.load(path.c_str(),1100)==LoadError::BadReference && !d.loaded());
    CHECK(d.load((dir+"/absent").c_str(),1000)==LoadError::FileNotFound);
    unsigned refused=0;
    for(size_t at=0;at<good.size();++at)for(uint8_t v:{uint8_t(0xff),uint8_t(0x80)}) {
        auto b=good;b[at]=uint8_t(b[at]^v);
        const auto e=load(b,at>=sizeof(dsf::FileHeader));refused+=e!=LoadError::None;
        if(e==LoadError::None){World w;EventMachine vm;CHECK(vm.init(d,w));vm.start();vm.update(kDt);vm.update(kDt);}
    }
    CHECK(refused>good.size()/2);
    for(size_t n=0;n<good.size();n+=7)CHECK(load({good.begin(),good.begin()+n},true)!=LoadError::None);
}
static void regions() {
    dsf::EventRegion r{};r.shape=dsf::kEventRegionBox;r.position[1]=2;r.axis_x[0]=.6f;r.axis_x[1]=.8f;r.axis_z[0]=-.8f;r.axis_z[1]=.6f;
    r.size[0]=4;r.size[1]=3;r.size[2]=1;
    CHECK(inside(r,{1.1f,2,1.4f}) && !inside(r,{1.4f,2,-1.1f}) && !inside(r,{0,1.9f,0}) && inside(r,{0,5,0}) && !inside(r,{0,5.1f,0}));
    r.shape=dsf::kEventRegionCylinder;CHECK(inside(r,{2.8f,2,2.8f}) && !inside(r,{2.9f,2,2.9f}));
    r.shape=dsf::kEventRegionSphere;CHECK(inside(r,{0,-1.9f,0}));
    r.shape=dsf::kEventRegionPoint;CHECK(!inside(r,{0,2,0}));
    CHECK(length(forward(r)-Vec3(-.8f,0,.6f))<1e-5f);
}
static void maps(const std::string& root) {
    for(const auto& m:world_maps::kMaps) {
        const std::string path=root+"/"+m.name+"/events.dsq";
        EventData d;const auto e=d.load(path.c_str(),m.id);
        if(e==LoadError::FileNotFound)continue;
        CHECK(e==LoadError::None);if(e!=LoadError::None){std::printf("%s: %s\n",m.name,loadErrorString(e));continue;}
        World w;EventMachine vm;CHECK(vm.init(d,w));vm.start();
        std::map<std::pair<uint32_t,Verdict>,int> blocked;
        for(uint32_t k=0;k<vm.count();++k)if(vm.verdict(k)>=Verdict::NoInstruction){Call c;vm.fetch(k,vm.blocker(k),&c);++blocked[{c.kind(),vm.verdict(k)}];}
        for(int k=0;k<90;++k)vm.update(kDt);
        const uint32_t running=vm.running();size_t acts=w.acts.size();
        for(int k=0;k<300;++k)vm.update(kDt);
        std::printf("%s: %u starts, %u bytes script, %u bytes state, running %u -> %u, refused %u, actions %zu +%zu;",m.name,vm.count(),
                    d.bytes(),vm.bytes(),running,vm.running(),vm.refused(),acts,w.acts.size()-acts);
        for(const auto& b:blocked)std::printf(" %u[%02u]x%d",b.first.first/100,b.first.first%100,b.second);
        std::printf("\n");
    }
}
// A game two machines see alike, whatever they ask and how often: every answer is a coin that keeps its side until the game
// turns it. One world has the short forms and counts its changes, the other has only test() and is asked for everything.
struct Coins {
    uint32_t turns[2][64]{},seed=0x9e3779b9u;        // [1]: those that move the revision
    uint32_t next() { seed^=seed<<13;seed^=seed>>17;return seed^=seed<<5; }
    bool side(uint32_t key,bool counted) const {
        uint32_t h=(key^turns[counted][key&63]*0x9e3779b9u)*0x85ebca6bu;
        return ((h^h>>15)*0xc2b2ae35u)>>30==0;
    }
};
struct Changing final : EventWorld {
    const Coins* coins=nullptr;
    bool brief=false;
    std::set<uint32_t> flags;
    mutable std::set<uint32_t> named;                // every flag looked up
    uint32_t revision=1,trace=2166136261u,seed=1,deeds=0;
    uint64_t asked=0;                                // what cost a decoded instruction
    void note(uint32_t v) { trace=(trace^v)*16777619u; }
    static uint32_t key(const Call& c) {
        uint32_t h=c.kind();
        for(uint32_t n=1;n<c.size;++n)h=(h^c.bytes[n])*16777619u;    // the first byte is the group
        return h^h>>16;
    }
    static bool saved(uint32_t k) { return k==kind(3,4) || k==kind(3,12) || k==kind(4,3) || k==kind(4,12); }
    static bool button(uint32_t k) { return k==kind(3,5) || k==kind(3,18) || k==kind(3,19) || k==kind(5,2); }
    bool flag(uint32_t id) const override { named.insert(id);return flags.count(id)!=0; }
    void put(uint32_t id,bool on) { if(on)flags.insert(id);else flags.erase(id);++revision; }
    void setFlag(uint32_t id,bool on) override { note(id*2+on);++deeds;put(id,on); }
    uint32_t flagRevision() const override { return brief?revision:0; }
    uint32_t random() override { seed=seed*1664525u+1013904223u;return seed>>8; }
    bool test(const Call& c) override {
        ++asked;
        const bool yes=coins->side(key(c),saved(c.kind()));
        if(yes && button(c.kind()))note(key(c));     // it is used up, or marked as heard
        return yes;
    }
    float act(const Call& c) override {
        const uint32_t k=key(c)^c.u8(0);note(k);++deeds;
        return k%5?0:float(k%40)*(1.f/30.f);
    }
#ifndef EVENTS_BEFORE                                // the same test on a machine without short forms
    bool counted(const Call& c) const override { return brief && saved(c.kind()); }
    bool resolve(const Call& c,Question* q) override {
        q->id=key(c);q->code=button(c.kind())?2:q->id%7==0?3:1;
        return brief && q->id%4!=0;
    }
    Answer answer(const Question& q) override {
        const bool yes=coins->side(q.id,false);
        return q.code==3 || (yes && q.code==2)?Answer::Ask:yes?Answer::Yes:Answer::No;
    }
#endif
};
static void changing(const std::string& root) {
    for(const auto& m:world_maps::kMaps) {
        EventData d;
        if(d.load((root+"/"+m.name+"/events.dsq").c_str(),m.id)!=LoadError::None)continue;
        Coins coins;Changing worlds[2];EventMachine vms[2];
        for(int k=0;k<2;++k){worlds[k].coins=&coins;worlds[k].brief=k==0;CHECK(vms[k].init(d,worlds[k]));vms[k].start();}
        int apart=-1;
        for(int frame=0;frame<1800 && apart<0;++frame) {
            for(int n=0;n<2;++n)if(coins.next()%4==0) {
                ++coins.turns[n][coins.next()%64];
                for(auto& w:worlds)w.revision+=uint32_t(n);
            }
            const auto& named=worlds[1].named;
            if(!named.empty() && coins.next()%6==0) {
                auto at=named.begin();std::advance(at,coins.next()%named.size());
                const uint32_t id=*at;const bool on=!worlds[1].flags.count(id);
                for(auto& w:worlds)w.put(id,on);
            }
            for(auto& vm:vms) {
                if(frame%500==499)vm.rest();
                if(frame==1100){vm.reset();vm.start();}
                vm.update(kDt);
            }
            bool same=worlds[0].trace==worlds[1].trace && worlds[0].flags==worlds[1].flags && worlds[0].seed==worlds[1].seed;
            for(uint32_t k=0;k<vms[0].count() && same;++k)same=vms[0].alive(k)==vms[1].alive(k) && vms[0].line(k)==vms[1].line(k);
            if(!same)apart=frame;
        }
        CHECK(apart<0);
        std::printf("%s: %u deeds in a changing game, %08x; %llu questions decoded instead of %llu%s\n",m.name,worlds[0].deeds,worlds[0].trace,
                    (unsigned long long)worlds[0].asked,(unsigned long long)worlds[1].asked,apart<0?"":", DIFFERENT");
    }
}
int main(int argc,char** argv) {
    if(argc<2){std::fprintf(stderr,"event_vm_tests <scratch dir> [<data>/maps]\n");return 2;}
    const std::string dir=argv[1];
    order(dir);conditions(dir);revisions(dir);buttons(dir);time(dir);parameters(dir);rest(dir);refusals(dir);broken(dir);regions();
    if(argc>2){maps(argv[2]);changing(argv[2]);}
    std::printf("event vm: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
