// What the event script of a map without a hand-written module does to the game: the actors, objects, ObjActs, placed
// effects, ladders and flags its instructions name (gameplay/events runs the script itself). A hand-written map has the
// part of its script that concerns its people. Everything is allocated when the map loads; the module (talk_module.h)
// owns it for one map session.
#pragma once
#include "gameplay/events/event_geometry.h"
#include "gameplay/events/event_vm.h"
#include "gameplay/progression/list_cursor.h"
#include "gameplay/props/breakable_system.h"
#include "runtime/actor_state.h"
#include "visuals/fog_gate.h"
#include "visuals/map_effects_file.h"
#include "visuals/treasure_presentation.h"
namespace ds::runtime {
class MapSession;
class PersistentSession;
struct SourceBoss;
class ScriptedMap final : public gameplay::events::EventWorld {
public:
    // The parts of GameRuntime a script reaches. `ui` is null without a lower screen.
    struct Services {
        MapSession* map=nullptr;
        PersistentSession* persistent=nullptr;
        gameplay::CharacterController* player=nullptr;
        ds::ui::DualScreenUI* ui=nullptr;
        const gameplay::WorldCollision* collision=nullptr;
    };
    ScriptedMap()=default;
    ~ScriptedMap() { release(); }
    ScriptedMap(const ScriptedMap&)=delete;
    ScriptedMap& operator=(const ScriptedMap&)=delete;
    // Before every call below that acts on the game.
    void attach(const Services& s) { s_=s; }
    // Before the actors load. False: the map has no usable script and runs the core runtime only.
    bool load(uint32_t map,const char* map_dir);
    // Before the actors load: the entities the script keeps away now, found by its first updates on a copy of the flags.
    // A character enabled only later in the visit stays away until the next one.
    int away(int32_t* entities,int capacity);
    // The actors and object instances exist; starts the script.
    bool bind();
    // The player stands in the map: what the script hides, opens or removes at once is done before the first frame.
    void settle();
    // One unpaused frame. `pressed`: the action button; `busy`: the player cannot use anything now. True: the press
    // was used.
    bool update(float dt,bool pressed,bool busy);
    // The objects whose clips carry a floor up or down, before the player's steps. The way the floor under the player
    // went: the caller carries them and the camera.
    // `turn` (optional): how far a floor that turns took him round, radians.
    Vec3 moveLifts(float dt,float* turn=nullptr);
    // Where the script sends the player, once its cutscene (takeScene) was shown, and the respawn point it sets. True once.
    // `scene`: the one that goes on where the player arrives.
    struct Travel { uint32_t map=0;Vec3 position;float yaw=0;uint32_t scene=0; };
    bool takeTravel(Travel* out) { if(!leaving() || travel_hold_ || scene_)return false;*out=travel_;travel_={};return true; }
    bool leaving() const { return travel_.map!=0; }
    int32_t firstMusic() const;
    // A scene the script shows here and now (2002[03], [04], [05]); the script waits while the runtime plays it. And the end of the
    // story (2003[21], the game's next cycle, which this port has not): the runtime ends the game after the scene.
    uint32_t takeScene() { const uint32_t v=scene_;scene_=0;return v; }
    bool storyEnded() const { return story_ended_; }
    uint32_t takeRespawnPoint() { const uint32_t v=respawn_;respawn_=0;return v; }
    void pauseHint();
    // The boss is dead: whoever was called to help goes home.
    void dismissHelpers();
    // Bonfire rest, after respawnActors.
    void rest();
    // Death, after respawnActors: the original loads the stage again (global_event.lua SoloPlayDeath_2), so the objects
    // are back at their placements and every event starts anew.
    void reload();
    bool ladderOpen(const Vec3& foot) const;
    bool atOpenSide() const { return open_side_>0; }
    void fogGates(visuals::FogGateFrame*) const;
    // Whether an effect the map places burns; the script switches those it names.
    bool effectShown(uint32_t entity) const;
    // The same for a row of effects.dfx, of the game's effect `kind`; `at`: where an object holds it now.
    bool effectShown(const visuals::PlacedEffect&,uint32_t kind,Vec3* at) const;
    // The treasures not taken yet that are nearest to `eye`, as many as fit.
    void treasures(const Vec3& eye,visuals::TreasureFrame*) const;
    bool takeSaveRequest() { const bool v=save_;save_=false;return v; }
    // The list of what can be left in the crow's nest is open; a button or a touch on it.
    bool nestOpen() const { return nest_.open; }
    void nestAction(const ds::ui::UIAction&);

