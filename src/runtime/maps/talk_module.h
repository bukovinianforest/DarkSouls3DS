#pragma once
#include "runtime/map_module.h"
namespace ds::runtime {
class ScriptedMap;
// A map whose characters speak by the game's talk scripts (npc_talk.h, maps/<map>/talk.dtk): where they stand and what
// the player does goes in, windows, voices and saves come out. It owns the map's event script too (scripted_map.h),
// loaded as data: the whole one of a map without a hand-written module (scripted_module.h), or the part that concerns
// the people of a hand-written map, who come from its roster (gameplay/progression/map_encounters.h) with their fights,
// deaths, shops and quests.
class TalkModule : public MapModule {
public:
    ~TalkModule() override;
    const ScriptedMap* script() const { return map_; }
    bool atOpenSide(GameRuntime&) override;
protected:
    // --- The event script, one call per hook of the module. Without the data (a hand-written map converted before its
    // people were) nothing happens and `peopled()` is false.
    void loadScript(GameRuntime&);                          // beforeActorsLoad
    void placeScript(GameRuntime&);                         // actorsLoaded: its characters, and those who speak
    void settleScript(GameRuntime&);                        // activated
    void restScript(GameRuntime&);                          // actorsReset
    void reloadScript(GameRuntime&);                        // playerRespawned
    void updateScript(GameRuntime&,RuntimeFrame&,bool busy); // interaction(), after updateTalk(); busy: no action button
    // afterGameplayFrame(): the scene the script asks for, or one of the module's own (tell()). True: it begins now.
    bool playScene(GameRuntime&);
    void tell(uint32_t scene) { told_=scene; }
    static bool busy(GameRuntime&);                         // no action button of the script can be pressed now
    void dropScript(GameRuntime&);                          // shutdown
    bool attach(GameRuntime&);                              // the script can run now; false: there is none
    bool peopled() const { return map_!=nullptr; }

    // The map's scripts; false: it has none, and nobody can be added.
    static bool loadTalk(GameRuntime&);
    // Actor `actor` speaks by `talk`; its part in fights stays the caller's.
    static bool addSpeaker(GameRuntime&,int actor,uint32_t talk,const char* name);
    // The actor of `entity` speaks by `talk`: it takes no part in fights and plays its placement's animation.
    static bool addBystander(GameRuntime&,uint32_t entity,uint32_t talk,const char* name);
    static void closeTalk(GameRuntime&);                    // the player leaves: rest, death, another map
    static void updateTalk(GameRuntime&,RuntimeFrame&);     // from interaction(): the hint, the button, every script
    static bool talkAction(GameRuntime&,const ds::ui::UIAction&);   // from uiAction()
    ScriptedMap* map_=nullptr;                              // null: no script, or no memory for it
private:
    void addSpeakers(GameRuntime&);
    static void finishTalk(GameRuntime&);
    float save_wait_=0;
    uint32_t told_=0;
    void holdActionPack(GameRuntime&,bool);
    bool action_pack_=false,by_speaker_=false;              // the map has clips of the player's own; its speakers ask for them
    bool pinned_=false;                                     // they are requested
};
} // namespace ds::runtime
