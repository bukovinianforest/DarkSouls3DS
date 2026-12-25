// The original's event interpreter for the maps that load their script as data (event_data.h). Behaviour from
// DarkSoulsRemastered.exe (SHA-256 7316a495...): update order 0x7C6850, one event 0x7CFC50, end and restart 0x7CFDD0,
// rest 0x7C7220, map load 0x7C76F0 (knowledge base emevd.*).
//
// Every start the script can make is known when the map loads, so all memory is taken once, there. An event with an
// instruction this port does not have (event_support.h), or with a test on something the map does not contain, never
// starts; events 0 and 50 always do and leave such instructions out.
#pragma once
#include <cstdint>
#include <cstring>
#include "event_data.h"
#include "event_support.h"
#include "flag_store.h"
namespace ds::gameplay::events {
// One instruction with the start arguments of its event in place (EventMachine::fetch fills it).
struct Call {
    Call()=default;
    Call(const Call&)=delete;                 // `bytes` may point into `own`
    Call& operator=(const Call&)=delete;
    uint16_t category=0;
    uint8_t index=0,size=0;
    uint32_t event=0;
    int32_t slot=0;
    const uint8_t* bytes=nullptr;             // the file's arguments, or `own` when the event's start changes them
    uint8_t own[dsf::kMaxInstructionArguments];
    uint32_t kind() const { return events::kind(category,index); }
    template<class T> T at(uint32_t offset) const {
        T v{};
        if(offset+sizeof(T)<=size)std::memcpy(&v,bytes+offset,sizeof(T));
        return v;
    }
    int32_t i32(uint32_t o) const { return at<int32_t>(o); }
    float f32(uint32_t o) const { return at<float>(o); }
    uint8_t u8(uint32_t o) const { return at<uint8_t>(o); }
    int8_t s8(uint32_t o) const { return at<int8_t>(o); }
    int16_t s16(uint32_t o) const { return at<int16_t>(o); }
};
// What a condition about the world asks, with everything it names looked up: the runtime's own short form of it.
struct Question {
    uint8_t code=0;
    int8_t compare=0;                         // how two numbers compare, or the wanted state
    uint16_t who=0;
    union { float value=0; uint32_t id; };
};
enum class Answer : uint8_t { No, Yes, Ask }; // Ask: only test() can tell
// The game as the script sees it.
class EventWorld : public FlagStore {
public:
    virtual ~EventWorld()=default;
    virtual uint32_t random()=0;
    // The things a condition names exist here.
    virtual bool knows(const Call&) const { return true; }
    // A Support::Test condition now. Not asked while the conditions before it have already decided its group: an action
    // button is offered only once they hold.
    virtual bool test(const Call&)=0;
    // An event that begins to wait looks its Support::Test conditions up once: with a short form, answer() is asked on
    // each frame instead of test() and says the same. False: this one has none.
    virtual bool resolve(const Call&,Question*) { return false; }
    virtual Answer answer(const Question&) { return Answer::Ask; }
    // Whatever this condition depends on is counted by flagRevision() as well.
    virtual bool counted(const Call&) const { return false; }
    // A Support::Act instruction. Returns the seconds the event waits for it.
    virtual float act(const Call&)=0;
};
enum class Verdict : uint8_t { Runs, Partial, NoInstruction, NoEntity };  // Partial: runs without some of it
class EventMachine {
public:
    static constexpr int kMaxStepLines=1024;     // one event in one update; the original has no limit
    static constexpr float kFrame=1.f/30.f;      // the original's wait frames
    EventMachine()=default;
    ~EventMachine() { shutdown(); }
    EventMachine(const EventMachine&)=delete;
    EventMachine& operator=(const EventMachine&)=delete;
    // Judges every start and takes the memory; false: no memory. Both arguments must outlive the machine.
    bool init(const EventData&,EventWorld&);
    void shutdown();
    // Map load: event 50 runs at once, event 0 in the next update.
    void start();
    // Once per unpaused gameplay frame.
    void update(float dt);
    // Bonfire rest, after the temporary flags are cleared and the actors reset.
    void rest();
    // Stage load without a new script: nothing runs until start().
    void reset();

    uint32_t count() const { return count_; }
    Verdict verdict(uint32_t start) const { return instances_[start].verdict; }
    uint16_t blocker(uint32_t start) const { return instances_[start].blocker; } // its first line that cannot run
    bool alive(uint32_t start) const { return instances_[start].state==State::Pending || instances_[start].state==State::Running; }
    uint32_t line(uint32_t start) const { return instances_[start].line; }
    uint32_t running() const;
    uint32_t refused() const { return refused_; }     // starts asked for and not run, counted once each
    uint32_t bytes() const { return bytes_; }
    void fetch(uint32_t start,uint32_t line,Call* out) const;
private:
    enum class State : uint8_t { Idle, Pending, Running, Ended };
    // Three of four conditions waited on ask a flag, a group or the clock. Those are read once, when they are added, and
    // so is what the runtime has a short form for.
    enum class Ask : uint8_t { World, Counted, Short, Timer, Group, Flag };
    struct Condition {
        uint16_t line;
        int8_t group;
        uint8_t ask : 3;           // Ask
        uint8_t value : 1;
        uint8_t known : 1;         // the runtime can answer it
        uint8_t wanted : 1;        // Group, Flag: the state that makes it true
        uint8_t hears : 1;         // looked at even when the conditions before it have decided its group
        uint8_t live : 1;          // the last answer came from more than the flags: it may change by itself
        Question of;               // Short: the question. Timer: value, seconds left. Group: compare, the group. Flag: id
    };
    struct Instance {
        uint32_t first=0;          // its conditions
        uint16_t line=0,latched=0,blocker=0;
        uint8_t conditions=0,capacity=0;
        State state=State::Idle;
        Verdict verdict=Verdict::Runs;
        bool started=false,asked=false;
        bool settled=false;        // stands at a wait and has latched its groups: nothing to do until a condition changes
        bool live=false;           // settled, and one of its conditions may change by itself
        uint32_t seen=0;           // settled: the flags' revision its other conditions were answered for; 0: ask them all
    };
    const dsf::EventRow& row(const Instance& i) const { return data_->events[data_->starts[uint32_t(&i-instances_)].row]; }
    void judge(uint32_t start);
    bool runnable(const Instance& i) const { return i.verdict==Verdict::Runs || i.verdict==Verdict::Partial; }
    void step(Instance&,float dt);
    // True: something besides the flags answered (time, the world), so the next step has to ask again (Condition::live).
    bool evaluate(Instance&,Condition&,float dt);
    bool group(const Instance&,int g,const Condition* before=nullptr) const;
    void latch(Instance&);
    void addCondition(Instance&,int g,float seconds);
    void addWait(Instance& i,float seconds) { if(seconds>0)addCondition(i,0,seconds); }
    // True: the event goes on with the next line.
    bool execute(Instance&,const Call&);
    void end(Instance&);
    void restart(Instance&);
    bool leave(Instance& i,uint8_t type) { if(type==1)restart(i);else end(i);return false; }
    void run(int32_t slot,uint32_t event,const uint8_t* args,uint32_t size);
    uint32_t flagId(const Call&,uint8_t type,int32_t flag) const;
    bool flagRange(const Call&,uint8_t state,uint8_t type,int32_t first,int32_t last) const;
    const EventData* data_=nullptr;
    EventWorld* world_=nullptr;
    Instance* instances_=nullptr;
    Condition* conditions_=nullptr;
    uint32_t count_=0,refused_=0,bytes_=0;
};
bool compare(int type,float left,float right);
} // namespace ds::gameplay::events
