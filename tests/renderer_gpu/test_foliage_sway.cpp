// Wind in plants: the one vertex uniform a swaying material takes, through citro3d and through the shortcut, against the
// game's formula. Real scene file, GPU call spy; the shader's arithmetic is tests/converter/test_world_shader.py's.
//   foliage_sway_tests <map folder with scene.dsm> [dump]     dump: every draw and every uniform write, for old against new
#include "engine/renderer/renderer.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <tex3ds.h>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x02000000u;}
namespace ds {bool ScreenDither::init(){return false;} void ScreenDither::shutdown(){} void ScreenDither::begin(uint32_t,unsigned,unsigned){} bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;} bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}}
namespace ds {bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}}
using namespace ds;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);return 1;}}while(0)
constexpr int kSway=11;                          // spy::location("sway")
static const float kSh[3][4]={{.2f,.1f,.1f,.5f},{.2f,.1f,.1f,.5f},{.2f,.1f,.1f,.5f}};

static bool near(float a,double b){return std::fabs(a-b)<=1e-5*std::fmax(1.0,std::fabs(b));}
// FRPG_Phn_*Foliage* and *Ivy* (knowledge base 237), one phase for the whole map.
static double cosines(double p){return std::cos(p)*std::cos(3*p)*std::cos(5*p)*std::cos(7*p);}
static bool matches(const float* got,uint16_t material,const float* scale,double seconds) {
    const double p=.3*seconds,turn=(material&7)*M_PI/8,level=.1*cosines(p),up=.1*.4*cosines(p/2);
    return near(got[0],level*std::cos(turn)/scale[0]) && near(got[1],(material&0x20 ? up : 0)/scale[1]) &&
           near(got[2],level*std::sin(turn)/scale[2]) && got[3]==0;
}

struct View {Scene scene;DrawItem items[2048];DrawList list;const SceneData* s=nullptr;};
static void frame(Renderer& r,View& v,std::vector<spy::State>* draws,unsigned* writes) {
    spy::draws.clear();std::memset(spy::uniform_writes,0,sizeof(spy::uniform_writes));
    r.beginFrame();r.drawScene(v.scene,v.list,Vec3(0,0,0),0,0,kSh,nullptr);r.endFrame();
    *draws=spy::draws;if(writes)std::memcpy(writes,spy::uniform_writes,sizeof(spy::uniform_writes));
}

