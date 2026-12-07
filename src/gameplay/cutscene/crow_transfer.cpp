#include "crow_transfer.h"
#include "engine/scene/scene.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ds::gameplay {
void CrowTransfer::clearPoses() {
    for(auto& cut:poses_)for(auto& pose:cut) {
        pose.playback.shutdown();std::free(pose.skin);pose.skin=nullptr;pose.visible=false;
    }
    cut_index_=0;
}
bool CrowTransfer::fail(const char* error) {
    error_=error;state_=State::Failed;clearPoses();return false;
}
void CrowTransfer::shutdown(CameraSystem& cameras) {
    clearPoses();sounds_.reset();
    if(handle_) { if(cameras.active()==handle_)cameras.setActive({});cameras.destroy(handle_);handle_={}; }
    camera_=CutsceneCameraDiagnostic{};
    state_=State::Idle;
}
bool CrowTransfer::start(const char* dir, bool arrival, const CharacterData* player,
                         const CharacterData* crow, const CharacterData* crestfallen, CameraSystem& cameras) {
    return startScene(dir,arrival?100225:180125,player,crow,crestfallen,cameras);
}
bool CrowTransfer::startScene(const char* dir,uint32_t id,const CharacterData* player,
                              const CharacterData* crow,const CharacterData* crestfallen,
                              CameraSystem& cameras,const CharacterData* nest) {
    shutdown(cameras);scene_=id;error_="none";
    arrival_=id==100225 || id==180130 || id==100226;
    switch(id) {
        case 180125:cuts_[0]=5;cuts_[1]=10;cuts_[2]=20;cut_count_=3;break;
        case 100225:cuts_[0]=110;cuts_[1]=120;cut_count_=2;break;
        case 100230:cuts_[0]=10;cuts_[1]=20;cuts_[2]=40;cut_count_=3;break;
        case 180130:case 100226:cuts_[0]=10;cut_count_=1;break;
        case 180126:cuts_[0]=10;cuts_[1]=100;cut_count_=2;break;
        default:return fail("unsupported source scene");
    }
    if(!dir || std::strlen(dir)>=sizeof(directory_) || !player || !crow || (id==100225&&!crestfallen) ||
       (id==180130&&!nest))
        return fail("missing map/model binding");
    std::snprintf(directory_,sizeof(directory_),"%s",dir);
    models_[0]=player;models_[1]=crow;models_[2]=id==100225 ? crestfallen : nullptr;
    models_[3]=id==180130 ? nest : nullptr;
    char path[256];std::snprintf(path,sizeof(path),"%s/cutscene_%lu.dcc",dir,(unsigned long)scene());
    const bool asylum=id/10000==18;
    if(!camera_.load(path,asylum ? CameraPositionHypothesis::RemoToRuntimeY200ZMirror : CameraPositionHypothesis::ZMirrorNoYOffset,
                     CameraOrientationHypothesis::XzyWorldAndLocalMirror) ||
       camera_.trackCount()!=cut_count_ || !camera_.startSequence() || camera_.trackId()!=cuts_[0])
        return fail("source camera unavailable");
    std::snprintf(path,sizeof(path),"%s/cutscene_%lu.dcs",dir,(unsigned long)scene());
    if(!sounds_.load(path))return fail("source sound cues unavailable");
    handle_=cameras.create();
    if(!handle_)return fail("camera allocation failed");
    for(unsigned i=0;i<cut_count_;++i)
        if(!loadCut(cuts_[i],i))return false;
    if(!sample() || !camera_.update(0,false,cameras,handle_)) {
        if(state_!=State::Failed)fail("camera/pose setup failed");
        return false;
    }
    cameras.setActive(handle_);state_=State::Playing;return true;
}
bool CrowTransfer::loadCut(uint32_t id,unsigned index) {
    if(index>=cut_count_ || cuts_[index]!=id)return fail("unexpected source cut");
    const char* roots[]={"c0000_0000","c3510_0000","c0000_0018","o8550"};
    const uint32_t entities[]={0,scene_/10000==10 ? 1020100u : UINT32_MAX,6270,1811300};
    for(unsigned i=0;i<4;++i) {
        auto& pose=poses_[index][i];pose.model=models_[i];
        if(!pose.model || (i==1 && ((scene_==180125 && id==5) || (scene_==100230 && id==10))))continue;
        char path[256];std::snprintf(path,sizeof(path),"%s/cutscene_%lu_%04lu_%s.dca",directory_,
                                    (unsigned long)scene(),(unsigned long)id,roots[i]);
        if(!pose.playback.load(path,id,entities[i],pose.model))
            return fail(pose.playback.allocationFailed() ? "source pose allocation failed" :
                                                         "exact source skeleton/root binding failed");
        if(std::strcmp(pose.playback.rootName(),roots[i]))return fail("source actor root mismatch");
        // No lossy simplification; failure keeps the validated ordinary float32 representation.
        pose.playback.compactLossless();
        if(residentBytes()>kMaxResidentBytes)return fail("cinematic cache budget exceeded");
        pose.skin=static_cast<Mat34*>(std::malloc(sizeof(Mat34)*pose.model->bone_count));
        if(!pose.skin)return fail("pose matrix allocation failed");
        pose.visible=true;
    }
    return true;
}
bool CrowTransfer::sample() {
    for(auto& pose:poses_[cut_index_])if(pose.visible && !pose.playback.sample(time(),&pose.root,pose.skin,pose.model->bone_count))
        return fail("source pose sample failed");
    return true;
}
bool CrowTransfer::update(float dt, CameraSystem& cameras, AudioSystem* audio) {
    if(!active() || !std::isfinite(dt) || dt<0)return false;
    const uint32_t previous=cut();const float end=camera_.duration();
    // Drain the old cut's tail before crossing; otherwise cues near a cut boundary can be lost.
    Vec3 listener; cameras.position(handle_,&listener);
    if(audio)audio->setListener(listener,camera_.yaw());
    if(audio && time()+dt>=end)sounds_.update(previous,end,listener,audio);
    if(!camera_.update(dt,false,cameras,handle_))return fail("source camera sample failed");
    if(!camera_.sequenceActive()) {state_=State::Finished;return true;}
    cut_index_=camera_.trackIndex();
    if(cut_index_>=3 || poses_[cut_index_][0].playback.cutId()!=cut())return fail("uncached source cut");
    if(!sample())return false;
    if(audio) { cameras.position(handle_,&listener);audio->setListener(listener,camera_.yaw());sounds_.update(cut(),time(),listener,audio); }
    return true;
}
void CrowTransfer::skip() { if(active())state_=State::Finished; }
void CrowTransfer::filterWorldDraws(const SceneData& scene,DrawList* list) const {
    if(!active() || scene_!=180130 || !pose(3).visible || !list || !list->items)return;
    uint32_t out=0;
    for(uint32_t i=0;i<list->count;++i) {
        const auto item=list->items[i];
        if(item.chunk<scene.chunk_count) {
            const auto part=scene.chunks[item.chunk].part;
            if(part<scene.part_count && scene.parts[part].kind==dsf::kPartObject &&
               scene.parts[part].entity_id==1811300 && !std::strcmp(scene.parts[part].name,"o8550"))continue;
        }
        list->items[out++]=item;
    }
    list->count=out;
}
size_t CrowTransfer::residentBytes() const {
    size_t bytes=0;for(const auto& cut:poses_)for(const auto& p:cut)
        bytes+=p.playback.residentBytes()+(p.skin?p.model->bone_count*sizeof(Mat34):0);
    return bytes;
}
}
