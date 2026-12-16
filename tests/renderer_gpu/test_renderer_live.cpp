#include "engine/renderer/renderer.h"
#include "engine/renderer/citro3d_queue_3ds.h"
#include <algorithm>
#include <string>
#include <cstdio>
#include <cstring>
#include <vector>
#include <cmath>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x01000000u;}
namespace ds {
bool ScreenDither::init(){return false;}void ScreenDither::shutdown(){}
void ScreenDither::begin(uint32_t,unsigned,unsigned){} bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;}bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}
bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}
}
using namespace ds;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"Live renderer line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static bool same(const spy::State& a,const spy::State& b,bool character=false){
    if(a.fog_mode!=b.fog_mode||a.alpha!=b.alpha||a.cutoff!=b.cutoff||a.cull!=b.cull)return false;
    if(a.fog_mode==GPU_FOG&&(a.fog_color!=b.fog_color||std::memcmp(a.fog.data,b.fog.data,sizeof(a.fog.data))))return false;
    for(unsigned i=0;i<6;++i)if(std::memcmp(&a.env[i],&b.env[i],sizeof(C3D_TexEnv)))return false;
    for(unsigned i=0;i<3;++i)if(a.filter[i]!=b.filter[i])return false;
    return !std::memcmp(a.uniform,b.uniform,sizeof(float)*4*(character?10:7));
}
int main(int argc,char** argv){
    if(argc!=3){std::fprintf(stderr,"usage: renderer_live <scene.dsm> <c2250.dsa>\n");return 2;}
    Renderer renderer;Scene scene;CHECK(renderer.init());CHECK(scene.open(argv[1],&renderer)==LoadError::None);
    CHECK(renderer.bindScene(&scene.data(),"/no-textures",RenderSettings()));
    Vec3 eye;for(unsigned i=0;i<scene.data().entity_count;++i)if(scene.data().entities[i].entity_id==1012962){const auto& e=scene.data().entities[i];eye=Vec3(e.pos[0],e.pos[1],e.pos[2]);break;}
    StreamConfig cfg;cfg.load_radius=24;cfg.lod0_radius=24;cfg.geometry_budget=32u<<20;StreamStats stats;scene.preload(eye,cfg,&stats);
    DrawList list;CHECK(Scene::allocDrawList(&list,scene.data().batch_count));VisParams view;view.eye=eye;view.draw_distance=80;view.use_draw_groups=false;scene.buildDrawList(view,&list);CHECK(list.count>0);
    float sh[3][4]={{.1f,.1f,.1f,.5f},{.2f,.2f,.2f,.4f},{.3f,.3f,.3f,.3f}};RenderStats render_stats;
    auto draw=[&](){spy::draws.clear();renderer.beginFrame();renderer.drawScene(scene,list,eye,0,0,sh,&render_stats);renderer.endFrame();return spy::draws;};
    const auto original=draw();CHECK(!original.empty());
    const auto again=draw();CHECK(again.size()==original.size());for(unsigned i=0;i<again.size();++i)CHECK(same(again[i],original[i]));
    // Dynamic fog: a source override reaches the draws, and a new revision rebuilds the bound LUT.
    FogOverride fog;for(unsigned i=0;i<kFogLutEntries;++i)fog.visibility[i]=.25f;fog.color[0]=.2f;fog.color[1]=.3f;fog.color[2]=.4f;fog.revision=1;
    renderer.setFogOverride(&fog,&fog);const auto source=draw();CHECK(source.size()==original.size());bool fog_changed=false;
    for(unsigned i=0;i<source.size();++i)fog_changed|=std::memcmp(source[i].fog.data,original[i].fog.data,sizeof(C3D_FogLut))!=0;CHECK(fog_changed);
    for(unsigned i=0;i<kFogLutEntries;++i)fog.visibility[i]=.75f;++fog.revision;const auto revised=draw();bool rebuilt=false;
    for(unsigned i=0;i<source.size();++i)rebuilt|=std::memcmp(source[i].fog.data,revised[i].fog.data,sizeof(C3D_FogLut))!=0;CHECK(rebuilt);
    // Actual character uniforms/material path, real converted model and release owner.
    CharacterData character;CHECK(ds::loadCharacter(argv[2],&character)==LoadError::None);CharacterGpu gpu;CHECK(renderer.loadCharacter(character,"/no-character-textures",&gpu));
    std::vector<Mat34> skin(character.bone_count);for(auto& m:skin){m={};m.m[0][0]=m.m[1][1]=m.m[2][2]=1;}
    auto draw_char=[&](){spy::draws.clear();renderer.beginFrame();renderer.drawCharacter(gpu,skin.data(),Vec3(),0,eye,0,0,sh,0,&render_stats);renderer.endFrame();return spy::draws;};
    const auto char_original=draw_char();CHECK(!char_original.empty());
    const auto char_again=draw_char();CHECK(char_again.size()==char_original.size());for(unsigned i=0;i<char_again.size();++i)CHECK(same(char_again[i],char_original[i],true));
    renderer.freeCharacter(&gpu);freeCharacter(&character);Scene::freeDrawList(&list);scene.close();renderer.shutdown();
    CHECK(spy::linear.empty());CHECK(texture_mock::live.empty());
    // A second renderer reaches the identical state for the same scene and view.
    Renderer full;Scene full_scene;CHECK(full.init());CHECK(full_scene.open(argv[1],&full)==LoadError::None);
    CHECK(full.bindScene(&full_scene.data(),"/no-textures",RenderSettings()));
    full_scene.preload(eye,cfg,&stats);DrawList full_list;CHECK(Scene::allocDrawList(&full_list,full_scene.data().batch_count));full_scene.buildDrawList(view,&full_list);
    spy::draws.clear();full.beginFrame();full.drawScene(full_scene,full_list,eye,0,0,sh,&render_stats);full.endFrame();CHECK(spy::draws.size()==original.size());
    for(unsigned i=0;i<original.size();++i)CHECK(same(original[i],spy::draws[i]));
    // Opt-in early GPU start (submit_split): identical draws; flush, split and queue-run order;
    // fallback without a recorded GX queue. Calls only: GPU overlap and timing are NOT verified.
    auto frame_events=[&](){spy::events.clear();spy::draws.clear();full.beginFrame();full.drawScene(full_scene,full_list,eye,0,0,sh,&render_stats);full.endFrame();return spy::events;};
    auto default_frame=[](const std::vector<spy::Event>& e){return e.size()==1&&e[0].kind=='E'&&e[0].value==0;};
    CHECK(default_frame(frame_events()));
    CHECK(!full.setSubmitSplit(8));CHECK(full.submitSplit()==0);CHECK(full.setSubmitSplit(0));CHECK(default_frame(frame_events()));
    gxCmdQueue_s queue;g_citro3d_queue=&queue;
    // End of frame: an idle queue is stopped, so C3D_FrameEnd queues and starts the rest as citro3d
    // does. A busy queue is only polled (timeout 0, no CPU wait) and left running: the last list and
    // the display transfers queue behind the split lists. The next frame starts again with F S R.
    // This checks the call order only, not the absence of a hardware race.
    for(const uint32_t every:{1u,8u})for(const bool busy:{false,true}){
        CHECK(full.setSubmitSplit(every));CHECK(full.submitSplit()==every);spy::queue_busy=busy;
        const auto split=frame_events();CHECK(spy::draws.size()==original.size());
        for(unsigned i=0;i<original.size();++i)CHECK(same(original[i],spy::draws[i]));
        const size_t splits=std::min<size_t>(spy::draws.size()/every,Renderer::kMaxSubmitSplits);CHECK(splits>0);
        std::string order;for(const auto& e:split)order+=e.kind;
        CHECK(order=="FSR"+std::string(splits-1,'S')+(busy?"FWE":"FWPE"));
        for(const auto& e:split)if(e.kind=='S'||e.kind=='E')CHECK(e.value==GX_CMDLIST_FLUSH);
        for(const auto& e:split)if(e.kind=='W')CHECK(e.value==0);
    }
    spy::queue_busy=false;
    CHECK(full.setSubmitSplit(0));CHECK(default_frame(frame_events()));
    // Stereo (3D slider). With the GX queue hook and room in the command buffer the right eye is
    // submitted behind the running left eye: flush, the left list (it flushes itself), the left
    // transfer, a queue run and no C3D_FrameBegin between the eyes; the frame ends on the early-submit
    // path. Without room, with overlap off or without the hook, the left eye's frame ends and
    // C3D_FrameBegin waits for the GPU as before. left_words models the left eye's list (spy draws
    // write no command words). Calls only: GPU ordering, overlap and timing are NOT verified.
    full.setStereoSlider(1.0f);CHECK(full.eyeCount()==2);
    float usage=0;
    auto stereo_frame=[&](uint32_t left_words,unsigned* frames){
        spy::events.clear();spy::draws.clear();const unsigned before=spy::frames;
        full.beginFrame();full.drawScene(full_scene,full_list,eye,0,0,sh,&render_stats);gpuCmdBufOffset+=left_words;
        full.beginRightEye();usage=full.cmdBufUsage();full.drawScene(full_scene,full_list,eye,0,0,sh,&render_stats);full.endFrame();
        *frames=spy::frames-before;std::string order;for(const auto& e:spy::events)order+=e.kind;return order;};
    unsigned frames=0;full.resetStereoSubmitStats();CHECK(full.stereoOverlap());
    for(const bool busy:{false,true}){
        spy::queue_busy=busy;CHECK(stereo_frame(100000,&frames)==(busy?"FSTRFWE":"FSTRFWPE"));CHECK(frames==1);
        CHECK(spy::draws.size()==2*original.size());CHECK(usage*spy::kCmdBufWords>=100000);
        for(const auto& e:spy::events)if(e.kind=='S'||e.kind=='E')CHECK(e.value==GX_CMDLIST_FLUSH);
    }
    spy::queue_busy=false;
    const auto waited="FSTEE";  // left list and transfer, C3D_FrameEnd(0), C3D_FrameBegin, the right frame's C3D_FrameEnd(0)
    CHECK(stereo_frame(120000,&frames)==waited);CHECK(frames==2);CHECK(spy::draws.size()==2*original.size());
    full.setStereoOverlap(false);CHECK(stereo_frame(0,&frames)==waited);CHECK(frames==2);full.setStereoOverlap(true);
    g_citro3d_queue=nullptr;CHECK(stereo_frame(0,&frames)==waited);CHECK(frames==2);
    {const auto& s=full.stereoSubmitStats();CHECK(s.overlapped==2&&s.waited==3&&s.full==1);}
    full.resetStereoSubmitStats();CHECK(full.stereoSubmitStats().overlapped==0);
    full.setStereoSlider(0.0f);CHECK(full.eyeCount()==1);CHECK(default_frame(frame_events()));
    Scene::freeDrawList(&full_list);full_scene.close();full.shutdown();CHECK(spy::linear.empty()&&texture_mock::live.empty());
    std::printf("Actual Renderer C++ + C3D boundary spy: %u checks; world draws=%zu; source fog revisions; stereo overlap/fallback call order. GPU pixels/performance NOT verified.\n",checks,original.size());
}
