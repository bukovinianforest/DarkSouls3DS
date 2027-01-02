// Which draws of the map are compared a little nearer than they are (decalDepthMapping): per draw, in the order of a real
// frame, for both passes, both eyes, both depth modes, through citro3d and through the shortcut. Real scene file, GPU call spy.
//   decal_depth_state_tests <map folder with scene.dsm> [background]
// The map needs opaque, alpha-tested and see-through batches where the player starts: one without them says "map not suitable" and
// exits with 3 (m18_00 has no such place). `background`: the background pass must have been drawn as well; without the word the
// program only says whether it was.
#include "engine/renderer/renderer.h"
#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <vector>
#include <tex3ds.h>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x02000000u;}
namespace ds {bool ScreenDither::init(){return false;} void ScreenDither::shutdown(){} void ScreenDither::begin(uint32_t,unsigned,unsigned){} bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;} bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}}
namespace ds {bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}}
using namespace ds;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);return 1;}}while(0)
static const float kSh[3][4]={{.2f,.1f,.1f,.5f},{.2f,.1f,.1f,.5f},{.2f,.1f,.1f,.5f}};

constexpr int kNotSuitable=3;
static bool need_background=false;
static bool has(const spy::State& s,const DepthMapping& m,bool z_buffer) {
    return s.z_buffer==z_buffer && s.depth_scale==m.scale && s.depth_offset==m.offset;
}

struct Seen {unsigned background=0,opaque=0,tested=0,transparent=0;};
// One drawScene: every draw against its material, and what it leaves behind.
static int pass(Renderer& r,const Scene& scene,const DrawList& list,SceneDrawPass which,Seen* seen) {
    const auto& s=scene.data();const auto& set=r.settings();const bool z=set.fog_depth==FogDepthMode::Perspective;
    const DepthMapping plain{fogDepthScale(set.fog_depth,set.znear),0},decal=decalDepthMapping(set.fog_depth,set.znear,set.zfar);
    CHECK(decal.offset>0 && decal.scale<plain.scale);
    spy::draws.clear();spy::depth_maps=0;
    r.drawScene(scene,list,viewMatrix(Vec3(0,0,0),0,0),kSh,nullptr,which);
    size_t at=0;unsigned changes=0;int last_pass=-1,last_blend=-1;
    for(uint32_t i=0;i<list.count;++i) {
        const auto& m=s.materials[s.batches[list.items[i].batch].material];
        if((which==SceneDrawPass::Transparent)!=(m.pass==dsf::kPassTransparent))continue;
        CHECK(at<spy::draws.size());
        const auto& d=spy::draws[at++];
        if(m.pass==dsf::kPassBackground){++seen->background;CHECK(has(d,{-1,0},!set.distance_fog));}
        else if(m.pass==dsf::kPassTransparent){++seen->transparent;CHECK(has(d,decal,z));}
        else if(m.blend==dsf::kBlendAlphaTest){++seen->tested;CHECK(has(d,decal,z));}
        else {++seen->opaque;CHECK(has(d,plain,z));}
        changes+=m.pass!=last_pass || m.blend!=last_blend;last_pass=m.pass;last_blend=m.blend;
    }
    CHECK(at && at==spy::draws.size());                  // the same draws as before, in the same order
    CHECK(spy::depth_maps<=changes+1);                   // only with the pass or the blend mode, and once at the end
    if(last_pass!=dsf::kPassBackground)CHECK(has(spy::state,plain,z));  // shadows, characters and effects follow
    return 0;
}

static int run(const std::string& dir,FogDepthMode mode) {
    Renderer r;Scene scene;CHECK(r.init());
    CHECK(scene.open((dir+"/scene.dsm").c_str(),&r)==LoadError::None);
    const auto& s=scene.data();
    RenderSettings settings;settings.zfar=52;settings.fog_depth=mode;settings.distance_fog=mode==FogDepthMode::Linear;
    CHECK(r.bindScene(&s,(dir+"/textures").c_str(),settings));
    StreamConfig sc;sc.geometry_budget=28u<<20;sc.lod0_radius=sc.load_radius=48;StreamStats st;
    scene.preload(Vec3(s.info->start_pos[0],s.info->start_pos[1],s.info->start_pos[2]),sc,&st);
    std::vector<DrawItem> items(4096);DrawList list;list.items=items.data();list.capacity=4096;
    for(uint32_t ci=0;ci<s.chunk_count;++ci){const auto& ch=s.chunks[ci];if(!scene.cellBlob(ch.cell,0))continue;
        for(uint32_t bi=ch.first_batch;bi<ch.first_batch+ch.batch_count && list.count<4096;++bi){DrawItem item{};item.chunk=ci;item.batch=bi;items[list.count++]=item;}}
    unsigned opaque=0,tested=0,transparent=0,background=0;
    for(uint32_t i=0;i<list.count;++i) {
        const auto& m=s.materials[s.batches[items[i].batch].material];
        ++(m.pass==dsf::kPassBackground?background:m.pass==dsf::kPassTransparent?transparent:m.blend==dsf::kBlendAlphaTest?tested:opaque);
    }
    if(!opaque || !tested || !transparent || (need_background && !background)) {
        std::printf("map not suitable: where the player starts it has %u opaque, %u alpha tested, %u see-through and %u background batches; nothing was checked\n",
                    opaque,tested,transparent,background);
        scene.close();r.shutdown();return kNotSuitable;
    }
    // The order of Scene::buildDrawList: pass, then blend mode. Then any order: no draw may inherit a mapping.
    const auto key=[&](const DrawItem& i){const auto& m=s.materials[s.batches[i.batch].material];return m.pass*16+m.blend;};
    for(bool sorted:{true,false}) {
        if(sorted)std::stable_sort(items.begin(),items.begin()+list.count,[&](const DrawItem& a,const DrawItem& b){return key(a)<key(b);});
        else std::shuffle(items.begin(),items.begin()+list.count,std::minstd_rand(1));
        for(float slider:{0.f,1.f})for(int fast=0;fast<2;++fast) {
            r.setStereoSlider(slider);CHECK(r.setFastSubmit(fast)==fast);fast_spy::draws=0;
            Seen seen;r.beginFrame();
            for(unsigned eye=0;eye<r.eyeCount();++eye) {
                if(eye)r.beginRightEye();
                if(pass(r,scene,list,SceneDrawPass::Opaque,&seen) || pass(r,scene,list,SceneDrawPass::Transparent,&seen))return 1;
            }
            r.endFrame();
            CHECK(has(spy::state,{-1,0},true));       // the picture and the HUD
            CHECK(seen.opaque && seen.tested && seen.transparent && (fast_spy::draws>0)==(fast==1));
            CHECK((seen.background>0)==(background>0));
            if(sorted && !fast && slider==0)std::printf("draws: %u background, %u opaque, %u alpha tested, %u see-through\n",
                                                        seen.background,seen.opaque,seen.tested,seen.transparent);
        }
    }
    if(!background)std::printf("the background pass is NOT covered: this map has none where the player starts\n");
    scene.close();r.shutdown();CHECK(spy::linear.empty() && texture_mock::live.empty());
    return 0;
}

int main(int argc,char** argv) {
    if(argc!=2 && !(argc==3 && std::string(argv[2])=="background"))return 2;
    need_background=argc==3;
    texture_mock::accept_import=true;
    for(FogDepthMode mode:{FogDepthMode::Perspective,FogDepthMode::Linear})if(const int failed=run(argv[1],mode))return failed;
    std::printf("decal depth state checks=%u failures=0; command words and picture NOT verified here\n",checks);
}
