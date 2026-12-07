#include "game_runtime.h"
#include "engine/renderer/render_preset.h"
#include "ui/renderlab_view.h"
#include <new>
namespace ds::runtime {
using namespace ds::app;
struct RenderLabState {
    renderlab::View view;
    renderlab::ViewInfo info;
    ds::ui::UiInputMapper input;
    struct Camera {Vec3 eye;float yaw=0,pitch=0,fov=55;Mat4 view;CameraBasis basis;};
    Camera frozen_camera,bookmark;
    bool frozen=false,have_bookmark=false,freeze_request=false,bookmark_request=false,restore_request=false;
    bool capture_pending=false,capture_original=false,restore_original=false,capture_ready=false,restore_deferred=false;
    unsigned capture_frames=0;
    ScreenSnapshot capture;
    float refresh=0;
};
bool GameRuntime::renderLabOpen()const{return renderlab_&&renderlab_->view.open();}
bool GameRuntime::renderLabFrozen()const{return renderlab_&&renderlab_->frozen&&!map_.crow_transfer.active();}
void GameRuntime::warnRenderMaterials(){
    const auto& preset=renderer.tuning().preset();
    // A material on a different map may become known after travel. No guessed fallback.
    for(unsigned i=0;i<preset.material_count;++i){const auto& o=preset.materials[i];if(std::strcmp(o.map,cfg.map))continue;bool known=false;
        for(unsigned m=0;m<map_.scene.data().material_count;++m)known|=renderer.worldMaterialKey(m)==o.material;
        for(int model=0;model<map_.actors.model_count;++model){const auto& g=map_.actors.models[model].gpu;
            for(unsigned m=0;g.material_ids&&m<map_.actors.models[model].data.material_count;++m)known|=g.material_ids[m]==o.material;}
        if(!known)logf("render preset: skipped unknown material map=%s key=%016llx",o.map,(unsigned long long)o.material);
    }
}
bool GameRuntime::initializeRenderLab(){
    warnRenderMaterials();
    if(!cfg.renderlab)return true;
    constexpr const char* prefix="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/renderlab/";
    const size_t root_size=std::strlen(cfg.renderlab_root);
    if(!ui_renderer.ready()||std::strncmp(cfg.renderlab_root,prefix,std::strlen(prefix))||
       root_size>=100||std::strstr(cfg.renderlab_root,"..")||std::strstr(cfg.renderlab_root,"//")||
       std::strncmp(cfg.save_dir,cfg.renderlab_root,root_size)||cfg.save_dir[root_size]!='/'||
       std::strncmp(cfg.log_dir,cfg.renderlab_root,root_size)||cfg.log_dir[root_size]!='/'){
        logf("RenderLab initialization rejected: UI/root isolation invalid");return false;
    }
    renderlab_=new(std::nothrow)RenderLabState;if(!renderlab_)return false;
    paused=true;fixed_clock.reset(); // editor preview only; INFO / Pause resumes the existing simulation
    renderlab_->view.status("Preview paused; INFO > Resume sim");
    makeDirs(cfg.renderlab_root);
    logf("RenderLab: shared Standard renderer; state=%lu B owner=%lu B; no second world/texture cache",
        (unsigned long)sizeof(RenderLabState),(unsigned long)sizeof(renderlab::Owner));
    return true;
}
void GameRuntime::pollRenderLab(Frame& f){
    if(!renderlab_)return;auto& lab=*renderlab_;
    const bool exit=(f.down&KEY_START)&&(f.held&KEY_SELECT);if(exit)return;
    if(f.down&KEY_SELECT){lab.view.toggle();lab.input.reset();}
    // SELECT belongs to the tuner, never toggles the non-colliding development camera.
    f.down&=~KEY_SELECT;f.held&=~KEY_SELECT;f.up&=~KEY_SELECT;
    if(!lab.view.open())return;
    auto& info=lab.info;std::snprintf(info.map,sizeof(info.map),"%s",cfg.map);
    unsigned count=map_.scene.data().material_count;
    for(int i=0;i<map_.actors.model_count;++i)count+=map_.actors.models[i].data.material_count;
    info.material_count=count;info.material_index=count?lab.view.materialIndex()%count:0;unsigned at=info.material_index;
    if(at<map_.scene.data().material_count){info.material=renderer.worldMaterialKey(at);std::snprintf(info.material_name,sizeof(info.material_name),"world: %.31s",map_.scene.data().materials[at].name);}
    else{at-=map_.scene.data().material_count;info.material=0;
        for(int i=0;i<map_.actors.model_count;++i){const auto& model=map_.actors.models[i];if(at>=model.data.material_count){at-=model.data.material_count;continue;}
            info.material=model.gpu.material_ids?model.gpu.material_ids[at]:0;
            std::snprintf(info.material_name,sizeof(info.material_name),"%.8s: %.31s",model.name,model.data.materials[at].name);break;}
    }
    touchPosition touch{};if(f.held&KEY_TOUCH)hidTouchRead(&touch);
    const bool was_open=lab.view.open();
    lab.view.update(lab.input.map(f.down,f.held,touch.px,touch.py,f.dt),renderer.tuning(),info);
    if(f.down&KEY_X)renderer.tuning().setOriginal(!renderer.tuning().comparingOriginal());
    if(f.down&KEY_Y){renderer.tuning().reset(lab.view.scope(),cfg.map,info.material);renderer.tuning().setOriginal(false);}
    using renderlab::Command;
    const auto command=lab.view.consume();
    if(command==Command::Save||command==Command::Load){
        char path[192];std::snprintf(path,sizeof(path),"%s/preset%u.ini",cfg.renderlab_root,lab.view.slot());
        renderlab::Preset p;renderlab::PresetResult result;
        if(command==Command::Save)result=renderlab::savePreset(path,renderer.tuning().preset());
        else{
            result=renderlab::loadPreset(path,cfg.render_asset_id,&p);
            if(result.ok()&&!renderer.tuning().replace(p))result.error=renderlab::PresetError::Incompatible;
            if(result.ok())warnRenderMaterials();
            else renderer.tuning().reset(renderlab::Scope::Global); // invalid/missing load: real defaults
            renderer.tuning().setOriginal(false);
        }
        char message[80];std::snprintf(message,sizeof(message),"%s: %s (%u unknown)",command==Command::Save?"Save":"Load",renderlab::presetError(result.error),result.unknown);lab.view.status(message);
        logf("RenderLab %s path=%s line=%u",message,path,result.line);
    }
    if(command==Command::Freeze)lab.freeze_request=true;
    if(command==Command::Bookmark)lab.bookmark_request=true;
    if(command==Command::Restore)lab.restore_request=true;
    if(command==Command::Before||command==Command::After){
        if(!lab.capture_pending&&!lab.capture_ready){lab.capture_pending=true;lab.capture_original=command==Command::Before;lab.capture_frames=2;
            lab.restore_original=renderer.tuning().comparingOriginal();renderer.tuning().setOriginal(lab.capture_original);lab.view.status("Capture queued: wait for presented frame");}
    }
    const u32 used=KEY_A|KEY_B|KEY_X|KEY_Y|KEY_L|KEY_R|KEY_DUP|KEY_DDOWN|KEY_DLEFT|KEY_DRIGHT|KEY_TOUCH;
    f.down&=~used;f.held&=~used;f.up&=~used;
    if(command==Command::Pause)f.down|=KEY_START; // existing pause owner handles clocks/action buffers
    if(was_open&&!lab.view.open())ui_input.reset();
}
void GameRuntime::prepareRenderLabCamera(Frame& f){
    if(!renderlab_||map_.crow_transfer.active())return;auto& lab=*renderlab_;
    RenderLabState::Camera camera;camera.eye=f.eye;camera.yaw=f.view_yaw;camera.pitch=f.view_pitch;camera.fov=f.view_fov;camera.view=f.camera_view;camera.basis=f.camera_basis;
    if(!f.active_camera){camera.basis.right={f.camera_view.m[0][0],f.camera_view.m[0][1],f.camera_view.m[0][2]};camera.basis.up={f.camera_view.m[1][0],f.camera_view.m[1][1],f.camera_view.m[1][2]};camera.basis.forward={-f.camera_view.m[2][0],-f.camera_view.m[2][1],-f.camera_view.m[2][2]};}
    if(lab.bookmark_request){lab.bookmark=lab.frozen?lab.frozen_camera:camera;lab.have_bookmark=true;lab.bookmark_request=false;lab.view.status("Camera bookmarked (map-local)");}
    if(lab.freeze_request){lab.frozen=!lab.frozen;if(lab.frozen)lab.frozen_camera=camera;lab.freeze_request=false;}
    if(lab.restore_request){if(lab.have_bookmark){lab.frozen_camera=lab.bookmark;lab.frozen=true;}else lab.view.status("No camera bookmark");lab.restore_request=false;}
    if(lab.frozen){const auto& c=lab.frozen_camera;f.eye=c.eye;f.view_yaw=c.yaw;f.view_pitch=c.pitch;f.view_fov=c.fov;f.camera_view=c.view;f.camera_basis=c.basis;}
    lab.info.frozen=lab.frozen;lab.info.paused=paused;lab.info.bookmark=lab.have_bookmark;
}
void GameRuntime::captureRenderLab(){
    if(!renderlab_||!renderlab_->capture_pending)return;auto& lab=*renderlab_;
    if(lab.capture_frames){--lab.capture_frames;return;}
    lab.capture_pending=false;lab.capture_ready=snapshotScreens(&lab.capture);
    lab.restore_deferred=true;
    if(!lab.capture_ready)lab.view.status("Capture allocation failed; no extra residency");
}
void GameRuntime::drawRenderLab(Frame& f){
    if(!renderlab_||!renderlab_->view.open())return;auto& lab=*renderlab_;
    lab.refresh+=f.dt;
    if(lab.refresh>=.25f){lab.refresh=0;lab.info.frame_ms=f.frame_ms;lab.info.heap=mallinfo().uordblks;lab.info.linear=linearSpaceFree();lab.info.geometry=renderer.geometryBytes();lab.info.draws=rstats.draw_calls;}
    const auto start=ticks();ui_renderer.renderLowerOverlay(lab.view.build(renderer.tuning(),lab.info));
    lab.info.ui_ms=msSince(start);f.ui_lower_ms+=lab.info.ui_ms;f.ui_lower_drawn=1;
}
void GameRuntime::finishRenderLabFrame(){
    if(!renderlab_)return;auto& lab=*renderlab_;
    if(lab.restore_deferred){renderer.tuning().setOriginal(lab.restore_original);lab.restore_deferred=false;}
    if(!lab.capture_ready)return;
    char path[192];const auto& s=lab.capture;
    std::snprintf(path,sizeof(path),"%s/%s-top.ppm",cfg.renderlab_root,lab.capture_original?"before":"after");
    const bool top=writeSnapshotPpm(path,s.top,s.top_width,s.top_height,s.top_format);
    std::snprintf(path,sizeof(path),"%s/%s-bottom.ppm",cfg.renderlab_root,lab.capture_original?"before":"after");
    const bool bottom=writeSnapshotPpm(path,s.bottom,s.bottom_width,s.bottom_height,s.bottom_format);
    logf("RenderLab capture: original=%u top=%u bottom=%u actual previously presented buffers; explicit request",unsigned(lab.capture_original),unsigned(top),unsigned(bottom));
    releaseSnapshotScreens(&lab.capture);lab.capture_ready=false;lab.view.status(top&&bottom?"Native captures saved":"Capture write failed");
}
void GameRuntime::shutdownRenderLab(){if(renderlab_){releaseSnapshotScreens(&renderlab_->capture);delete renderlab_;renderlab_=nullptr;}}
} // namespace ds::runtime
