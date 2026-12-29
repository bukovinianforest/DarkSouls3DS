#include "visuals/fog_gate_visuals.h"
#include <filesystem>
#include <cassert>
#include <cstdio>
extern "C" {u32 __ctru_linear_heap=0,__ctru_linear_heap_size=0;}
using namespace ds;using namespace ds::visuals;namespace fs=std::filesystem;
int main(int argc,char**argv){assert(argc==3);spy::model_texenv_flush=true;const fs::path bundle=argv[1],fixture=argv[2];fs::create_directories(fixture);
 FogGateVisuals owner;for(const char* map:{"m18_01_00_00","m10_01_00_00","m10_02_00_00","m18_01_00_00"}) {
  const auto dir=bundle/"maps"/map;FogGateData d;assert(loadFogGates((dir/"fog_gates.fgx").c_str(),&d)==LoadError::None);
  const bool empty=std::string(map)=="m10_02_00_00",burg=std::string(map)=="m10_01_00_00";const unsigned walls=empty?0:burg?6:2; // the Burg: Taurus, the Bell Gargoyles' two walls, the two walls of light
  assert(d.count==walls);
  if(std::string(map)=="m10_01_00_00")assert(d.gates[0].entity==1011891&&d.gates[0].fxr==81005&&d.gates[1].entity==1011893&&d.gates[1].fxr==81006&&d.gates[2].entity==1011991&&d.gates[3].entity==1011993&&d.gates[4].entity==1011701&&d.gates[5].entity==1011703);
  fs::copy_file(dir/"fog_gates.fgx",fixture/"fog_gates.fgx",fs::copy_options::overwrite_existing);
  for(unsigned i=0;i<2;++i){auto p=fixture/(i?"fog_20035.t3x":"fog_20032.t3x");if(empty){fs::remove(p);continue;}FILE*f=fopen(p.c_str(),"wb");unsigned v[]={i?256u:128u,i?256u:128u,GPU_ETC1A4};assert(f&&fwrite(v,sizeof(v),1,f)==1);fclose(f);}
  assert(owner.init(fixture.c_str()));assert(owner.gpuBytes()==(empty?0:81920+walls*9504));assert(texture_mock::live.size()==(empty?0:2));
  FogGateFrame frame;frame.count=d.count;for(unsigned i=0;i<d.count;++i)frame.instances[i]={d.gates[i].entity,true};
  RenderStats stats;Mat4 view=Mat4::identity();view.m[2][3]=-1e5f; // every wall is in front of the eye
  constexpr float far=1e6f;owner.draw(frame,view,far,0xffffff,&stats,0,1);owner.advance(7);spy::array_draws.clear();owner.draw(frame,view,far,0xffffff,&stats,0,1);
  assert(spy::array_draws.size()==(empty?0:2+5*walls));for(unsigned i=0;i<d.count;++i)assert(owner.age(d.gates[i].entity)==7);
  printf("MAP %s records=%u profiles=%u GPU_bytes=%u draws=%zu\n",map,d.count,d.profile_count,owner.gpuBytes(),spy::array_draws.size());
  owner.shutdown();assert(spy::linear.empty()&&texture_mock::live.empty());
 }
 puts("PASS real Asylum/Burg/empty Firelink through one owner and map switch cleanup; no rasterization");
}
