// The talk scripts of a map's characters (maps/<map>/talk.dtk, dsm_format.h): their rows and texts, and the machine
// that runs one. The machine knows no menu and no actor: it says which window the script wants, the runtime
// (runtime/npc_talk.h) shows it and reports what the player did there.
#pragma once
#include <cstdint>
#include "event_data.h"
#include "flag_store.h"
#include "gameplay/progression/progression_state.h"
namespace ds::gameplay::events {
class TalkData {
public:
    TalkData()=default;
    ~TalkData() { unload(); }
    TalkData(const TalkData&)=delete;
    TalkData& operator=(const TalkData&)=delete;
    // Reads and checks the whole file: every index and offset below is safe afterwards.
    LoadError load(const char* path);
    void unload();
    bool loaded() const { return file_!=nullptr; }
    uint32_t bytes() const { return bytes_; }
    int script(uint32_t talk) const;                    // TALK row, -1: none
    const dsf::TalkLine* line(uint32_t row) const;      // TalkParam row, null: none
    const char* say(const dsf::TalkLine& l) const { return text.rows+l.text; }
    const char* message(int32_t id) const;              // "" when the file has no such text
    Table<dsf::TalkShopRow> shop(int32_t first,int32_t last) const;

    Table<dsf::TalkScript> scripts;
    Table<dsf::TalkState> states;
    Table<dsf::TalkCommand> commands;
    Table<int32_t> arguments;
    Table<dsf::TalkTransition> transitions;
    Table<uint16_t> code;
    Table<int32_t> constants;
    Table<dsf::TalkLine> lines;
    Table<dsf::TalkText> texts;
    Table<char> text;
    Table<dsf::TalkShopRow> stock;
private:
    LoadError bind(uint32_t size);
    uint8_t* file_=nullptr;
    uint32_t bytes_=0;
};

// What one speaker's script can ask about this step.
struct TalkView {
    float distance=1e9f,height=0;       // metres to the player; how far above
    float angle=180;                    // the talk metric (progression/talk_geometry.h), not degrees
    float health=100;                   // the speaker's, percent
    bool dead=false,disabled=false;     // the speaker
    bool attacked=false;                // hit by the player since the last step
    bool player_dead=false,player_attacks=false,player_moves=false;
    bool other_talks=false;             // the player talks to somebody else
    bool talk=false;                    // the talk button went down
    float player_health=100;            // percent
};

class TalkMachine {
public:
    enum class Window : uint8_t { None, List, Dialog, Shop, Enhance, Change, Repair, Sell };
    enum class Gift : uint8_t { None, Given, NoRoom };
    struct Entry { int16_t index=0; int32_t text=0; };
    static constexpr unsigned kMaxEntries=20;           // Frampt: 5 and one for each kindled soul
    static constexpr int32_t kFirstMenuFlag=331;        // CombineMenuFlagAndEventFlag's menu flags 331..362
    // The original keeps a character from being spoken to for a while after ForceEndTalk; its length is not known.
    static constexpr float kQuietSeconds=.5f;

    bool bind(const TalkData& data,uint32_t talk);      // false: the file has no such script
    bool bound() const { return data_!=nullptr; }
    uint32_t talk() const { return bound()?data_->scripts[row_].id:0; }
    // Runs the script for one step: a transition enters the next state at once, a few of them follow each other.
    // `flags`: the map's flags, null: the save's (outlives the machine's steps, not kept by it).
    void step(const TalkView& view,ProgressionState& state,float dt,FlagStore* flags=nullptr);
    unsigned state() const { return bound()?data_->states[state_].id:0; }

    // The line being spoken, null: none. The player or the runtime ends it.
    const dsf::TalkLine* line() const { return line_; }
    uint32_t lineSerial() const { return line_serial_; }
    void nextLine();
    void skipLines() { if(line_){line_=nullptr;++line_serial_;} }   // the rest of the conversation
    bool helpShown() const { return help_>0; }          // the script offers to talk
    int32_t help() const { return help_; }

    Window window() const { return window_; }
    uint32_t windowSerial() const { return window_serial_; }    // counts the windows opened
    bool engaged() const { return line_ || window_!=Window::None; }
    unsigned entryCount() const { return entry_count_; }
    const Entry& entry(unsigned i) const { return entries_[i]; }
    void pickEntry(unsigned i) { if(window_==Window::List && i<entry_count_)closeList(entries_[i].index); }
    int32_t dialogText() const { return dialog_text_; }
    bool dialogAsks() const { return dialog_kind_==8 || dialog_kind_==3; }   // yes or no, else a notice
    // How many of the covenant's offering, 1 to dialogLimit(); 0: the dialog asks for no number.
    unsigned dialogLimit(const ProgressionState& state) const;
    uint32_t priceTag() const { return price_tag_; }        // the souls a text may name
    void answerDialog(bool yes,unsigned amount=0) {
        if(window_!=Window::Dialog)return;
        window_=Window::None;dialog_result_=yes?1:2;amount_=yes?amount:0;
    }
    // Leaves the open window: nothing picked, nothing answered, a shop closed.
    void closeWindow();
    void used() { used_=true; }                         // the player bought, sold or improved something in a menu
    int32_t shopFirst() const { return argument_[0]; }
    int32_t shopLast() const { return argument_[1]; }
    bool enhancesArmor() const { return argument_[0]==10; }     // OpenEnhanceShop: 0 weapons, 10 armour
    uint32_t menuFlags() const { return menu_flags_; }          // bit n: menu flag kFirstMenuFlag + n
    // An item the script handed over (or could not) since the last call.
    Gift takeGift(uint32_t* key,uint32_t* count);
    bool flagsChanged() { const bool c=flags_changed_;flags_changed_=false;return c; }     // or the player's own state
private:
    void show(Window w) { window_=w;++window_serial_; }
    void closeList(int result) { window_=Window::None;list_result_=result; }
    // What a step works on.
    struct Game {
        ProgressionState& state;
        FlagStore* flags;
        bool flag(uint32_t id) const { return flags?flags->flag(id):state.flag(id); }
        void setFlag(uint32_t id,bool on) const { if(flags)flags->setFlag(id,on);else state.setFlag(id,on); }
    };
    void enter(unsigned state,const Game&);
    void run(const dsf::TalkCommand&,const Game&);
    bool test(const dsf::TalkTransition&,const TalkView&,const Game&) const;
    double call(unsigned function,const double* a,unsigned n,const TalkView&,const Game&) const;
    void change(int32_t type,int32_t id,int32_t count,ProgressionState&);
    void changeStatus(int32_t status,int32_t how,int32_t value,ProgressionState&);
    const TalkData* data_=nullptr;
    const dsf::TalkLine* line_=nullptr;
    int row_=-1;
    uint16_t state_=0;
    bool started_=false,attacked_=false,used_=false,flags_changed_=false;
    Window window_=Window::None;
    Gift gift_=Gift::None;
    uint8_t entry_count_=0,dialog_kind_=0;
    int16_t list_result_=0,dialog_result_=0;
    Entry entries_[kMaxEntries];
    int32_t help_=-1,dialog_text_=0,argument_[2]{};
    uint32_t menu_flags_=0,line_serial_=0,window_serial_=0,gift_key_=0,gift_count_=0,price_tag_=0;
    unsigned amount_=0;                                 // the number the last dialog gave
    uint8_t ranked_=0,points_before_=0;                 // the covenant whose devotion changed last, and what it was
    float quiet_=0;
};
} // namespace ds::gameplay::events