    const gameplay::events::EventMachine& machine() const { return machine_; }
    const gameplay::events::EventData& data() const { return data_; }
    // Lists the starts that do not run, and why. Also at bind().
    void report() const;

    bool flag(uint32_t id) const override;
    uint32_t flagRevision() const override;
    uint32_t number(uint32_t first,unsigned bits) const;
    int32_t flagsOn(int32_t first,int32_t last) const;   // how many of [first, last) are on
    void setNumber(uint32_t first,unsigned bits,uint32_t n);
    void setFlag(uint32_t id,bool on) override;
    uint32_t random() override;
    bool knows(const gameplay::events::Call&) const override;
    bool test(const gameplay::events::Call&) override;
    bool resolve(const gameplay::events::Call&,gameplay::events::Question*) override;
    gameplay::events::Answer answer(const gameplay::events::Question&) override;
    bool counted(const gameplay::events::Call&) const override;
    float act(const gameplay::events::Call&) override;

    // One object of the script. It blocks while present, whole and solid.
    struct Object {
        CharHandle ch;
        int part=-1,breakable=-1;
        int16_t clip=-1;             // playing, or the pose it stays in
        bool present=true,solid=true,destroyed=false;
        bool fixed=false;            // chests and levers: their body stays when a part of them moves
        bool moving=false,opens=false;
        bool passing=false;          // the player walks through this fog wall now
        bool lift=false,looping=false; // moveLifts keeps its clip and its collision at one time
        float time=0,seconds=0;
        Vec3 shift;                  // how far a script has moved it from its place (2005[11])
        uint32_t glow=0;             // the effect the script lit on it (2006[04]); no script of the game lights two at once
    };
    const Object* object(int32_t entity) const;
    CharHandle objectNamed(const char* part) const;     // by its MSB name
    // Where a point of data().objects[object] is now, and the way it looks along the ground.
    void posedPoint(uint32_t object,const dsf::EventDummy&,Vec3* point,Vec3* direction) const;
    void objectPoint(uint32_t object,const dsf::EventDummy*,Vec3* point,Vec3* direction) const;
    // A collision part that rides a bone of its object (EventLift).
    struct Lift {
        int part=-1,bone=-1;float height=0;bool closed=true;
        bool handle=false;           // a point of the script rides it: a lever somebody pushes round
        int twin=-1;                 // an earlier one on the same bone of the same object, or -1
        Mat34 rest,now;              // the bone in the bind pose and in its clip
        Vec3 lo,hi;                  // the part's bounds there; of one that turns, all round its axis
        Vec3 axis;                   // of one that turns: a point of its upright axis
        float sine=0,cosine=1;       // and how far round it is
    };
    const Lift& lift(uint32_t i) const { return lifts_[i]; }
    bool treasureLeft(uint32_t i) const;           // data().treasures[i] is on offer
    // What the crow brought for something left in its nest (2003[34]): a lot to pick up there, and the trade it ends.
    struct Present { uint32_t lot=0,trade=0;Vec3 at; };
    static constexpr int kMaxPresents=24;          // the game has 21 trades
    const Present& present(int i) const { return presents_[i]; }
    // A white summon sign (PlaceSummonSign 2003[25], kind 0) and the character it calls.
    struct Sign {
        int32_t entity=0;
        uint32_t called=0,sent=0;    // flags: the player used it; its character has gone
        Vec3 at;float yaw=0;
        float leave=0;               // seconds until its character goes home
        bool placed=false,here=false; // on offer; its character is with the player
    };
    static constexpr int kMaxSigns=visuals::TreasureFrame::kMaxSigns;
    const Sign& sign(int i) const { return signs_[i]; }
    // An MSB spawner event (dsf::EncounterSpawner, one state per row).
    struct Spawner {
        bool on=true,due=false;      // a script lets it work; one of its characters is missing
        float check=0,wait=0;        // seconds to the next look at them, and to the next arrival
        int32_t left=-1;             // arrivals until the next rest
        uint8_t place=0;
    };
    const Spawner& spawner(int i) const { return spawners_[i]; }
private:
    enum class Kind : uint8_t { None, Character, Object, Region, Effect, Boss };
    struct Binding { int32_t entity; uint16_t index; Kind kind; };
    // `used`: off offer until a script switches the act on again; `heard`: a running event reacted to its last use.
    struct Act { bool enabled=true,used=false,performed=false,heard=false; };
    // The script's hold on one actor; Actor's own fields say what the rest of the runtime does with it.
    struct Character {
        int16_t ai=-1;
        bool touched=false,ai_off=false;
        bool hung=false,floating=false; // placed without gravity; without it now
        bool still=false;            // its clips do not run (2004[39])
        bool forced=false,looping=false,falling=false;
        bool turned=false;           // SetTeamType changed its side
        bool vanishes=false;int16_t watched=-1;  // the clip it plays takes it away; which clip that is
        int clip=-1;                 // forced clip index
        float speed=0,ground=0;
        float moved=-1,stretch=1;    // seconds of a forced clip that have carried it (-1: it carries nobody); how far
        int32_t owed=-1;             // a clip to play once it is in memory, -1: none
        bool owed_loop=false;float owed_left=0;
        Vec3 faced;                  // the last place the script turned it to
    };
    // The flags a trial run of the script sets, and whom it lets in.
    struct Trial;
    void unbind();   // what bind() made; the loaded data stays
    void release();
    void begin();
    bool elsewhere(int32_t entity) const;
    bool nextDoor(int32_t id) const;
    void forgetVisit(bool load);
    void bindEntities();
    bool bindBreakables();
    void unlockRefused();
    void logOnce(uint32_t id,const char* what) const;
    Binding find(int32_t entity) const;
    bool position(int32_t entity,Vec3* out) const;
    Vec3 feet(const Actor&) const;
    gameplay::events::Stance stance() const;
    // Actors
    Actor* character(int32_t entity,Character** script=nullptr);
    void apply(Actor&,Character&);
    void place(Actor&,Character&,const Vec3&,float yaw);
    void setPresent(Actor&,Character&,bool on);
    void kill(Actor&,Character&,bool reward,bool played=false);
    void setTeam(Actor&,Character&,uint8_t team);
    void drop(Actor&,Character&,float above=0);
    float freeWay(Vec3 at,const Vec3& way,float most) const;
    float force(Actor&,Character&,uint32_t clip,bool loop);
    float forcePlayer(uint32_t clip,bool loop);
    void endForcedClip();
    void updateCharacters(float dt);
    void move(int32_t entity,const gameplay::events::Call&);
    // Bosses (source_boss.h)
    SourceBoss* boss(int32_t entity) const;
    bool testBoss(const SourceBoss&,const gameplay::events::Call&) const;
    void actBoss(SourceBoss&,const gameplay::events::Call&);
    void showBar(const gameplay::events::Call&);
    void rewardBoss(uint32_t area);
    void rewardWildBosses();
    int spawnerOf(int32_t entity) const;
    float between(float least,float most);
    void resetSpawners();
    void everyoneHere();
    void updateSpawners(float dt);
    void walkThrough(int object);
    void updatePassage();
    // Objects
    void refresh(uint32_t object);
    float play(uint32_t object,int clip,bool loop,bool at_end);
    void destroy(uint32_t object);
    void restore(uint32_t object);
    void updateObjects(float dt);
    void bindLifts();
    void poseLifts(uint32_t object);
    void placeLift(uint32_t lift);
    // Traps (scripted_traps.cpp)
    void createHazard(const gameplay::events::Call&);
    void endHazard(uint32_t name);
    void endHazards();
    void updateHazards(float dt);
    void shoot(const gameplay::events::Call&);
    bool struck(int32_t entity);
    void refuseLift(uint32_t lift,const char* why);
    Vec3 dummyPoint(const dsf::EventObject&,const dsf::EventDummy&) const;
    bool turns(const dsf::EventDummy& d) const;
    static Vec3 riding(const Lift& l,const Vec3& p);
    Vec3 dummyForward(const dsf::EventObject&,const dsf::EventDummy&) const;
    bool characterPoint(int32_t entity,int32_t dummy,Vec3* point,Vec3* direction) const;
    // Items
    bool award(uint32_t lot);
    bool presentAtHand() const; // something the nest brought lies within reach: it goes before another trade
    void updateTreasures();
    // Helpers
    void placeSign(const gameplay::events::Call&);
    bool signOnOffer(const Sign&) const;
    void updateSigns(float dt);
    void sendHome(Sign&);
    void forgetSigns(bool load);
    // ObjActs and action buttons
    void updateActs();
    bool approach(const dsf::EventObjAct&,int side,gameplay::events::Approach*) const;
    bool qualified(const dsf::EventObjAct&) const;
    bool playerHas(uint32_t effect) const;   // the SpEffect of a worn ring, a good, a spell or a script
    void perform(uint32_t act,int side,const gameplay::events::Approach&);
    void performed(uint32_t act,int side);
    int actOf(int32_t entity,int32_t param,int n) const;
    int floorPart(int32_t entity,int n) const;
    bool fights(uint32_t character) const;
    void switchActs(int32_t entity,int32_t param,int32_t which,bool on);
    bool button(const gameplay::events::Call&);
    bool offer(int32_t text);
    bool offer(const char* words);
    void message(int32_t id);
    // The crow's nest
    void showNest();
    void bringPresent(const gameplay::events::Call&);