int main(int argc,char** argv) {
    if(argc<2)return 2;
    const std::string dir=argv[1];texture_mock::accept_import=true;
    Renderer r;static View v;CHECK(r.init());CHECK(r.setFastSubmit(1)==1);
    CHECK(spy::uniform_writes[kSway]==1);        // the register is a number before the first still vertex multiplies it by 0
    CHECK(v.scene.open((dir+"/scene.dsm").c_str(),&r)==LoadError::None);
    v.s=&v.scene.data();RenderSettings settings;CHECK(r.bindScene(v.s,(dir+"/textures").c_str(),settings));
    const auto& s=*v.s;auto* materials=const_cast<dsf::Material*>(s.materials);
    StreamConfig sc;sc.geometry_budget=28u<<20;sc.lod0_radius=sc.load_radius=48;StreamStats st;
    // The densest place of the map by swaying vertices, or where the player starts.
    Vec3 eye(s.info->start_pos[0],s.info->start_pos[1],s.info->start_pos[2]);uint32_t most=0;
    for(uint32_t ci=0;ci<s.chunk_count;++ci){const auto& ch=s.chunks[ci];uint32_t n=0;
        for(uint32_t bi=ch.first_batch;bi<ch.first_batch+ch.batch_count;++bi)if(s.materials[s.batches[bi].material].reserved&dsf::kSwayMoves)n+=s.batches[bi].index_count;
        if(n>most){most=n;eye=Vec3((ch.aabb_min[0]+ch.aabb_max[0])*.5f,(ch.aabb_min[1]+ch.aabb_max[1])*.5f,(ch.aabb_min[2]+ch.aabb_max[2])*.5f);}}
    v.scene.preload(eye,sc,&st);
    v.list.items=v.items;v.list.capacity=2048;
    for(uint32_t ci=0;ci<s.chunk_count;++ci){const auto& ch=s.chunks[ci];if(!v.scene.cellBlob(ch.cell,0))continue;
        for(uint32_t bi=ch.first_batch;bi<ch.first_batch+ch.batch_count && v.list.count<2048;++bi){DrawItem item{};item.chunk=ci;item.batch=bi;v.items[v.list.count++]=item;}}
    CHECK(v.list.count>8);
    if(argc>2) {
        // The scene as it is; the words of a real frame differ exactly when one of these lines does.
        spy::draws.clear();spy::log_uniforms=true;
        for(int fast=0;fast<2;++fast) {
            r.setFastSubmit(fast);r.beginFrame();r.drawScene(v.scene,v.list,Vec3(0,0,0),0,0,kSh,nullptr);r.endFrame();
        }
        std::printf("draws %zu\n",spy::draws.size());return 0;
    }
    const uint32_t batches=v.list.count;
    std::vector<uint16_t> own(s.material_count);
    for(uint32_t i=0;i<s.material_count;++i){own[i]=materials[i].reserved;materials[i].reserved=0;}
    std::vector<spy::State> draws,other;unsigned writes[32];
    // A scene without plants never touches the register.
    for(int fast=0;fast<2;++fast) {
        r.setFastSubmit(fast);fast_spy::draws=0;frame(r,v,&draws,writes);
        CHECK(draws.size()==batches && writes[kSway]==0 && fast_spy::draws==(fast ? batches : 0));
    }
    // One material in two sways, each its own way.
    for(uint32_t i=0;i<s.material_count;i+=2)materials[i].reserved=uint16_t(0x10|(i/2%8)|(i&4 ? 0x20 : 0));
    // What stands still before the first plant keeps the register of the frame before; its amplitude of 0 makes nothing of it.
    const auto same=[&](uint32_t i) {
        for(int u=0;u<32;++u)if((u!=kSway || materials[s.batches[v.items[i].batch].material].reserved) &&
                                std::memcmp(draws[i].uniform[u],other[i].uniform[u],sizeof(other[i].uniform[u])))return false;
        return true;
    };
    double seconds=0;
    for(float dt:{0.f,.5f,1/30.f,10.f,20.f,-1.f}) {
        r.advanceSway(dt);if(dt>0)seconds+=dt;
        for(int fast=0;fast<2;++fast) {
            r.setFastSubmit(fast);frame(r,v,&draws,writes);CHECK(draws.size()==batches);
            unsigned expected=0;const float* last=nullptr;
            for(uint32_t i=0;i<batches;++i) {
                const auto& m=materials[s.batches[v.items[i].batch].material];if(!m.reserved)continue;
                const float* got=draws[i].uniform[kSway];
                CHECK(matches(got,m.reserved,s.chunks[v.items[i].chunk].dq_scale,seconds));
                if(!last || std::memcmp(last,got,12))++expected;
                last=got;
            }
            CHECK(last && writes[kSway]==expected);  // only when it changes
            if(!fast){other=draws;continue;}
            for(uint32_t i=0;i<batches;++i)CHECK(same(i));
        }
        frame(r,v,&other,nullptr);               // the other eye, and a paused game
        for(uint32_t i=0;i<batches;++i)CHECK(same(i));
    }
    // The file's own plants, if it has any: what they cost.
    unsigned plants=0;
    for(uint32_t i=0;i<s.material_count;++i){materials[i].reserved=own[i];CHECK(!(own[i]&0xff) || (own[i]&dsf::kSwayMoves));}   // the high byte: its texture's flow
    for(uint32_t i=0;i<batches;++i)plants+=(materials[s.batches[v.items[i].batch].material].reserved&dsf::kSwayMoves)!=0;
    frame(r,v,&draws,writes);
    std::printf("sway: %u draws, %u of plants, %u uploads\n",batches,plants,writes[kSway]);
    v.scene.close();r.shutdown();CHECK(spy::linear.empty() && texture_mock::live.empty());
    std::printf("foliage sway checks=%u failures=0; command words and picture NOT verified here\n",checks);
}
