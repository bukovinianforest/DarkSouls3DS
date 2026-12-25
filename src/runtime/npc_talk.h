#pragma once
#include "gameplay/events/talk_script.h"
#include "gameplay/progression/equipment_improvement.h"
#include "gameplay/progression/list_cursor.h"
#include "ui/ui_system.h"
namespace ds::runtime {
// The characters of a map that speak: their talk scripts, and the windows those scripts open on the lower screen
// (the lines, the lists, shops, a smith's lists). One of them at a time holds the player's attention. The runtime
// says where everybody is and plays the voices; this class holds no actor and no sound.
class NpcTalk {
public:
    static constexpr unsigned kMaxSpeakers=16;
    LoadError load(const char* path) { reset();return data_.load(path); }
    // The flags the scripts read and set, null: the save's. Kept until reset().
    void useFlags(gameplay::events::FlagStore* flags) { flags_=flags; }
    // Every script from its beginning (the map is entered again).
    void restart(ui::DualScreenUI* ui);
    void reset();                       // forgets the speakers and the file
    // `actor` is the caller's number for the speaker, `name` a string that outlives this object. False: no script.
    bool add(uint32_t talk,int actor,const char* name);
    unsigned count() const { return count_; }
    int actor(unsigned i) const { return speakers_[i].actor; }
    // The player struck speaker i since the last call; `hits` counts their blows.
    bool struck(unsigned i,uint8_t hits) { const bool s=speakers_[i].hits!=hits;speakers_[i].hits=hits;return s; }
    const gameplay::events::TalkMachine& machine(unsigned i) const { return speakers_[i].machine; }

    // One step of every script. views[i] is what speaker i sees; `talk` in it is set by answer() below.
    void update(gameplay::events::TalkView* views,gameplay::ProgressionState& state,ui::DualScreenUI& ui,float dt);
    // A button or a touch on the windows shown; false: not for this class.
    bool action(const ui::UIAction& action,gameplay::ProgressionState& state,ui::DualScreenUI& ui);
    // The player leaves the conversation at once (death, a map change).
    void close(ui::DualScreenUI& ui);

    bool active() const { return owner_>=0; }       // the lower screen is taken
    int offered() const;                            // the speaker who offers to talk now, -1: nobody
    void talkTo(int speaker) { pressed_=speaker; }  // the talk button, for the next update
    // What happened since the last call.
    bool takeChange() { const bool c=changed_;changed_=false;return c; }        // the player's state: save it
    bool takeImproved() { const bool c=improved_;improved_=false;return c; }    // worn equipment may have changed
    bool takeVoice(uint32_t* id) { const bool c=voice_changed_;voice_changed_=false;*id=voice_;return c; }  // 0: silence
private:
    struct Speaker {
        gameplay::events::TalkMachine machine;
        int actor=-1;
        const char* name="";
        uint32_t line_serial=0;
        uint8_t hits=0;
    };
    // One row of a shop with something left, as MerchantTransaction reads it.
    struct Goods { uint32_t row=0,item=0,price=0,flag=0,trade=0;int quantity=0;uint8_t category=0,trade_count=0; };
    Goods goods(const dsf::TalkShopRow& r) const;
    unsigned shopRows(const gameplay::ProgressionState& s,unsigned first,Goods* out,unsigned capacity) const;
    unsigned purchaseLimit(const Goods& g,const gameplay::ProgressionState& s) const;
    void settle(gameplay::ProgressionState& s,ui::DualScreenUI& ui);
    void show(const gameplay::ProgressionState& s,ui::DualScreenUI& ui);
    void buy(gameplay::ProgressionState& s);
    // What the player may sell: held, not worn, worth something. Returns how many rows there are.
    struct Spare { uint32_t key=0,count=0,price=0; };
    unsigned spareRows(const gameplay::ProgressionState& s,unsigned first,Spare* out,unsigned capacity) const;
    void sell(gameplay::ProgressionState& s);
    unsigned amountLimit(const gameplay::ProgressionState& s) const;        // of the window that asks for a number, 0: none
    void speak(uint32_t voice) { voice_=voice;voice_changed_=true; }
    ui::ServiceSnapshot listWindow(const gameplay::events::TalkMachine& m,const char* name) const;
    ui::ServiceSnapshot shopWindow(const gameplay::ProgressionState& s,const char* name) const;
    ui::ServiceSnapshot sellWindow(const gameplay::ProgressionState& s,const char* name) const;
    ui::DialogueSnapshot purchaseWindow(const gameplay::ProgressionState& s) const;
    ui::DialogueSnapshot saleWindow(const gameplay::ProgressionState& s) const;

    gameplay::events::TalkData data_;
    gameplay::events::FlagStore* flags_=nullptr;
    Speaker speakers_[kMaxSpeakers];
    unsigned count_=0;
    static constexpr float kNear=10;         // metres; talks begin within 3 and are over beyond 8
    static constexpr unsigned kTurns=4;
    int owner_=-1,pressed_=-1;
    unsigned turn_=0;
    float remark_=0;                    // seconds left of a line nobody asked for
    uint32_t window_serial_=0,voice_=0;
    bool stale_=false,changed_=false,improved_=false,voice_changed_=false,buying_=false;
    const char* notice_="";             // why a purchase failed
    unsigned amount_=1;
    gameplay::ListCursor list_,shop_;
    gameplay::ImproveMenu improve_;
    gameplay::events::TalkView view_;   // the owner's last view
};
} // namespace ds::runtime
