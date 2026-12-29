#include "talk_module.h"
#include "scripted_map.h"
#include "runtime/bonfire_ui.h"
#include "runtime/game_runtime.h"
#include "runtime/source_boss.h"
#include "gameplay/progression/talk_geometry.h"
#include <cmath>
#include <cstdio>
#include <new>
#include <sys/stat.h>
namespace ds::runtime {
using namespace ds::app;
using gameplay::events::TalkView;
namespace {
constexpr float kSavePause=2.f;    // seconds between saves of flags the script sets
constexpr uint8_t kActionPack=99;  // chars/c0000/wp_a99.dsa: the player's clips only this map uses (map_actions.py)
// On a hand-written map only its speakers and the doors one pulls ask for them, and its memory is short: held near one
// of them alone.
constexpr float kActionPackNear=15.f,kActionPackFar=20.f,kDoorPackNear=8.f,kDoorPackFar=10.f;
bool hasActionPack(const char* map_dir) {
    char path[224];
    if(std::snprintf(path,sizeof(path),"%s/chars/c0000/wp_a%u.dsa",map_dir,unsigned(kActionPack))>=int(sizeof(path)))return false;
    struct stat info;
    return stat(path,&info)==0;
}
// A speaking place without a body (a c1000 of the original) has a negative actor number.
constexpr int anchorActor(int anchor) { return -1-anchor; }
// A large creature (source_boss.h) speaks as an actor above every ordinary one.
constexpr int bossActor(int boss) { return kMaxActors+boss; }
}
TalkModule::~TalkModule() { delete map_; }

// --- The event script --------------------------------------------------------------------------
void TalkModule::loadScript(GameRuntime& rt) {
    delete map_;map_=nullptr;
    auto& map=session(rt);auto& A=map.actors;
    A.people=false;A.people_away_count=0;A.script_object_count=0;
    const uint32_t id=world_maps::id(config(rt).map);
    const bool people=world_maps::hasModule(id); // of a hand-written map
    if(people && !(config(rt).chars && config(rt).original_ai))return;
    map_=new(std::nothrow) ScriptedMap;
    if(!map_){logf("event script: no memory");return;}
    if(!map_->load(id,map.map_dir)){delete map_;map_=nullptr;return;}
    action_pack_=hasActionPack(map.map_dir);by_speaker_=people;
    if(!people)holdActionPack(rt,true);
    if(!people || !attach(rt))return;
    A.people=true;
    A.people_away_count=map_->away(A.people_away,Actors::kMaxAway);
    for(const auto& row:map_->data().objects)
        if(row.flags&dsf::kEventObjectActor && A.script_object_count<Actors::kMaxScriptObjects)
            std::memcpy(A.script_objects[A.script_object_count++],row.part,sizeof(row.part));
    logf("event script: %d people are away",A.people_away_count);
}
bool TalkModule::attach(GameRuntime& rt) {
    if(map_)map_->attach({&session(rt),&persistentSession(rt),&playerCharacter(rt),uiReady(rt)?&dualScreen(rt):nullptr,&collision(rt)});
    return map_!=nullptr;
}
void TalkModule::placeScript(GameRuntime& rt) {
    // The people of a hand-written map come with its roster; without it that map keeps its own few.
    const bool nobody=world_maps::hasModule(world_maps::id(config(rt).map)) && !session(rt).actors.people;
    if(attach(rt) && (nobody || !map_->bind())){delete map_;map_=nullptr;}
    addSpeakers(rt);
}
void TalkModule::addSpeakers(GameRuntime& rt) {
    const auto* roster=gameplay::map_encounter::loaded();
    if(!map_ && session(rt).actors.people)return;
    if(!roster || !(roster->speaker_count || roster->anchor_count) || !loadTalk(rt))return;
    auto& map=session(rt);auto& A=map.actors;
    map.npc_talk.useFlags(map_);
    for(uint32_t s=0;s<roster->speaker_count;++s) {
        const auto& speaker=roster->speakers[s];
        int actor=0;
        while(actor<A.actor_count && A.actors[actor].progression_key!=speaker.key)++actor;
        if(actor<A.actor_count)addSpeaker(rt,actor,speaker.talk,speaker.name);
        else {
            int boss=0;
            while(boss<A.boss_count && A.bosses[boss].npc->key!=speaker.key)++boss;
            const bool added=boss<A.boss_count && !A.bosses[boss].gone && map.npc_talk.add(speaker.talk,bossActor(boss),speaker.name);
            if(added)map.npc_talk.struck(map.npc_talk.count()-1,A.bosses[boss].player_hits);
            logf("speaker key=%lu talk=t%lu: %s",(unsigned long)speaker.key,(unsigned long)speaker.talk,added?"a large creature":"nobody");
        }
    }
    for(uint32_t i=0;i<roster->anchor_count;++i) {
        const auto& anchor=roster->anchors[i];
        const bool added=map.npc_talk.add(anchor.talk,anchorActor(int(i)),anchor.name);
        logf("speaking place talk=t%lu script=%u",(unsigned long)anchor.talk,unsigned(added));
    }
}
void TalkModule::settleScript(GameRuntime& rt) {
    if(!attach(rt))return;
    map_->settle();
    if(map_->takeSaveRequest())saveProgression(rt,false);
}
void TalkModule::restScript(GameRuntime& rt) {
    if(uiReady(rt))closeTalk(rt);
    if(attach(rt))map_->rest();
}
void TalkModule::reloadScript(GameRuntime& rt) {
    if(attach(rt))map_->reload();
    session(rt).npc_talk.restart(uiReady(rt)?&dualScreen(rt):nullptr);
}
void TalkModule::dropScript(GameRuntime& rt) {
    holdActionPack(rt,false);
    session(rt).script_hint=nullptr;
    session(rt).npc_talk.reset();
    delete map_;map_=nullptr;
}
void TalkModule::holdActionPack(GameRuntime& rt,bool hold) {
    hold=hold && action_pack_;
    if(hold==pinned_)return;
    auto& packs=session(rt).actors.weapon_packs;
    if(hold)packs.pin(kActionPack);else packs.unpin(kActionPack);
    pinned_=hold;
}
bool TalkModule::busy(GameRuntime& rt) {
    auto& player=playerCharacter(rt);const auto& A=session(rt).actors;const auto state=player.state();
    return dualScreen(rt).menuOpen() || dualScreen(rt).dialogueActive() || !player.grounded() || player.health()<=0 ||
           (state!=CharacterState::Idle && state!=CharacterState::Moving && state!=CharacterState::Running) || playerUsingItem(rt) ||
           A.bonfire_hint>=0 || A.enemy_loot_hint>=0;
}
bool TalkModule::playScene(GameRuntime& rt) {
    uint32_t scene=map_ ? map_->takeScene() : 0;
    if(!scene)scene=told_;
    told_=0;
    return scene && beginStoryScene(rt,scene);
}
bool TalkModule::atOpenSide(GameRuntime&) { return map_ && map_->atOpenSide(); }
void TalkModule::updateScript(GameRuntime& rt,RuntimeFrame& frame,bool busy) {
    if(by_speaker_)holdActionPack(rt,session(rt).talk_distance<(pinned_?kActionPackFar:kActionPackNear) ||
        session(rt).actors.doors.pullDistance(playerCharacter(rt).position())<(pinned_?kDoorPackFar:kDoorPackNear));
    if(map_->update(frame.dt,(frame.down&KEY_A)!=0,busy)) {
        frame.down&=~(KEY_A|KEY_R|KEY_Y|KEY_B);
        combatInput(rt).clear();
    }
    auto& menu=session(rt).bonfire_menu;    // the altar's list: event 11800200 takes the souls, then clears the flag again
    if(menu.offering()) {
        using Menu=gameplay::BonfireMenu;
        if(menu.takeOffering())map_->setFlag(Menu::kOffering,true);
        else if(!map_->flag(Menu::kOffering)) {
            menu.offered(map_->flag(Menu::kAllGiven),playerCharacter(rt));
            showBonfireMenu(dualScreen(rt),menu,persistentSession(rt).progression);
        }
    }
    if(const uint32_t spawn=map_->takeRespawnPoint()) {
        setRespawnPoint(rt,spawn);
        persistentSession(rt).progression.markPlayerStateChanged(); // the save holds it
        saveProgression(rt,false);
    }
    ScriptedMap::Travel travel;
    if(map_->takeTravel(&travel))sendPlayer(rt,travel.map,travel.position,travel.yaw,travel.scene);
    save_wait_-=frame.dt;
    if(save_wait_<=0 && map_->takeSaveRequest()){saveProgression(rt,false);save_wait_=kSavePause;}
}

// --- Speech ------------------------------------------------------------------------------------
bool TalkModule::loadTalk(GameRuntime& rt) {
    auto& map=session(rt);
    char path[256];
    std::snprintf(path,sizeof(path),"%s/talk.dtk",map.map_dir);
    const auto e=map.npc_talk.load(path);
    logf("talk scripts: %s %s",path,loadErrorString(e));
    return e==LoadError::None;
}
bool TalkModule::addSpeaker(GameRuntime& rt,int actor,uint32_t talk,const char* name) {
    auto& map=session(rt);
    const bool added=map.npc_talk.add(talk,actor,name);
    if(added)map.npc_talk.struck(map.npc_talk.count()-1,map.actors.actors[actor].player_hits);
    logf("speaker entity=%ld talk=t%lu actor=%d script=%u",(long)map.actors.actors[actor].entity_id,(unsigned long)talk,actor,unsigned(added));
    return added;
}
bool TalkModule::addBystander(GameRuntime& rt,uint32_t entity,uint32_t talk,const char* name) {
    auto& map=session(rt);auto& A=map.actors;
    for(int i=0;i<A.actor_count;++i) {
        auto& a=A.actors[i];
        if(uint32_t(a.entity_id)!=entity)continue;
        a.interaction_only=true;a.engaged=true;a.can_attack=false;
        A.combat.setEnabled(a.combat,false);
        const auto& data=A.models[a.model].data;
        // The converter writes the placement's animation alone; each wake of a sleeping model plays it again.
        a.clip=data.anim_count?0:-1;
        if(a.clip>=0)a.standby=int32_t(data.anims[0].id);
        if(a.clip>=0 && a.ch) {
            AnimPlayParams p;p.loop=AnimLoop::Loop;
            A.anim.play(A.world.animation(a.ch),a.clip,p);
        }
        return addSpeaker(rt,i,talk,name);
    }
    logf("speaker entity=%lu talk=t%lu: no actor",(unsigned long)entity,(unsigned long)talk);
    return false;
}
void TalkModule::closeTalk(GameRuntime& rt) {
    auto& talk=session(rt).npc_talk;
    if(talk.active())talk.close(dualScreen(rt));
    finishTalk(rt);
}
void TalkModule::updateTalk(GameRuntime& rt,RuntimeFrame& f) {
    auto& map=session(rt);auto& talk=map.npc_talk;auto& A=map.actors;
    if(!talk.count())return;
    auto& ui=dualScreen(rt);auto& player=playerCharacter(rt);
    const bool alive=player.health()>0 && player.state()!=CharacterState::Dead;
    if(talk.active() && !alive)talk.close(ui);
    // The player can begin to talk when standing free, as with every other interaction.
    const bool free=alive && uiReady(rt) && !ui.menuOpen() && !ui.dialogueActive() && player.grounded() &&
        (player.state()==CharacterState::Idle || player.moving()) && A.door_hint<0 && A.ladder_hint<0 && A.bonfire_hint<0;
    const int offered=free?talk.offered():-1;
    map.talk_hint=offered>=0;
    if(offered>=0 && (f.down&KEY_A)) {
        talk.talkTo(offered);
        f.down&=~KEY_A;f.held=0;f.cp.dx=f.cp.dy=0;combatInput(rt).clear();
    }
    TalkView views[NpcTalk::kMaxSpeakers];
    for(unsigned i=0;i<talk.count();++i) {
        TalkView& v=views[i];
        CharTransform at;
        v.player_dead=!alive;v.player_moves=player.moving();
        v.player_attacks=A.attack.swing>=0;
        v.player_health=player.maxHealth()>0?100.f*player.health()/player.maxHealth():0;
        const auto see=[&](const Vec3& place) {
            const auto where=TalkGeometry::sample(player.position(),place,player.yaw());
            if(where.valid){v.distance=where.distance;v.angle=where.metric;v.height=player.position().y-place.y;}
            else v.disabled=true;
        };
        if(talk.actor(i)<0) {
            const auto& place=gameplay::map_encounter::loaded()->anchors[-1-talk.actor(i)];
            v.health=100;see(vec3(place.position));
            continue;
        }
        if(talk.actor(i)>=kMaxActors) {
            const auto& b=A.bosses[talk.actor(i)-kMaxActors];
            v.dead=b.dead || b.controller.hp()<=0;v.disabled=!b.placed() || !A.world.visible(b.actor.handle());
            v.health=100.f*b.controller.hp()/b.controller.maxHp();
            v.attacked=talk.struck(i,b.player_hits);
            if(!v.disabled)see(b.actor.feet());
            continue;
        }
        const auto& a=A.actors[talk.actor(i)];
        v.dead=a.dead || a.health<=0;
        v.disabled=!a.visit_enabled || !a.ch || !A.world.visible(a.ch) || !A.world.getTransform(a.ch,&at);
        v.health=a.max_health>0?100.f*a.health/a.max_health:0;
        v.attacked=talk.struck(i,a.player_hits);
        if(!v.disabled)see(at.position);
    }
    map.talk_distance=1e9f;
    for(unsigned i=0;i<talk.count();++i)map.talk_distance=std::fmin(map.talk_distance,views[i].distance);
    talk.update(views,persistentSession(rt).progression,ui,f.dt);
    finishTalk(rt);
}
bool TalkModule::talkAction(GameRuntime& rt,const ds::ui::UIAction& action) {
    auto& talk=session(rt).npc_talk;
    if(!talk.action(action,persistentSession(rt).progression,dualScreen(rt)))return false;
    finishTalk(rt);
    return true;
}
void TalkModule::finishTalk(GameRuntime& rt) {
    auto& talk=session(rt).npc_talk;auto& persistent=persistentSession(rt);
    uint32_t voice=0;
    if(talk.takeVoice(&voice)) {
        if(voice)persistent.finite_audio.play(voice);else persistent.finite_audio.stop();
    }
    if(talk.takeImproved())improvedEquipment(rt);
    if(talk.takeChange())saveProgression(rt,false);
}
} // namespace ds::runtime
