#include "visuals/surface_effects.h"
#include <filesystem>
#include <cassert>
#include <cstdio>
#include <cmath>
#include <map>
#include <vector>
extern "C" {u32 __ctru_linear_heap=0,__ctru_linear_heap_size=0;}
using namespace ds;using namespace ds::visuals;namespace fs=std::filesystem;
static void texture(const fs::path& dir,const char* name,unsigned size,int fmt=GPU_ETC1A4) {
    FILE* f=fopen((dir/name).c_str(),"wb");assert(f);unsigned v[]={size,size,unsigned(fmt)};assert(fwrite(v,sizeof(v),1,f)==1);fclose(f);
}
static void clean(){assert(spy::linear.empty()&&texture_mock::live.empty());}
static void water(const fs::path& dir) {
    // Minimal HOST-only surface fixture; no claim that Firelink contains water.
    struct Payload {WaterPatch patch;WaterVertex vertices[3];uint16_t indices[3];};
    Payload p{};p.patch.index_count=3;p.patch.max[0]=p.patch.max[2]=1;
    p.vertices[1].position[0]=1;p.vertices[2].position[2]=1;
    for(unsigned i=0;i<3;++i){p.vertices[i].normal[1]=1;p.indices[i]=i;std::memset(p.vertices[i].color,255,4);}
    constexpr unsigned bytes=sizeof(WaterPatch)+3*sizeof(WaterVertex)+6;
    WaterHeader h{dsf::fourcc('D','S','W','1'),1,sizeof(WaterHeader),sizeof(WaterHeader)+bytes,3,3,1,crc32(&p,bytes),0};
    FILE* f=fopen((dir/"water.dsw").c_str(),"wb");assert(f);assert(fwrite(&h,sizeof(h),1,f)==1&&fwrite(&p,bytes,1,f)==1);fclose(f);
}
static void depth(const spy::State& s){assert(s.depth&&s.depth_function==GPU_GREATER&&s.depth_write==GPU_WRITE_COLOR&&s.cull==GPU_CULL_NONE&&!s.alpha);}
int main(int argc,char** argv) {
    spy::model_texenv_flush=true;
    assert(argc==3);const fs::path bundle=argv[1],dir=argv[2];fs::create_directories(dir);
    for(const char* f:{"fog_gates.fgx","bombs.bfx"})fs::copy_file(bundle/"maps/m18_01_00_00"/f,dir/f,fs::copy_options::overwrite_existing);
    water(dir);
    texture(dir,"fog_20032.t3x",128);texture(dir,"fog_20035.t3x",256);
    texture(dir,"treasure_1036.t3x",128);texture(dir,"bonfire_flame.t3x",256);texture(dir,"water_normal.t3x",128);
    for(unsigned id:{991,801,1046,20016,20031,1055,20030,50153}){char name[32];snprintf(name,sizeof(name),"bomb_%u.t3x",id);texture(dir,name,128);}
    TreasureFrame frame;frame.count=2;frame.points[0].position={0,1,-3};frame.points[1]={{2,1,-3},0,0,true};
    SurfaceVertex v[12];assert(treasureVertices(frame,.1f,{1,0,0},{0,1,0},v,12)==12);
    assert(v[0].color[3]==255&&v[0].color[0]==128&&v[6].color[1]==255);
    assert(std::fabs(v[1].position[0]-v[0].position[0]-.46875f)<1e-6);
    assert(std::fabs(v[7].position[0]-v[6].position[0]-1.5f)<1e-6);
    assert(treasureVertices(frame,0,{1,0,0},{0,1,0},v,6)==6&&v[0].color[3]==192);
    assert(treasureVertices(frame,NAN,{1,0,0},{0,1,0},v,12)==0);
    CoatingFrame coating;SurfaceVertex cv[CoatingFrame::kCapacity*6];
    Mat34 weapon{};weapon.m[0][0]=weapon.m[1][1]=weapon.m[2][2]=1;weapon.m[0][3]=2;
    for(uint32_t goods:{310u,311u}) {
        gameplay::PlayerEffects::Coating effect{goods,202000,59.95f,0,false};
        coating=coatingPresentation(effect,weapon);assert(coating.count==4 && coating.goods==goods);
        const auto* anchors=weapon_fx_source::anchors(202000);
        assert(coating.points[0].x==2+anchors->points[0][0]);
        assert(coatingVertices(coating,{1,0,0},{0,1,0},cv,24)==24);
        assert(std::fabs(cv[1].position[0]-cv[0].position[0]-.625f)<1e-6);
        assert(cv[0].color[0]==255 && cv[0].color[1]==(goods==310?128:188));
        assert(cv[0].color[3]>=126 && cv[0].color[3]<=128);
        coating.age=1;assert(coatingVertices(coating,{1,0,0},{0,1,0},cv,7)==6 && cv[0].color[3]==255);
        coating.age=NAN;assert(coatingVertices(coating,{1,0,0},{0,1,0},cv,24)==0);
    }
    coating=coatingPresentation({311,202000,59,0,false},weapon);
    SurfaceEffects fx;assert(fx.init(dir.c_str(),true,true,true)&&fx.treasuresReady()&&fx.waterReady()&&fx.flameReady());
    const auto view=Mat4::identity();RenderSettings settings;settings.fog=false;VisParams vis;vis.draw_distance=10000;
    float color[]={.1f,.2f,.3f};float sh[3][4]{};C3D_Tex dummy;RenderStats stats;
    fx.drawGates(FogGateFrame{2,{{1811991,true},{1811701,true}}},view,settings,nullptr,color,&dummy,&stats);
    assert(!spy::array_draws.empty());depth(spy::array_draws.back().state);assert(spy::array_draws.back().state.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    fx.advance(5);fx.drawGates(FogGateFrame{2,{{1811991,true},{1811701,true}}},view,settings,nullptr,color,&dummy,&stats);
    fx.drawTreasures(frame,view,settings,nullptr,color,&dummy,&stats);
    auto s=spy::array_draws.back().state;depth(s);assert(s.blend[3]==GPU_ONE&&s.env[0].func[1]==GPU_MODULATE);
    assert(s.uniform[spy::location("uvScale")][0]==.79f);
    const auto core_draws=spy::array_draws.size();const auto core_vertices=stats.vertices;
    fx.drawTreasures(frame,view,settings,nullptr,color,&dummy,&stats,coating);
    assert(spy::array_draws.size()==core_draws+1 && spy::array_draws.back().count==36);
    assert(stats.vertices-core_vertices==36);depth(spy::array_draws.back().state);
    assert(spy::array_draws.back().state.blend[3]==GPU_ONE);
    for(float x:s.uniform[spy::location("flow")])assert(x==0);
    for(unsigned i=1;i<6;++i)assert(s.env[i].func[0]==GPU_REPLACE&&s.env[i].func[1]==GPU_REPLACE);
    dsl::FlameRecord flame{};flame.height=2;flame.width=1;flame.columns=flame.rows=8;flame.cycle_seconds=1;
    const auto previous=spy::array_draws.size();fx.drawBonfires(&flame,1,1,view,vis,settings,nullptr,color,&dummy,&stats);
    assert(spy::array_draws.size()==previous+1);
    depth(spy::array_draws.back().state);assert(spy::array_draws.back().state.blend[3]==GPU_ONE);
    gameplay::ProjectilePool pool;Mat34 hand{};hand.m[0][0]=hand.m[1][1]=hand.m[2][2]=1;
    BombFxData source;assert(loadBombFx((dir/"bombs.bfx").c_str(),&source)==LoadError::None);
    const auto bomb_start=spy::array_draws.size();
    const float held=(source.header->held_start+source.header->held_end)*.5f;
    fx.drawBombs(pool,view,settings,nullptr,color,&dummy,&hand,0,held,&stats);
    freeBombFx(&source);assert(spy::array_draws.size()>bomb_start);
    depth(spy::array_draws.back().state);assert(spy::array_draws.back().state.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    fx.drawWater(view,vis,settings,nullptr,color,sh,&dummy,&stats);assert(!spy::draws.empty());
    depth(spy::draws.back());assert(spy::draws.back().blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    fx.drawGates(FogGateFrame{1,{{1811991,true}}},view,settings,nullptr,color,&dummy,&stats);s=spy::array_draws.back().state;
    depth(s);assert(s.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);for(unsigned i=1;i<6;++i)assert(s.env[i].func[0]==GPU_REPLACE);
    // Stereo's second eye (setReplay): the first eye's draws again, from the vertices it built, with
    // other inputs ignored and no linear memory written or flushed while the GPU may still read it.
    // Shadows and projectile proxies (empty pool here) are not covered. Calls/memory only.
    struct EyeDraws {std::vector<spy::ArrayDraw> arrays;std::vector<spy::State> elements;};
    auto draw_eye=[&](bool replay){
        const size_t a=spy::array_draws.size(),e=spy::draws.size();
        const TreasureFrame none;fx.setReplay(replay);
        fx.drawGates(replay ? FogGateFrame{} : FogGateFrame{2,{{1811991,true},{1811701,true}}},view,settings,nullptr,color,&dummy,&stats);
        fx.drawTreasures(replay ? none : frame,view,settings,nullptr,color,&dummy,&stats,replay ? CoatingFrame{} : coating);
        fx.drawBonfires(&flame,1,replay ? 0 : 1,view,vis,settings,nullptr,color,&dummy,&stats);
        fx.drawBombs(pool,view,settings,nullptr,color,&dummy,replay ? nullptr : &hand,0,held,&stats);
        fx.drawWater(view,vis,settings,nullptr,color,sh,&dummy,&stats);
        fx.setReplay(false);
        return EyeDraws{{spy::array_draws.begin()+a,spy::array_draws.end()},{spy::draws.begin()+e,spy::draws.end()}};
    };
    auto same_state=[](const spy::State& a,const spy::State& b){
        return !std::memcmp(a.env,b.env,sizeof(a.env)) && !std::memcmp(a.uniform,b.uniform,sizeof(a.uniform)) &&
               !std::memcmp(a.blend,b.blend,sizeof(a.blend)) && a.depth==b.depth && a.depth_write==b.depth_write &&
               a.alpha==b.alpha && a.cull==b.cull && a.fog_mode==b.fog_mode && a.fog_color==b.fog_color;};
    fx.advance(.25f);const unsigned eye_flushes=spy::range_flushes;
    const auto left=draw_eye(false);assert(spy::range_flushes>eye_flushes && left.arrays.size()>=4 && !left.elements.empty());
    std::map<void*,std::vector<uint8_t>> linear;
    for(const auto& [p,n]:spy::linear)linear[p].assign(static_cast<uint8_t*>(p),static_cast<uint8_t*>(p)+n);
    const unsigned left_flushes=spy::range_flushes;
    const auto right=draw_eye(true);
    assert(spy::range_flushes==left_flushes);
    for(const auto& [p,n]:spy::linear)assert(!std::memcmp(p,linear.at(p).data(),n));
    assert(right.arrays.size()==left.arrays.size() && right.elements.size()==left.elements.size());
    for(size_t i=0;i<left.arrays.size();++i)
        assert(right.arrays[i].first==left.arrays[i].first && right.arrays[i].count==left.arrays[i].count &&
               same_state(right.arrays[i].state,left.arrays[i].state));
    for(size_t i=0;i<left.elements.size();++i)assert(same_state(right.elements[i],left.elements[i]));
    // The next frame builds from its own inputs again; a replay right after advance has nothing to repeat.
    fx.advance(.25f);const auto next=draw_eye(false);assert(spy::range_flushes>left_flushes && next.arrays.size()==left.arrays.size());
    fx.advance(.25f);const auto stale=draw_eye(true);assert(stale.arrays.empty());
    fx.shutdown();clean();
    TreasureVisuals t;for(unsigned i=0;i<3;++i){assert(t.init(dir.c_str())&&t.gpuBytes()==16384+(TreasureFrame::kCapacity+CoatingFrame::kCapacity)*6*sizeof(SurfaceVertex));t.shutdown();clean();}
    texture_mock::fail_at=texture_mock::calls+1;assert(!t.init(dir.c_str()));t.shutdown();clean();texture_mock::fail_at=0;
    spy::linear_fail_at=spy::linear_calls+1;assert(!t.init(dir.c_str()));clean();spy::linear_fail_at=0;
    texture(dir,"treasure_1036.t3x",64);assert(!t.init(dir.c_str()));clean();
    fs::remove(dir/"treasure_1036.t3x");assert(fx.init(dir.c_str(),false,false,false)&&!fx.treasuresReady());fx.shutdown();clean();
    texture(dir,"treasure_1036.t3x",128);
    assert(fx.init(dir.c_str(),false,false,false)&&fx.treasuresReady());fx.shutdown();clean();
    fs::remove(dir/"fog_20035.t3x");assert(!fx.init(dir.c_str(),false,true,true)&&!fx.ready());fx.shutdown();clean();
    puts("PASS production surface owners: original core vertices, additive vs source-over, depth/no-depth-write, six-stage TEV reset across fog/treasure/bonfire/bombs/water, stereo second-eye replay without linear writes, repeated lifecycle and missing/corrupt texture fallback; GPU spy only");
}
