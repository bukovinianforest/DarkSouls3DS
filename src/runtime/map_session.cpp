#include "map_session.h"
#include "actor_integration.h"
#include "app/linear_phase_log.h"
namespace ds::runtime {
using namespace ds::app;
void MapSession::releaseRemoObjects() {
        for(auto& slot:remo_objects) {
            if(slot.handle) {
                actors.world.setExternalSkinMatrices(slot.handle,nullptr,0);
                actors.world.setTransform(slot.handle,slot.original_transform);
                actors.world.setVisible(slot.handle,slot.original_visible);
            }
            free(slot.skin);slot.skin=nullptr;slot.handle=CharHandle();slot.playback.shutdown();
        }
    }

void MapSession::shutdown() {
    if(!lifecycle_.owned())return;
    uint32_t actor_gpu=0;
    for(int i=0;i<actors.model_count;++i)actor_gpu+=actors.models[i].gpu.gpu_bytes;
    logf("map resources: stage=before-release map=%s models=%d actor_gpu=%lu scene_meta=%lu collision=%lu geometry=%lu textures=%lu",
         map_id_,actors.model_count,(unsigned long)actor_gpu,(unsigned long)scene.data().meta_size,
         (unsigned long)coll.size,(unsigned long)renderer_.geometryBytes(),(unsigned long)renderer_.textures().residentBytes());
    auto allocator=[&](const char* stage){const auto s=observeLinearMemory();const auto aligned=observeLinearMemory(128);
        const auto heap=mallinfo();
        logf("linear allocator: stage=%s map=%s complete=%u free=%lu largest16=%lu live_bytes=%lu allocations=%lu errors=%lu heap=%lu arena_free=%lu VRAM_free=%lu largest128=%lu complete128=%u",
            stage,map_id_,unsigned(s.complete),(unsigned long)s.free,(unsigned long)s.largest,
            (unsigned long)s.live_bytes,(unsigned long)s.live_allocations,(unsigned long)s.errors,
            (unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)vramSpaceFree(),
            (unsigned long)aligned.largest,unsigned(aligned.complete));};
    logf("combat overlap trace: retained=%lu omitted=%lu capacity=128",
        (unsigned long)actors.overlap_records,(unsigned long)actors.overlap_omitted);
    allocator("before-map-release");
    logf("world texture storage: map=%s VRAM_loads=%lu linear_fallbacks=%lu VRAM_free=%lu",
        map_id_,(unsigned long)renderer_.textures().vramLoads(),(unsigned long)renderer_.textures().vramFallbacks(),(unsigned long)vramSpaceFree());
    const auto& textures=renderer_.textures();
    logf("texture import recovery: map=%s retained=%lu overwritten=%lu",map_id_,
        (unsigned long)textures.importRecoveryCount(),(unsigned long)textures.importRecoveryOverwritten());
    for(uint32_t i=0;i<textures.importRecoveryCount();++i){const auto& r=textures.importRecovery(i);
        logf("texture import attempt: map=%s id=%lu file_bytes=%lu malloc_refusals=%lu last_request=%lu caller=%lx recovered=%u",
            map_id_,(unsigned long)r.id,(unsigned long)r.file_bytes,(unsigned long)r.malloc_refusals,
            (unsigned long)r.last_request,(unsigned long)r.caller,unsigned(r.recovered));}
    {const auto st=textures.importStats();
    logf("texture import refusals: map=%s observed=%lu attempted=%lu in_frame=%lu retries=%lu recovered=%lu max_recovery_frames=%lu pending=%lu oldest_frames=%lu required_refs=%lu terminal=%lu events=%lu overwritten=%lu",
        map_id_,(unsigned long)st.refusals_observed,(unsigned long)st.refusals_attempted,
        (unsigned long)st.refusals_in_frame,(unsigned long)st.retries,
        (unsigned long)st.recovered,(unsigned long)st.max_recovery,(unsigned long)st.pending,(unsigned long)st.oldest_pending,
        (unsigned long)scene.requiredTexturesPending(),(unsigned long)st.terminal,
        (unsigned long)textures.refusalEventCount(),(unsigned long)textures.refusalEventsOverwritten());}
    for(uint32_t i=0;i<textures.refusalEventCount();++i){const auto& e=textures.refusalEvent(i);
        logf("texture import refusal: map=%s id=%lu frame=%lu reason=%u request=%lu largest=%lu observed=%u pending=%lu attempts=%u",
            map_id_,(unsigned long)e.id,(unsigned long)e.frame,unsigned(e.reason),(unsigned long)e.request,
            (unsigned long)e.largest,unsigned(e.observed),(unsigned long)e.pending,unsigned(e.attempts));}
    lifecycle_.shutdown(*this);
    allocator("after-map-release");
    logLinearPhase(LinearPhase::Released,map_id_,true);
    // Flush bounded evidence only after quiescence/release, via the existing async logger.
    const auto& waits=renderer_.geometryWaits();
    logf("geometry readiness waits: map=%s count=%lu retained=%lu overwritten=%lu classes=%lu overflow=%lu unresolved=%lu trace_bytes=%lu capacity_skips=%lu",
        map_id_,(unsigned long)(waits.count()+waits.overwritten()),(unsigned long)waits.count(),(unsigned long)waits.overwritten(),
        (unsigned long)waits.classesCount(),(unsigned long)waits.classOverflow(),(unsigned long)waits.unresolved(),
        (unsigned long)sizeof(GeometryAllocationTrace),(unsigned long)renderer_.geometryCapacitySkips());
    for(uint32_t i=0;i<waits.classesCount();++i){const auto& c=waits.failureClass(i);const auto& first=c.first;
        logf("geometry readiness class: map=%s cell=%lu lod=%ld waits=%lu first_frame=%lu last_frame=%lu request=%lu deferred=%lu free=%lu largest16=%lu complete=%u allocated_frame=%lu ready_frame=%lu max_allocate_delay=%lu max_ready_delay=%lu resolved=%lu pending=%u gpu_waits=%lu pressure_waits=%lu cancelled=%lu cancel_reason=%lu max_cancel_delay=%lu",
            map_id_,(unsigned long)first.cell,(long)first.lod,(unsigned long)c.count,(unsigned long)first.frame,(unsigned long)c.last.frame,
            (unsigned long)first.requested,(unsigned long)first.deferred,(unsigned long)first.linear_free,(unsigned long)first.largest,unsigned(first.complete),
            (unsigned long)c.allocated_frame,(unsigned long)c.ready_frame,(unsigned long)c.max_allocate_delay,(unsigned long)c.max_ready_delay,
            (unsigned long)c.resolved,unsigned(c.pending),(unsigned long)c.gpu_waits,(unsigned long)c.pressure_waits,
            (unsigned long)c.cancelled,(unsigned long)c.cancel_reason,(unsigned long)c.max_cancel_delay);
    }
    const auto& trace=renderer_.resources();
    logf("resource timeline: map=%s retained=%lu overwritten=%lu bytes=%u tick_hz=%llu largest_per_event=not_sampled allocator_snapshot=independent_ledger geometry_alignment=16 texture_alignment=library-defined",
        map_id_,(unsigned long)trace.count(),(unsigned long)trace.overwritten(),unsigned(sizeof(ResourceTrace)),
        (unsigned long long)SYSCLOCK_ARM11);
    for(unsigned owner=0;owner<2;++owner) {
        const auto& t=trace.totals(ResourceOwner(owner));
        logf("resource totals: map=%s owner=%u live=%lu deferred=%lu peak_payload=%lu allocations=%lu frees=%lu failures=%lu",
            map_id_,owner,(unsigned long)t.live,(unsigned long)t.deferred,(unsigned long)t.peak,
            (unsigned long)t.allocations,(unsigned long)t.frees,(unsigned long)t.failures);
    }
    for(uint32_t i=0;i<trace.count();++i) {
        const auto& e=trace.at(i);
        logf("resource event: map=%s serial=%lu frame=%lu tick=%llu owner=%u op=%u id=%lu lod=%d ptr=%lx bytes=%lu free=%lu live=%lu deferred=%lu",
            map_id_,(unsigned long)e.serial,(unsigned long)e.frame,(unsigned long long)e.tick,unsigned(e.owner),unsigned(e.op),
            (unsigned long)e.id,int(e.lod),(unsigned long)e.address,(unsigned long)e.size,(unsigned long)e.linear_free,
            (unsigned long)e.live,(unsigned long)e.deferred);
    }
    logf("map resources: stage=after-release map=%s models=%d scene_open=%u scene_meta=%u collision=%u bvh=%u "
         "query=%u nav_polys=%lu lua_bytes=%lu geometry=%lu textures=%lu",
         map_id_,actors.model_count,unsigned(scene.isOpen()),unsigned(scene.data().meta!=nullptr),unsigned(coll.data!=nullptr),
         unsigned(coll_bvh.data!=nullptr),unsigned(col_query.valid()),(unsigned long)navmesh.polyCount(),
         (unsigned long)actors.original_ai.memoryBytes(),(unsigned long)renderer_.geometryBytes(),
         (unsigned long)renderer_.textures().residentBytes());
}
void MapSession::waitForGpu() { renderer_.waitIdle(); }
void MapSession::releaseSurfaces() { actors.strikes=nullptr;strikes.bind(nullptr);surfaces.shutdown(); }
void MapSession::closeMusic() {
    boss_music.shutdown(); music_streamer.shutdown();
    if(music_streamer.workerJoined()){freeAmbience(&boss_music_data);freeAmbience(&gargoyle_music_data);}
    music_track=0;script_music=script_track=script_music_failed=0;
    logf("map teardown: music joined=%u result=%ld",unsigned(music_streamer.workerJoined()),(long)music_streamer.lastJoinResult());
}
// After the sound bank and the ambience: the places with a short loop, as loud against the ambient regions as the data
// say, and what the event script has switched before the sounds were there. `sample_block`: bytes a streamed bank plays from.
void MapSession::startSoundPlaces(float ambience_master,uint32_t sample_block) {
    if(ambience.place_count) {
        SoundPlacesConfig config;
        config.gain=ambience_master/AudioConfig().master;
        // A playing wave stays in the block of a streamed bank: most of it is left to everything else.
        if(sound_bank.info && (sound_bank.info->flags&dsf::kSoundBankStreamed))config.sample_bytes=sample_block/8*3;
        const bool ready=sound_places.init(&audio,&sound_bank,&ambience,config);
        logf("sound places: %lu %s, %lu without a sound, at most %lu at once in %lu KiB",(unsigned long)ambience.place_count,
             ready?"ready":"unavailable",(unsigned long)sound_places.unknown(),(unsigned long)SoundPlaces::kLoops,
             (unsigned long)(config.sample_bytes/1024));
    }
    for(uint32_t i=0;i<silent_sound_count;++i)switchSound(silent_sounds[i],false);
    if(script_music && ambientSound(script_music))script_music=0;
}
// Whether a region or a place of the map has this entity (music does not).
bool MapSession::ambientSound(int32_t entity) const {
    for(uint32_t i=0;ambience.entities && i<ambience.emitter_count;++i)if(ambience.entities[i]==entity)return true;
    for(uint32_t i=0;i<ambience.place_count;++i)if(ambience.places[i].entity==entity)return true;
    return false;
}
// The event script switches a sound; false: not one of the regions and places loaded now.
bool MapSession::switchSound(int32_t entity,bool on) {
    uint32_t at=0;
    while(at<silent_sound_count && silent_sounds[at]!=entity)++at;
    if(on && at<silent_sound_count)silent_sounds[at]=silent_sounds[--silent_sound_count];
    else if(!on && at==silent_sound_count) {
        if(at<kSilentSounds)silent_sounds[silent_sound_count++]=entity;
        else logf("event script: no room to keep sound %ld switched off",(long)entity);
    }
    for(uint32_t i=0;ambience.entities && i<ambience.emitter_count;++i)
        if(ambience.entities[i]==entity)amb.setEmitterEnabled(i,on);
    for(uint32_t i=0;i<ambience.place_count;++i)
        if(ambience.places[i].entity==entity)sound_places.setEnabled(i,on);
    return ambientSound(entity);
}
void MapSession::closeAmbience() {
    sound_places.shutdown(); amb.shutdown(); streamer.shutdown();
    if(streamer.workerJoined())freeAmbience(&ambience);
    logf("map teardown: ambience joined=%u result=%ld",unsigned(streamer.workerJoined()),(long)streamer.lastJoinResult());
}
void MapSession::closeSound() {
    // The overlay first: its reader stops before the block can go, and it detaches while the base bank is
    // still uploaded (a re-upload or release() would free the overlay block too). A block still draining
    // is freed by sound_backend.shutdown() (release); the bank's metadata is a member, valid until then.
    gargoyle_sounds.close();
    audio.shutdown(); sound_backend.shutdown(); freeSoundBank(&sound_bank);
    coating_audio={};coating_sound=0;
}
void MapSession::releaseCinematics() {
    crow_transfer.shutdown(cameras);
    renderer_.freeCharacter(&crow_gpu);freeCharacter(&crow_data);
    for(auto& m:story_stage.models){renderer_.freeCharacter(&m.gpu);freeCharacter(&m.data);}
    story_stage.model_count=story_stage.moved_count=0;
    renderer_.freeCharacter(&crow_nest_gpu);freeCharacter(&crow_nest_data);
    renderer_.freeCharacter(&bell_cinematic_gpu);freeCharacter(&bell_cinematic_data);
    free(remo_actor_skin); remo_actor_skin = nullptr;
    for (ExtraRemoActor& slot : extra_remo_actors) {
        free(slot.skin); slot.skin=nullptr; slot.playback.shutdown();
    }
    remo_actor_playback.shutdown(); opening_sound_cues.reset(); releaseRemoObjects();
}
void MapSession::releaseActors() {
    logf("world object owner release phase=%u active=%u",unsigned(source_object_action.phase()),unsigned(source_object_action.active()));
    source_object_action.load(false);source_object_hint=false;
    logf("chest owner release active=%u door=%d",unsigned(chest_event.active()),chest_event.door());
    chest_event.clear();chest_loot_hint=-1;
    if (actors_acquired_) freeActors(&actors, &renderer_);
    actors_acquired_ = false;
    // Controllers and callbacks no longer run after CharacterWorld/animation shutdown.
    actors.original_ai.shutdown();
}
void MapSession::releaseLighting() {
    renderer_.setWorldLighting(nullptr);
    renderer_.setSourceTone(SourceTone());
    renderer_.setFogOverride(nullptr, nullptr); lighting.shutdown(); freeLighting(&light_data);
}
void MapSession::releaseFrameDiagnostics() {
    prof.shutdown();
    linearFree(profiler_linear);profiler_linear=nullptr;
    if(draw_list_linear){linearFree(dl.items);dl=DrawList();draw_list_linear=false;}
    else Scene::freeDrawList(&dl);
}
void MapSession::closeScene() { releaseBreakables(); scene.close(); }
void MapSession::releaseBreakables() {
    auto& b=breakables;
    b.cache.stop(&renderer_);  // the GPU is idle here (waitForGpu ran first in the teardown)
    b.piles.shutdown();
    b.system.shutdown();
    if(actors.breakables==&b.system)actors.breakables=nullptr;
    if(b.cell_first || b.on)scene.setBreakableMask(nullptr,0,nullptr,nullptr,nullptr);
    std::free(b.cell_first);std::free(b.run_order);std::free(b.hide);std::free(b.skin);std::free(b.merged);
    freeBreakables(&b.table);
    b.cell_first=b.run_order=nullptr;b.hide=nullptr;b.skin=nullptr;b.bits=nullptr;b.merged=nullptr;b.scripted_first=0xFFFFFFFFu;
    b.hide_count=b.skin_bones=b.broken=0;
    for(auto& r:b.treasure_record)r=-1;
    b.on=b.debris=b.skin_logged=b.sound_logged=false;
    breakable_treasure_hint=-1;
}
void MapSession::stopReader() { reader.stop();logf("map teardown: reader joined=%u result=%ld async=%u",
    unsigned(reader.workerJoined()),(long)reader.lastJoinResult(),unsigned(async)); }
void MapSession::detachSpatial() {
    player_passage.clear(); // cancel only the owned action before borrowed queries disappear
    const auto camera_bytes=adjacent_camera.residentBytes();
    adjacent_camera.shutdown();
    if(camera_bytes)logf("merchant camera released: normal=%lu remaining=%lu",
        (unsigned long)camera_bytes,(unsigned long)adjacent_camera.residentBytes());
    nav_query.shutdown(); navmesh.shutdown(); cameras.shutdown(); col_query.shutdown();
    player_window.shutdown(); camera_window.shutdown();
}
void MapSession::releaseCollision() {
    player_passage.clear();
    fog_barriers.clear();
    gargoyle_barriers.clear();
    player_collision_layers.clear();
    actors.sight=nullptr; sight.clear();
    freeCollisionBvh(&coll_bvh); world.shutdown(); freeCollision(&coll);
}
void MapSession::unbindRenderer() { renderer_.unbindScene(); }
} // namespace ds::runtime