    Services s_{};
    gameplay::events::EventData data_;
    gameplay::events::EventMachine machine_;
    visuals::FogGateData gates_{};
    uint32_t map_=0;
    Binding* bindings_=nullptr;
    Object* objects_=nullptr;
    Lift* lifts_=nullptr;
    Travel travel_;
    // The event that sends the player away has more to say after its cutscene: a frame later it sets the flags, the items and
    // the respawn point of the arrival. This map runs on for as long.
    static constexpr uint8_t kTravelHold=3;
    uint8_t travel_hold_=0;
    uint32_t respawn_=0,scene_=0;bool story_ended_=false;
    Act* acts_=nullptr;
    Character* characters_=nullptr;
    uint8_t *effects_=nullptr,*ladders_=nullptr,*treasures_=nullptr,*flags_=nullptr; // one byte an entry; flags_: a bit each
    uint32_t binding_count_=0;
    int character_count_=0;
    uint32_t seed_=0x2545f491u,map_flag_revision_=0;     // of flags_
    char hint_[48]{};
    float frame_=0;                      // seconds of this update
    bool busy_=true,pressed_=false,used_=false,save_=false;
    bool performed_=false;               // some act was, in this update
    bool arriving_=false,outside_=false; // the player comes from another map; the script's first updates see them still there
    Trial* trial_=nullptr;               // only inside away()
    Sign signs_[kMaxSigns];
    Spawner spawners_[gameplay::map_encounter::kMaxSpawners];
    float sign_wait_=0;                  // until the next one can be used
    // The player leaves an item from a list: this port has no dropping. `chosen` waits for the next update, `left` lies in
    // the nest during that one, when the script asks what it is.
    struct Nest { bool open=false;gameplay::ListCursor cursor;uint32_t chosen=0,left=0; };
    Nest nest_;
    Present presents_[kMaxPresents];
    float open_side_=0;                  // seconds left of the effect that opens a door from this side
    // An object that hurts whoever its point touches; its swing and attack are Actors::traps'.
    struct Hazard {
        uint32_t name=0;             // the flag number the script calls it by, 0: free
        uint32_t dummy=0;uint16_t object=0;bool placed=false;
        float radius=0,life=0,interval=0,wait=0;
        Vec3 at;                     // where it was last
    };
    Hazard hazards_[MapTraps::kHazards];
    int32_t waiting_[MapTraps::kTargets]{};  // the objects that wait for a blow
    int wall_=-1,passing_=-1;        // the boss's fog wall the player has just used, and is walking through
    gameplay::CharacterController::ActionClip::Path forced_path_{}; // ... and the way it takes, when it walks round something
    uint32_t forced_clip_=0;         // what a script makes the player play, while he does
    mutable uint32_t logged_[16]{};
    mutable uint8_t logged_count_=0;
};
} // namespace ds::runtime
