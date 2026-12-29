#include "scripted_map.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include "engine/assets/breakable_file.h"
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/combat/loadout_source_tables.h"
#include "gameplay/progression/coating_source_tables.h"
#include "gameplay/progression/effect_source_tables.h"
#include "gameplay/progression/item_catalog.h"
#include "gameplay/progression/spare_items.h"
#include "gameplay/progression/world_flag_table.h"
#include "gameplay/progression/world_maps.h"
#include "runtime/actor_integration.h"
#include "runtime/lot_award.h"
#include "runtime/map_session.h"
#include "runtime/maps/platform_pose.h"
#include "runtime/persistent_session.h"
#include "runtime/map_paths.h"
#include "runtime/source_boss.h"
#include "gameplay/events/boss_requests.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"
namespace ds::runtime {
using namespace ds::app;
namespace ev=ds::gameplay::events;
using ev::Call;
using ev::kind;
namespace {
constexpr int32_t kPlayer=10000;
constexpr uint8_t kWarrior=0;               // the class every game of the port starts with
// SpEffects with sightSearchEnemyCut and hearingSearchEnemyCut 100 that scripts give the player, and how long they last.
constexpr struct { uint32_t effect; float seconds; } kUnseen[]={{4130,.1f},{4140,2}};
float unseenBy(uint32_t effect) {
    for(const auto& u:kUnseen)if(u.effect==effect)return u.seconds;
    return 0;
}
// An SpEffect that changes nothing and lasts three seconds (SpEffectParam.effectEndurance): scripts give it to a player who stands
// on the side of a door that opens, and the door's ObjActParam row asks for it.
constexpr uint32_t kAtOpenSide=4150;
constexpr float kAtOpenSideTime=3;
// SpEffectParam.targetPriority of those that scripts give the player: added to the player's score as a target.
constexpr struct { uint32_t effect; float priority; } kPreferred[]={{5500,10}};
float priorityOf(uint32_t effect) {
    for(const auto& p:kPreferred)if(p.effect==effect)return p.priority;
    return 0;
}
// The SpEffects whose presence the port knows. A question about another one keeps its event from starting.
// Sunlight Maggot (EquipParamProtector 110, residentSpEffectId3): SpEffect 6950, stateInfo 147 like Cast Light (620), endless.
constexpr uint32_t kSunlightMaggot=110000,kMaggotLight=6950;
bool playerCanHave(uint32_t effect) {
    if(effect==kMaggotLight)return true;
    for(const auto& r:gameplay::loadout_source::kRings)if(r.supported && r.effect==effect)return true;
    for(const auto& e:gameplay::effect_source::kEffects)if(e.effect==effect && e.duration!=0)return true;
    for(const auto& c:gameplay::coating_source::kItems)if(c.effect==effect)return true;
    return unseenBy(effect)>0 || effect==kAtOpenSide;
}
// A door's body leaves the way at this part of its opening clip (DoorSystem's own rule).
constexpr float kOpenAt=.35f;
constexpr float kActionSlack=.35f;                     // DoorSystem::Config
constexpr float kMessageSeconds=4.f;
constexpr float kBodilessEnd=.9f;
constexpr float kFallGravity=18.f,kFallSpeed=25.f;     // CharacterController settings
constexpr float kFallReach=60.f;
constexpr float kSunk=.5f;                             // metres: the places the scripts name lie up to 0.3 under the floor
constexpr dsf::EventActKind actKind(const dsf::EventObjAct& a) { return dsf::EventActKind(a.flags&dsf::kEventActKindMask); }
constexpr int kNobody=INT32_MIN;
constexpr int32_t kIdleAi=1;                             // NpcThinkParam row that does nothing (goal 11000)
constexpr uint32_t kSleep=gameplay::bomb_source::kTalismanSleep,kSleepIcon=gameplay::bomb_source::kTalismanDry;  // Lloyd's Talisman
constexpr uint32_t kTaeState=231;                      // TAE event the script asks for with 4[08]
constexpr float kOwedSeconds=10;                       // so long a clip waits for the one whom it was meant for
constexpr float kPersonRadius=.4f,kPersonHeight=1.8f;   // the room a helper needs where it appears
constexpr int32_t kThroughWallClip=7410;               // the player's way through a fog wall
constexpr float kWallDepth=.5f;                        // half a fog wall and some air
constexpr float kVictorySeconds=5.f;
constexpr int32_t kSignPrompt=50000000,kSummoning=140010; // Event_text
constexpr float kSignReach=1.2f,kSignWait=16.f;        // 0x4CABF0 and 0x416B80; the player's facing does not matter
constexpr int kLeverClips=7500;                        // player clips of chests (7521) and levers (80xx)
constexpr int32_t kAnyAct=-1;
constexpr float kGateSlide=.3f,kGateTurn=.94f;         // metres and cosine (20 deg): a lift's gate has left its place
constexpr float kBeltLevel=.8660f;                      // cosine (30 deg): a floor of a belt carries somebody (lifts.py STAND)
constexpr float kFarLoop=70;                            // metres: nothing of a looping object is drawn from here
constexpr float kNowhere=-100000.f;                    // CollisionWorld's own place for parts that are out of the way
constexpr uint8_t kShown=1,kTaken=2;                    // treasures_
constexpr int32_t kPillageCorpse=10010101,kPillageChest=10010107;  // native 0x4CF4E0
constexpr uint32_t kPosedLifts=CollisionWorld::kMaxVerticalParts; // more are never bound
constexpr float kFootReach=.3f;                        // the floor a grounded player stands on
Vec3 at(const float (&p)[3]) { return Vec3(p[0],p[1],p[2]); }
float yawOfModel(const Vec3& f) { return std::atan2(f.x,f.z); }     // models face +z
float yawOfPlayer(const Vec3& f) { return std::atan2(-f.x,-f.z); }  // the controller faces -z
template<class T> T* table(uint32_t count) { return count?new(std::nothrow) T[count]():nullptr; }
template<class T> bool missing(const T* rows,uint32_t count) { return count && !rows; }
// What the scripts ask about a character; null: the player.
bool isDead(const Actor* who,const gameplay::CharacterController& player) { return who?who->dead:player.health()<=0; }
float healthOf(const Actor* who,const gameplay::CharacterController& player) { return who?who->health:player.health(); }
float healthShare(const Actor* who,const gameplay::CharacterController& player) {
    const float most=who?who->max_health:player.maxHealth();
    return most>0?healthOf(who,player)/most:0;
}
// A helper waits for its sign without a model; the map has it all the same.
bool isPresent(const Actor* who) { return !who || who->helper || (who->visit_enabled && !who->dormant); }
bool actorEvent(const Actors& A,const Actor& who,uint32_t type,int32_t id,float dt) {
    const AnimHandle h=who.ch?A.world.animation(who.ch):AnimHandle();
    return A.anim.valid(h) && clipEventNow(A.models[who.model].data,A.anim.clip(h),A.anim.time(h),dt,type,id);
}
bool wears(const Actor* who,uint32_t effect) {
    return who && effect && (who->stance==effect || (who->talisman>0 && (effect==kSleep || effect==kSleepIcon)));
}
// Question::code: the conditions that events wait for on most frames.
enum Asks : uint8_t { kInRegion=1,kDead,kHealth,kHealthShare,kPresent,kAttacked,kWears,kDestroyed,kPerformed,kNearObject,kInPlace };
constexpr uint16_t kAskPlayer=0xffff;
int storedFlag(uint32_t id) {
    const auto* end=std::end(world_flag_source::kFlags);
    const auto* at=std::lower_bound(std::begin(world_flag_source::kFlags),end,id);
    return at!=end && *at==id?int(at-world_flag_source::kFlags):-1;
}
// Native 0x7C7220: group 1 sections 5 and 6 and group 0 section 5 are forgotten at a rest. 0x4F1170, a stage load: group 0
// section 4 too.
bool forgottenAtRest(uint32_t id,bool load) {
    const uint32_t group=id/10000000,section=id/1000%10;
    return id<100000000 && ((group==1 && (section==5 || section==6)) || (group==0 && (section==5 || (load && section==4))));
}
const char* verdictName(ev::Verdict v) {
    switch(v) {
    case ev::Verdict::Runs:return "runs";
    case ev::Verdict::Partial:return "partial";
    case ev::Verdict::NoInstruction:return "instruction";
    case ev::Verdict::NoEntity:return "entity";
    }
    return "?";
}
} // namespace
struct ScriptedMap::Trial {
    static constexpr int kMaxFlags=512,kMaxPeople=64;
    struct Row { int32_t id;bool on; };
    Row flags[kMaxFlags],people[kMaxPeople];
    int flag_count=0,people_count=0;
    static const Row* find(const Row* rows,int count,int32_t id) {
        for(int i=0;i<count;++i)if(rows[i].id==id)return &rows[i];
        return nullptr;
    }
    static void set(Row* rows,int* count,int most,int32_t id,bool on) {
        if(auto* r=const_cast<Row*>(find(rows,*count,id)))r->on=on;
        else if(*count<most)rows[(*count)++]={id,on};
    }
};

// --- Session ---------------------------------------------------------------------------------
bool ScriptedMap::load(uint32_t map,const char* map_dir) {
    release();
    map_=map;arriving_=s_.persistent && s_.persistent->progression.currentMap()!=map;
    char path[224];
    std::snprintf(path,sizeof(path),"%s/events.dsq",map_dir);
    const LoadError e=data_.load(path,map);
    if(e!=LoadError::None) {
        logf("event script: map=%lu %s",(unsigned long)map,e==LoadError::FileNotFound?"has none":loadErrorString(e));
        return false;
    }
    std::snprintf(path,sizeof(path),"%s/fog_gates.fgx",map_dir);
    if(visuals::loadFogGates(path,&gates_)!=LoadError::None)gates_.count=0;
    return true;
}
void ScriptedMap::unbind() {
    endHazards();
    machine_.shutdown();
    delete[] bindings_;delete[] objects_;delete[] lifts_;delete[] acts_;delete[] characters_;delete[] effects_;delete[] ladders_;delete[] treasures_;delete[] flags_;
    bindings_=nullptr;objects_=nullptr;lifts_=nullptr;acts_=nullptr;characters_=nullptr;effects_=ladders_=treasures_=flags_=nullptr;
    for(Sign& s:signs_)s=Sign();
    sign_wait_=0;binding_count_=0;character_count_=0;logged_count_=0;hint_[0]=0;save_=false;wall_=passing_=-1;forced_clip_=0;
}
void ScriptedMap::release() {
    unbind();
    gates_.count=gates_.profile_count=0;
    data_.unload();
}
int ScriptedMap::away(int32_t* entities,int capacity) {
    trial_=new(std::nothrow) Trial;
    ev::EventMachine machine;
    if(!trial_ || !machine.init(data_,*this)){logf("event script: no memory for a trial run");delete trial_;trial_=nullptr;return 0;}
    machine.start();
    outside_=arriving_;machine.update(0);machine.update(0);outside_=false;
    for(int i=0;i<3;++i)machine.update(0);
    // Hidden inside an object that the player may still break (EMEVD 11015130, the crystal lizard's barrel): it is here.
    const auto inside=[&](int32_t entity) {
        ev::Call c;
        for(uint32_t i=0;i<machine.count();++i) {
            // knows() leaves every event that asks about an object out of the trial, so such an event has not run at all.
            if(!machine.alive(i) && machine.verdict(i)!=ev::Verdict::NoEntity)continue;
            bool breaks=false;
            for(uint32_t line=0,end=data_.events[data_.starts[i].row].count;line<end;++line) {
                machine.fetch(i,line,&c);
                if(!breaks && c.kind()==kind(1003,2) && flag(uint32_t(c.i32(4)))==(c.u8(1)!=0))break;  // over: it is dead
                if(c.kind()==kind(5,0))breaks=true;
                else if(breaks && c.kind()==kind(2004,5) && c.i32(0)==entity && c.u8(4))return true;
            }
        }
        return false;
    };
    int n=0;
    for(int i=0;i<trial_->people_count;++i)if(!trial_->people[i].on && n<capacity && !inside(trial_->people[i].id))entities[n++]=trial_->people[i].id;
    if(trial_->flag_count==Trial::kMaxFlags || trial_->people_count==Trial::kMaxPeople)logf("event script: the trial run ran out of room");
    machine.shutdown();
    delete trial_;trial_=nullptr;
    return n;
}
// A character of the map that is not loaded: nothing happens to it.
bool ScriptedMap::elsewhere(int32_t entity) const {
    if(entity==kPlayer || find(entity).kind!=Kind::None)return false;
    return trial_?entity>0 && !data_.region(entity) && data_.object(entity)<0:s_.map->actors.people && s_.map->actors.personAway(entity);
}
// An object, a place or an ObjAct of another map, by its number (map, block, own number). The original keeps the
// neighbour loaded beside this map; here nobody can use or enter what is not there.
bool ScriptedMap::nextDoor(int32_t id) const {
    const uint32_t block=uint32_t(id>0?id:0)/10000%1000,map=block/10*100+block%10;
    return map!=map_ && gameplay::world_maps::name(map) && std::strcmp(gameplay::world_maps::sceneName(map),gameplay::world_maps::sceneName(map_));
}
bool ScriptedMap::bind() {
    if(bindings_)unbind();  // placed again on the same map
    auto& A=s_.map->actors;
    character_count_=A.actor_count;
    const uint32_t entities=uint32_t(A.actor_count+A.boss_count)+data_.objects.count+data_.regions.count+data_.vfx.count;
    bindings_=table<Binding>(entities);objects_=table<Object>(data_.objects.count);lifts_=table<Lift>(data_.lifts.count);
    acts_=table<Act>(data_.acts.count);
    characters_=table<Character>(uint32_t(A.actor_count));effects_=table<uint8_t>(data_.vfx.count);
    ladders_=table<uint8_t>(data_.ladders.count);treasures_=table<uint8_t>(data_.treasures.count);flags_=table<uint8_t>((data_.flags.count+7)/8);
    if(missing(bindings_,entities) || missing(objects_,data_.objects.count) || missing(lifts_,data_.lifts.count) || missing(acts_,data_.acts.count) ||
       missing(characters_,uint32_t(A.actor_count)) || missing(effects_,data_.vfx.count) || missing(ladders_,data_.ladders.count) || missing(treasures_,data_.treasures.count) ||
       missing(flags_,(data_.flags.count+7)/8)) {
        logf("event script: no memory for %lu entities",(unsigned long)entities);
        return false;
    }
    bindEntities();
    if(!bindBreakables())logf("event script: no memory for the map's breakable objects");
    // Its own objects first: a script line can open, hide or remove any of them.
    if(!machine_.init(data_,*this)) {
        logf("event script: no memory for %lu event starts",(unsigned long)data_.starts.count);
        return false;
    }
    begin();
    report();
    return true;
}
// Everything as the map's data places it; what earlier visits changed comes back from the saved flags.
void ScriptedMap::begin() {
    s_.map->actors.asked_flags.count=0;s_.map->actors.player_priority=0;
    for(uint32_t i=0;i<data_.objects.count;++i)
        if(objects_[i].ch && data_.objects[i].clip>=0)play(i,data_.objects[i].clip,true,false);
    for(uint32_t i=0;i<data_.vfx.count;++i)effects_[i]=1;
    while(s_.map->silent_sound_count)s_.map->switchSound(s_.map->silent_sounds[0],true);
    for(uint32_t i=0;i<data_.treasures.count;++i) {
        bool due=false;
        for(uint32_t lot:data_.treasures[i].lots)due|=lot && s_.persistent->progression.lotDue(lot);
        treasures_[i]=uint8_t((due?0:kTaken)|(data_.treasures[i].flags&dsf::kEventTreasureHidden?0:kShown));
    }
    for(uint32_t i=0;i<data_.acts.count;++i) {
        const auto& act=data_.acts[i];
        if(actKind(act)!=dsf::kEventActDoor || !act.map_flag || !flag(act.map_flag))continue;
        acts_[i].used=true;
        play(act.object,act.object_clip,false,true);
    }
    for(Spawner& s:spawners_)s.on=true;
    everyoneHere();
    resetSpawners();
    unlockRefused();
    machine_.start();
}
// The original's map holds everybody, and its script puts away on every visit those whose story has them elsewhere. The
// data mark whom it puts away in a new game (kEncounterHidden): here they stand, until the script says so again.
void ScriptedMap::everyoneHere() {
    auto& A=s_.map->actors;
    const auto lost=[&](int32_t entity) {                // an event that does not run here would put it away
        Call c;
        for(uint32_t i=0;i<machine_.count();++i) {
            if(machine_.verdict(i)==ev::Verdict::Runs || machine_.verdict(i)==ev::Verdict::Partial)continue;
            for(uint32_t n=0;n<data_.events[data_.starts[i].row].count;++n) {
                machine_.fetch(i,n,&c);
                if(c.kind()==kind(2004,5) && c.i32(0)==entity && !c.u8(4))return true;
            }
        }
        return false;
    };
    for(int i=0;i<character_count_;++i) {
        Actor& a=A.actors[i];
        const uint32_t flags=gameplay::map_encounter::flags(a.progression_key);
        if(flags&dsf::kEncounterHidden && !(flags&dsf::kEncounterHelper) && a.entity_id>0 && !lost(a.entity_id))setPresent(a,characters_[i],true);
    }
}
void ScriptedMap::bindEntities() {
    auto& A=s_.map->actors;auto& world=s_.map->world;
    const auto bindOne=[&](int32_t entity,uint32_t index,Kind k) {
        if(entity>0 && entity!=kPlayer)bindings_[binding_count_++]={entity,uint16_t(index),k};
    };
    for(int i=0;i<A.actor_count;++i) {
        bindOne(A.actors[i].entity_id,uint32_t(i),Kind::Character);
        characters_[i].ai=int16_t(enemyAiForActor(&A,i));
        characters_[i].floating=characters_[i].hung=A.actors[i].held;
    }
    for(int i=0;i<A.boss_count;++i)bindOne(A.bosses[i].npc->entity,uint32_t(i),Kind::Boss);
    const CollisionData* coll=world.data();
    for(uint32_t i=0;i<data_.objects.count;++i) {
        const auto& row=data_.objects[i];Object& o=objects_[i];
        bindOne(row.entity,i,Kind::Object);
        o.fixed=row.flags&dsf::kEventObjectChest;
        for(const auto& act:data_.acts)o.fixed|=act.object==i && act.player_clip>=kLeverClips;
        for(uint32_t k=0;k<A.world.capacity() && !o.ch;++k)
            if(const CharHandle h=A.world.handleAt(k);h && !std::strcmp(A.world.name(h),row.part))o.ch=h;
        for(uint32_t k=0;coll && k<coll->part_count && o.part<0;++k)
            if(!std::strncmp(coll->parts[k].name,row.part,sizeof(row.part)))o.part=int(k);
        if(o.part>=0 && !world.preparePartDisable(uint32_t(o.part))) {
            logf("event script: object %.16s cannot free its place",row.part);o.part=-1;
        }
        if(!o.ch)continue;
        A.world.setRotation(o.ch,row.rotation);
    }
    bindLifts();
    for(uint32_t i=0;i<data_.regions.count;++i)bindOne(data_.regions[i].entity,i,Kind::Region);
    for(uint32_t i=0;i<data_.vfx.count;++i)bindOne(data_.vfx[i].entity,i,Kind::Effect);
    std::sort(bindings_,bindings_+binding_count_,[](const Binding& a,const Binding& b){return a.entity<b.entity;});
}
// The objects of the script that ObjectParam lets the player break stand behind the map's ordinary breakable props in one
// table, and use their sweeps. Their bits are this visit's: nothing about them is saved.
bool ScriptedMap::bindBreakables() {
    auto& b=s_.map->breakables;
    const uint32_t count=data_.breakables.count,first=b.on?b.table.record_count:0;
    // Some of them have a row among the props already.
    for(uint32_t i=0;i<data_.objects.count;++i)for(uint32_t k=0;k<first && data_.objects[i].entity>0;++k)
        if(b.table.records[k].entity_id==data_.objects[i].entity)objects_[i].breakable=int(k);
    if(!count || b.merged || (!b.on && b.table.buffer))return true;
    const uint32_t total=first+count,bits=(total+7)/8;
    const size_t records=total*sizeof(dsf::BreakableRecord);
    auto* block=static_cast<dsf::BreakableRecord*>(std::calloc(records+bits,1));
    auto* hide=static_cast<uint8_t*>(std::calloc(bits,1));
    uint8_t* broken=block?reinterpret_cast<uint8_t*>(block)+records:nullptr;
    if(b.on) {  // the save's bitset has the room: it is sized for every prop of the original map
        uint32_t saved=0;
        broken=s_.persistent->progression.brokenBits(map_,b.table.table_hash,&saved);
        if(broken!=b.bits || saved<bits)broken=nullptr;
    }
    if(!block || !hide || !broken){std::free(block);std::free(hide);return false;}
    if(first)std::memcpy(block,b.table.records,first*sizeof(*block));
    for(uint32_t i=0;i<count;++i) {
        const auto& row=data_.breakables[i];const auto& o=data_.objects[row.object];
        auto& r=block[first+i];
        r.entity_id=o.entity;r.model=uint16_t(std::strtoul(o.part+1,nullptr,10));
        r.debris_model=dsf::kNoDebrisModel;r.sound_event=r.model*100000u;
        r.coll_part=objects_[row.object].part<0?dsf::kNoCollPart:uint32_t(objects_[row.object].part);
        r.hp=row.hp;r.defense=row.defense;r.flags=row.flags;
        std::memcpy(r.position,o.position,sizeof(r.position));std::memcpy(r.rotation,o.rotation,sizeof(r.rotation));
        std::memcpy(r.box_center,row.box_center,sizeof(r.box_center));std::memcpy(r.box_half,row.box_half,sizeof(r.box_half));
        broken[(first+i)>>3]=uint8_t(broken[(first+i)>>3]&~(1u<<((first+i)&7)));
        objects_[row.object].breakable=int(first+i);
    }
    std::free(b.hide);b.hide=hide;b.hide_count=0;
    b.merged=block;b.scripted_first=first;b.bits=broken;
    b.table.map=uint16_t(map_);b.table.records=block;b.table.record_count=total;
    if(!b.system.init(&b.table,b.bits)) {
        s_.map->releaseBreakables();
        for(uint32_t i=0;i<data_.objects.count;++i)objects_[i].breakable=-1;
        return false;
    }
    b.on=true;
    s_.map->actors.breakables=&b.system;
    return true;
}
// What a start that does not run would have opened. A ladder counts as registered. A boss this port does not have yet
// never dies, and only its death takes its fog wall away: a wall that no running event would remove is not there.
void ScriptedMap::unlockRefused() {
    const auto runs=[&](uint32_t i){return machine_.verdict(i)==ev::Verdict::Runs || machine_.verdict(i)==ev::Verdict::Partial;};
    const auto open=[&](uint32_t start,int o) {
        const auto& e=data_.events[data_.starts[start].row];
        if(!objects_[o].present)return;
        objects_[o].present=false;refresh(uint32_t(o));
        const Vec3 wall=at(data_.objects[uint32_t(o)].position);
        for(uint32_t v=0;v<data_.vfx.count;++v)if(length(at(data_.vfx[v].position)-wall)<3.f)effects_[v]=0;
        logf("event script: event=%lu: nothing here would remove the wall %.16s, it is open",(unsigned long)e.id,data_.objects[uint32_t(o)].part);
    };
    const auto removed=[&](int32_t wall) {
        for(uint32_t i=0;i<machine_.count();++i) {
            if(!runs(i))continue;
            bool reward=false,off=false;Call c;
            for(uint32_t n=0;n<data_.events[data_.starts[i].row].count;++n) {
                machine_.fetch(i,n,&c);
                reward|=c.kind()==kind(2003,12);off|=c.kind()==kind(2005,3) && c.i32(0)==wall && !c.u8(4);
            }
            if(reward && off)return true;
        }
        return false;
    };
    const auto crosses=[&](uint32_t start) {
        Call c;
        for(uint32_t n=0;n<data_.events[data_.starts[start].row].count;++n) {
            machine_.fetch(start,n,&c);
            if(c.kind()==kind(2003,18) && c.i32(0)==kPlayer && c.i32(4)==kThroughWallClip)return true;
        }
        return false;
    };
    for(uint32_t i=0;i<machine_.count();++i) {
        const auto& e=data_.events[data_.starts[i].row];
        for(uint32_t n=0;n<e.count;++n) {
            Call c;machine_.fetch(i,n,&c);
            for(uint32_t k=0;!runs(i) && c.kind()==kind(2009,0) && k<data_.ladders.count;++k)if(data_.ladders[k].entity==c.i32(8))ladders_[k]=1;
            if(c.kind()!=kind(3,19))continue;
            // A running event that opens a door (its object moves) is no boss's wall.
            if(const int o=data_.object(c.i32(36));o>=0 && (!runs(i) || (crosses(i) && !removed(c.i32(36)))))open(i,o);
        }
    }
}
void ScriptedMap::report() const {
    uint32_t refused=0,partial=0;
    for(uint32_t i=0;i<machine_.count();++i) {
        const ev::Verdict v=machine_.verdict(i);
        if(v==ev::Verdict::Runs)continue;
        ++(v==ev::Verdict::Partial?partial:refused);
        Call c;machine_.fetch(i,machine_.blocker(i),&c);
        logf("event script: event=%lu slot=%ld %s line=%u kind=%u[%02u]",(unsigned long)c.event,(long)c.slot,verdictName(v),
             unsigned(machine_.blocker(i)),unsigned(c.category),unsigned(c.index));
    }
    logf("event script: map=%lu events=%lu starts=%lu refused=%lu partial=%lu objects=%lu regions=%lu file=%lu state=%lu bytes",
         (unsigned long)map_,(unsigned long)data_.events.count,(unsigned long)machine_.count(),(unsigned long)refused,
         (unsigned long)partial,(unsigned long)data_.objects.count,(unsigned long)data_.regions.count,(unsigned long)data_.bytes(),
         (unsigned long)machine_.bytes());
}
void ScriptedMap::settle() {
    busy_=true;pressed_=used_=false;
    // The original loads a map while the player still walks towards it; a few characters leave or come only then.
    if(arriving_){outside_=true;machine_.update(0);machine_.update(0);outside_=arriving_=false;}
    // Event 0 starts the others, which read each other's flags.
    for(int i=0;i<3;++i)machine_.update(0);
    updateCharacters(0);
}
bool ScriptedMap::update(float dt,bool pressed,bool busy) {
    busy_=busy;pressed_=pressed;used_=false;hint_[0]=0;wall_=-1;
    if(travel_hold_)--travel_hold_;
    auto& asked=s_.map->actors.asked_flags;
    for(uint8_t i=0;i<asked.count;++i)setFlag(asked.rows[i].id,asked.rows[i].on);
    asked.count=0;
    updateObjects(dt);
    updatePassage();
    endForcedClip();
    updateCharacters(dt);
    updateTreasures();
    open_side_=std::fmax(0.f,open_side_-dt);
    updateSigns(dt);
    updateSpawners(dt);
    rewardWildBosses();
    updateActs();
    if(nest_.open && (s_.player->health()<=0 || !s_.ui->model().service.active)){nest_.open=false;showNest();}
    nest_.left=nest_.chosen;nest_.chosen=0;
    frame_=dt;
    machine_.update(dt);
    nest_.left=0;
    s_.map->actors.traps.struck=0;
    updateHazards(dt);
    for(uint32_t i=0;performed_ && i<data_.acts.count;++i) {
        // An act whose event does not run here would stay on offer for ever: one use is all it gets.
        if(acts_[i].performed && !acts_[i].heard)acts_[i].used=true;
        acts_[i].performed=acts_[i].heard=false;
    }
    performed_=false;
    s_.map->script_hint=hint_[0]?hint_:nullptr;
    return used_;
}
void ScriptedMap::pauseHint() {
    hint_[0]=0;
    if(s_.map)s_.map->script_hint=nullptr;
}
void ScriptedMap::reload() {
    forgetVisit(true);
    for(uint32_t i=0;i<data_.objects.count;++i) {
        Object& o=objects_[i];
        if(o.destroyed)restore(i);
        Object fresh;
        fresh.ch=o.ch;fresh.part=o.part;fresh.breakable=o.breakable;fresh.fixed=o.fixed;fresh.lift=o.lift;
        o=fresh;
        if(o.ch)s_.map->actors.anim.stop(s_.map->actors.world.animation(o.ch));
        for(uint32_t k=0;k<data_.lifts.count;++k)if(data_.lifts[k].object==i){lifts_[k].height=0;lifts_[k].closed=true;}
        refresh(i);
    }
    for(uint32_t i=0;i<data_.acts.count;++i)acts_[i]=Act();
    for(uint32_t i=0;i<data_.ladders.count;++i)ladders_[i]=0;
    for(int i=0;i<character_count_;++i)if(characters_[i].turned) {
        Actor& a=s_.map->actors.actors[i];
        characters_[i].turned=false;
        a.friendly=a.interaction_only=gameplay::map_encounter::flags(a.progression_key)&dsf::kEncounterFriendly;
        if(a.friendly)a.engaged=true;
    }
    machine_.reset();
    begin();
    settle();
}
void ScriptedMap::rest() {
    forgetVisit(false);
    resetSpawners();
    machine_.rest();
    machine_.update(0);
    // Back at its placement in the air with gravity on: it falls again.
    for(int i=0;i<character_count_;++i)
        if(characters_[i].hung && characters_[i].touched && !characters_[i].floating && !s_.map->actors.actors[i].dead) {
            drop(s_.map->actors.actors[i],characters_[i]);apply(s_.map->actors.actors[i],characters_[i]);
        }
    updateCharacters(0);
}
// The temporary flags and the script's hold on the characters.
void ScriptedMap::forgetVisit(bool load) {
    busy_=true;pressed_=used_=false;pauseHint();
    if(load)endHazards();
    wall_=-1;s_.map->script_music=0;s_.map->actors.asked_flags.count=0;s_.map->actors.player_priority=0;
    if(passing_>=0){objects_[passing_].passing=false;refresh(uint32_t(passing_));passing_=-1;}
    for(uint32_t i=0;i<data_.flags.count;++i)
        if(forgottenAtRest(data_.flags[i],load))flags_[i>>3]=uint8_t(flags_[i>>3]&~(1u<<(i&7)));
    forgetSigns(load);
    if(nest_.open){nest_.open=false;showNest();}
    nest_.chosen=0;
    if(load)for(Present& gift:presents_)gift={};
    ++map_flag_revision_;
    auto& A=s_.map->actors;
    for(int i=0;i<character_count_;++i) {
        Character& c=characters_[i];Actor& a=A.actors[i];
        if(!c.touched)continue;
        if(load)a.immortal=false;
        if(load && a.untouchable){a.untouchable=false;A.combat.setEnabled(a.combat,a.touchable());}
        c.forced=c.looping=c.falling=false;c.speed=0;
        a.standby=Actor::kSourceStandby;a.kneels=false;
        if(a.parts && a.ch)A.world.setDisplayMask(a.ch,A.models[a.model].data.instances[a.instance].reserved);
        a.parts=0;
        if(c.ai>=0)A.enemy_ai[c.ai].nest_set=false,A.enemy_ai[c.ai].event_request={};
        apply(a,c);
        if(a.aliveForGameplay())playIdle(&A,a,0);
    }
}
bool ScriptedMap::ladderOpen(const Vec3& foot) const {
    for(uint32_t i=0;i<data_.ladders.count;++i) {
        const Vec3 d=at(data_.ladders[i].foot)-foot;
        if(d.x*d.x+d.z*d.z<=1.f && std::fabs(d.y)<=1.f)return ladders_[i];
    }
    return false;
}
bool ScriptedMap::effectShown(uint32_t entity) const {
    const Binding b=find(int32_t(entity));
    return b.kind!=Kind::Effect || effects_[b.index]!=0;
}
bool ScriptedMap::effectShown(const visuals::PlacedEffect& p,uint32_t kind,Vec3* at) const {
    if(!p.dummy)return effectShown(p.entity);
    const int o=data_.object(int32_t(p.entity));
    if(o<0 || objects_[o].glow!=kind)return false;
    if(const auto* d=data_.dummy(data_.objects[o],p.dummy)){Vec3 way;posedPoint(uint32_t(o),*d,at,&way);}
    return true;
}
void ScriptedMap::fogGates(visuals::FogGateFrame* out) const {
    for(unsigned i=0;i<gates_.count && out->count<visuals::kMaxFogGates;++i)
        out->instances[out->count++]={gates_.gates[i].entity,effectShown(gates_.gates[i].entity)};
}
bool ScriptedMap::treasureLeft(uint32_t i) const {
    const auto& t=data_.treasures[i];
    return treasures_[i]==kShown && (t.object<0 || (objects_[t.object].present && !objects_[t.object].destroyed));
}
void ScriptedMap::treasures(const Vec3& eye,visuals::TreasureFrame* out) const {
    constexpr unsigned most=visuals::treasure_source::kMaxStatic;
    float far[most];unsigned count=0;
    for(uint32_t i=0;i<data_.treasures.count;++i) {
        if(!treasureLeft(i))continue;
        const Vec3 p=at(data_.treasures[i].shine),gap=p-eye;
        const float d=dot(gap,gap);
        unsigned to=count;
        while(to && far[to-1]>d)--to;
        if(to==most)continue;
        if(count<most)++count;
        for(unsigned k=count-1;k>to;--k)far[k]=far[k-1],out->points[k]=out->points[k-1];
        far[to]=d;out->points[to]={p,0,data_.treasures[i].lots[0],false};
    }
    for(const Present& gift:presents_)if(gift.lot && count<most)out->points[count++]={gift.at,0,gift.lot,false};
    out->count=count;
    out->sign_count=0;
    for(const Sign& s:signs_)if(signOnOffer(s))out->signs[out->sign_count++]={s.at,s.yaw,std::fmax(.25f,1.f-sign_wait_/kSignWait)};
}
void ScriptedMap::logOnce(uint32_t id,const char* what) const {
    for(unsigned i=0;i<logged_count_;++i)if(logged_[i]==id)return;
    if(logged_count_==sizeof(logged_)/sizeof(logged_[0]))return;
    logged_[logged_count_++]=id;
    logf("event script: %s %lu",what,(unsigned long)id);
}

// --- Entities and flags ----------------------------------------------------------------------
ScriptedMap::Binding ScriptedMap::find(int32_t entity) const {
    const Binding *first=bindings_,*end=bindings_+binding_count_;
    const Binding* b=std::lower_bound(first,end,entity,[](const Binding& x,int32_t e){return x.entity<e;});
    return b!=end && b->entity==entity?*b:Binding{entity,0,Kind::None};
}
Vec3 ScriptedMap::feet(const Actor& a) const {
    CharTransform t;
    return s_.map->actors.world.getTransform(a.ch,&t)?t.position:a.rest();
}
bool ScriptedMap::position(int32_t entity,Vec3* out) const {
    if(entity==kPlayer){*out=s_.player->position();return true;}
    const Binding b=find(entity);
    switch(b.kind) {
    case Kind::Character:*out=feet(s_.map->actors.actors[b.index]);return true;
    case Kind::Object:*out=at(data_.objects[b.index].position)+objects_[b.index].shift;return true;
    case Kind::Region:*out=at(data_.regions[b.index].position);return true;
    case Kind::Effect:*out=at(data_.vfx[b.index].position);return true;
    case Kind::Boss: {
        const SourceBoss& boss=s_.map->actors.bosses[b.index];
        *out=boss.actor.active()?boss.actor.feet():boss.home;
        return true;
    }
    case Kind::None:break;
    }
    return false;
}
ev::Stance ScriptedMap::stance() const {
    const float yaw=s_.player->yaw();
    return {s_.player->position(),Vec3(-std::sin(yaw),0,-std::cos(yaw))};
}
const ScriptedMap::Object* ScriptedMap::object(int32_t entity) const {
    const int i=data_.object(entity);
    return i<0 || !objects_?nullptr:&objects_[i];
}
bool ScriptedMap::flag(uint32_t id) const {
    const uint32_t* end=data_.flags.end();
    const uint32_t* f=std::lower_bound(data_.flags.begin(),end,id);
    if(trial_) {
        const auto* r=Trial::find(trial_->flags,trial_->flag_count,int32_t(id));
        return r?r->on:(f==end || *f!=id) && s_.persistent->progression.flag(id);
    }
    if(f!=end && *f==id){const uint32_t i=uint32_t(f-data_.flags.begin());return (flags_[i>>3]>>(i&7))&1;}
    return s_.persistent->progression.flag(id);
}
// The save's number goes back only together with the save's flags (a transaction that failed).
uint32_t ScriptedMap::flagRevision() const { return trial_?0:s_.persistent->progression.revision()+map_flag_revision_+1; }
void ScriptedMap::setFlag(uint32_t id,bool on) {
    if(trial_){if(flag(id)!=on)Trial::set(trial_->flags,&trial_->flag_count,Trial::kMaxFlags,int32_t(id),on);return;}
    const uint32_t* end=data_.flags.end();
    const uint32_t* f=std::lower_bound(data_.flags.begin(),end,id);
    if(f!=end && *f==id) {
        const uint32_t i=uint32_t(f-data_.flags.begin()),bit=1u<<(i&7);
        const uint8_t next=uint8_t(on?flags_[i>>3]|bit:flags_[i>>3]&~bit);
        if(next!=flags_[i>>3]){flags_[i>>3]=next;++map_flag_revision_;}
        return;
    }
    // Nothing reads any other flag of the original's scripts: the save has no room for them.
    if(storedFlag(id)<0 && id>=10000)return;
    auto& p=s_.persistent->progression;
    if(p.flag(id)==on)return;
    if(!p.setFlag(id,on))logOnce(id,"no room for flag");
    save_=true;
}
// A number a script keeps in consecutive flags, the lowest bit first (the order in the original is not known; nothing
// reads those flags one by one).
uint32_t ScriptedMap::number(uint32_t first,unsigned bits) const {
    uint32_t n=0;
    for(unsigned i=0;i<bits && i<32;++i)if(flag(first+i))n|=1u<<i;
    return n;
}
// Native 0x487730: the last flag itself is left out.
int32_t ScriptedMap::flagsOn(int32_t first,int32_t last) const {
    int32_t n=0;
    for(int32_t f=first;f>0 && f<last && f-first<256;++f)n+=flag(uint32_t(f));
    return n;
}
void ScriptedMap::setNumber(uint32_t first,unsigned bits,uint32_t n) {
    if(bits<32 && n>>bits)n=(1u<<bits)-1;
    for(unsigned i=0;i<bits && i<32;++i)setFlag(first+i,n>>i&1u);
}
uint32_t ScriptedMap::random() {
    seed_=seed_*1664525u+1013904223u;
    return seed_>>8;
}

// --- Conditions ------------------------------------------------------------------------------
bool ScriptedMap::knows(const Call& c) const {
    const auto isCharacter=[&](int32_t e){return e==kPlayer || find(e).kind==Kind::Character || find(e).kind==Kind::Boss || elsewhere(e);};
    Vec3 p;
    // Nobody is anywhere yet, and nothing can be used.
    if(trial_ && (c.category==5 || (c.category==3 && (c.index==2 || c.index==3 || c.index==5 || c.index==7 || c.index==14 || c.index>=18))))return false;
    switch(c.kind()) {
    case kind(3,2):return isCharacter(c.i32(4)) && (data_.region(c.i32(8)) || nextDoor(c.i32(8)));
    case kind(3,3):return (position(c.i32(4),&p) || elsewhere(c.i32(4))) && position(c.i32(8),&p);
    case kind(3,7):return data_.region(c.i32(4)) || nextDoor(c.i32(4));
    case kind(3,14):return data_.region(c.i32(4))!=nullptr;
    case kind(2003,34):return gameplay::item_catalog::lot(uint32_t(c.i32(0))) && data_.region(c.i32(4));
    case kind(3,5):case kind(3,18):
        if(c.i32(4)==1)return data_.region(c.i32(8))!=nullptr;
        return c.i32(4)==0?data_.object(c.i32(8))>=0 || nextDoor(c.i32(8)):isCharacter(c.i32(8));
    case kind(3,19):return c.i32(4)==1 && data_.region(c.i32(8)) && data_.object(c.i32(36))>=0;
    case kind(4,6):return find(c.i32(4)).kind==Kind::Boss;
    case kind(4,8):return find(c.i32(4)).kind==Kind::Boss || find(c.i32(4)).kind==Kind::Character;
    case kind(5,1):return data_.object(c.i32(4))>=0 && c.i32(8)==-1;  // of the player's side, or of anyone
    case kind(2005,9): {
        const int o=data_.object(c.i32(4));
        const auto* what=gameplay::map_encounter::behavior(uint32_t(c.i32(12)));
        return o>=0 && what && what->attack && data_.dummy(data_.objects[uint32_t(o)],c.i32(8));
    }
    case kind(2003,5): {
        const auto* what=gameplay::map_encounter::behavior(uint32_t(c.i32(12)));
        const int o=data_.object(c.i32(4));
        return what && what->bullet && (o>=0?data_.dummy(data_.objects[uint32_t(o)],c.i32(8))!=nullptr:isCharacter(c.i32(4)));
    }
    case kind(2003,3):return spawnerOf(c.i32(0))>=0;
    case kind(4,4):return isCharacter(c.i32(4)) && c.i32(4)!=kPlayer && c.i32(8)==kPlayer;
    case kind(11,2):return floorPart(c.i32(4),0)>=0;
    case kind(2004,18):return find(c.i32(0)).kind==Kind::Boss && data_.region(c.i32(4));  // the script gives it to a boss only
    case kind(2004,32):return isCharacter(c.i32(0)) && c.i32(0)!=kPlayer;
    case kind(2004,33):return find(c.i32(0)).kind==Kind::Boss && find(c.i32(4)).kind==Kind::Boss;
    case kind(2005,5):return actOf(c.i32(0),c.i32(4),0)>=0;
    case kind(2005,11):return data_.object(c.i32(0))>=0 && isCharacter(c.i32(4));
    // An ordinary enemy is one capsule here: a part that only stops blows (a boulder it carries) is left out.
    case kind(2004,22):return find(c.i32(0)).kind==Kind::Boss || (find(c.i32(0)).kind==Kind::Character && c.u8(20) && c.f32(16)==0);
    case kind(2004,23):case kind(2004,25):return find(c.i32(0)).kind==Kind::Character && (c.index==23?c.i32(8)==0:c.f32(8)==0);
    case kind(4,1):return isCharacter(c.i32(4)) && c.i32(4)!=kPlayer && (c.i32(8)==kPlayer || c.i32(8)==-1);
    case kind(4,3):return c.i32(4)==kPlayer;
    case kind(4,5):case kind(2004,8):case kind(2004,21): {
        // The effects that switch an enemy's animation set; of the others only the removal, and Lloyd's Talisman's sleep.
        const bool action=c.category==2004;
        const Binding b=find(c.i32(action?0:4));
        const uint32_t effect=uint32_t(c.i32(action?4:8));
        if(!action && c.i32(4)==kPlayer)return playerCanHave(effect);
        if(action && c.i32(0)==kPlayer)return priorityOf(effect)>0 || (c.kind()==kind(2004,8) && (unseenBy(effect)>0 || effect==kAtOpenSide));
        if(b.kind==Kind::Boss) {
            const SourceBoss& large=s_.map->actors.bosses[b.index];
            return large.set(effect) || gameplay::map_encounter::mutedGroup(large.npc->key,effect)>=0;
        }
        if(b.kind!=Kind::Character)return false;
        return c.kind()==kind(2004,21) || s_.map->actors.actors[b.index].set(effect) ||
               (!action && (effect==kSleep || effect==kSleepIcon));
    }
    case kind(4,9):return isCharacter(c.i32(4)) && c.i32(4)!=kPlayer && (c.u8(8)==0 || c.u8(8)==3);
    case kind(4,0):case kind(4,2):case kind(4,7):case kind(4,14):return isCharacter(c.i32(4));
    case kind(5,0):return data_.object(c.i32(4))>=0;
    case kind(2002,4): {                                 // not to a map the data lacks: the event that goes there never starts
        const auto* travel=data_.travel(c.i32(8));
        return travel && !(s_.persistent && s_.persistent->absent(travel->map));
    }
    case kind(2003,4):case kind(2003,36):return gameplay::item_catalog::lot(uint32_t(c.i32(0)))!=nullptr;
    case kind(2004,37):return find(c.i32(0)).kind==Kind::Character;
    case kind(2003,23):return gameplay::world_maps::checkpointMap(uint32_t(c.i32(0)))!=0;
    case kind(2003,25): {                                // the other kinds are the invasions, which the port does not have
        const Binding b=find(c.i32(4));
        return c.i32(0)==0 && b.kind==Kind::Character && s_.map->actors.actors[b.index].helper && data_.region(c.i32(8));
    }
    case kind(2009,4):return find(c.i32(0)).kind==Kind::Boss;
    case kind(2004,19):return find(c.i32(0)).kind==Kind::Character && c.i32(4)==kIdleAi;
    case kind(5,2):
        for(const auto& act:data_.acts)if(act.id && act.id==c.i32(4))return true;
        return nextDoor(c.i32(4));
    default:return true;
    }
}
bool ScriptedMap::test(const Call& c) {
    auto& A=s_.map->actors;const auto& p=s_.persistent->progression;
    const auto actor=[&](int32_t e)->const Actor* {
        const Binding b=find(e);
        return b.kind==Kind::Character?&A.actors[b.index]:nullptr;
    };
    if(c.category==4 && c.index!=12 && c.index!=13 && c.i32(4)!=kPlayer && elsewhere(c.i32(4)))switch(c.index) {
    case 0:return !c.u8(8);                                   // alive
    case 2:return ev::compare(c.s8(8),1.f,c.f32(12));         // unhurt
    case 14:return ev::compare(c.s8(8),1e6f,float(c.i32(12)));
    default:return false;
    }
    if(c.category==4)if(const SourceBoss* b=boss(c.i32(4)))return testBoss(*b,c);
    Vec3 a,b;
    switch(c.kind()) {
    case kind(3,2):case kind(3,7): {
        const bool all=c.kind()==kind(3,7);
        const auto* r=data_.region(c.i32(all?4:8));
        if(!r)return !c.u8(1);                               // next door
        return position(all?kPlayer:c.i32(4),&a) && ev::inside(*r,a)==(c.u8(1)!=0);
    }
    case kind(3,3):return position(c.i32(4),&a) && position(c.i32(8),&b) && (length(a-b)<=c.f32(12))==(c.u8(1)!=0);
    case kind(3,4):return (p.quantity(gameplay::ItemKind(c.u8(1)),uint32_t(c.i32(4)))>0)==(c.u8(8)!=0);
    case kind(3,5):case kind(3,18):case kind(3,19):return button(c);
    case kind(3,14): {
        if(nest_.left)return true;
        const auto* nest=data_.region(c.i32(4));
        if(s_.ui && !nest_.open && !presentAtHand() && ev::inside(*nest,s_.player->position()) && offer("Leave an item")) {
            nest_.open=true;nest_.cursor={};showNest();
        }
        return false;
    }
    case kind(3,15):return nest_.left && nest_.left==gameplay::inventoryKey(gameplay::ItemKind(c.i32(4)),uint32_t(c.i32(8)));
    case kind(3,8): {
        char here[16];std::snprintf(here,sizeof(here),"m%02u_%02u",unsigned(c.u8(2)),unsigned(c.u8(3)));
        return (!outside_ && !std::strncmp(gameplay::world_maps::sceneName(map_),here,6))==(c.u8(1)!=0);
    }
    case kind(1003,7): {
        char there[16];std::snprintf(there,sizeof(there),"m%02u_%02u",unsigned(c.u8(2)),unsigned(c.u8(3)));
        return (!std::strncmp(gameplay::world_maps::sceneName(map_),there,6))==(c.u8(1)!=0);
    }
    case kind(3,11):return ev::compare(c.s8(2),0,float(c.s8(3)));
    case kind(3,21):return c.u8(1)!=0;                   // the added chapters are owned: Remastered holds them
    case kind(3,24):return ev::compare(c.s8(1),float(helpersPresent(&A)),float(c.u8(2)));
    case kind(3,12):return ev::compare(c.s8(9),float(number(uint32_t(c.i32(4)),c.u8(8))),float(c.i32(12)));
    case kind(4,11):return c.u8(1)==kWarrior;
    case kind(4,12):return p.covenant()==c.u8(1);
    case kind(4,0):return isDead(actor(c.i32(4)),*s_.player)==(c.u8(8)!=0);
    case kind(4,1): {
        const Actor* who=actor(c.i32(4));
        return who && who->attacked_by_player;
    }
    case kind(4,2):return ev::compare(c.s8(8),healthShare(actor(c.i32(4)),*s_.player),c.f32(12));
    case kind(4,14):return ev::compare(c.s8(8),healthOf(actor(c.i32(4)),*s_.player),float(c.i32(12)));
    case kind(4,3):return c.s8(8)==0?p.human():c.s8(8)==8 && !p.human();
    case kind(4,5):
        return (c.i32(4)==kPlayer?playerHas(uint32_t(c.i32(8))):wears(actor(c.i32(4)),uint32_t(c.i32(8))))==(c.u8(12)!=0);
    case kind(4,7):return isPresent(actor(c.i32(4)))==(c.u8(8)!=0);
    case kind(4,8): {
        const Actor* who=actor(c.i32(4));
        return who && isPresent(who) &&
               (actorEvent(A,*who,kTaeState,c.i32(8),frame_) || (who->kneels && c.i32(8)==ev::kKneelMessage))==(c.u8(12)!=0);
    }
    case kind(4,9): {
        const Binding who=find(c.i32(4));
        return who.kind==Kind::Character && characters_[who.index].ai>=0 && fights(who.index)==(c.u8(8)==3);
    }
    case kind(4,4): {                                    // its AI is on and has seen the player
        const Binding who=find(c.i32(4));
        return who.kind==Kind::Character && fights(who.index)==(c.u8(12)!=0);
    }
    case kind(4,10):return (gameplay::weaponBase(p.weapon())==gameplay::kSkullLantern || gameplay::weaponBase(p.shield())==gameplay::kSkullLantern)==(c.u8(1)!=0);
    case kind(4,13):return ev::compare(c.u8(1),float(p.stats().level),float(c.i32(4)));
    case kind(11,2): {
        gameplay::SurfaceHit hit;
        if(!s_.player->grounded() || !s_.collision->ground(s_.player->position()+Vec3(0,.3f,0),1.f,&hit))return false;
        for(int k=0,part=0;(part=floorPart(c.i32(4),k))>=0;++k)if(part==hit.part)return true;
        return false;
    }
    case kind(5,0): {
        const int o=data_.object(c.i32(4));
        return o>=0 && objects_[o].destroyed==(c.u8(1)!=0);
    }
    case kind(5,1):return struck(c.i32(4));
    case kind(5,2):
        for(uint32_t i=0;i<data_.acts.count;++i)
            if(acts_[i].performed && data_.acts[i].id==c.i32(4))return acts_[i].heard=true;
        return false;
    default:return false;
    }
}
// Its AI is on and busy with an enemy.
bool ScriptedMap::fights(uint32_t character) const {
    const auto& A=s_.map->actors;
    if(characters_[character].ai<0)return false;
    const HollowAiState state=A.enemy_ai[characters_[character].ai].controller.state();
    return !A.actors[character].event_controlled && state!=HollowAiState::Idle && state!=HollowAiState::Dead;
}
// The n-th part of the map's collision with this entity id, or -1.
int ScriptedMap::floorPart(int32_t entity,int n) const {
    const CollisionData* coll=s_.map->world.data();
    for(const auto& row:data_.switches)for(uint32_t k=0;row.entity==entity && coll && k<coll->part_count;++k)
        if(!std::strncmp(coll->parts[k].name,row.part,sizeof(row.part)) && n--==0)return int(k);
    return -1;
}
// The n-th ObjAct of an object with this ObjActParam row, or -1.
int ScriptedMap::actOf(int32_t entity,int32_t param,int n) const {
    const int o=data_.object(entity);
    for(uint32_t i=0;o>=0 && i<data_.acts.count;++i)
        if(data_.acts[i].object==uint32_t(o) && (param<0 || data_.acts[i].param==param) && n--==0)return int(i);
    return -1;
}
// Rows and characters stay where they are for as long as the script is bound, so that a condition finds its own once.
bool ScriptedMap::resolve(const Call& c,ev::Question* out) {
    if(trial_)return false;
    ev::Question& q=*out;q=ev::Question();
    const auto who=[&](int32_t entity) {  // the player or a character of the map
        const Binding b=find(entity);
        q.who=entity==kPlayer?kAskPlayer:b.index;
        return entity==kPlayer || (b.kind==Kind::Character && b.index!=kAskPlayer);
    };
    const auto about=[&](Asks code,int compare){q.code=code;q.compare=int8_t(compare);return who(c.i32(4));};
    switch(c.kind()) {
    case kind(3,2):case kind(3,7): {
        const bool all=c.kind()==kind(3,7);
        const auto* r=data_.region(c.i32(all?4:8));
        if(!r || !who(all?kPlayer:c.i32(4)))return false;
        q.code=kInRegion;q.compare=c.u8(1)!=0;q.id=uint32_t(r-data_.regions.begin());
        return true;
    }
    case kind(4,0):return about(kDead,c.u8(8)!=0);
    case kind(4,1):return about(kAttacked,1) && q.who!=kAskPlayer;
    case kind(4,2):q.value=c.f32(12);return about(kHealthShare,c.s8(8));
    case kind(4,14):q.value=float(c.i32(12));return about(kHealth,c.s8(8));
    case kind(4,5):q.id=uint32_t(c.i32(8));return about(kWears,c.u8(12)!=0);
    case kind(4,7):return about(kPresent,c.u8(8)!=0);
    case kind(5,0): {
        const int o=data_.object(c.i32(4));
        q.code=kDestroyed;q.compare=c.u8(1)!=0;q.id=uint32_t(o);
        return o>=0;
    }
    case kind(5,2):q.code=kPerformed;return true;
    case kind(3,5):case kind(3,18):case kind(3,19):
        if(c.i32(4)==1) {
            const auto* r=data_.region(c.i32(8));
            if(!r)return false;
            q.code=kInPlace;q.id=uint32_t(r-data_.regions.begin());
            return true;
        }
        if(c.i32(4)==0) {
            const int o=data_.object(c.i32(8));
            if(o<0 || o>=kAskPlayer)return false;
            const auto* d=c.s16(16)>=0?data_.dummy(data_.objects[uint32_t(o)],c.s16(16)):nullptr;
            // How far from the object, on the ground, its button can reach at all.
            const float reach=std::fabs(c.f32(20))+(d?length(at(d->position)):0)*1.01f+.1f;
            q.code=kNearObject;q.who=uint16_t(o);q.value=reach*reach;
            return true;
        }
        return false;
    default:return false;
    }
}
ev::Answer ScriptedMap::answer(const ev::Question& q) {
    const auto say=[](bool yes){return yes?ev::Answer::Yes:ev::Answer::No;};
    const auto who=[&]()->const Actor*{return q.who==kAskPlayer?nullptr:&s_.map->actors.actors[q.who];};
    switch(q.code) {
    case kInRegion: {
        const Actor* a=who();
        return say(ev::inside(data_.regions[q.id],a?feet(*a):s_.player->position())==(q.compare!=0));
    }
    case kDead:return say(isDead(who(),*s_.player)==(q.compare!=0));
    case kHealth:return say(ev::compare(q.compare,healthOf(who(),*s_.player),q.value));
    case kHealthShare:return say(ev::compare(q.compare,healthShare(who(),*s_.player),q.value));
    case kPresent:return say(isPresent(who())==(q.compare!=0));
    case kAttacked:return say(who()->attacked_by_player);
    case kWears:return say((q.who==kAskPlayer?playerHas(q.id):wears(who(),q.id))==(q.compare!=0));
    case kDestroyed:return say(objects_[q.id].destroyed==(q.compare!=0));
    // The rest only says no: whoever may be right goes through test().
    case kPerformed:return performed_?ev::Answer::Ask:ev::Answer::No;
    case kNearObject: {
        const Vec3 gap=at(data_.objects[q.who].position)-s_.player->position();
        return busy_ || gap.x*gap.x+gap.z*gap.z>q.value?ev::Answer::No:ev::Answer::Ask;
    }
    case kInPlace:
        return busy_ || !ev::inside(data_.regions[q.id],s_.player->position()+Vec3(0,ev::kRegionLift,0))?ev::Answer::No:ev::Answer::Ask;
    default:return ev::Answer::Ask;
    }
}
// Items, covenant, humanity and level are the player's saved state, and every change of that moves its revision.
bool ScriptedMap::counted(const Call& c) const {
    switch(c.kind()) {
    case kind(3,4):case kind(3,11):case kind(3,12):case kind(3,21):case kind(4,3):case kind(4,11):case kind(4,12):case kind(4,13):return !trial_;
    default:return false;
    }
}
CharHandle ScriptedMap::objectNamed(const char* part) const {
    for(uint32_t i=0;i<data_.objects.count;++i)
        if(!std::strncmp(data_.objects[i].part,part,sizeof(data_.objects[i].part)))return objects_[i].ch;
    return {};
}
Vec3 ScriptedMap::dummyPoint(const dsf::EventObject& o,const dsf::EventDummy& d) const {
    CharTransform t;t.position=at(o.position)+objects_[size_t(&o-data_.objects.begin())].shift;std::memcpy(t.rotation,o.rotation,sizeof(t.rotation));
    if(turns(d))return applyMat34(transformMatrix(t),applyMat34(lifts_[d.lift].now,riding(lifts_[d.lift],at(d.position))));
    Vec3 p=applyMat34(transformMatrix(t),at(d.position));
    if(d.lift>=0)p.y+=lifts_[d.lift].height;
    return p;
}
// Whether a point rides a part of its object that does not only go up and down. riding(): it in the space of that bone.
bool ScriptedMap::turns(const dsf::EventDummy& d) const {
    return d.lift>=0 && lifts_[d.lift].bone>=0 && data_.lifts[d.lift].flags&(dsf::kEventLiftGate|dsf::kEventLiftSpins);
}
Vec3 ScriptedMap::riding(const Lift& l,const Vec3& p) {
    return turnedBack(l.rest,p-Vec3(l.rest.m[0][3],l.rest.m[1][3],l.rest.m[2][3]));
}
Vec3 ScriptedMap::dummyForward(const dsf::EventObject& o,const dsf::EventDummy& d) const {
    CharTransform t;std::memcpy(t.rotation,o.rotation,sizeof(t.rotation));
    Vec3 f=at(d.forward);
    if(turns(d))f=turned(lifts_[d.lift].now,turnedBack(lifts_[d.lift].rest,f));
    return ev::flatUnit(applyMat34(transformMatrix(t),f));
}
// Where a script finds a point of a character, and its direction. A character's own +z axis is its back.
bool ScriptedMap::characterPoint(int32_t entity,int32_t dummy,Vec3* point,Vec3* direction) const {
    if(!position(entity,point))return false;
    const Binding b=find(entity);
    auto& A=s_.map->actors;
    const SourceBoss* large=b.kind==Kind::Boss && A.bosses[b.index].actor.active()?&A.bosses[b.index]:nullptr;
    if(b.kind!=Kind::Character && !large){*direction=stance().facing*-1.f;return true;}
    const CharHandle ch=large?large->actor.handle():A.actors[b.index].ch;
    CharTransform t;t.rotation[3]=1;
    A.world.getTransform(ch,&t);
    const Mat34 world=transformMatrix(t);
    *direction=ev::flatUnit(Vec3(-world.m[0][2],0,-world.m[2][2]));
    if(dummy<0)return true;
    const auto& c=large?*large->actor.data():A.models[A.actors[b.index].model].data;
    const PoseSource pose{&A.anim,A.world.animation(ch),nullptr};
    Vec3 p,ahead;unsigned found=0;
    for(uint32_t i=0;i<c.dummy_count;++i) {
        if(c.dummies[i].ref_id==dummy && dummyWorldPosition(c,i,pose,world,&p))found|=1;
        if(c.dummies[i].ref_id==(dummy|dsf::kDummyAhead) && dummyWorldPosition(c,i,pose,world,&ahead))found|=2;
    }
    if(found!=3)return true;
    *point=p;*direction=ev::flatUnit(ahead-p);
    return true;
}
bool ScriptedMap::offer(int32_t text) { return offer(data_.message(text)); }
bool ScriptedMap::offer(const char* words) {
    if(busy_ || hint_[0])return false;
    std::snprintf(hint_,sizeof(hint_),"B: %s",words?words:"Use");
    if(!pressed_ || used_)return false;
    used_=true;
    return true;
}
bool ScriptedMap::button(const Call& c) {
    if(busy_)return false;
    const ev::Stance who=stance();
    const int32_t type=c.i32(4),entity=c.i32(8);
    const float degrees=c.f32(12);
    bool here=false;
    if(type==1) {
        const auto* r=data_.region(entity);
        here=r && ev::atRegion(who,*r,degrees);
    } else if(type==0) {
        const int i=data_.object(entity);
        if(i<0)return false;
        const auto& o=data_.objects[uint32_t(i)];
        const auto* d=c.s16(16)>=0?data_.dummy(o,c.s16(16)):nullptr;
        Vec3 p,f;objectPoint(uint32_t(i),d,&p,&f);
        here=ev::atAnchor(who,p,f,c.f32(20),degrees);
    } else {
        Vec3 p,f;
        const Binding b=find(entity);
        if(b.kind!=Kind::Character || !s_.map->actors.actors[b.index].aliveForGameplay() || !characterPoint(entity,c.s16(16),&p,&f))
            return false;
        here=ev::atAnchor(who,p,f,c.f32(20),degrees);
    }
    int line=-1;
    if(here && (c.kind()==kind(3,18) || c.kind()==kind(3,19)) && c.i32(36)>0) {
        const int i=line=data_.object(c.i32(36));
        if(i>=0) {
            const auto& o=data_.objects[uint32_t(i)];
            const auto *a=data_.dummy(o,201),*b=data_.dummy(o,202);
            if(a && b)here=ev::intoLine(who,dummyPoint(o,*a),dummyPoint(o,*b));
        }
    }
    if(!here || (c.kind()==kind(3,19) && !objects_[line].present) || !offer(c.i32(24)))return false;
    if(c.kind()==kind(3,19))wall_=line;
    return true;
}

// --- Actions ---------------------------------------------------------------------------------
void ScriptedMap::message(int32_t id) {
    const char* words=data_.message(id);
    if(words && s_.ui)s_.ui->postMessage(words,kMessageSeconds);
}
float ScriptedMap::act(const Call& c) {
    auto& p=s_.persistent->progression;
    Character* script=nullptr;
    const int32_t entity=c.i32(0);
    if(trial_) {
        if(c.kind()==kind(2004,5) && entity!=kPlayer)Trial::set(trial_->people,&trial_->people_count,Trial::kMaxPeople,entity,c.u8(4));
        else if(c.kind()==kind(2003,31) || c.kind()==kind(2003,32)) {
            const uint32_t n=number(uint32_t(entity),c.u8(4));
            setNumber(uint32_t(entity),c.u8(4),c.index==31?n+1:0);
        }
        return 0;
    }
    switch(c.kind()) {
    case kind(1005,1):case kind(1005,2): {
        const int o=data_.object(c.i32(4));
        return o>=0 && objects_[o].destroyed==(c.u8(1)!=0)?1.f:0.f;
    }
    case kind(2003,1):case kind(2003,18):case kind(2003,46): {
        const int32_t clip=c.i32(4);const bool loop=c.u8(8);float seconds=0;
        if(clip<0)return 0;
        // 46 (0x7CC520) first brings the character into the world and gives the wait a clock of its own.
        if(c.index==46){Character* it=nullptr;if(Actor* a=character(entity,&it))setPresent(*a,*it,true);}
        if(entity==kPlayer){seconds=forcePlayer(uint32_t(clip),loop);if(seconds>0 && wall_>=0 && clip==kThroughWallClip)walkThrough(wall_);}
        else if(SourceBoss* b=boss(entity)) {
            seconds=forceSourceBoss(&s_.map->actors,*b,uint32_t(clip),loop);
            if(seconds<=0 && !b->gone)logOnce(uint32_t(clip),"a boss lacks clip");
        }
        else if(Actor* a=character(entity,&script))seconds=force(*a,*script,uint32_t(clip),loop);
        else if(const int o=data_.object(entity);o>=0) {
            if(c.kind()==kind(2003,1) && objects_[o].moving && objects_[o].clip==clip)return 0;
            seconds=play(uint32_t(o),clip,loop,false);
        }
        if(c.index==46 && c.f32(12)>0)seconds=std::fmin(seconds,c.f32(12));
        return c.u8(9) && !loop?seconds:0;
    }
    case kind(2002,4):
        if(const auto* t=data_.travel(c.i32(8))){
            // An event may run round before the player is gone (m11 11100710): the wait goes on, it does not begin again.
            if(!leaving()){travel_hold_=kTravelHold;scene_=uint32_t(entity);}
            // A scene that ends in the other map goes on there with its last cuts (dsconv.story_scene LANDS); most have none.
            travel_={t->map,at(t->position),playerHeading(t->yaw),uint32_t(t->map)!=map_?uint32_t(entity):0};
        }
        return 0;
    case kind(2002,5): {
        // After the scene the player stands where the bridge took them. Its axis and angle (whole degrees) are of the game's
        // space, whose z the port turns over.
        const float x=c.f32(8),z=-c.f32(12),angle=-float(c.i32(16))*(3.14159265f/180.f);auto& player=*s_.player;
        const Vec3 from=player.position()-Vec3(x,0,z);const float sine=std::sin(angle),cosine=std::cos(angle);
        const Vec3 moved(cosine*from.x+sine*from.z-from.x,c.f32(20),cosine*from.z-sine*from.x-from.z);
        player.carry(moved,angle);
        scene_=uint32_t(entity);return 0;
    }
    case kind(2002,3):(leaving() ? travel_.scene : scene_)=uint32_t(entity);return 0;   // after a journey: shown there
    case kind(2003,21):story_ended_=true;return 0;
    case kind(2003,23):respawn_=uint32_t(entity);return 0;
    case kind(2003,25):placeSign(c);return 0;
    case kind(2003,35): {                          // 0x489E40, 0x3FC860: the bloodstain and the drops of one box go to another
        const auto *from=data_.region(entity),*to=data_.region(c.i32(4));
        if(!from || !to || from->shape!=dsf::kEventRegionBox || to->shape!=dsf::kEventRegionBox)return 0;
        if(p.recoveryOnCurrentMap() && ev::inside(*from,p.recovery().position) &&
           p.moveRecovery(ev::across(*from,*to,p.recovery().position)))save_=true;
        for(uint8_t i=0;i<p.enemyLootCount();++i) {
            const Vec3 at=p.enemyLoot(i)->position;
            if(p.enemyLootOnCurrentMap(i) && ev::inside(*from,at) && p.moveEnemyLoot(i,ev::across(*from,*to,at)))save_=true;
        }
        return 0;
    }
    case kind(2003,24):
        p.consume(gameplay::inventoryKey(gameplay::ItemKind(c.i32(0)),uint32_t(c.i32(4))),std::max<uint32_t>(c.u8(8),1));
        save_=true;return 0;
    case kind(2003,31): {
        const uint32_t n=number(uint32_t(entity),c.u8(4)),most=c.i32(8)>0?uint32_t(c.i32(8)):UINT32_MAX;
        setNumber(uint32_t(entity),c.u8(4),n<most?n+1:n);
        return 0;
    }
    case kind(2003,32):setNumber(uint32_t(entity),c.u8(4),0);return 0;
    case kind(2004,38):s_.persistent->progression.betrayCovenant();s_.persistent->progression.joinCovenant(0);save_=true;return 0;
    case kind(2003,4):case kind(2003,36):award(uint32_t(entity));return 0;
    case kind(2003,33):   // the crow takes it; what it brings is there when the map loads again (event 11815110)
        if(nest_.left && !flag(uint32_t(entity)) && s_.persistent->progression.consume(nest_.left,1)){setFlag(uint32_t(entity),true);save_=true;}
        return 0;
    case kind(2003,34):bringPresent(c);return 0;
    case kind(2003,3):if(const int i=spawnerOf(entity);i>=0)spawners_[i].on=c.u8(4);return 0;
    case kind(2005,4):
        for(uint32_t i=0;i<data_.treasures.count;++i)
            if(data_.treasures[i].entity==entity)treasures_[i]=uint8_t(c.u8(4)?treasures_[i]|kShown:treasures_[i]&~kShown);
        return 0;
    case kind(2004,3):case kind(2004,40):case kind(2004,41):case kind(2004,42):move(entity,c);return 0;
    case kind(2004,14): {
        Vec3 from,to;
        if(!position(entity,&from) || !position(c.i32(4),&to))return 0;
        const Vec3 f=ev::flatUnit(to-from);
        if(ev::flatDot(f,f)<.5f)return 0;
        if(entity==kPlayer)s_.player->shortMove(from,yawOfPlayer(f),s_.collision);
        else if(Actor* a=character(entity,&script)){s_.map->actors.world.setYaw(a->ch,yawOfModel(f));script->faced=to;}
        else if(SourceBoss* b=boss(entity))placeSourceBoss(*b,from,yawOfModel(f));
        return 0;
    }
    case kind(2010,2): {
        Vec3 from;
        if(position(entity,&from))
            pushSound(&s_.map->actors,TaeSoundCue{uint8_t(c.i32(4)),uint32_t(c.i32(8))},from,0,"event script",0);
        return 0;
    }
    case kind(2010,3):
        if(s_.map->switchSound(entity,c.u8(4)))return 0;
        if(c.u8(4))s_.map->script_music=entity;
        else if(s_.map->script_music==entity)s_.map->script_music=0;
        return 0;
    case kind(2003,19):   // the drawing parameters of a map area: the runtime loads the other set before the next picture
        if(c.s16(0)==std::atoi(s_.map->map_id_+1))s_.map->light_slot=c.s16(2)==1;   // native 0x566420
        return 0;
    case kind(2003,11):showBar(c);return 0;
    case kind(2003,12):rewardBoss(uint32_t(entity));return 0;
    case kind(2005,1):case kind(2005,8):if(const int o=data_.object(entity);o>=0)destroy(uint32_t(o));return 0;
    case kind(2005,2):if(const int o=data_.object(entity);o>=0)restore(uint32_t(o));return 0;
    case kind(2005,3):if(const int o=data_.object(entity);o>=0){objects_[o].present=c.u8(4);refresh(uint32_t(o));}return 0;
    case kind(2005,6):switchActs(entity,c.i32(4),kAnyAct,c.u8(8));return 0;
    case kind(2005,14):switchActs(entity,c.i32(4),c.i32(8),c.u8(12));return 0;
    case kind(2005,9):createHazard(c);return 0;
    case kind(2005,5):if(const int i=actOf(entity,c.i32(4),std::max(0,int(c.i32(8))));i>=0)performed(uint32_t(i),0);return 0;
    case kind(2005,11): {
        Vec3 p,f;
        const int o=data_.object(entity);
        if(o<0 || !characterPoint(c.i32(4),c.i32(8),&p,&f))return 0;
        objects_[o].shift=p-at(data_.objects[uint32_t(o)].position);
        CharTransform t;
        if(s_.map->actors.world.getTransform(objects_[o].ch,&t)){t.position=p;s_.map->actors.world.setTransform(objects_[o].ch,t);}
        return 0;
    }
    case kind(2005,12):endHazard(uint32_t(entity));return 0;
    case kind(2003,5):shoot(c);return 0;
    case kind(2005,7):if(const int o=data_.object(entity);o>=0)play(uint32_t(o),c.i32(4),false,true);return 0;
    case kind(2006,1):case kind(2006,2):
        if(const Binding b=find(entity);b.kind==Kind::Effect)effects_[b.index]=c.kind()==kind(2006,2);
        return 0;
    case kind(2006,4):case kind(2006,5):
        if(const int o=data_.object(entity);o>=0)objects_[o].glow=c.index==4?uint32_t(c.i32(8)):0;
        return 0;
    case kind(2007,1):case kind(2007,3):case kind(2007,4):message(entity);return 0;
    case kind(2009,0):
        for(uint32_t i=0;i<data_.ladders.count;++i)if(data_.ladders[i].entity==c.i32(8))ladders_[i]=1;
        return 0;
    case kind(2011,1): {
        const CollisionData* coll=s_.map->world.data();
        for(const auto& row:data_.switches)for(uint32_t k=0;row.entity==entity && coll && k<coll->part_count;++k)
            if(!std::strncmp(coll->parts[k].name,row.part,sizeof(row.part)) && !s_.map->fall_triggers.setEnabled(k,c.u8(4)))
                s_.map->world.setPartEnabled(k,c.u8(4));
        return 0;
    }
    case kind(2012,1): {
        auto& scene=s_.map->scene;const auto& d=scene.data();
        for(const auto& row:data_.switches)for(uint32_t k=0;row.entity==entity && k<d.part_count;++k)
            if(!std::strncmp(d.parts[k].name,row.part,sizeof(row.part)))scene.setPartHidden(k,!c.u8(4));
        return 0;
    }
    default:break;
    }
    if(SourceBoss* b=boss(entity)){actBoss(*b,c);return 0;}
    if(entity==kPlayer && c.kind()==kind(2004,15)){s_.player->setUntouchable(c.u8(4));return 0;}
    if(entity==kPlayer && c.kind()==kind(2004,31)){s_.player->setThroughMap(c.u8(4));return 0;}
    if(entity==kPlayer && c.kind()==kind(2004,8)) {
        auto& left=s_.map->actors.player_unseen;
        left=std::fmax(left,unseenBy(uint32_t(c.i32(4))));
        if(uint32_t(c.i32(4))==kAtOpenSide)open_side_=kAtOpenSideTime;
        if(const float more=priorityOf(uint32_t(c.i32(4))))s_.map->actors.player_priority=more;
        return 0;
    }
    if(entity==kPlayer && c.kind()==kind(2004,21)) {
        if(priorityOf(uint32_t(c.i32(4))))s_.map->actors.player_priority=0;
        return 0;
    }
    // The rest acts on one actor.
    Actor* a=character(entity,&script);
    if(!a)return 0;
    auto& A=s_.map->actors;
    EnemyAiRuntime* ai=script->ai>=0?&A.enemy_ai[script->ai]:nullptr;
    switch(c.kind()) {
    case kind(2004,1):case kind(2004,19):          // row 1 of NpcThinkParam, the only one the scripts name, does nothing
        script->ai_off=c.index==19 || !c.u8(4);
        if(!script->ai_off && script->looping){script->forced=script->looping=false;if(a->aliveForGameplay())playIdle(&A,*a,.15f);}
        break;
    case kind(2004,4):kill(*a,*script,c.u8(4));return 0;
    case kind(2004,2):setTeam(*a,*script,c.u8(4));return 0;
    case kind(2004,44):
        a->standby=-1;
        setTeam(*a,*script,c.u8(4));
        if(!script->forced && a->aliveForGameplay() && a->react<=0 && !a->critical_reserved)playIdle(&A,*a,.2f);
        return 0;
    case kind(2004,5):setPresent(*a,*script,c.u8(4));return 0;
    case kind(2004,6): {
        const bool kneel=c.i32(4)==ev::kKneelRequest;
        if((!kneel && c.i32(4)!=ev::kRiseRequest) || kneel==a->kneels || !a->aliveForGameplay() || a->critical_reserved)return 0;
        a->kneels=false;                                     // the names of the clips are its own
        if(force(*a,*script,kneel?ev::kKneel:ev::kRise,kneel)<=0)break;
        a->kneels=kneel;
        break;
    }
    case kind(2004,9): {
        // Rests in the standby clip, or in its plain idle; `cancel` is how it leaves a standby.
        const bool rested=a->standby!=-1;
        a->standby=c.i32(4)>=0?c.i32(4):-1;
        if(rested && a->standby<0 && c.i32(12)>=0 && a->aliveForGameplay())force(*a,*script,uint32_t(c.i32(12)),false);
        else if(!script->forced && a->aliveForGameplay() && a->react<=0 && !a->critical_reserved)playIdle(&A,*a,.2f);
        break;
    }
    case kind(2004,10):
        if(c.u8(4)) {
            if(script->floating){script->floating=false;drop(*a,*script);}
        } else {script->floating=true;script->falling=false;}
        break;
    case kind(2004,31):break;                     // the body itself; see apply()
    case kind(2004,39):                           // 0x37BE60: a bit of the character's clip control
        script->still=!c.u8(4);
        if(!script->still)A.anim.resume(A.world.animation(a->ch));
        return 0;
    case kind(2004,15):a->untouchable=c.u8(4);A.combat.setEnabled(a->combat,a->touchable());return 0;
    case kind(2004,13):
        if(const auto* r=data_.region(c.i32(4));ai && r) {
            // The point may lie beside the walkable floor (region 1202732 of the great cats, 0.8 m): the way home ends next to it.
            NavLocateResult near;const Vec3 p=at(r->position);
            const bool beside=locateHollowGoal(s_.map->navmesh,p,enemyWays(*a),&near,4) && near.how==NavLocate::Nearest;
            ai->nest=beside?near.point.pos:p;ai->nest_set=true;
        }
        return 0;
    case kind(2004,16):if(ai && a->aliveForGameplay())ai->controller.reset(feet(*a));return 0;
    case kind(2004,17):if(ai && c.u8(8)<ai->event_request.size())ai->event_request[c.u8(8)]=c.i32(4);return 0;
    case kind(2004,32):if(ai && c.u8(8)<ai->event_request.size())ai->event_request[c.u8(8)]=c.i32(4)+flagsOn(c.i32(12),c.i32(16));return 0;
    case kind(2004,12):a->immortal=c.u8(4);return 0;
    case kind(2004,20):if(ai)ai->controller.replan();return 0;
    case kind(2004,8):case kind(2004,21): {
        const uint32_t effect=uint32_t(c.i32(4)),want=c.index==8?effect:0;
        if(effect==gameplay::weapon_versus::kUndyingEffect){a->unbound=c.index==21;return 0;}
        if(c.index==21 && (effect==kSleep || effect==kSleepIcon)){a->talisman=0;return 0;}
        if(!a->set(effect) || (c.index==21 && a->stance!=effect))return 0;
        setStance(&A,*a,want);
        if(!script->forced && a->aliveForGameplay() && a->react<=0 && !a->critical_reserved)playIdle(&A,*a,.2f);
        return 0;
    }
    case kind(2004,26): {
        // Bit of NpcParam modelDispMask: 0 off, 1 on, 2 the other way. A mask of 0 draws every part. Its model may sleep.
        const auto* npc=map_encounter::byKey(a->progression_key);
        const uint32_t seen=A.world.displayMask(a->ch),placed=npc?npc->mask|1u<<31:~0u,bit=1u<<(c.u8(4)&15);
        const uint32_t now=seen?seen:a->parts?a->parts:placed;
        a->parts=c.u8(5)==0?now&~bit:c.u8(5)==1?now|bit:now^bit;
        A.world.setDisplayMask(a->ch,a->parts);
        return 0;
    }
    case kind(2004,37):
        if(p.dropMandatoryLoot(a->progression_key,a->dead?a->rest():feet(*a)))save_=true;
        return 0;
    case kind(2004,43):script->forced=script->looping=false;if(a->aliveForGameplay())playIdle(&A,*a,0);break;
    default:return 0;
    }
    apply(*a,*script);
    return 0;
}

// --- Actors ----------------------------------------------------------------------------------
Actor* ScriptedMap::character(int32_t entity,Character** script) {
    const Binding b=find(entity);
    if(b.kind!=Kind::Character)return nullptr;
    characters_[b.index].touched=true;
    if(script)*script=&characters_[b.index];
    return &s_.map->actors.actors[b.index];
}
void ScriptedMap::apply(Actor& a,Character& c) {
    a.awaiting=c.ai_off && !c.forced && !c.falling;
    a.event_controlled=c.ai_off || c.floating || c.forced || c.falling || a.kneels;
    if(a.held) {
        // The script took over an actor the loader held (no gravity, no body): it can be hit where it hangs.
        a.held=false;
        s_.map->actors.combat.setEnabled(a.combat,a.touchable());
    }
    if(c.floating && !c.forced && !c.falling)a.awaiting=true;
}
void ScriptedMap::place(Actor& a,Character& c,const Vec3& p,float yaw) {
    auto& A=s_.map->actors;
    a.relocated=true;a.place=p;a.place_yaw=yaw;
    A.world.setPosition(a.ch,p);A.world.setYaw(a.ch,yaw);
    A.combat.setPosition(a.combat,p);
    if(c.ai>=0) {
        auto& ai=A.enemy_ai[c.ai];
        ai.nest=p;ai.nest_set=true;
        if(a.aliveForGameplay())ai.controller.reset(p);
    }
}
void ScriptedMap::setPresent(Actor& a,Character& c,bool on) {
    auto& A=s_.map->actors;
    if(a.visit_enabled==on)return;
    a.visit_enabled=on;
    const bool shown=a.aliveForGameplay();
    A.world.setVisible(a.ch,shown);
    A.combat.setEnabled(a.combat,a.touchable());
    if(!on){endNpcSwing(&A,a);c.forced=c.looping=c.falling=false;}
    else if(shown) {
        a.react=0;
        A.combat.setPosition(a.combat,feet(a));
        if(c.ai>=0)A.enemy_ai[c.ai].controller.reset(feet(a));
        playIdle(&A,a,0);
    }
    apply(a,c);
}
// `played`: the clip it is in was its death; it stays in that pose, gone if the clip faded it out.
void ScriptedMap::kill(Actor& a,Character& c,bool reward,bool played) {
    if(a.dead)return;
    auto& A=s_.map->actors;
    const bool shown=a.aliveForGameplay();
    endNpcSwing(&A,a);
    a.health=0;a.dead=true;a.react=0;
    c.forced=c.looping=c.falling=false;
    A.combat.setEnabled(a.combat,false);
    if(c.ai>=0)A.enemy_ai[c.ai].controller.markDead();
    if(shown) {
        const auto& data=A.models[a.model].data;
        const AnimHandle h=A.world.animation(a.ch);
        const int clip=animationIndex(data,actorAnimationId(a,data,kTargetDeathClip));
        if(played)A.world.setVisible(a.ch,!gameplay::sourceFadedOut(data,uint32_t(A.anim.clip(h)),A.anim.time(h)));
        else if(clip>=0) {
            AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=.08f;
            A.anim.play(h,clip,p);
        } else A.world.setVisible(a.ch,false);
    }
    if(reward){s_.persistent->progression.defeatEnemy(a.progression_key,nullptr);save_=true;}
    else save_|=s_.persistent->progression.recordScriptedDeath(a.progression_key);
    apply(a,c);
}
// Who fights the player: the sides of the enemies (6, 7), of a hostile character (9) and of the invaders (3, 4).
void ScriptedMap::setTeam(Actor& a,Character& c,uint8_t team) {
    const bool hostile=team==3 || team==4 || team==6 || team==7 || team==9;
    c.turned=true;
    if(a.helper && !hostile)return;                         // it fights on the player's side as it is (2: a white phantom)
    if(a.interaction_only!=hostile)return;
    a.friendly=a.interaction_only=!hostile;
    a.engaged=!hostile;
    if(!hostile)endNpcSwing(&s_.map->actors,a);
    if(c.ai>=0 && a.aliveForGameplay())s_.map->actors.enemy_ai[c.ai].controller.reset(feet(a));
    logf("event script: entity=%ld is %s now (team %u)",(long)a.entity_id,hostile?"hostile":"friendly",unsigned(team));
}
// Gravity acts on it: it falls to the floor below. The first faces under a ceiling placement are the ceiling's own.
// `above`: how far over its feet that floor may be.
void ScriptedMap::drop(Actor& a,Character& c,float above) {
    const Vec3 from=feet(a);
    Vec3 origin=from+Vec3(0,above,0);gameplay::SurfaceHit hit;
    bool found=false;
    for(int i=0;i<6 && !found && s_.collision;++i) {
        const float left=kFallReach-(from.y-origin.y);
        if(left<=0 || !s_.collision->ground(origin,left,&hit))break;
        found=hit.normal.y>=.3f;
        if(!found)origin.y=hit.point.y-.05f;
    }
    if(!found){logOnce(uint32_t(a.entity_id),"no floor under entity");return;}
    if(a.dormant || !a.visit_enabled || from.y-hit.point.y<.05f) {
        place(a,c,hit.point,a.restYaw());
        return;
    }
    c.falling=true;c.speed=0;c.ground=hit.point.y;
}
// How far a body gets from `at` along `way`, up to `most` metres: over floor, through the scripts' objects, up to a wall of the map.
float ScriptedMap::freeWay(Vec3 at,const Vec3& way,float most) const {
    constexpr float kStep=.2f,kBody=.4f;
    float gone=0;
    for(;gone+kStep<=most;gone+=kStep) {
        gameplay::SurfaceHit hit;
        if(!s_.collision->ground(at+way*(kStep+kBody)+Vec3(0,.6f,0),2.f,&hit))break;
        bool wall=s_.collision->raycast(at+Vec3(0,1,0),way,kStep+kBody,&hit);
        for(uint32_t i=0;i<data_.objects.count && wall;++i)wall=objects_[i].part<0 || objects_[i].part!=int(hit.part);
        if(wall || !s_.collision->ground(at+way*kStep+Vec3(0,.6f,0),2.f,&hit))break;
        at=hit.point;
    }
    return gone;
}
float ScriptedMap::force(Actor& a,Character& c,uint32_t clip,bool loop) {
    auto& A=s_.map->actors;
    const auto& data=A.models[a.model].data;
    const int index=animationIndex(data,actorAnimationId(a,data,clip)); // the script names a clip of its present set
    if(index<0){logOnce(clip,"an actor lacks clip");return 0;}
    const float seconds=data.anims[index].duration;
    c.owed=-1;
    if(!a.aliveForGameplay() || a.critical_reserved) {
        // Enabled by its script a moment ago and still on its way into memory: a severed neck far from where the hydra's unit slept.
        // Or the player holds it: the pair of a backstab or a riposte plays to its end first.
        if(a.visit_enabled && !a.dead){c.owed=int32_t(clip);c.owed_loop=loop;c.owed_left=kOwedSeconds;}
        return seconds;
    }
    endNpcSwing(&A,a);
    AnimPlayParams p;p.loop=loop?AnimLoop::Loop:AnimLoop::Once;p.fade=.1f;
    if(!A.anim.play(A.world.animation(a.ch),index,p))return 0;
    a.react=0;a.clip=index;
    c.forced=true;c.looping=loop;c.clip=index;c.moved=-1;
    Vec3 way;
    if(a.helper && clip==uint32_t(kThroughWallClip) && rootMotionDelta(data,uint32_t(index),0,seconds,&way)) {
        // From anywhere before the wall to the floor behind it, twice as far as the clip goes at most and into no parapet.
        const Vec3 start=feet(a),gap=c.faced-start;
        const float goes=std::sqrt(way.x*way.x+way.z*way.z),far=std::sqrt(gap.x*gap.x+gap.z*gap.z);
        float most=std::fmin(far,2*goes);
        if(s_.collision && far>.1f)most=freeWay(start,Vec3(gap.x/far,0,gap.z/far),most);
        c.moved=0;c.stretch=goes>.1f && most>.1f?most/goes:1.f;
    }
    apply(a,c);
    return seconds;
}
// A loop holds the player (kneeling before an altar) until the script plays the next clip.
float ScriptedMap::forcePlayer(uint32_t clip,bool loop) {
    auto& player=*s_.player;auto& A=s_.map->actors;
    gameplay::CharacterController::ActionClip action;
    if(A.player_model<0 || !actionClip(playerView(&A),clip,&action)){logOnce(clip,"the player lacks clip");return 0;}
    if(player.health()<=0)return 0;
    if(loop){action.loop_in_place=true;action.count=0;}
    else if(action.count && actionPath(playerView(&A),clip,&forced_path_))action.path=&forced_path_;
    if(!player.startAction(action,player.position(),player.yaw())) {
        player.cancelAction(player.actionClipId());
        if(!player.startAction(action,player.position(),player.yaw()))return 0;
    }
    forced_clip_=clip;
    return action.duration;
}
// What a script makes the player play can be his end: TAE 0 flag 12 kills (native 0x33E390, KB 256). So the Abyss takes who has no ring.
void ScriptedMap::endForcedClip() {
    if(!forced_clip_)return;
    auto& player=*s_.player;const auto& view=playerView(&s_.map->actors);
    const int clip=animationIndex(view,forced_clip_);
    if(clip<0 || player.actionClipId()!=forced_clip_)forced_clip_=0;
    else if(sourceActionFlag(view,unsigned(clip),player.stateTime(),12) && player.kill())
        logf("event script: clip %lu kills the player",(unsigned long)forced_clip_);
}
void ScriptedMap::updateCharacters(float dt) {
    auto& A=s_.map->actors;
    for(int i=0;i<character_count_;++i) {
        Character& c=characters_[i];
        Actor& a=A.actors[i];
        if(c.still && a.ch) {
            const AnimHandle h=A.world.animation(a.ch);
            if(A.anim.state(h)==AnimState::Playing)A.anim.pause(h);
        }
        if(a.ch && a.dead && gameplay::map_encounter::flags(a.progression_key)&dsf::kEncounterBodiless) {
            // Its effect ends in the death clip's first 0.9 s, where the clip lets the last one go (c4170 clip 2000).
            const AnimHandle h=A.world.animation(a.ch);
            if(A.anim.time(h)>=kBodilessEnd || A.anim.state(h)!=AnimState::Playing)A.world.setVisible(a.ch,false);
        }
        if(a.ch && a.visit_enabled && !a.dead) {
            // TAE action flag 46 takes away whoever plays the clip, as the scripts do (0x33E390 -> 0x323970, KB 297): the
            // crystal lizard's burrow. A rest brings it back.
            const AnimHandle h=A.world.animation(a.ch);const int clip=A.anim.clip(h);const auto& data=A.models[a.model].data;
            if(clip!=c.watched) {
                c.watched=int16_t(clip);
                c.vanishes=clip>=0 && gameplay::sourceActionPassed(data,uint32_t(clip),1e6f,46);
            }
            if(c.vanishes && gameplay::sourceActionPassed(data,uint32_t(clip),A.anim.time(h),46)) {
                logf("event script: enemy %ld vanishes by its clip %lu",long(a.progression_key),(unsigned long)data.anims[clip].id);
                setPresent(a,c,false);
                continue;
            }
        }
        if(c.owed>=0) {
            if(a.dead || !a.visit_enabled || (!c.owed_loop && (c.owed_left-=dt)<0))c.owed=-1;
            else if(!a.dormant && !a.critical_reserved)force(a,c,uint32_t(c.owed),c.owed_loop);
        }
        if(!c.forced && !c.falling)continue;
        if(!a.aliveForGameplay()) {
            if(c.falling)place(a,c,Vec3(a.rest().x,c.ground,a.rest().z),a.restYaw());
            c.forced=c.looping=c.falling=false;apply(a,c);
            continue;
        }
        if(c.falling) {
            Vec3 p=feet(a);
            c.speed=std::min(c.speed+kFallGravity*dt,kFallSpeed);p.y-=c.speed*dt;
            if(p.y<=c.ground) {
                p.y=c.ground;c.falling=false;
                place(a,c,p,a.restYaw());apply(a,c);
            } else {A.world.setPosition(a.ch,p);A.combat.setPosition(a.combat,p);}
        }
        if(c.forced) {
            // Over, or a hit reaction replaced it (which goes back to the idle by itself).
            const AnimHandle h=A.world.animation(a.ch);
            const bool replaced=A.anim.clip(h)!=c.clip;
            // TAE action flag 12 ends the life of whoever plays the clip (0x33DBA0, its first frame): a severed neck's 8100.
            const auto& data=A.models[a.model].data;
            if(!replaced && gameplay::sourceActionPassed(data,uint32_t(c.clip),A.anim.time(h),12)) {
                kill(a,c,false,true);
                continue;
            }
            // A helper crosses the boss's fog wall by the clip alone, whatever stands in its way.
            if(c.moved>=0 && !replaced) {
                Vec3 step;const float now=A.anim.time(h);
                if(now>c.moved && rootMotionDelta(A.models[a.model].data,uint32_t(c.clip),c.moved,now,&step)) {
                    step=step*c.stretch;
                    CharTransform t;A.world.getTransform(a.ch,&t);
                    const float yaw=2.f*std::atan2(t.rotation[1],t.rotation[3]),cs=std::cos(yaw),sn=std::sin(yaw);
                    const Vec3 p=t.position+Vec3(cs*step.x+sn*step.z,0,-sn*step.x+cs*step.z);
                    A.world.setPosition(a.ch,p);A.combat.setPosition(a.combat,p);
                }
                c.moved=now;
            }
            if(!replaced && (c.looping || !A.anim.finished(h)))continue;
            c.forced=c.looping=false;apply(a,c);
            if(c.moved>=0) {
                Vec3 p=feet(a);gameplay::SurfaceHit hit;
                if(s_.collision && s_.collision->ground(p+Vec3(0,.6f,0),2.f,&hit))p.y=hit.point.y;
                CharTransform t;A.world.getTransform(a.ch,&t);
                place(a,c,p,2.f*std::atan2(t.rotation[1],t.rotation[3]));
                c.moved=-1;
            }
            if(!replaced && a.react<=0)playIdle(&A,a,.15f);
        }
    }
}
void ScriptedMap::move(int32_t entity,const Call& c) {
    Vec3 p,f(0,0,1);
    const int32_t type=c.u8(4),destination=c.i32(8),dummy=c.i32(12);
    if(type==1) {
        const auto* r=data_.region(destination);
        if(!r)return;
        p=at(r->position);f=ev::forward(*r)*-1.f;  // 0x47F580 copies the region's yaw, and a character at yaw 0 looks along -z
    } else if(const int i=type==0?data_.object(destination):-1;i>=0) {
        objectPoint(uint32_t(i),dummy>=0?data_.dummy(data_.objects[uint32_t(i)],dummy):nullptr,&p,&f);
    } else if(type==2) {
        if(!characterPoint(destination,dummy,&p,&f))return;
        f=f*-1.f;  // 0x4AB110 copies the yaw of the point's +z axis (0x233C90), an object's 0x47F740 turns it round
    } else if(!position(destination,&p))return;
    if(entity==kPlayer) {
        if(!s_.player->shortMove(p,yawOfPlayer(f),s_.collision,true))logOnce(uint32_t(destination),"the player cannot be moved to");
        return;
    }
    if(SourceBoss* b=boss(entity)){placeSourceBoss(*b,p,yawOfModel(f));return;}
    Character* script=nullptr;
    if(Actor* a=character(entity,&script)) {
        script->falling=false;place(*a,*script,p,yawOfModel(f));
        // None of the moves (0x47F580, 0x47F740, 0x4AB110) touches gravity; only 2004[10] switches it off (0x4878C0).
        if(!script->floating)drop(*a,*script,kSunk);
        apply(*a,*script);
    }
}

// --- Bosses ----------------------------------------------------------------------------------
SourceBoss* ScriptedMap::boss(int32_t entity) const {
    if(!s_.map->actors.boss_count)return nullptr;
    const Binding b=find(entity);
    return b.kind==Kind::Boss?&s_.map->actors.bosses[b.index]:nullptr;
}
bool ScriptedMap::testBoss(const SourceBoss& b,const Call& c) const {
    const float hp=b.dead?0:b.controller.hp();
    switch(c.kind()) {
    case kind(4,0):return b.dead==(c.u8(8)!=0);
    case kind(4,1):return hp<b.controller.maxHp();
    case kind(4,2):return ev::compare(c.s8(8),hp/b.controller.maxHp(),c.f32(12));
    case kind(4,14):return ev::compare(c.s8(8),hp,float(c.i32(12)));
    case kind(4,6): {
        const auto* part=b.part(c.i32(8));
        return part && ev::compare(c.s8(16),part->damage.health(),float(c.i32(12)));
    }
    case kind(4,5):return b.hasEffect(uint32_t(c.i32(8)))==(c.u8(12)!=0);
    case kind(4,7):return b.placed()==(c.u8(8)!=0);
    case kind(4,8):return b.placed() && sourceBossEvent(b,kTaeState,c.i32(8))==(c.u8(12)!=0);
    case kind(4,9):return b.fighting()==(c.u8(8)==3);
    case kind(4,4):return (b.fighting() && b.controller.state()!=gameplay::AsylumDemonState::Standby)==(c.u8(12)!=0);
    default:return false;
    }
}
void ScriptedMap::actBoss(SourceBoss& b,const Call& c) {
    auto& A=s_.map->actors;
    if(b.gone)return;
    switch(c.kind()) {
    case kind(2004,1):enableSourceBoss(b,c.u8(4));return;
    case kind(2004,4):b.paid|=!c.u8(4);killSourceBoss(&A,b);return;
    case kind(2004,5):showSourceBoss(&A,b,c.u8(4));return;
    case kind(2004,6): {
        const uint32_t clip=ev::bossRequestClip(c.i32(4));
        if(clip && !ev::bossHears(clip,b.plainClip(b.actor.clipState().anim_id)))return;
        if(!clip || forceSourceBoss(&A,b,clip,false)<=0)logOnce(uint32_t(c.i32(4)),"a boss has no clip for request");
        return;
    }
    case kind(2004,9): {
        // Rests in the standby clip, or in its plain idle; `cancel` is how a waiting one leaves a standby.
        const bool rested=b.standby!=0,waits=b.prop || b.controller.state()==gameplay::AsylumDemonState::Standby;
        b.standby=c.i32(4)>=0 && b.actor.hasClip(uint32_t(c.i32(4)))?uint32_t(c.i32(4)):0;
        if(rested && !b.standby && waits && c.i32(12)>=0)forceSourceBoss(&A,b,uint32_t(c.i32(12)),false);
        return;
    }
    case kind(2004,8):b.addEffect(uint32_t(c.i32(4)));return;
    case kind(2004,21):b.removeEffect(uint32_t(c.i32(4)));return;
    case kind(2004,13):if(const auto* r=data_.region(c.i32(4))){b.nest=at(r->position);b.nest_set=true;}return;
    case kind(2004,43):haltSourceBoss(b);return;
    case kind(2004,15):b.invincible=c.u8(4);return;
    case kind(2004,17):if(c.u8(8)<b.event_request.size())b.event_request[c.u8(8)]=c.i32(4);return;
    case kind(2004,32):if(c.u8(8)<b.event_request.size())b.event_request[c.u8(8)]=c.i32(4)+flagsOn(c.i32(12),c.i32(16));return;
    case kind(2004,18):b.ai.setEventPoint(uint32_t(c.i32(4)));return;
    case kind(2004,12):b.immortal=c.u8(4);return;
    case kind(2004,33):b.bearer=boss(c.i32(4));return;
    case kind(2004,20):if(!b.prop){b.ai.replan();b.controller.replanSource();}return;
    case kind(2004,22): {
        gameplay::PartDamageProfile p{float(c.i32(8)),c.u8(20)?0.f:c.f32(12),c.f32(16)};
        if(!b.createPart(c.s16(4),uint8_t(c.s16(6)),p))logOnce(uint32_t(c.s16(4)),"no room for boss part");
        return;
    }
    case kind(2004,26): {
        // Bit 31 is nobody's: without it a model whose last part goes would draw all of them again.
        const uint32_t seen=A.world.displayMask(b.actor.handle()),now=seen?seen|1u<<31:~0u,bit=1u<<(c.u8(4)&15);
        A.world.setDisplayMask(b.actor.handle(),c.u8(5)==0?now&~bit:c.u8(5)==1?now|bit:now^bit);
        return;
    }
    case kind(2009,4):scaleSourceBoss(b,helpersPresent(&A));return;
    case kind(2004,27):b.setBodies(c.u8(4),c.u8(5)==0);return;
    default:return;
    }
}
void ScriptedMap::showBar(const Call& c) {
    SourceBoss* b=boss(c.i32(4));
    if(!b || b->gone)return;
    b->bar=c.u8(0) && !b->dead?c.s16(8):-1;
    const char* name=data_.message(dsf::kEventNameText+c.s16(10));
    b->title=name?name:"";
}
// The first track the script can start while a boss is alive.
int32_t ScriptedMap::firstMusic() const {
    const auto& A=s_.map->actors;
    bool alive=false;
    for(int i=0;i<A.boss_count;++i)alive|=A.bosses[i].thinks && !A.bosses[i].gone;
    for(uint32_t i=0;alive && i<machine_.count();++i) {
        if(machine_.verdict(i)!=ev::Verdict::Runs && machine_.verdict(i)!=ev::Verdict::Partial)continue;
        for(uint32_t n=0;n<data_.events[data_.starts[i].row].count;++n) {
            Call c;machine_.fetch(i,n,&c);
            if(c.kind()==kind(2010,3) && c.u8(4) && !s_.map->ambientSound(c.i32(0)))return c.i32(0);
        }
    }
    return 0;
}
void ScriptedMap::dismissHelpers() { for(Sign& s:signs_)if(s.here)s.leave=kVictorySeconds; }
void ScriptedMap::rewardBoss(uint32_t area) {
    const auto* row=gameplay::map_encounter::boss(area);
    if(!row){logOnce(area,"no reward known for");return;}
    if(SourceBoss* b=boss(int32_t(area)))b->bar=-1;
    s_.persistent->progression.addSouls(row->souls);
    save_=true;
    dismissHelpers();
    if(s_.ui)s_.ui->postMessage("VICTORY ACHIEVED",kVictorySeconds);
    logf("event script: boss %lu won, souls=%lu",(unsigned long)area,(unsigned long)row->souls);
}
// The clip that takes the player through a boss's fog wall turns off their collision (TAE flag 19). Here the wall gives
// way until the clip is over and they stand clear of it.
void ScriptedMap::walkThrough(int object) {
    if(passing_>=0 && passing_!=object){objects_[passing_].passing=false;refresh(uint32_t(passing_));}
    passing_=object;
    objects_[object].passing=true;refresh(uint32_t(object));
}
void ScriptedMap::updatePassage() {
    if(passing_<0)return;
    const auto& player=*s_.player;
    if(player.state()==gameplay::CharacterState::Acting && player.health()>0)return;
    const auto& o=data_.objects[uint32_t(passing_)];
    const auto *a=data_.dummy(o,201),*b=data_.dummy(o,202);
    if(a && b) {
        const Vec3 from=dummyPoint(o,*a),way=dummyPoint(o,*b)-from,gap=player.position()-from;
        const float n=way.x*way.x+way.z*way.z,along=n>0?(gap.x*way.x+gap.z*way.z)/n:-1;
        const float across=n>0?std::fabs(gap.x*way.z-gap.z*way.x)/std::sqrt(n):0;
        if(along>=0 && along<=1 && across<player.settings().radius+kWallDepth)return;
    }
    objects_[passing_].passing=false;refresh(uint32_t(passing_));passing_=-1;
}

// The death of a large creature that is no boss of the game: what an ordinary enemy gives, once.
void ScriptedMap::rewardWildBosses() {
    auto& A=s_.map->actors;
    for(int i=0;i<A.boss_count;++i) {
        SourceBoss& b=A.bosses[i];
        if(!b.wild || b.gone || b.paid || !b.actor.active() || !(b.dead || b.controller.hp()<=0))continue;
        const Vec3 ground=b.actor.feet();
        auto& progression=s_.persistent->progression;
        const uint32_t souls=progression.defeatEnemy(b.npc->key,&ground);
        b.paid=progression.enemyDefeated(b.npc->key);
        if(!b.paid){logOnce(b.npc->key,"no room for the death of");continue;}  // no souls either: asked again next frame
        logf("event script: %s is dead, souls=%lu",b.npc->model,(unsigned long)souls);
        save_=true;
    }
}

// --- Spawners --------------------------------------------------------------------------------
// Native 0x34A8A0 and 0x34AA20 (SHA-256 7316a495...).
int ScriptedMap::spawnerOf(int32_t entity) const {
    const auto* roster=gameplay::map_encounter::active();
    for(uint32_t i=0;roster && entity>0 && i<roster->spawner_count;++i)if(roster->spawners[i].entity==entity)return int(i);
    return -1;
}
float ScriptedMap::between(float least,float most) { return least+(most-least)*float(random()&0xffff)/65535.f; }
void ScriptedMap::resetSpawners() {
    const auto* roster=gameplay::map_encounter::active();
    auto& A=s_.map->actors;
    for(uint32_t i=0;roster && i<roster->spawner_count;++i) {
        const auto& row=roster->spawners[i];Spawner& s=spawners_[i];
        s.due=false;s.place=0;s.left=row.limit;
        s.check=between(1,2);s.wait=between(row.least_wait,row.most_wait);
        // Those it has yet to bring: a rest or a death has put everyone it brought before back at their own places.
        for(uint32_t k=row.initial;k<row.key_count;++k)
            for(int n=0;n<character_count_;++n)if(A.actors[n].progression_key==row.keys[k])setPresent(A.actors[n],characters_[n],false);
    }
}
void ScriptedMap::updateSpawners(float dt) {
    const auto* roster=gameplay::map_encounter::active();
    if(!roster || !roster->spawner_count)return;
    auto& A=s_.map->actors;
    for(uint32_t i=0;i<roster->spawner_count;++i) {
        const auto& row=roster->spawners[i];Spawner& s=spawners_[i];
        const bool look=!s.due && (s.check-=dt)<=0,come=s.due && s.on && s.left && (s.wait-=dt)<=0;
        if(!look && !come)continue;
        int pool[32];uint32_t living=0,known=0;           // of the actors, or -1 - of the bosses
        const auto there=[&](int n){return n<0?A.bosses[-1-n].placed() && !A.bosses[-1-n].dead:A.actors[n].visit_enabled && !A.actors[n].dead;};
        for(uint32_t k=0;k<row.key_count;++k) {
            int who=kNobody;
            for(int n=0;n<character_count_ && who==kNobody;++n)if(A.actors[n].progression_key==row.keys[k])who=n;
            for(int n=0;n<A.boss_count && who==kNobody;++n)if(A.bosses[n].npc->key==row.keys[k] && !A.bosses[n].gone)who=-1-n;
            if(who!=kNobody){living+=there(who);pool[known++]=who;}
        }
        if(look){s.check=between(1,2);s.due=living<known && living<row.most;continue;}
        s.due=false;s.wait=between(row.least_wait,row.most_wait);
        uint32_t coming=std::min(row.least_new+random()%(row.most_new-row.least_new+1),row.most-std::min(row.most,living));
        for(;coming && s.left;--coming) {
            s.place=uint8_t((s.place+1)%row.place_count);
            const float* room=row.places[s.place];
            const Vec3 place(room[0],room[1],room[2]);
            bool taken=false;int next=kNobody;float farthest=-1;
            for(uint32_t k=0;k<known;++k) {
                const int n=pool[k];
                const Vec3 p=n<0?A.bosses[-1-n].actor.feet():feet(A.actors[n]),gap=p-place,far=p-s_.player->position();
                const bool present=n<0?A.bosses[-1-n].present:A.actors[n].visit_enabled;
                if(there(n))taken|=gap.x*gap.x+gap.z*gap.z<room[4]*room[4] && gap.y+.1f>=0 && gap.y+.1f<=room[5];
                else if(const float d=present?dot(far,far):1e30f;d>farthest){farthest=d;next=n;} // absent ones first
            }
            if(taken || next==kNobody)continue;
            if(next<0) {
                SourceBoss& b=A.bosses[-1-next];
                reviveSourceBoss(&A,b,place,room[3]);
                if(s.left>0)--s.left;
                logf("event script: spawner %ld brings %lu, %ld left",(long)row.entity,(unsigned long)b.npc->key,(long)s.left);
                continue;
            }
            Actor& a=A.actors[next];
            s_.persistent->progression.beginLife(a.progression_key);
            reviveActor(&A,next);
            Character& c=characters_[next];
            c.touched=true;c.forced=c.looping=c.falling=false;
            this->place(a,c,place,room[3]);apply(a,c);
            if(s.left>0)--s.left;
            logf("event script: spawner %ld brings %s, %ld left",(long)row.entity,A.world.name(a.ch),(long)s.left);
        }
    }
}

// --- Items -----------------------------------------------------------------------------------
bool ScriptedMap::award(uint32_t lot) {
    const bool given=awardLot(s_.persistent->progression,s_.ui,lot);
    save_|=given;
    return given;
}
bool ScriptedMap::presentAtHand() const {
    float nearest=kTreasureReachSquared;
    for(const Present& gift:presents_) {
        const float place[3]={gift.at.x,gift.at.y,gift.at.z};
        if(gift.lot && treasureNearer(s_.player->position(),place,&nearest))return true;
    }
    return false;
}
void ScriptedMap::updateTreasures() {
    if(busy_ || !canPillage(*s_.player))return;
    int best=-1;float nearest=kTreasureReachSquared;
    for(Present& gift:presents_) {
        const float place[3]={gift.at.x,gift.at.y,gift.at.z};
        if(!gift.lot || !treasureNearer(s_.player->position(),place,&nearest))continue;
        if(offer(kPillageCorpse) && award(gift.lot)){setFlag(gift.trade,false);gift={};}
        return;
    }
    for(uint32_t i=0;i<data_.treasures.count;++i) {
        if(treasureLeft(i) && treasureNearer(s_.player->position(),data_.treasures[i].position,&nearest))best=int(i);
    }
    if(best<0 || !offer(data_.treasures[uint32_t(best)].flags&dsf::kEventTreasureChest?kPillageChest:kPillageCorpse))return;
    bool taken=true;
    for(uint32_t lot:data_.treasures[uint32_t(best)].lots)if(lot)taken&=award(lot);
    if(taken)treasures_[best]|=kTaken;
}

// --- The crow's nest -------------------------------------------------------------------------
// The original's player drops an item there; this port has no dropping, so he picks one from a list. What the crow does not
// want stays with him.
void ScriptedMap::showNest() {
    const auto& state=s_.persistent->progression;
    ui::ServiceSnapshot list;
    if(nest_.open) {
        list=ui::serviceWindow("The nest",nest_.cursor.index,gameplay::spareItems(state,0,nullptr,0));
        std::snprintf(list.empty,sizeof(list.empty),"Nothing to leave");
        std::snprintf(list.pick,sizeof(list.pick),"Leave");
        gameplay::SpareItem spare[ui::ServiceSnapshot::kRows];
        gameplay::spareItems(state,list.first,spare,list.rows);
        for(unsigned r=0;r<list.rows;++r) {
            list.row[r].item=ui::itemOfKey(spare[r].key);
            std::snprintf(list.row[r].value,sizeof(list.row[r].value),"%lu",(unsigned long)spare[r].count);
        }
    }
    s_.ui->setService(list);
}
void ScriptedMap::nestAction(const ui::UIAction& a) {
    using Type=ui::UIActionType;
    if(!nest_.open || !s_.ui)return;
    const auto& state=s_.persistent->progression;
    if(a.type==Type::ServiceBack)nest_.open=false;
    else if(a.type==Type::ServiceMove) {
        const int page=ui::ServiceSnapshot::kRows;
        nest_.cursor.move(a.slot==ui::kServiceUp?-1:a.slot==ui::kServiceDown?1:a.slot==ui::kServicePageUp?-page:page,
                          gameplay::spareItems(state,0,nullptr,0));
    } else if(a.type==Type::ServicePick) {
        const auto& shown=s_.ui->model().service;
        // A tap on another row selects it first, as in the other menus.
        if(a.slot!=shown.cursor)nest_.cursor.index=unsigned(shown.first)+a.slot;
        else if(gameplay::SpareItem spare;gameplay::spareItems(state,nest_.cursor.index,&spare,1)>nest_.cursor.index) {
            nest_.chosen=spare.key;nest_.open=false;
        }
    } else return;
    showNest();
}
void ScriptedMap::bringPresent(const Call& c) {
    const auto* r=data_.region(c.i32(4));
    const uint32_t trade=uint32_t(c.i32(8));
    Present* free=nullptr;
    for(Present& gift:presents_) {
        if(gift.lot && gift.trade==trade)return;
        if(!gift.lot && !free)free=&gift;
    }
    if(!free)return;
    // They would lie in one point: each a little further round the middle.
    const float turn=2.4f*float(free-presents_);
    *free={uint32_t(c.i32(0)),trade,at(r->position)+Vec3(.3f*std::sin(turn),0,.3f*std::cos(turn))};
    gameplay::SurfaceHit hit;
    if(s_.collision && s_.collision->ground(free->at+Vec3(0,1,0),3.f,&hit))free->at.y=hit.point.y;
}

// --- Helpers ---------------------------------------------------------------------------------
void ScriptedMap::placeSign(const Call& c) {
    const auto* r=data_.region(c.i32(8));
    const int32_t entity=c.i32(4);
    Sign* free=nullptr;
    for(Sign& s:signs_) {
        if(s.entity==entity){free=&s;break;}
        if(!s.entity && !free)free=&s;
    }
    if(!r || !free){logOnce(uint32_t(entity),"no room for the sign of");return;}
    if(free->here)return;
    Sign s;
    s.entity=entity;s.called=uint32_t(c.i32(12));s.sent=uint32_t(c.i32(16));
    s.at=at(r->position);s.yaw=yawOfModel(ev::forward(*r));s.placed=true;
    gameplay::SurfaceHit hit;
    if(s_.collision && s_.collision->ground(s.at+Vec3(0,1,0),3.f,&hit))s.at.y=hit.point.y+.04f;
    *free=s;
    logf("event script: sign of entity=%ld at %.2f %.2f %.2f",(long)entity,s.at.x,s.at.y,s.at.z);
}
// Only a human sees it.
bool ScriptedMap::signOnOffer(const Sign& s) const {
    return s.placed && !s.here && s_.persistent->progression.human() && helpersPresent(&s_.map->actors)<kMaxHelpers;
}
void ScriptedMap::sendHome(Sign& s) {
    Character* script=nullptr;
    if(Actor* a=character(s.entity,&script))setPresent(*a,*script,false);
    s.here=false;s.leave=0;
}
void ScriptedMap::updateSigns(float dt) {
    sign_wait_=std::fmax(0.f,sign_wait_-dt);
    auto& A=s_.map->actors;
    for(Sign& s:signs_) {
        Character* script=nullptr;
        if(s.here) {
            Actor* a=character(s.entity,&script);
            if(!a){s.here=false;continue;}
            if(a->dead && s.leave<=0) {
                const int clip=A.anim.clip(A.world.animation(a->ch));
                s.leave=.1f+(a->dormant || clip<0?0:A.models[a->model].data.anims[clip].duration);
            }
            if(s.leave<=0 || (s.leave-=dt)>0)continue;
            setFlag(s.sent,true);
            logf("event script: helper entity=%ld went home (%s)",(long)s.entity,a->dead?"killed":"the boss is dead");
            sendHome(s);
            continue;
        }
        if(sign_wait_>0 || !signOnOffer(s))continue;
        const Vec3 gap=s_.player->position()-s.at;
        if(gap.x*gap.x+gap.z*gap.z>=kSignReach*kSignReach || std::fabs(gap.y)>=kSignReach || !offer(kSignPrompt))continue;
        Actor* a=character(s.entity,&script);
        if(!a)continue;
        s.placed=false;s.here=true;sign_wait_=kSignWait;
        setFlag(s.called,true);
        message(kSummoning);
        a->dead=false;a->react=0;a->health=a->max_health;
        // A sign may lie closer to a rock than a body stands (the one below the butterfly's bridge).
        Vec3 at=s.at;gameplay::SurfaceHit floor;
        if(!s_.collision || !s_.collision->resolveCapsule(&at,kPersonRadius,kPersonHeight) ||
           !s_.collision->ground(at+Vec3(0,.5f,0),1.f,&floor))at=s.at;
        else at.y=floor.point.y;
        place(*a,*script,at,s.yaw);
        setPresent(*a,*script,true);
        logf("event script: helper entity=%ld called, HP=%.0f",(long)s.entity,a->health);
    }
}
// The original's rule for a helper at a rest is not known. Here they go home, and the sign is on offer again.
void ScriptedMap::forgetSigns(bool load) {
    sign_wait_=0;
    for(Sign& s:signs_) {
        if(!s.entity)continue;
        const bool again=!load && (s.placed || s.here || flag(s.sent));
        if(s.here)sendHome(s);
        if(load){s=Sign();continue;}
        setFlag(s.called,false);setFlag(s.sent,false);
        s.placed=again;
    }
}

// --- Objects ---------------------------------------------------------------------------------
void ScriptedMap::refresh(uint32_t i) {
    const Object& o=objects_[i];
    const bool here=o.present && !o.destroyed;
    s_.map->actors.world.setVisible(o.ch,here);
    if(o.part>=0)s_.map->world.setPartEnabled(uint32_t(o.part),here && o.solid && !o.passing);
    if(o.lift)for(uint32_t k=0;k<data_.lifts.count;++k)if(data_.lifts[k].object==i)placeLift(k);
}
float ScriptedMap::play(uint32_t i,int id,bool loop,bool at_end) {
    Object& o=objects_[i];auto& A=s_.map->actors;
    const auto* clip=id<0?nullptr:data_.clip(data_.objects[i],id);
    if(!clip) {
        if(id>=0)logOnce(uint32_t(id),"an object lacks clip");
        return 0;
    }
    o.clip=int16_t(id);o.seconds=clip->seconds;o.time=at_end?clip->seconds:0;
    o.opens=clip->flags&dsf::kEventClipOpens;o.moving=!at_end;
    if((at_end || loop) && !o.fixed)o.solid=!o.opens;   // a loop is a pose it stays in: a bridge that begins on its side
    if(const AnimHandle h=A.world.animation(o.ch);A.anim.valid(h)) {
        AnimPlayParams p;p.loop=loop?AnimLoop::Loop:AnimLoop::Once;p.start_time=o.time;
        if(o.lift){p.speed=0;p.fade=0;}
        A.anim.play(h,A.anim.findClip(A.anim.modelOf(h),uint32_t(id)),p);
    }
    o.looping=loop;
    if(loop)o.moving=false;
    if(o.lift)poseLifts(i);
    refresh(i);
    return at_end?0:clip->seconds;
}
void ScriptedMap::updateObjects(float dt) {
    const auto& b=s_.map->breakables;
    for(uint32_t i=0;i<data_.objects.count;++i) {
        Object& o=objects_[i];
        if(o.breakable>=0 && b.on && !o.destroyed && b.system.broken(uint32_t(o.breakable))){o.destroyed=true;refresh(i);}
        if(!o.moving)continue;
        if(!o.lift)o.time+=dt;
        const bool solid=o.fixed || (o.opens?o.solid && o.time<o.seconds*kOpenAt:o.solid || o.time>=o.seconds);
        if(solid!=o.solid){o.solid=solid;refresh(i);}
        if(o.time>=o.seconds)o.moving=false;
    }
}
void ScriptedMap::destroy(uint32_t i) {
    Object& o=objects_[i];auto& b=s_.map->breakables;
    if(o.breakable>=0 && b.on)b.system.destroy(uint32_t(o.breakable));
    o.destroyed=true;refresh(i);
}
void ScriptedMap::restore(uint32_t i) {
    Object& o=objects_[i];auto& b=s_.map->breakables;
    if(o.breakable>=0 && b.on)b.system.restore(uint32_t(o.breakable));
    o.destroyed=false;refresh(i);
}

// --- Lifts -----------------------------------------------------------------------------------
void ScriptedMap::refuseLift(uint32_t k,const char* why) {
    // Left in its bind pose it would be an invisible floor or wall somewhere on its way.
    auto& world=s_.map->world;Lift& l=lifts_[k];
    if(l.part>=0 && !world.setPartEnabled(uint32_t(l.part),false))world.setVerticalOffset(uint32_t(l.part),kNowhere);
    l.part=-1;
    logf("event script: moving part %.16s: %s",data_.lifts[k].part,why);
}
void ScriptedMap::bindLifts() {
    auto& A=s_.map->actors;auto& world=s_.map->world;const CollisionData* coll=world.data();
    for(uint32_t k=0;k<data_.lifts.count;++k) {
        const auto& row=data_.lifts[k];Lift& l=lifts_[k];Object& o=objects_[row.object];
        for(uint32_t p=0;coll && p<coll->part_count && l.part<0;++p)
            if(!std::strncmp(coll->parts[p].name,row.part,sizeof(row.part)))l.part=int(p);
        const CharacterData* data=o.ch?A.world.modelData(A.world.model(o.ch)):nullptr;
        l.bone=data?findBone(*data,row.bone):-1;
        if(l.part<0 || l.bone<0){refuseLift(k,"no collision or no bone");continue;}
        o.lift=true;
        A.anim.setForcedLod(A.world.animation(o.ch),0); // the drawn floor follows the collision every frame
        const bool spins=row.flags&dsf::kEventLiftSpins;
        if(!spins && s_.map->col_query.broadPhase()==CollisionBroadPhase::Bvh &&
           !world.coversVerticalTravel(s_.map->coll_bvh,uint32_t(l.part),row.low,row.high))refuseLift(k,"collision.bvh misses its travel");
        else if(!world.bindVerticalPart(uint32_t(l.part)))refuseLift(k,"no free slot");
        if(!boneModel(*data,nullptr,l.bone,&l.rest)){l.bone=-1;continue;}
        for(const auto& d:data_.dummies)l.handle|=d.lift==int(k);
        l.now=l.rest;
        if(spins) {
            CharTransform t;const auto& place=data_.objects[row.object];
            t.position=at(place.position);std::memcpy(t.rotation,place.rotation,sizeof(t.rotation));
            l.axis=applyMat34(transformMatrix(t),Vec3(l.rest.m[0][3],l.rest.m[1][3],l.rest.m[2][3]));
        }
        for(uint32_t j=0;j<k && j<kPosedLifts && l.twin<0;++j)
            if(data_.lifts[j].object==row.object && lifts_[j].bone==l.bone)l.twin=int(j);
    }
    for(uint32_t k=0;k<data_.lifts.count;++k){lifts_[k].lo=Vec3(1e9f,1e9f,1e9f);lifts_[k].hi=Vec3(-1e9f,-1e9f,-1e9f);}
    for(uint32_t t=0;coll && data_.lifts.count && t<coll->triangle_count;++t) {
        const auto& tri=coll->triangles[t];
        if(!(world.partFlags(tri.part)&dsf::kCollPartDoor))continue;
        for(uint32_t k=0;k<data_.lifts.count;++k)if(lifts_[k].part==int(tri.part))
            for(const uint32_t v:tri.v) {
                const Vec3 p=vec3(coll->vertices+3*size_t(v));Vec3 lo=p,hi=p;
                if(data_.lifts[k].flags&dsf::kEventLiftSpins) {
                    const Vec3 a=lifts_[k].axis;const float r=std::hypot(p.x-a.x,p.z-a.z);
                    lo=Vec3(a.x-r,p.y,a.z-r);hi=Vec3(a.x+r,p.y,a.z+r);
                }
                lifts_[k].lo=vmin(lifts_[k].lo,lo);lifts_[k].hi=vmax(lifts_[k].hi,hi);
            }
    }
}
void ScriptedMap::placeLift(uint32_t k) {
    const Lift& l=lifts_[k];const Object& o=objects_[data_.lifts[k].object];auto& world=s_.map->world;
    if(l.part<0)return;
    const bool here=o.present && !o.destroyed && l.closed;
    if(here && data_.lifts[k].flags&dsf::kEventLiftSpins)world.setPartTurn(uint32_t(l.part),l.axis.x,l.axis.z,l.sine,l.cosine,l.height);
    else world.setVerticalOffset(uint32_t(l.part),here?l.height:kNowhere);
}
// Every moving part of the object where its clip has it now.
void ScriptedMap::poseLifts(uint32_t i) {
    auto& A=s_.map->actors;const Object& o=objects_[i];
    const CharacterData* data=o.ch?A.world.modelData(A.world.model(o.ch)):nullptr;
    const int clip=o.clip>=0?A.anim.findClip(A.anim.modelOf(A.world.animation(o.ch)),uint32_t(o.clip)):-1;
    LocalTq pose[kMaxPlatformTracks];  // one sample for all floors of the object: the wheel of Blighttown has a dozen
    if(!data || (clip>=0 && !sampleObject(*data,clip,o.time,pose)))return;
    Mat34 posed[kPosedLifts];uint32_t valid=0;
    for(uint32_t k=0;k<data_.lifts.count;++k) {
        const auto& row=data_.lifts[k];Lift& l=lifts_[k];
        if(row.object!=i || l.bone<0)continue;
        const Mat34& rest=l.rest;Mat34 now;
        if(l.twin>=0) {
            if(!(valid&1u<<l.twin))continue;
            now=posed[l.twin];
        } else {
            if(!boneModel(*data,clip>=0?pose:nullptr,l.bone,&now))continue;
            if(k<kPosedLifts){posed[k]=now;valid|=1u<<k;}
        }
        l.now=now;
        l.height=std::clamp(now.m[1][3]-rest.m[1][3],row.low,row.high);
        if(row.flags&dsf::kEventLiftGate) {
            const float dx=now.m[0][3]-rest.m[0][3],dz=now.m[2][3]-rest.m[2][3];
            float trace=0;
            for(int r=0;r<3;++r)for(int c=0;c<3;++c)trace+=now.m[r][c]*rest.m[r][c];
            // A lever is no wall to whoever pushes it round.
            l.closed=dx*dx+dz*dz<=kGateSlide*kGateSlide && (trace-1)*.5f>=kGateTurn && !(l.handle && o.time<o.seconds);
        }
        if(row.flags&dsf::kEventLiftSpins) {
            // now = turn * rest: the first row of the turn, about y.
            const float c=now.m[0][0]*rest.m[0][0]+now.m[0][1]*rest.m[0][1]+now.m[0][2]*rest.m[0][2];
            const float s=now.m[0][0]*rest.m[2][0]+now.m[0][1]*rest.m[2][1]+now.m[0][2]*rest.m[2][2],n=std::hypot(c,s);
            if(n>.5f){l.cosine=c/n;l.sine=s/n;}
        }
        if(row.flags&dsf::kEventLiftBelt)l.closed=(row.flags&dsf::kEventLiftTurned?-now.m[1][1]:now.m[1][1])>kBeltLevel;
    }
}
Vec3 ScriptedMap::moveLifts(float dt,float* turn) {
    Vec3 carried(0,0,0);
    if(!data_.lifts.count || !lifts_ || !(dt>0))return carried;
    auto& A=s_.map->actors;
    int floor=-1;
    GroundHit ground;
    CollisionFilter solid;solid.accept=gameplay::PlayerCollisionLayers::accept;solid.user=&s_.map->player_collision_layers;
    const Vec3 feet=s_.player->position();
    bool above=false; // a floor of a lift lies where the ground query looks
    for(uint32_t k=0;k<data_.lifts.count && !above;++k) {
        const Lift& l=lifts_[k];constexpr float slack=.05f;
        if(l.part<0 || feet.x<l.lo.x-slack || feet.x>l.hi.x+slack || feet.z<l.lo.z-slack || feet.z>l.hi.z+slack)continue;
        const float y=s_.map->world.verticalOffset(uint32_t(l.part)),reach=kFootReach+slack;
        above=feet.y+reach>=l.lo.y+y && feet.y-reach<=l.hi.y+y;
    }
    if(above && s_.player->grounded() && s_.player->health()>0 && s_.map->col_query.groundQuery(feet,kFootReach,kFootReach,0,solid,&ground))
        for(uint32_t k=0;k<data_.lifts.count;++k)if(lifts_[k].part==int(ground.surface.part))floor=int(k);
    for(uint32_t i=0;i<data_.objects.count;++i) {
        Object& o=objects_[i];
        if(!o.lift || !(o.moving || o.looping) || o.clip<0)continue;
        o.time+=dt;
        if(o.looping && o.seconds>0)o.time=std::fmod(o.time,o.seconds);
        o.time=std::min(o.time,o.seconds);
        // Nobody can stand on a far one or see it (draw distance 45 m); its floors catch up when somebody comes near.
        const Vec3 gap=at(data_.objects[i].position)-s_.player->position();
        if(o.looping && gap.x*gap.x+gap.z*gap.z>kFarLoop*kFarLoop)continue;
        const Lift before=floor>=0?lifts_[floor]:Lift();
        A.anim.seek(A.world.animation(o.ch),o.time);
        poseLifts(i);
        for(uint32_t k=0;k<data_.lifts.count;++k)if(data_.lifts[k].object==i)placeLift(k);
        if(floor>=0 && data_.lifts[floor].object==i) {
            const Lift& l=lifts_[floor];
            carried.y+=l.height-before.height;
            if(data_.lifts[floor].flags&dsf::kEventLiftSpins) {
                const float c=l.cosine*before.cosine+l.sine*before.sine,s=l.sine*before.cosine-l.cosine*before.sine;
                const float x=feet.x-l.axis.x,z=feet.z-l.axis.z;
                carried.x+=c*x+s*z-x;carried.z+=c*z-s*x-z;
                if(turn)*turn+=std::atan2(s,c);
            }
        }
    }
    return carried;
}

// --- ObjActs ---------------------------------------------------------------------------------
bool ScriptedMap::approach(const dsf::EventObjAct& act,int side,ev::Approach* out) const {
    const auto& o=data_.objects[act.object];
    const bool door=actKind(act)==dsf::kEventActDoor;
    if(side && !door)return false;
    const auto* d=data_.dummy(o,act.dummy+(door && !side));
    if(!d)return false;
    const Vec3 f=dummyForward(o,*d);
    out->at=out->stand=dummyPoint(o,*d);
    out->ahead=door || !(act.flags&dsf::kEventActMoves);
    out->facing=out->ahead?f*-1.f:f;
    if(!door)return true;
    if(const auto* place=data_.dummy(o,act.dummy+(side?20:21)))out->stand=dummyPoint(o,*place);
    return true;
}
bool ScriptedMap::playerHas(uint32_t effect) const {
    if(effect==kMaggotLight && s_.persistent->progression.equipped(gameplay::EquipmentSlot::Head)==kSunlightMaggot)return true;
    for(const auto slot:{gameplay::EquipmentSlot::Ring1,gameplay::EquipmentSlot::Ring2})
        if(const auto* r=gameplay::loadout_source::ring(s_.persistent->progression.equipped(slot));r && r->supported && r->effect==effect)return true;
    return s_.persistent->player_.effects().running(effect) || (unseenBy(effect)>0 && s_.map->actors.player_unseen>0) ||
           (effect==kAtOpenSide && open_side_>0);
}
bool ScriptedMap::qualified(const dsf::EventObjAct& act) const {
    if(act.pass_flag && flag(act.pass_flag))return true;
    const auto met=[&](int type,int32_t id) {
        return type==0 || (type==1 && s_.persistent->progression.has(uint32_t(id))) || (type==2 && playerHas(uint32_t(id)));
    };
    const int first=act.types&15,second=act.types>>4;
    return met(first,act.requirement) || (second && met(second,act.alternate));
}
void ScriptedMap::updateActs() {
    if(busy_)return;
    const ev::Stance who=stance();
    int best=-1,from=0;float nearest=1e9f;ev::Approach chosen{};
    for(uint32_t i=0;i<data_.acts.count;++i) {
        const auto& act=data_.acts[i];const Object& o=objects_[act.object];
        if(!acts_[i].enabled || acts_[i].used || !o.present || o.destroyed || o.moving)continue;
        const Vec3 gap=at(data_.objects[act.object].position)-who.feet;
        const float reach=act.distance+kActionSlack;
        if(gap.x*gap.x+gap.z*gap.z>64.f)continue;   // the largest act object is a gate a few metres wide
        for(int side=0;side<2;++side) {
            ev::Approach a;
            if(!approach(act,side,&a) || !ev::atObject(who,a,reach,act.player_angle,act.object_angle))continue;
            const float d=length(a.at-who.feet);
            if(d<nearest){nearest=d;best=int(i);from=side;chosen=a;}
        }
    }
    if(best<0 || !offer(data_.acts[uint32_t(best)].prompt))return;
    if(qualified(data_.acts[uint32_t(best)]))perform(uint32_t(best),from,chosen);
    else message(data_.acts[uint32_t(best)].failed);
}
void ScriptedMap::perform(uint32_t i,int side,const ev::Approach& a) {
    const auto& act=data_.acts[i];auto& player=*s_.player;auto& A=s_.map->actors;
    const uint32_t id=act.player_clip>0?uint32_t(act.player_clip+(side?2:0)):0;
    gameplay::CharacterController::ActionClip clip;
    if(A.player_model>=0 && id && actionClip(playerView(&A),id,&clip)) {
        const Vec3 feet=player.position();
        if(!player.startAction(clip,act.flags&dsf::kEventActMoves?Vec3(a.stand.x,feet.y,a.stand.z):feet,yawOfPlayer(a.facing)))return;
    } else if(id)logOnce(id,"the player lacks clip");
    performed(i,side);
}
// What an ObjAct does once somebody has begun it: the player, or a script by itself (2005[05]).
void ScriptedMap::performed(uint32_t i,int side) {
    const auto& act=data_.acts[i];
    const auto kind=actKind(act);
    acts_[i].performed=performed_=true;
    acts_[i].used=kind==dsf::kEventActDoor;
    if(act.map_flag && kind!=dsf::kEventActOnce)setFlag(act.map_flag,kind==dsf::kEventActDoor || !flag(act.map_flag));
    play(act.object,act.object_clip,false,false);
    logf("event script: ObjAct id=%ld param=%ld side=%d object=%.16s",(long)act.id,(long)act.param,side,
         data_.objects[act.object].part);
}
// `param`: an ObjActParam row, -1 for every ObjAct of the object; `which`: the n-th of those, -1 for all.
void ScriptedMap::switchActs(int32_t entity,int32_t param,int32_t which,bool on) {
    const int o=data_.object(entity);
    int32_t n=0;
    for(uint32_t i=0;o>=0 && i<data_.acts.count;++i) {
        if(data_.acts[i].object!=uint32_t(o) || (param>=0 && data_.acts[i].param!=param))continue;
        if(which>=0 && n++!=which)continue;
        acts_[i].enabled=on;
        if(on)acts_[i].used=false;
    }
}
} // namespace ds::runtime
