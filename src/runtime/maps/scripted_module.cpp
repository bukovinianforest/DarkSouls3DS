#include "scripted_module.h"
#include "runtime/game_runtime.h"
#include "runtime/source_boss.h"
#include "scripted_map.h"
#include <cstdio>
namespace ds::runtime {
using namespace ds::app;
namespace { constexpr uint32_t kSceneEffect=0x80000000u; }      // map_effects.bin: a scene lights it (story_scene.py)
bool ScriptedModule::uiAction(GameRuntime& rt,const ds::ui::UIAction& action) {
    if(!attach(rt))return false;
    if(map_->nestOpen()){map_->nestAction(action);return true;}
    return talkAction(rt,action);
}
int32_t ScriptedModule::firstMusic(GameRuntime& rt) { return attach(rt)?map_->firstMusic():0; }
void ScriptedModule::interaction(GameRuntime& rt,RuntimeFrame& frame) {
    if(!attach(rt))return;
    if(gamePaused(rt)){map_->pauseHint();return;}
    updateTalk(rt,frame);
    updateScript(rt,frame,busy(rt));
}
void ScriptedModule::beforeNpcUpdate(GameRuntime& rt,RuntimeFrame& frame) {
    auto& A=session(rt).actors;
    if(!A.boss_count)return;
    const uint64_t started=ticks();
    updateSourceBossesBefore(&A,playerCharacter(rt),session(rt).navmesh,session(rt).nav_query,playerUsingItem(rt),frame.combat_dt);
    frame.boss_ms+=msSince(started);
}
void ScriptedModule::afterBossUpdate(GameRuntime& rt,RuntimeFrame& frame) {
    auto& map=session(rt);
    if(!map.actors.boss_count)return;
    const uint64_t started=ticks();
    updateSourceBossesAfter(&map.actors,playerCharacter(rt),map.col_query,map.fall_triggers);
    frame.boss_ms+=msSince(started);
}
void ScriptedModule::beforePlayerSteps(GameRuntime& rt,RuntimeFrame&,float dt) {
    if(!attach(rt))return;
    float turn=0;
    const Vec3 carried=map_->moveLifts(dt,&turn);
    if(carried.x==0 && carried.y==0 && carried.z==0 && turn==0)return;
    playerCharacter(rt).carry(carried,turn);
    followCamera(rt).translate(carried);
}
bool ScriptedModule::ladderOpen(GameRuntime&,const Vec3& foot,bool registered) {
    return registered || (map_ && map_->ladderOpen(foot));
}
void ScriptedModule::prepareVisuals(GameRuntime& rt,RuntimeFrame& frame) {
    if(!map_)return;
    map_->fogGates(&frame.fog_gates);
    map_->treasures(frame.eye,&frame.treasures);
    auto& effects=session(rt).surfaces.effects();
    const auto& data=effects.data();
    const auto& scenes=session(rt).crow_transfer;
    for(uint32_t i=0;i<data.placed_count;++i) {
        const auto& p=data.placed[i];
        if(!p.entity)continue;
        Vec3 at=vec3(p.position);
        if(p.entity&kSceneEffect) {
            const bool lit=scenes.active() && scenes.telling() &&
                scenes.story().effect(scenes.cutIndex(),scenes.time(),p.entity,&at);
            effects.put(i,!lit);
            if(lit)effects.move(i,at);
            continue;
        }
        const bool shown=map_->effectShown(p,data.books[p.book].source,&at);
        effects.put(i,!shown);
        if(shown && p.dummy)effects.move(i,at);
    }
}
void ScriptedModule::afterGameplayFrame(GameRuntime& rt,const Vec3&) {
    if(!map_)return;
    if(playScene(rt))return;
    if(map_->storyEnded()) {
        // The game goes on to its next cycle here and clears these two; there is none, so the save stays as Gwyn's
        // death left it and either end can be chosen again.
        for(const uint32_t end:{20u,21u})map_->setFlag(end,false);
        persistentSession(rt).story_ended_=true;
    }
}

// --- Boss music ------------------------------------------------------------------------------
bool GameRuntime::openScriptMusic(int32_t entity) {
    map_.script_track=0;
    map_.boss_music.shutdown();map_.music_streamer.shutdown();
    char path[256];
    LoadError error=LoadError::None;
    std::snprintf(path,sizeof(path),"%s/music_%ld.dsb",map_.map_dir,(long)entity);
    if(map_.music_streamer.workerJoined()) {
        freeAmbience(&map_.boss_music_data);
        error=loadAmbience(path,&map_.boss_music_data);
        if(error==LoadError::None && openMusicTrack(map_.boss_music_data,map_.boss_music_data.emitters[0].sound_id)) {
            map_.script_track=entity;
            logf("source music %s: entity %ld ready, channels 22/23, source gain %.3f",cfg.map,(long)entity,
                 map_.boss_music_data.emitters[0].volume);
            return true;
        }
    }
    map_.script_music_failed=entity;
    logf("source music %s: entity %ld unavailable (%s, %s)",cfg.map,(long)entity,loadErrorString(error),path);
    return false;
}
void GameRuntime::selectScriptMusic() {
    const int32_t want=map_.script_music;
    if(want && want!=map_.script_track && want!=map_.script_music_failed && !map_.boss_music.playing())openScriptMusic(want);
}
CharHandle ScriptedModule::objectNamed(GameRuntime&,const char* part) { return script() ? script()->objectNamed(part) : CharHandle(); }
} // namespace ds::runtime
