#include "crow_transfer.h"
#include "crow_transfer_source.h"
#include "engine/scene/scene.h"
#include "gameplay/progression/parish_bell_source.h"
#include <algorithm>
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
    clearPoses();sounds_.reset();story_.shutdown();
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
    for(auto& poses:poses_in_cut_)poses=0xF;
    return begin(cameras);
}
bool CrowTransfer::startBell(const char* dir,const CharacterData* player,const CharacterData* bell,CameraSystem& cameras) {
    namespace pb=parish_bell_source;
    shutdown(cameras);scene_=pb::kCutscene;error_="none";arrival_=false;
    static_assert(sizeof(pb::kCutsceneCuts)/sizeof(pb::kCutsceneCuts[0])==3,"three cached cuts");
    for(unsigned i=0;i<3;++i) {cuts_[i]=pb::kCutsceneCuts[i];poses_in_cut_[i]=pb::kCutscenePoses[i];}
    cut_count_=3;
    if(!dir || std::strlen(dir)>=sizeof(directory_) || !player || !bell)return fail("missing map/model binding");
    std::snprintf(directory_,sizeof(directory_),"%s",dir);
    models_[0]=player;models_[1]=bell;models_[2]=nullptr;models_[3]=nullptr;
    return begin(cameras);
}
bool CrowTransfer::loadStory(const char* dir,uint32_t scene,CameraSystem& cameras) {
    shutdown(cameras);scene_=scene;error_="none";arrival_=false;
    if(!dir || std::strlen(dir)>=sizeof(directory_))return fail("missing map/model binding");
    std::snprintf(directory_,sizeof(directory_),"%s",dir);
    char path[256];std::snprintf(path,sizeof(path),"%s/cutscene_%lu.dst",dir,(unsigned long)scene);
    if(!story_.load(path,scene)) {const char* why=story_.error();return fail(why);}
    cut_count_=story_.cutCount();
    for(unsigned i=0;i<cut_count_;++i)cuts_[i]=story_.cut(i).id;
    for(auto& model:models_)model=nullptr;
    return true;
}
bool CrowTransfer::startStory(CameraSystem& cameras) {
    if(!story_.ready())return fail("missing map/model binding");
    return begin(cameras);
}
bool CrowTransfer::begin(CameraSystem& cameras) {
    const char* dir=directory_;
    char path[256];std::snprintf(path,sizeof(path),"%s/cutscene_%lu.dcc",dir,(unsigned long)scene());
    const bool asylum=scene_/10000==18 && !telling();    // the Asylum's scenes are 200 m up; the Kiln's stand where its map does
    if(!camera_.load(path,asylum ? CameraPositionHypothesis::RemoToRuntimeY200ZMirror : CameraPositionHypothesis::ZMirrorNoYOffset,
                     CameraOrientationHypothesis::XzyWorldAndLocalMirror,telling() ? story_.origin() : Vec3(),telling() ? story_.axesTurn() : 0) ||
       camera_.trackCount()!=cut_count_ || !camera_.startSequence() || camera_.trackId()!=cuts_[0])
        return fail("source camera unavailable");
    // The bell scene has no cues: its TAE has no PlaySound and its bank only 'blank'. The ringing is
    // EMEVD 11015170, which the map module plays during the scene.
    std::snprintf(path,sizeof(path),"%s/cutscene_%lu.dcs",dir,(unsigned long)scene());
    if(scene_==parish_bell_source::kCutscene)sounds_.clear(); // no cues left from an earlier scene
    else if(!sounds_.load(path)) {
        if(!telling())return fail("source sound cues unavailable");
        sounds_.clear();                        // some scenes of the game have none
    }
    handle_=cameras.create();
    if(!handle_)return fail("camera allocation failed");
    if((!telling() && !loadPoses()) || !measureShots())return false;
    if(!sample() || !camera_.update(0,false,cameras,handle_)) {
        if(state_!=State::Failed)fail("camera/pose setup failed");
        return false;
    }
    cameras.setActive(handle_);state_=State::Playing;return true;
}
bool CrowTransfer::loadPoses() {
    const bool bell=scene_==parish_bell_source::kCutscene;
    const char* crow_roots[]={"c0000_0000","c3510_0000","c0000_0018","o8550"};
    const char* bell_roots[]={"c0000_0000","o1303",nullptr,nullptr};
    const char* const* roots=bell ? bell_roots : crow_roots;
    const uint32_t entities[]={0,bell ? parish_bell_source::kBell : scene_/10000==10 ? 1020100u : UINT32_MAX,6270,1811300};
    struct Want { unsigned cut,actor;long bytes; } wants[12];
    unsigned count=0;
    char path[256];
    const auto name=[&](const Want& w) {
        std::snprintf(path,sizeof(path),"%s/cutscene_%lu_%04lu_%s.dca",directory_,(unsigned long)scene(),
                      (unsigned long)cuts_[w.cut],roots[w.actor]);
    };
    for(unsigned cut=0;cut<cut_count_;++cut)for(unsigned i=0;i<4;++i) {
        auto& pose=poses_[cut][i];pose.model=models_[i];
        if(!pose.model || !(poses_in_cut_[cut]>>i&1u) ||
           (i==1 && ((scene_==180125 && cuts_[cut]==5) || (scene_==100230 && cuts_[cut]==10))))continue;
        Want& w=wants[count++];w={cut,i,0};name(w);
        if(FILE* f=std::fopen(path,"rb")) { if(!std::fseek(f,0,SEEK_END))w.bytes=std::ftell(f);std::fclose(f); }
    }
    // The largest file first: each is packed into a block of its own and then freed, so the later ones fit into the hole
    // it leaves. In the order of the cuts the last and largest found 12 MiB free and no 5.4 MiB in one piece.
    std::sort(wants,wants+count,[](const Want& a,const Want& b) {
        return a.bytes!=b.bytes ? a.bytes>b.bytes : a.cut!=b.cut ? a.cut<b.cut : a.actor<b.actor;
    });
    for(unsigned k=0;k<count;++k) {
        const Want& w=wants[k];auto& pose=poses_[w.cut][w.actor];name(w);
        if(!pose.playback.load(path,cuts_[w.cut],entities[w.actor],pose.model))
            return fail(pose.playback.allocationFailed() ? "source pose allocation failed" :
                                                         "exact source skeleton/root binding failed");
        if(std::strcmp(pose.playback.rootName(),roots[w.actor]))return fail("source actor root mismatch");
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
    if(telling())return story_.sample(cut_index_,time()) || fail("source pose sample failed");
    for(auto& pose:poses_[cut_index_])if(pose.visible && !pose.playback.sample(time(),&pose.root,pose.skin,pose.model->bone_count))
        return fail("source pose sample failed");
    return true;
}
bool CrowTransfer::measureShots() {
    // Six samples a second of the source camera and of every root the cut animates. Skins written
    // here are sampled again before they are drawn (sample() below and on each cut's first frame).
    constexpr float kStep=1.0f/6.0f;
    for(auto& shot:shots_)shot=Shot{};
    for(unsigned i=0;i<cut_count_;++i) {
        const float duration=camera_.trackDuration(i);
        Shot& shot=shots_[i];
        for(unsigned k=0;;++k) {
            const float t=std::min(duration,float(k)*kStep);
            CutsceneCameraPose camera;
            if(!camera_.sampleTrack(i,t,&camera))return fail("source camera sample failed");
            shot.fov=std::max(shot.fov,camera.fov);
            const auto see=[&](const Vec3& at) {
                const float reach=length(at-camera.position);
                if(reach>shot.reach) {shot.reach=reach;shot.subject=at;}
            };
            if(telling()) {
                if(!story_.sample(i,t,false))return fail("source pose sample failed");
                for(uint32_t p=0;p<story_.people();++p)see(story_.person(p).root.position);
            } else for(auto& pose:poses_[i]) {
                if(!pose.visible)continue;
                CharTransform root;
                if(!pose.playback.sample(t,&root,pose.skin,pose.model->bone_count))return fail("source pose sample failed");
                see(root.position);
            }
            if(t>=duration)break;
        }
    }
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
    // The scenery of another map is not in memory: the cuts it stands in are passed over.
    for(cut_index_=camera_.trackIndex();telling() && story_.elsewhere(cut_index_);cut_index_=camera_.trackIndex()) {
        if(!camera_.update(std::max(0.f,camera_.duration()-camera_.time())+1e-3f,false,cameras,handle_))return fail("source camera sample failed");
        if(!camera_.sequenceActive()) {state_=State::Finished;return true;}
    }
    // The first animated pose of the cut (the player in every crow cut; the bell alone in bell cut 35).
    const Pose* lead=nullptr;
    if(telling()) {
        if(cut_index_>=cut_count_ || cuts_[cut_index_]!=cut())return fail("uncached source cut");
    } else if(cut_index_<kPoseCuts)for(const auto& pose:poses_[cut_index_])if(pose.visible) {lead=&pose;break;}
    if(!telling() && (!lead || lead->playback.cutId()!=cut()))return fail("uncached source cut");
    if(!sample())return false;
    if(audio) { cameras.position(handle_,&listener);audio->setListener(listener,camera_.yaw());sounds_.update(cut(),time(),listener,audio); }
    return true;
}
void CrowTransfer::skip() { if(active())state_=State::Finished; }
void CrowTransfer::filterWorldDraws(const SceneData& scene,DrawList* list) const {
    // The nest o8550 (180130) and the bell o1303 (100100) while their source poses are drawn.
    const bool bell=scene_==parish_bell_source::kCutscene;
    if(!active() || !(scene_==180130 || bell) || !pose(bell ? 1 : 3).visible || !list || !list->items)return;
    const uint32_t entity=bell ? parish_bell_source::kBell : 1811300u;
    const char* name=bell ? "o1303" : "o8550";
    uint32_t out=0;
    for(uint32_t i=0;i<list->count;++i) {
        const auto item=list->items[i];
        if(item.chunk<scene.chunk_count) {
            const auto part=scene.chunks[item.chunk].part;
            if(part<scene.part_count && scene.parts[part].kind==dsf::kPartObject &&
               scene.parts[part].entity_id==entity && !std::strcmp(scene.parts[part].name,name))continue;
        }
        list->items[out++]=item;
    }
    list->count=out;
}
const uint32_t* CrowTransfer::sourceGroups(uint32_t scene,uint32_t cut) {
    for(const auto& v:crow_source::kVisibility)if(v.scene==scene && v.cut==cut)return v.groups;
    if(scene==parish_bell_source::kCutscene)
        for(unsigned i=0;i<3;++i)if(parish_bell_source::kCutsceneCuts[i]==cut)return parish_bell_source::kCutsceneGroups[i];
    return nullptr;
}
const uint32_t* CrowTransfer::displayGroups() const {
    return telling() ? cut_index_<story_.cutCount() ? story_.cut(cut_index_).groups : nullptr : sourceGroups(scene_,cut());
}
size_t CrowTransfer::residentBytes() const {
    size_t bytes=story_.residentBytes();for(const auto& cut:poses_)for(const auto& p:cut)
        bytes+=p.playback.residentBytes()+(p.skin?p.model->bone_count*sizeof(Mat34):0);
    return bytes;
}
}
