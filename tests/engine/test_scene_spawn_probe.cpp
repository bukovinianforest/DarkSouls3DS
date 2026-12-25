// Synthetic malformed-container tests plus real converted bonfire spawns.
// The forced allocation failure models the observed preflight OOM, not an
// actual Old 3DS heap/headroom measurement.
#include "engine/assets/scene_file.h"
#include "runtime/map_paths.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <filesystem>
#include <vector>
#include <limits>
using namespace ds;
static unsigned checks=0,failures=0,allocations=0;
static size_t deny_size=0;
extern "C" void* __real_malloc(size_t);
extern "C" void* __wrap_malloc(size_t size){++allocations;return deny_size&&size==deny_size?nullptr:__real_malloc(size);}
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"%s:%d %s\n",__FILE__,__LINE__,#x);}}while(0)
static void seal(std::vector<uint8_t>& bytes){auto* h=reinterpret_cast<dsf::FileHeader*>(bytes.data());h->meta_crc32=crc32(bytes.data()+sizeof(*h),h->meta_end-sizeof(*h));}
static std::vector<uint8_t> synthetic(){
 const uint32_t at=sizeof(dsf::FileHeader)+2*sizeof(dsf::SectionEntry),end=at+sizeof(dsf::MapInfo)+2*sizeof(dsf::Entity);
 std::vector<uint8_t> b(end);auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());
 *h={dsf::kSceneMagic,dsf::kSceneVersion,sizeof(*h),end,2,sizeof(*h),end,0,0};
 auto* sec=reinterpret_cast<dsf::SectionEntry*>(b.data()+sizeof(*h));sec[0]={dsf::kSecInfo,at,sizeof(dsf::MapInfo),1};sec[1]={dsf::kSecEntities,at+sizeof(dsf::MapInfo),2*sizeof(dsf::Entity),2};
 auto* info=reinterpret_cast<dsf::MapInfo*>(b.data()+at);std::strcpy(info->map_id,"m99_00_00_00");
 auto* e=reinterpret_cast<dsf::Entity*>(b.data()+sec[1].offset);e[0].kind=dsf::kEntCharacter;e[0].entity_id=123;e[1].kind=dsf::kEntSpawnPoint;e[1].entity_id=123;e[1].pos[0]=4;e[1].pos[1]=5;e[1].pos[2]=6;e[1].yaw=.75f;
 seal(b);return b;
}
static void write(const std::string& path,const std::vector<uint8_t>& b){std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(b.data()),std::streamsize(b.size()));CHECK(bool(f));}
static void corrupt(const std::string& path,std::vector<uint8_t> b,LoadError expected,bool crc=true){
 if(crc)seal(b);write(path,b);SceneSpawnProbe p;p.entity.entity_id=987;const auto e=readSceneSpawn(path.c_str(),123,&p);CHECK(e==expected);CHECK(p.entity.entity_id==987&&!p.found);
}
int main(int argc,char**argv){
 if(argc!=4){std::fprintf(stderr,"usage: scene_spawn_probe_tests Asylum-scene Burg-scene Firelink-scene\n");return 2;}
 char temp[]="/tmp/ds-spawn-probe-XXXXXX";CHECK(mkdtemp(temp));const std::string path=std::string(temp)+"/scene.dsm";auto good=synthetic();write(path,good);SceneSpawnProbe p;
 CHECK(readSceneSpawn(path.c_str(),123,&p)==LoadError::None&&p.found&&p.entity.pos[0]==4&&p.entity.yaw==.75f);
 CHECK(readSceneSpawn(path.c_str(),124,&p)==LoadError::None&&!p.found);
 CHECK(readSceneSpawn(nullptr,123,&p)==LoadError::BadReference);CHECK(readSceneSpawn(path.c_str(),123,nullptr)==LoadError::BadReference);
 CHECK(readSceneSpawn((path+".missing").c_str(),123,&p)==LoadError::FileNotFound);
 for(unsigned kind=0;kind<13;++kind){auto b=good;auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());auto* sec=reinterpret_cast<dsf::SectionEntry*>(b.data()+sizeof(*h));auto* e=reinterpret_cast<dsf::Entity*>(b.data()+sec[1].offset);LoadError expected=LoadError::BadSectionTable;bool crc=true;
  switch(kind){case 0:h->magic=0;expected=LoadError::BadMagic;break;case 1:h->version=dsf::kContextSceneVersion+1;expected=LoadError::BadVersion;break;
   case 2:++h->header_size;break;case 3:++h->section_table_offset;break;case 4:h->section_count=65;break;
   case 5:sec[1].offset=UINT32_MAX-3;break;case 6:++sec[1].count;break;case 7:sec[0].type=dsf::kSecEntities;expected=LoadError::BadSectionTable;break;
   case 8:e[0].kind=dsf::kEntSpawnPoint;expected=LoadError::BadReference;break;case 9:e[1].pos[0]=std::numeric_limits<float>::quiet_NaN();expected=LoadError::BadReference;break;
   case 10:b.back()^=1;crc=false;expected=LoadError::CrcMismatch;break;case 11:b.pop_back();crc=false;expected=LoadError::Truncated;break;
   case 12:std::memset(b.data()+sec[0].offset,'x',16);expected=LoadError::BadReference;break;}
  corrupt(path,b,expected,crc);
 }
 const int32_t ids[]={1812960,1012962,1022960};
 for(int i=0;i<3;++i){SceneData scene;CHECK(loadScene(argv[i+1],&scene)==LoadError::None);Vec3 expected;float yaw=0;CHECK(runtime::findMapSpawn(scene,uint32_t(ids[i]),&expected,&yaw));const size_t bytes=scene.meta_size;freeScene(&scene);
  deny_size=bytes;CHECK(loadScene(argv[i+1],&scene)==LoadError::OutOfMemory&&!scene.meta);allocations=0;
  CHECK(readSceneSpawn(argv[i+1],ids[i],&p)==LoadError::None&&p.found);CHECK(allocations==0);deny_size=0;Vec3 actual;float actual_yaw=0;
  CHECK(runtime::findMapSpawn(p,uint32_t(ids[i]),&actual,&actual_yaw));CHECK(length(actual-expected)<.00001f&&actual_yaw==yaw);
  std::printf("BOUNDED_SPAWN map=%s entity=%d metadata=%zu no_metadata_allocation=1 source_position=(%.7f %.7f %.7f)\n",p.info.map_id,ids[i],bytes,actual.x,actual.y,actual.z);
 }
 write(path,good);for(unsigned i=0;i<128;++i)CHECK(readSceneSpawn(path.c_str(),123,&p)==LoadError::None&&p.found);
 std::filesystem::remove_all(temp);std::printf("Scene spawn probe: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
