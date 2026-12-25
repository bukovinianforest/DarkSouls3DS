#include "game_runtime.h"
#include "gameplay/progression/parish_bell_source.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::beginCrowTransfer(bool arrival) {
    return beginCrowScene(arrival?100225:180125);
}
bool GameRuntime::beginCrowScene(uint32_t scene) {
    renderer.waitIdle();
    renderer.beginFrame();renderer.drawFade(1.0f);renderer.endFrame();renderer.waitIdle();
    // A crow camera replaces the gameplay view. Release its streamed geometry
    // before loading the pose cache: total free linear RAM can be sufficient
    // while those blobs leave no contiguous space for a 3.9/5.4 MB DCA file.
    // unloadAll retains scene metadata, collision, actors and progression.
    const uint32_t previous_geometry=map_.scene.geometryBytes();
    map_.scene.unloadAll();
    renderer.waitIdle(); // SceneBackend defers GPU buffer/texture releases.
    logf("crow preparation: reclaimed_geometry=%lu linear_free=%lu normal_used=%lu",
         (unsigned long)previous_geometry,(unsigned long)linearSpaceFree(),
         (unsigned long)mallinfo().uordblks);
    char directory[224],path[256];
    // Cutscene 100100 (Parish bell): the cinematic bell o1303 takes the crow's place.
    const bool bell=scene==gameplay::parish_bell_source::kCutscene;
    // The far cuts of a scene as pre-rendered frames, when its pack is installed: textures before the pose cache.
    if(!cfg.dev_prerender)openCinematicVideo(scene);
    CharacterData& cinematic_data=bell ? map_.bell_cinematic_data : map_.crow_data;
    CharacterGpu& cinematic_gpu=bell ? map_.bell_cinematic_gpu : map_.crow_gpu;
    const char* cinematic=bell ? "o1303" : "c3510";
    snprintf(directory,sizeof(directory),"%s/cinematics/%s",map_.map_dir,cinematic);
    snprintf(path,sizeof(path),"%s/c3510.dsa",directory);
    const CharacterData* crest=nullptr;
    for(int i=0;i<map_.actors.model_count;++i)
        if(!strcmp(map_.actors.models[i].name,"n6270"))crest=&map_.actors.models[i].data;
    bool nest_ready=true;
    const char* failed_stage="player binding";
    LoadError load_error=LoadError::None;
    if(scene==180130) {
        snprintf(path,sizeof(path),"%s/cinematics/o8550/o8550.dsa",map_.map_dir);
        char textures[224];snprintf(textures,sizeof(textures),"%s/cinematics/o8550",map_.map_dir);
        failed_stage="nest DSA";
        load_error=loadCharacter(path,&map_.crow_nest_data);
        nest_ready=load_error==LoadError::None;
        if(nest_ready) {failed_stage="nest GPU";nest_ready=renderer.loadCharacter(map_.crow_nest_data,textures,&map_.crow_nest_gpu);}
    }
    snprintf(path,sizeof(path),"%s/%s.dsa",directory,cinematic);
    bool ready=game_mode && map_.actors.player_model>=0 && nest_ready;
    if(ready) {failed_stage=bell?"bell DSA":"crow DSA";load_error=loadCharacter(path,&cinematic_data);ready=load_error==LoadError::None;}
    if(ready) {failed_stage=bell?"bell GPU":"crow GPU";ready=renderer.loadCharacter(cinematic_data,directory,&cinematic_gpu);}
    if(ready) {failed_stage="source playback";ready=bell ?
        map_.crow_transfer.startBell(map_.map_dir,&map_.actors.models[map_.actors.player_model].data,&cinematic_data,map_.cameras) :
        map_.crow_transfer.startScene(map_.map_dir,scene,
        &map_.actors.models[map_.actors.player_model].data,&map_.crow_data,crest,map_.cameras,
        scene==180130?&map_.crow_nest_data:nullptr);}
    if(!ready) {
        logf("crow scene=%lu unavailable stage=%s load_error=%u: %s; source state retained",
             (unsigned long)scene,failed_stage,unsigned(load_error),map_.crow_transfer.error());
        closeCinematicVideo();
        map_.crow_transfer.shutdown(map_.cameras);renderer.freeCharacter(&map_.crow_gpu);freeCharacter(&map_.crow_data);
        renderer.freeCharacter(&map_.crow_nest_gpu);freeCharacter(&map_.crow_nest_data);
        renderer.freeCharacter(&map_.bell_cinematic_gpu);freeCharacter(&map_.bell_cinematic_data);
        // A rejected destination must still leave the current map drawable.
        follow.reset(player.position(),player.yaw(),&cameraCollision());preloadMap();fade_in=kFadeIn;
        return false;
    }
    paused=false;opening_handoff=false;fixed_clock.reset();combat_input.clear();releaseLock(LockLoss::Reset);
    pending_roll=pending_jump=b_tracking=b_jump_press=false;bow_aim.reset();ui.clearDialogue();
    map_.actors.sound_count=0;
    logf("crow scene=%lu start cut=%lu duration=%.3f pose_bytes=%lu crow_gpu=%lu bell_gpu=%lu; gameplay suspended",
         (unsigned long)map_.crow_transfer.scene(),(unsigned long)map_.crow_transfer.cut(),map_.crow_transfer.duration(),
         (unsigned long)map_.crow_transfer.residentBytes(),(unsigned long)map_.crow_gpu.gpu_bytes,
         (unsigned long)map_.bell_cinematic_gpu.gpu_bytes);
    logf("crow memory scene=%lu normal_used=%lu linear_free=%lu vram_free=%lu nest_gpu=%lu player_checkpoint=%lu",
         (unsigned long)scene,(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree(),
         (unsigned long)vramSpaceFree(),(unsigned long)map_.crow_nest_gpu.gpu_bytes,(unsigned long)active_respawn_entity);
    // Same current-view streaming preloader; no second map or cinematic rendering pipeline.
    preloadMap();frame_start=ticks();
    return true;
}
void GameRuntime::finishCrowTransfer() {
    const uint32_t scene=map_.crow_transfer.scene();
    const bool completed=map_.crow_transfer.state()==CrowTransfer::State::Finished;
    logf("crow scene=%lu finish status=%u reason=%s",(unsigned long)map_.crow_transfer.scene(),
         unsigned(map_.crow_transfer.state()),map_.crow_transfer.error());
    renderer.waitIdle();
    closeCinematicVideo();
    for(uint32_t voice=0;voice<map_.sound_backend.voiceCount();++voice)map_.sound_backend.stop(voice);
    map_.audio.update();
    map_.crow_transfer.shutdown(map_.cameras);renderer.freeCharacter(&map_.crow_gpu);freeCharacter(&map_.crow_data);
    renderer.freeCharacter(&map_.crow_nest_gpu);freeCharacter(&map_.crow_nest_data);
    renderer.freeCharacter(&map_.bell_cinematic_gpu);freeCharacter(&map_.bell_cinematic_data);
    logf("crow released scene=%lu pose_bytes=%lu crow_gpu=%lu nest_gpu=%lu normal_used=%lu linear_free=%lu",
         (unsigned long)scene,(unsigned long)map_.crow_transfer.residentBytes(),(unsigned long)map_.crow_gpu.gpu_bytes,
         (unsigned long)map_.crow_nest_gpu.gpu_bytes,(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    map_.scfg.geometry_budget=gameplayGeometryBudget();
    fixed_clock.reset();combat_input.clear();frame_start=ticks();
    if(scene==180125 || scene==100230 || scene==180126) {
        map_.crow_nest.abort(player);
        if(completed) {
            saveProgression(true);persistent_.map_transfer_before_=persistent_.progression;
            persistent_.crow_return_arrival_=scene==180125?100225:scene==100230?180130:100226;
            const char* destination=world_maps::name(scene==100230?world_maps::Asylum:world_maps::Firelink);
            const uint32_t region=scene==180125?1022960:scene==100230?1812110:1022121;
            if(maps_ && persistent_.player_.canTravel() &&
               maps_->requestTransition(destination,region,player.position(),player.yaw())) {
                logf("crow return: source transport queued scene=%lu destination=%s region=%lu checkpoint=%lu",
                     (unsigned long)scene,destination,(unsigned long)region,(unsigned long)active_respawn_entity);
                return;
            }
            persistent_.crow_return_arrival_=0;
        }
        follow.reset(player.position(),player.yaw(),&cameraCollision());preloadMap();fade_in=kFadeIn;
        logf("crow return: departure failed; progression and departure anchor preserved");return;
    }
    if(scene==gameplay::parish_bell_source::kCutscene) {
        // EMEVD 11010700 plays 100100 with PlayCutscene (no player move): gameplay resumes where it was.
        follow.reset(player.position(),player.yaw(),&cameraCollision());preloadMap();fade_in=kFadeIn;
        logf("Parish bell cutscene %lu finished completed=%u position=(%.4f %.4f %.4f) yaw=%.6f",
             (unsigned long)scene,unsigned(completed),player.position().x,player.position().y,player.position().z,player.yaw());
        return;
    }
    if(scene==100225 || scene==180130 || scene==100226) {
        if(completed && scene!=100225)map_.crow_completed_scene=scene;
        follow.reset(player.position(),player.yaw(),&cameraCollision());preloadMap();fade_in=kFadeIn;
        logf("crow return: arrival scene=%lu completed=%u position=(%.4f %.4f %.4f) yaw=%.6f checkpoint=%lu",
             (unsigned long)scene,unsigned(completed),player.position().x,player.position().y,player.position().z,
             player.yaw(),(unsigned long)active_respawn_entity);
        return;
    }
}
float GameRuntime::prerenderStep() {
    // The frame shown last was drawn from this frame's streaming state: nothing in flight, every
    // visible cell resident, no texture import waiting. A chunk drawn at LOD1 for want of LOD0
    // (detail fallback) that the streamer does not read is final, not pending.
    constexpr float kStep=1.0f/30.0f;     // the REMO frame rate
    constexpr uint32_t kSettled=3;        // renders at one time; the presented buffer lags by up to two
    constexpr uint32_t kMaxHolds=900;     // 30 s: written anyway, marked unsettled
    auto& p=prerender_;
    const auto& s=map_.sstats;
    const bool settled=!s.loading && !s.visible_read_pending && s.read_role==kReadIdle && s.loads_this_frame==0 &&
        s.visible_cells==s.resident_visible_cells && s.visible_budget_blocks==0 && !map_.scene.textureImportReady();
    p.settled=settled ? p.settled+1 : 0;
    ++p.holds;
    if(p.settled<kSettled && p.holds<kMaxHolds)return 0.0f;
    if(p.settled<kSettled) {
        ++p.unsettled;
        logf("prerender: unsettled cut=%lu time=%.4f visible=%lu resident=%lu budget_blocks=%lu read_role=%u fallback=%lu",
             (unsigned long)map_.crow_transfer.cut(),map_.crow_transfer.time(),(unsigned long)s.visible_cells,
             (unsigned long)s.resident_visible_cells,(unsigned long)s.visible_budget_blocks,unsigned(s.read_role),
             (unsigned long)map_.dl.detail_fallback_chunks);
    }
    p.capture=true;p.cut=map_.crow_transfer.cut();
    p.index=uint32_t(std::lround(std::fmax(0.0f,map_.crow_transfer.time())/kStep));
    p.settled=0;p.holds=0;
    return kStep;
}
void GameRuntime::drawCrowTransfer(Frame& f) {
    for(unsigned i=0;i<4;++i) {
        const auto& pose=map_.crow_transfer.pose(i);if(!pose.visible)continue;
        const CharacterGpu* gpu=&map_.crow_gpu;
        if(i==0)gpu=&map_.actors.models[map_.actors.player_model].gpu;
        if(i==1 && map_.crow_transfer.scene()==gameplay::parish_bell_source::kCutscene)gpu=&map_.bell_cinematic_gpu;
        if(i==2)for(int j=0;j<map_.actors.model_count;++j)
            if(&map_.actors.models[j].data==pose.model)gpu=&map_.actors.models[j].gpu;
        if(i==3)gpu=&map_.crow_nest_gpu;
        CharacterDisplayMask mask=0;
        if(i==0)mask=playerAppearanceMask(equipmentDisplayMask(persistent_.progression),
                                         persistent_.progression.human(),equippedArmor(persistent_.progression));
        renderer.drawCharacter(*gpu,pose.skin,transformMatrix(pose.root),f.eye,f.camera_view,
                               map_.scene.data().envs[f.env].sh,mask,&rstats);
        // The player's worn pack armor follows the same pose.
        if(i==0)for(const auto& armor:map_.actors.armor_packs)if(armor.armor && armor.gpu.data)
            renderer.drawCharacter(armor.gpu,pose.skin,transformMatrix(pose.root),f.eye,f.camera_view,
                                   map_.scene.data().envs[f.env].sh,armorPackMask(equippedArmor(persistent_.progression)),&rstats);
    }
}
void GameRuntime::updateCrowNest(Frame& f) {
    if(map_.crow_completed_scene) {
        if(map_.crow_completed_scene==180130 && !persistent_.progression.setFlag(11020000))
            logf("crow return: completion flag storage failed");
        logf("crow return: source completion boundary scene=%lu flag11020000=%u; checkpoint retained=%lu",
             (unsigned long)map_.crow_completed_scene,unsigned(persistent_.progression.flag(11020000)),
             (unsigned long)active_respawn_entity);
        map_.crow_completed_scene=0;saveProgression(true);
    }
    auto& nest=map_.crow_nest;const auto before=nest.phase();
    const uint32_t map=world_maps::id(cfg.map);
    const bool gameplay_ui=!ui.menuOpen() && !ui.dialogueActive() && !map_.bonfire_menu.active();
    const bool a=gameplay_ui && (f.down&KEY_A)!=0;
    if(nest.busy()) {nest.tick(f.dt,a,persistent_.progression,player);f.down&=~KEY_A;}
    else if(a && nest.available(map,persistent_.progression,player)) {
        if(nest.interact(map,persistent_.progression,player)) {
            f.down&=~KEY_A;combat_input.clear();releaseLock(LockLoss::Reset);
        }
    }
    map_.crow_nest_hint=gameplay_ui && (nest.available(map,persistent_.progression,player) || nest.phase()==CrowNest::Phase::Wait);
    if(before!=nest.phase())logf("crow nest event map=%lu phase=%u->%u action=%lu time=%.4f temporary11025060=%u A=%u position=(%.4f %.4f %.4f)",
        (unsigned long)map,unsigned(before),unsigned(nest.phase()),(unsigned long)player.actionClipId(),
        player.actionClipTime(),unsigned(nest.temporaryFlag()),unsigned(a),player.position().x,player.position().y,player.position().z);
}
}
