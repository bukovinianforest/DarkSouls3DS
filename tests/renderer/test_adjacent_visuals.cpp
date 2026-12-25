#include "engine/scene/scene.h"
#include "engine/core/crc32.h"
#include "lighting/lighting_file.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace ds;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
struct Backend final:SceneBackend {
    unsigned live=0,refs=0;uint32_t bytes=0,peak=0;bool textures=true,gpu=false,pending=false;std::vector<std::pair<void*,uint32_t>> allocations;std::vector<void*> retired;
    void* allocGeometry(uint32_t n)override{void* p=nullptr;if(posix_memalign(&p,16,n))return nullptr;++live;bytes+=n;if(bytes>peak)peak=bytes;allocations.push_back({p,n});return p;}
    void freeGeometry(void* p)override{if(!p)return;if(gpu){retired.push_back(p);return;}for(auto& a:allocations)if(a.first==p){bytes-=a.second;a.first=nullptr;--live;free(p);return;}CHECK(false);}
    bool acquireTexture(uint32_t)override{++refs;return textures;}
    void releaseTexture(uint32_t)override{CHECK(refs);--refs;}
    bool texturePending(uint32_t)const override{return pending;}
    void complete(){gpu=false;for(void* p:retired)freeGeometry(p);retired.clear();}
};
struct Reader final:BlobReader {
    const SceneData* source=nullptr;void* dest=nullptr;uint32_t cell=0;int lod=0;bool ready=false;std::string path;unsigned waits=0;
    explicit Reader(const std::string& p):path(p){}
    bool submit(const SceneData* s,uint32_t c,int l,uint8_t* d,bool)override{CHECK(!source);source=s;cell=c;lod=l;dest=d;ready=false;return true;}
    int poll()override{if(!source||!ready)return 0;FILE* f=fopen(path.c_str(),"rb");CHECK(f);auto& c=source->cells[cell];auto e=readAt(f,c.blob_offset[lod],dest,c.blob_size[lod]);fclose(f);source=nullptr;dest=nullptr;return e==LoadError::None?1:-1;}
    void wait()override{++waits;ready=true;}
    LoadError error()const override{return LoadError::ReadFailed;}
};
void lightingDependencies(const std::string& path) {
 LightingData data;CHECK(loadLighting(path.c_str(),&data)==LoadError::None);
 CHECK(data.world_zone_count>0 && data.char_light_count>0 && data.fog_count>0);
 std::vector<uint8_t> bytes(data.data,data.data+data.size);bytes.back()^=1;
 LightingData bad;CHECK(parseLighting(bytes.data(),bytes.size(),&bad)!=LoadError::None);CHECK(!bad.data);
 CHECK(loadLighting((path+".missing").c_str(),&bad)==LoadError::FileNotFound);CHECK(!bad.data);
 freeLighting(&data);CHECK(!data.data);
}
void corruptMetadata(const std::string& path) {
 SceneData source;CHECK(loadScene(path.c_str(),&source)==LoadError::None);
 SceneSpawnProbe probe;CHECK(readSceneSpawn(path.c_str(),0,&probe)==LoadError::None);
 const uint32_t size=source.meta_size;
 auto reject=[&](size_t offset,uint32_t value){
  std::vector<uint8_t> bytes(source.meta,source.meta+size);memcpy(bytes.data()+offset,&value,4);
  auto* header=reinterpret_cast<dsf::FileHeader*>(bytes.data());
  header->meta_crc32=crc32(bytes.data()+sizeof(*header),size-sizeof(*header));
  SceneData bad;CHECK(parseScene(bytes.data(),size,source.file_size,&bad)!=LoadError::None);
 };
 reject(reinterpret_cast<const uint8_t*>(&source.contexts[0].env)-source.meta,source.env_count);
 reject(reinterpret_cast<const uint8_t*>(source.chunk_contexts)-source.meta,256);
 for(uint32_t i=0;i<source.cell_count;++i)if(source.cells[i].flags&dsf::kCellRequiredCoverage){
  reject(reinterpret_cast<const uint8_t*>(&source.cells[i].flags)-source.meta,8);
  reject(reinterpret_cast<const uint8_t*>(&source.chunk_contexts[source.cells[i].first_chunk])-source.meta,0);
  break;
 }
 freeScene(&source);
}
void exercise(const std::string& root,const char* map,uint32_t cap){
 std::string path=root+"/maps/"+map+"/scene.dsm";lightingDependencies(root+"/maps/"+map+"/lighting.dsl");corruptMetadata(path);Backend b;Scene s;CHECK(s.open(path.c_str(),&b)==LoadError::None);CHECK(s.data().context_count==(strcmp(map,"m10_02_00_00")?2u:4u));
 const auto& d=s.data();uint32_t required=s.requiredCoverageBytes();CHECK(required>0 && required<cap);
 VisParams p;p.eye={-104.7f,-31.8f,42.5f};p.draw_distance=80;p.lod1_distance=24;p.category_mask=0xb;memcpy(p.draw_groups,d.contexts[1].active_groups,16);p.frustum.build(p.eye,.5f,-.1f,.96f,400.f/240,.15f,80);
 StreamConfig cfg;cfg.geometry_budget=cap;cfg.visibility=&p;StreamStats st;s.preload(p.eye,cfg,&st);CHECK(s.requiredCoverageReady());CHECK(s.geometryBytes()<=cap);
 DrawList dl;CHECK(Scene::allocDrawList(&dl,d.batch_count));unsigned samples=0;
 for(unsigned seam=0;seam<2;++seam){memcpy(p.draw_groups,d.contexts[seam].active_groups,16);p.eye=seam?Vec3(-104.7f,-31.8f,42.5f):Vec3(-47.2f,-31.6f,10.4f);
  for(unsigned orbit=0;orbit<8;++orbit){p.frustum.build(p.eye,float(orbit)*.785398f,(orbit%3==0?-.6f:orbit%3==1?-.15f:.4f),.96f,400.f/240,.15f,80);s.updateStreaming(p.eye,cfg,&st);s.buildDrawList(p,&dl);unsigned adjacent=0;
   for(unsigned i=0;i<dl.count;++i){auto ci=dl.items[i].chunk;int context=s.chunkContext(ci,p.draw_groups);CHECK(context!=-2);if(context>=0){++adjacent;CHECK(unsigned(context)==seam || (d.chunk_contexts[ci]&(1u<<context)));}}
   CHECK(s.requiredCoverageReady());samples+=adjacent;
  }
 }
 CHECK(samples>0);printf("%s required=%u geometry=%u peak=%u adjacent_draw_samples=%u\n",map,required,s.geometryBytes(),b.peak,samples);
 // Source namespaces cannot pass the other map's mask as an active one.
 uint32_t empty[4]{};for(unsigned i=0;i<d.chunk_count;++i)if(d.chunk_contexts[i])CHECK(s.chunkContext(i,empty)==-2);
 Scene::freeDrawList(&dl);b.gpu=true;unsigned live=b.live;s.close();CHECK(b.refs==0);CHECK(b.live==live);CHECK(!b.retired.empty());b.complete();CHECK(b.live==0&&b.bytes==0);
 // Same owner re-attaches cleanly; bounded budget and missing textures reject readiness.
 CHECK(s.open(path.c_str(),&b)==LoadError::None);cfg.geometry_budget=required-16;s.preload(p.eye,cfg,&st);CHECK(!s.requiredCoverageReady());s.close();CHECK(!b.live&&!b.refs);
 b.textures=false;CHECK(s.open(path.c_str(),&b)==LoadError::None);cfg.geometry_budget=cap;s.preload(p.eye,cfg,&st);CHECK(!s.requiredCoverageReady());s.close();CHECK(!b.live&&!b.refs);b.textures=true;
 // An import refused for memory is pending, not failed: not ready until the backend imports it,
 // then ready without reopening the scene or acquiring again.
 b.textures=false;b.pending=true;CHECK(s.open(path.c_str(),&b)==LoadError::None);s.preload(p.eye,cfg,&st);CHECK(!s.requiredCoverageReady());
 {const unsigned refs=b.refs;b.pending=false;CHECK(s.requiredCoverageReady());CHECK(b.refs==refs);}
 s.close();CHECK(!b.live&&!b.refs);b.textures=true;
 // Close while an existing reader still owns one required blob; join before free.
 Reader reader(path);CHECK(s.open(path.c_str(),&b,&reader)==LoadError::None);cfg.max_async_starts=1;s.updateStreaming(p.eye,cfg,&st);CHECK(reader.source);s.close();CHECK(reader.waits==1 && !reader.source);CHECK(!b.live&&!b.refs);
 CHECK(s.open((root+"/missing.dsm").c_str(),&b)==LoadError::FileNotFound);CHECK(!b.live&&!b.refs);
}
int main(int argc,char**argv){if(argc!=2)return 2;exercise(argv[1],"m10_01_00_00",14924080);exercise(argv[1],"m10_02_00_00",20u<<20);printf("checks=%u failures=%u\n",checks,failures);return failures?1:0;}
