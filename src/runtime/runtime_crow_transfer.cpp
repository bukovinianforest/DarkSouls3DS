#include "game_runtime.h"
#include "map_paths.h"
#include "gameplay/progression/parish_bell_source.h"
#include "ui/ui_draw_list.h"
#include <sys/stat.h>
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
    char directory[224],path[256],scenes[sizeof(map_.map_dir)];
    // The Asylum's second visit has its scenes in the folder of the whole map.
    if(!mapFile(scenes,sizeof(scenes),cfg.data_root,cfg.map,"cinematics"))std::snprintf(scenes,sizeof(scenes),"%s",map_.map_dir);
    else if(char* last=std::strrchr(scenes,'/'))*last=0;
    // Cutscene 100100 (Parish bell): the cinematic bell o1303 takes the crow's place.
    const bool bell=scene==gameplay::parish_bell_source::kCutscene;
    // The far cuts of a scene as pre-rendered frames, when its pack is installed: textures before the pose cache.
    if(!cfg.dev_prerender)openCinematicVideo(scene);
    CharacterData& cinematic_data=bell ? map_.bell_cinematic_data : map_.crow_data;
    CharacterGpu& cinematic_gpu=bell ? map_.bell_cinematic_gpu : map_.crow_gpu;
    const char* cinematic=bell ? "o1303" : "c3510";
    snprintf(directory,sizeof(directory),"%s/cinematics/%s",scenes,cinematic);
    snprintf(path,sizeof(path),"%s/c3510.dsa",directory);
    const CharacterData* crest=nullptr;
    for(int i=0;i<map_.actors.model_count;++i)
        if(!strcmp(map_.actors.models[i].name,"n6270"))crest=&map_.actors.models[i].data;
    bool nest_ready=true;
    const char* failed_stage="player binding";
    LoadError load_error=LoadError::None;
    if(scene==180130) {
        snprintf(path,sizeof(path),"%s/cinematics/o8550/o8550.dsa",scenes);
        char textures[224];snprintf(textures,sizeof(textures),"%s/cinematics/o8550",scenes);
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
        map_.crow_transfer.startBell(scenes,&map_.actors.models[map_.actors.player_model].data,&cinematic_data,map_.cameras) :
        map_.crow_transfer.startScene(scenes,scene,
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
// A model of the scene: the one the map has loaded, else read for the scene alone.
const CharacterData* GameRuntime::storyModel(const char* name) {
    for(int m=0;m<map_.actors.model_count;++m) {
        const auto& own=map_.actors.models[m];
        if(!strcmp(own.name,name) && own.data.data && own.gpu.data)return &own.data;
    }
    auto& stage=map_.story_stage;
    for(uint32_t i=0;i<stage.model_count;++i)if(!strcmp(stage.models[i].name,name))return &stage.models[i].data;
    if(stage.model_count==stage.kModels)return nullptr;
    auto& next=stage.models[stage.model_count];
    for(const char* folder:{"cinematics","chars","objs"}) {
        char directory[224],path[256];struct stat info;
        char place[32];std::snprintf(place,sizeof(place),"%s/%s",folder,name);
        if(!mapFile(directory,sizeof(directory),cfg.data_root,cfg.map,place))continue;
        std::snprintf(path,sizeof(path),"%s/%s.dsa",directory,name);
        if(stat(path,&info))continue;
        // In linear memory, which the streamed world has just left: the normal heap of a large map has no room for it.
        const LoadError error=loadCharacterBody(path,&next.data,[](size_t n)->void*{return linearAlloc(n);},linearFree);
        if(error==LoadError::None && renderer.loadCharacter(next.data,directory,&next.gpu)) {
            std::snprintf(next.name,sizeof(next.name),"%s",name);
            ++stage.model_count;return &next.data;
        }
        renderer.freeCharacter(&next.gpu);freeCharacter(&next.data);
        logf("scene model %s: %s",name,error==LoadError::None?"no room for its mesh":loadErrorString(error));return nullptr;
    }
    logf("scene model %s: not in the data",name);
    return nullptr;
}
// The model of a prop from its MSB name: o1190_0000, A15B01_o5100_0000.
void GameRuntime::storyPropModel(const char* part,char (&name)[8]) {
    const char* at=part;
    while(*at && !(*at=='o' && at[1]>='0' && at[1]<='9'))++at;
    std::snprintf(name,sizeof(name),"%.5s",*at?at:part);
}
// The map's objects take the places the scene gives them; the others it moves are drawn with its people.
void GameRuntime::poseStoryProps() {
    auto& stage=map_.story_stage;auto& world=map_.actors.world;auto& story=map_.crow_transfer.story();
    const uint32_t cut=map_.crow_transfer.cutIndex();
    for(uint32_t i=0;i<story.propCount(cut);++i) {
        const auto* prop=story.prop(cut,i,map_.crow_transfer.time());
        if(!prop || prop->kind!=gameplay::StoryScene::PropKind::Object)continue;
        const CharHandle ch=map_module_.get().objectNamed(*this,prop->name);
        if(!world.valid(ch))continue;
        uint32_t at=0;while(at<stage.moved_count && stage.moved[at].ch!=ch)++at;
        if(at==stage.moved_count) {
            if(at==gameplay::StoryScene::kMaxProps)continue;
            auto& m=stage.moved[stage.moved_count++];m.ch=ch;world.getTransform(ch,&m.home);m.visible=world.visible(ch);
        }
        world.setTransform(ch,prop->root);world.setVisible(ch,true);
        world.setExternalSkinMatrices(ch,prop->skin,prop->skin && prop->model ? prop->model->bone_count : 0);
    }
}
// The scene is over: its own models go, the map's objects return.
void GameRuntime::strikeStory() {
    auto& stage=map_.story_stage;auto& world=map_.actors.world;
    for(uint32_t i=0;i<stage.moved_count;++i) {
        const auto& m=stage.moved[i];
        world.setExternalSkinMatrices(m.ch,nullptr,0);world.setTransform(m.ch,m.home);world.setVisible(m.ch,m.visible);
    }
    for(uint32_t i=0;i<stage.model_count;++i){renderer.freeCharacter(&stage.models[i].gpu);freeCharacter(&stage.models[i].data);}
    stage.model_count=stage.moved_count=0;
}
bool GameRuntime::beginStoryScene(uint32_t scene) {
    char file[32],path[256];struct stat info;
    std::snprintf(file,sizeof(file),"cutscene_%lu.dst",(unsigned long)scene);
    if(!game_mode || map_.actors.player_model<0 || !mapFile(path,sizeof(path),cfg.data_root,cfg.map,file) || stat(path,&info)) {
        logf("scene %lu: not in the data of %s, the game goes on",(unsigned long)scene,cfg.map);return false;
    }
    path[std::strlen(path)-std::strlen(file)-1]=0;  // the folder
    renderer.waitIdle();
    renderer.beginFrame();renderer.drawFade(1.0f);renderer.endFrame();renderer.waitIdle();
    map_.scene.unloadAll();renderer.waitIdle();     // room for the scene, as in beginCrowScene
    auto& player_transfer=map_.crow_transfer;
    bool ready=player_transfer.loadStory(path,scene,map_.cameras);
    auto& story=player_transfer.story();
    const char* stage="scene file";
    for(uint32_t i=0;ready && i<story.modelCount();++i) {
        stage=story.modelName(i);
        const CharacterData* model=!strcmp(stage,"c0000") ? &map_.actors.models[map_.actors.player_model].data : storyModel(stage);
        ready=model && story.bind(i,model);
    }
    if(ready) {stage="camera and sounds";ready=player_transfer.startStory(map_.cameras);}
    if(!ready) {
        logf("scene %lu unavailable at %s: %s / %s",(unsigned long)scene,stage,player_transfer.error(),story.error());
        player_transfer.shutdown(map_.cameras);strikeStory();
        follow.reset(player.position(),player.yaw(),&cameraCollision());preloadMap();fade_in=kFadeIn;
        return false;
    }
    paused=false;fixed_clock.reset();combat_input.clear();releaseLock(LockLoss::Reset);
    pending_roll=pending_jump=b_tracking=b_jump_press=false;bow_aim.reset();ui.clearDialogue();
    map_.actors.sound_count=0;
    // An object of its own that the scene moves without bones: named by no model row. Without it the scene goes on.
    for(uint32_t cut=0;cut<story.cutCount();++cut)for(uint32_t i=0;i<story.propCount(cut);++i)
        if(const auto* prop=story.prop(cut,i,0,false);prop && prop->kind==gameplay::StoryScene::PropKind::Object &&
           !map_.actors.world.valid(map_module_.get().objectNamed(*this,prop->name))) {
            char name[8];storyPropModel(prop->name,name);storyModel(name);
        }
    poseStoryProps();
    uint32_t own=0;for(const auto& m:map_.story_stage.models)own+=m.gpu.gpu_bytes;
    logf("scene %lu start: cuts=%lu bytes=%lu own_models=%lu/%lu normal_used=%lu linear_free=%lu",(unsigned long)scene,
         (unsigned long)player_transfer.cutCount(),(unsigned long)player_transfer.residentBytes(),
         (unsigned long)map_.story_stage.model_count,(unsigned long)own,(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    preloadMap();frame_start=ticks();
    return true;
}
const CharacterGpu* GameRuntime::storyGpu(const CharacterData* model) const {
    for(int m=0;m<map_.actors.model_count;++m)if(&map_.actors.models[m].data==model)return &map_.actors.models[m].gpu;
    for(uint32_t m=0;m<map_.story_stage.model_count;++m)if(&map_.story_stage.models[m].data==model)return &map_.story_stage.models[m].gpu;
    return nullptr;
}
void GameRuntime::drawStoryScene(Frame& f) {
    const auto& story=map_.crow_transfer.story();
    const float(*light)[4]=map_.scene.data().envs[f.env].sh;
    for(uint32_t i=0;i<story.people();++i) {
        const auto& person=story.person(i);const Mat34 world=transformMatrix(person.root);
        const auto& mine=map_.actors.models[map_.actors.player_model];
        if(person.model==&mine.data) {
            renderer.drawCharacter(mine.gpu,person.skin,world,f.eye,f.camera_view,light,
                playerAppearanceMask(equipmentDisplayMask(persistent_.progression),persistent_.progression.human(),
                                     equippedArmor(persistent_.progression)),&rstats);
            for(const auto& armor:map_.actors.armor_packs)if(armor.armor && armor.gpu.data)
                renderer.drawCharacter(armor.gpu,person.skin,world,f.eye,f.camera_view,light,
                                       armorPackMask(equippedArmor(persistent_.progression)),&rstats);
            continue;
        }
        if(const CharacterGpu* gpu=storyGpu(person.model))renderer.drawCharacter(*gpu,person.skin,world,f.eye,f.camera_view,light,0,&rstats);
    }
    auto& played=map_.crow_transfer.story();const uint32_t cut=map_.crow_transfer.cutIndex();
    for(uint32_t i=0;i<played.propCount(cut);++i) {
        const auto* prop=played.prop(cut,i,map_.crow_transfer.time());
        if(!prop || prop->kind!=gameplay::StoryScene::PropKind::Object || map_.actors.world.valid(map_module_.get().objectNamed(*this,prop->name)))continue;
        char name[8];storyPropModel(prop->name,name);
        const CharacterData* model=nullptr;
        for(int m=0;m<map_.actors.model_count;++m)if(!strcmp(map_.actors.models[m].name,name))model=&map_.actors.models[m].data;
        for(uint32_t m=0;m<map_.story_stage.model_count;++m)if(!strcmp(map_.story_stage.models[m].name,name))model=&map_.story_stage.models[m].data;
        if(const CharacterGpu* gpu=storyGpu(model);gpu && gpu->data) {
            static const auto rest=[]{std::array<Mat34,gameplay::StoryScene::kMaxBones> all;for(auto& b:all)b=transformMatrix({});return all;}();
            if(prop->skin || model->bone_count<=rest.size())
                renderer.drawCharacter(*gpu,prop->skin?prop->skin:rest.data(),transformMatrix(prop->root),f.eye,f.camera_view,light,0,&rstats);
        }
    }
}
void GameRuntime::drawStoryLine() {
    using namespace ds::ui;
    const char* line=map_.crow_transfer.story().line(map_.crow_transfer.cutIndex(),map_.crow_transfer.time());
    if(!line)return;
    constexpr int kWidth=368,kLines=3,kBottom=232;
    DrawCmd commands[2*kLines];char text[512];UiDrawList list;
    list.attach({commands,2*kLines,text,sizeof(text),nullptr,0});
    const char* starts[kLines];int lengths[kLines];bool more=false;
    const UiSkin* skin=ui_renderer.skin();
    const int height=skin ? skin->lineHeight(SkinFont::Body) : 12;
    const int rows=skin ? wrapSkinText(*skin,SkinFont::Body,line,kWidth,kLines,starts,lengths,&more)
                        : wrapText(line,kWidth/UiDrawList::kGlyph,kLines,starts,lengths,&more);
    for(int r=0;r<rows;++r) {
        const int y=kBottom-(rows-r)*height;const bool cut=more && r==rows-1;
        char row[160];std::snprintf(row,sizeof(row),"%.*s%s",std::min(lengths[r],150),starts[r],cut?"..":"");
        for(const int shade:{1,0}) {
            const uint32_t color=shade?0xff000000u:0xffe8e8e8u;
            if(skin)list.skinTextCentered(*skin,SkinFont::Body,shade,400,y+shade,row,color);
            else list.text((400-textWidth(row))/2+shade,y+shade,row,color);
        }
    }
    ui_renderer.renderOverlay(list);
}
void GameRuntime::finishCrowTransfer() {
    const bool told=map_.crow_transfer.telling();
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
    strikeStory();
    logf("crow released scene=%lu pose_bytes=%lu crow_gpu=%lu nest_gpu=%lu normal_used=%lu linear_free=%lu",
         (unsigned long)scene,(unsigned long)map_.crow_transfer.residentBytes(),(unsigned long)map_.crow_gpu.gpu_bytes,
         (unsigned long)map_.crow_nest_gpu.gpu_bytes,(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    map_.scfg.geometry_budget=gameplayGeometryBudget();
    fixed_clock.reset();combat_input.clear();frame_start=ticks();
    if(told) {
        // The script goes on where it was; it may end the game at once, so the picture stays black a little longer.
        follow.reset(player.position(),player.yaw(),&cameraCollision());preloadMap();fade_in=2*kFadeIn;
        return;
    }
    if(scene==180125 || scene==100230 || scene==180126) {
        map_.crow_nest.abort(player);
        if(completed) {
            saveProgression(true);persistent_.map_transfer_before_=persistent_.progression;
            persistent_.crow_return_arrival_=scene==180125?100225:scene==100230?180130:100226;
            const char* destination=persistent_.mapName(scene==100230?world_maps::Asylum:world_maps::Firelink);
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
    if(map_.crow_transfer.telling()){drawStoryScene(f);return;}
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
    const uint32_t map=world_maps::place(world_maps::id(cfg.map));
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
