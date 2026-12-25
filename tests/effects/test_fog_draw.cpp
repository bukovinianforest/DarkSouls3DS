#include "visuals/fog_gate_visuals.h"
#include <filesystem>
#include <cstdio>
#include <cassert>
#include <limits>
#include <cmath>
#include <fstream>
#include "fog_fixture.h"
extern "C" {u32 __ctru_linear_heap=0,__ctru_linear_heap_size=0;}
using namespace ds;using namespace ds::visuals;
namespace fs=std::filesystem;
static void texture(const fs::path& dir,unsigned id,unsigned size,int fmt=GPU_ETC1A4) {
    auto path=dir/("fog_"+std::to_string(id)+".t3x");FILE* f=fopen(path.c_str(),"wb");assert(f);
    unsigned v[]={size,size,unsigned(fmt)};assert(fwrite(v,sizeof(v),1,f)==1);fclose(f);
}
static void clean(){assert(spy::linear.empty()&&texture_mock::live.empty());}
int main(int argc,char** argv) {
    spy::model_texenv_flush=true;
    assert(argc==3);const fs::path dir=argv[2];fs::create_directories(dir);
    fs::copy_file(argv[1],dir/"fog_gates.fgx",fs::copy_options::overwrite_existing);
    texture(dir,20032,128);texture(dir,20035,256);
    FogGateVisuals fog;assert(fog.init(dir.c_str()));assert(fog.gpuBytes()==100928);
    Mat4 view=Mat4::identity();view.m[2][3]=-1e5f; // every wall is in front of the eye
    constexpr float kFar=1e6f;constexpr uint32_t kFogColor=0xffffff;RenderStats stats{};
    fog.draw(FogGateFrame{2,{{1811991,true},{1811701,true}}},view,kFar,kFogColor,&stats,0,1);fog.advance(5);
    spy::array_draws.clear();fog.draw(FogGateFrame{2,{{1811991,true},{1811701,true}}},view,kFar,kFogColor,&stats,0,1);
    assert(spy::array_draws.size()==12);
    assert(spy::array_draws[0].count==12&&spy::array_draws[11].count==720);
    assert(spy::array_draws[0].state.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    assert(spy::array_draws[0].state.env[0].func[0]==GPU_REPLACE);
    for(unsigned i=1;i<=10;++i) {
        const auto& s=spy::array_draws[i].state;
        assert(spy::array_draws[i].count==6&&s.blend[2]==GPU_SRC_ALPHA&&s.blend[3]==GPU_ONE);
        assert(s.env[0].src[0][0]==GPU_TEXTURE0&&s.env[0].src[0][1]==GPU_TEXTURE1);
        assert(s.env[0].func[0]==GPU_MODULATE&&s.env[1].func[0]==GPU_MODULATE);
        assert(s.uniform[1][0]==1&&s.uniform[0][1]!=s.uniform[0][3]);
    }
    const auto& smoke=spy::array_draws.back().state;
    assert(smoke.blend[3]==GPU_ONE_MINUS_SRC_ALPHA&&smoke.env[1].func[0]==GPU_REPLACE);
    assert(smoke.uniform[1][0]==.79f);
    for(float x:smoke.uniform[0])assert(x==0);
    spy::array_draws.clear();fog.draw(FogGateFrame{},view,kFar,kFogColor,&stats,0,1);assert(spy::array_draws.empty());
    fog.advance(10);fog.draw(FogGateFrame{1,{{1811991,true}}},view,kFar,kFogColor,&stats,0,1);
    assert(spy::array_draws.size()==3&&spy::array_draws[0].count==6&&spy::array_draws[2].count==6);
    fog.shutdown();assert(!fog.ready()&&fog.gpuBytes()==0);clean();fog.shutdown();clean();
    // Reattach, missing/corrupt textures and partial GPU allocation must unwind.
    for(unsigned repeat=0;repeat<3;++repeat){assert(fog.init(dir.c_str()));fog.shutdown();clean();}
    fs::remove(dir/"fog_20035.t3x");assert(!fog.init(dir.c_str()));clean();
    texture(dir,20035,128);assert(!fog.init(dir.c_str()));clean();
    texture(dir,20035,256,GPU_RGBA8);assert(!fog.init(dir.c_str()));clean();
    texture(dir,20035,256);
    texture_mock::fail_at=texture_mock::calls+2;assert(!fog.init(dir.c_str()));clean();
    texture_mock::fail_at=0;assert(fog.init(dir.c_str()));fog.shutdown();clean();
    // Same owner accepts unrelated keys, multiple profiles and 0/1/3 records.
    FogGateData source;assert(loadFogGates(argv[1],&source)==LoadError::None);
    auto generic=source;generic.count=3;generic.profile_count=2;
    generic.profiles[1]=generic.profiles[0];generic.profiles[1].id=2;
    generic.profiles[1].veil.shade=.5f;generic.profiles[1].veil.scroll1=-.1f;
    for(unsigned i=0;i<3;++i){generic.gates[i]=source.gates[i%2];generic.gates[i].entity=42+i;generic.gates[i].fxr=900+i;generic.gates[i].position[0]+=10*i;}
    generic.gates[2].profile=2;generic.gates[2].width=3;
    const auto path=dir/"fog_gates.fgx";
    const auto loads=[&](const FogGateData& d,bool expected){writeFog(path,d);FogGateData read;auto e=loadFogGates(path.c_str(),&read);assert((e==LoadError::None)==expected);if(!expected)assert(!read.count&&!read.profile_count);};
    loads(generic,true);const auto textures_before=texture_mock::calls;assert(fog.init(dir.c_str()));
    assert(texture_mock::calls==textures_before+2&&texture_mock::live.size()==2); // per map, not per instance/profile
    assert(fog.gpuBytes()==81920+3*9504);
    FogGateFrame active{3,{{42,true},{43,true},{44,true}}};
    fog.draw(active,view,kFar,kFogColor,&stats,0,1);fog.advance(3);spy::array_draws.clear();fog.draw(active,view,kFar,kFogColor,&stats,0,1);
    assert(fog.age(42)==3&&fog.age(44)==3&&fog.age(999)==0);
    // Shared texture0/1 is one owner; smoke subsequently binds only unit0.
    assert(spy::bound[1] && spy::bound[1]->width==128 && spy::bound[0]->width==256);
    const auto allocs=spy::linear_calls,texcalls=texture_mock::calls;
    std::swap(active.instances[0],active.instances[2]);fog.draw(active,view,kFar,kFogColor,&stats,0,1);
    assert(fog.age(42)==3&&fog.age(44)==3);
    active.instances[0].enabled=false;fog.draw(active,view,kFar,kFogColor,&stats,0,1);fog.advance(1);
    assert(fog.age(44)==0&&fog.age(42)==4);
    active.instances[0].enabled=true;fog.draw(active,view,kFar,kFogColor,&stats,0,1);assert(fog.age(44)==0&&fog.age(42)==4);
    fog.advance(1);assert(fog.age(44)==1&&fog.age(42)==5);
    assert(spy::linear_calls==allocs&&texture_mock::calls==texcalls);
    auto bad_state=active;bad_state.count=kMaxFogGates+1;spy::array_draws.clear();fog.draw(bad_state,view,kFar,kFogColor,&stats,0,1);assert(spy::array_draws.empty()&&fog.age(42)==0);
    bad_state=active;bad_state.instances[1]=bad_state.instances[0];fog.draw(bad_state,view,kFar,kFogColor,&stats,0,1);assert(spy::array_draws.empty());
    fog.draw(FogGateFrame{1,{{999,true}}},view,kFar,kFogColor,&stats,0,1);assert(spy::array_draws.empty());
    // Profiles affect actual colour, UV flow and instance placement without FXR lookup.
    SurfaceVertex vertices[6];float flow[4];const auto& gate=generic.gates[2];
    assert(fogVeilVertices(gate,generic.profiles[1],3,0,vertices,6,flow)==6);
    assert(vertices[0].color[0]==127&&std::fabs(flow[1]-.3f)<1e-6f);
    assert(vertices[0].position[0]>20);
    fog.shutdown();clean();
    std::swap(generic.gates[0],generic.gates[2]);writeFog(path,generic);assert(fog.init(dir.c_str()));
    fog.draw(active,view,kFar,kFogColor,&stats,0,1);assert(fog.age(42)==0&&fog.age(44)==0);fog.shutdown();clean();
    generic.count=1;generic.profile_count=1;generic.gates[0]=source.gates[0];generic.gates[0].entity=999;
    writeFog(path,generic);assert(fog.init(dir.c_str())&&fog.gpuBytes()==91424);fog.shutdown();clean();
    const auto zero_allocs=spy::linear_calls,zero_textures=texture_mock::calls;
    loads(FogGateData{},true);assert(fog.init(dir.c_str())&&fog.ready()&&fog.gpuBytes()==0);
    fog.draw(active,view,kFar,kFogColor,&stats,0,1);fog.advance(10);fog.shutdown();clean();
    assert(spy::linear_calls==zero_allocs&&texture_mock::calls==zero_textures);
    // Invalid references, unsupported family, non-finite/unsafe source fields.
    auto invalid=source;invalid.gates[1].entity=invalid.gates[0].entity;loads(invalid,false);
    invalid=source;invalid.gates[0].profile=99;loads(invalid,false);
    invalid=source;invalid.gates[0].entity=0;loads(invalid,false);
    invalid=source;invalid.profiles[0].family=99;loads(invalid,false);
    invalid=source;invalid.profile_count=2;invalid.profiles[1]=invalid.profiles[0];loads(invalid,false);
    invalid=source;invalid.profiles[0].veil.life=0;loads(invalid,false);
    invalid=source;invalid.profiles[0].veil.scroll1=std::numeric_limits<float>::infinity();loads(invalid,false);
    invalid=source;invalid.gates[0].position[0]=std::numeric_limits<float>::quiet_NaN();loads(invalid,false);
    invalid=source;invalid.gates[0].width=-1;loads(invalid,false);
    invalid=source;invalid.gates[0].alpha_time[2]=invalid.gates[0].alpha_time[1];loads(invalid,false);
    invalid={};invalid.profile_count=1;invalid.profiles[0]=source.profiles[0];loads(invalid,false);
    const auto corrupt_header=[&](unsigned index,uint32_t value){writeFog(path,source);FILE* f=fopen(path.c_str(),"r+b");assert(f);fseek(f,index*4,SEEK_SET);assert(fwrite(&value,4,1,f)==1);fclose(f);FogGateData d;assert(loadFogGates(path.c_str(),&d)!=LoadError::None&&!d.count);};
    corrupt_header(0,dsf::fourcc('F','G','X','1'));corrupt_header(1,7);
    corrupt_header(2,kMaxFogGates+1);corrupt_header(3,kMaxFogGates+1);corrupt_header(4,123);corrupt_header(5,0);
    writeFog(path,source);{std::ofstream f(path,std::ios::app|std::ios::binary);f.put('x');}
    {FogGateData d;assert(loadFogGates(path.c_str(),&d)==LoadError::BadSectionTable);}
    writeFog(path,source);spy::linear_fail_at=spy::linear_calls+1;assert(!fog.init(dir.c_str()));clean();spy::linear_fail_at=0;
    puts("PASS production fog draw blend/TEV, fixed capacity, disable/re-enable, attach/detach and partial-load cleanup; no rasterization");
}
