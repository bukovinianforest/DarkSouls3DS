// Real DSM/DSL + Renderer submission; GPU boundary stand-ins do not rasterize or decode T3X.
#include "engine/renderer/renderer.h"
#include "lighting/lighting_system.h"
#include <algorithm>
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
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);return 1;}}while(0)
static bool near(float a,float b){return fabs(a-b)<2e-7f;}
static const char* partName(const void* p,uint32_t i){return static_cast<const CollisionData*>(p)->parts[i].name;}
int run(const std::string& root,const char* map){
 Renderer r;Scene scene;LightingData ld;LightingSystem lighting;CollisionData cd;CHECK(r.init());
 const std::string dir=root+"/maps/"+map;CHECK(scene.open((dir+"/scene.dsm").c_str(),&r)==LoadError::None);const auto& s=scene.data();
 CHECK(loadLighting((dir+"/lighting.dsl").c_str(),&ld)==LoadError::None);CHECK(loadCollision((dir+"/collision.dsc").c_str(),&cd)==LoadError::None);
 RenderSettings settings;settings.zfar=100;settings.fog_depth=FogDepthMode::Linear;settings.distance_fog=true;
 CHECK(r.bindScene(&s,(dir+"/textures").c_str(),settings));LightingConfig lc;lc.znear=settings.znear;lc.zfar=settings.zfar;lc.fog_depth=settings.fog_depth;lc.distance_fog=true;CHECK(lighting.init(&ld,partName,&cd,cd.part_count,lc));CHECK(r.setWorldLighting(&lighting));
 const char* target=!strcmp(map,"m10_02_00_00")?"m2310B2_0000":"b2_m2310B2_0000";
 uint32_t pi=~0u;for(unsigned i=0;i<s.part_count;++i)if(!strcmp(s.parts[i].name,target))pi=i;CHECK(pi!=~0u);
 // Exact archived ray-hit chunk. Foreign export preserves its source bounds and material.
 SceneData reference;CHECK(loadScene((root+"/maps/m10_02_00_00/scene.dsm").c_str(),&reference)==LoadError::None);
 // The chunk of the part that lies under the recorded eye (chunk numbers change with every conversion).
 unsigned under=~0u;for(unsigned i=0;i<reference.chunk_count;++i){const auto& c=reference.chunks[i];
  if(!strcmp(reference.parts[c.part].name,"m2310B2_0000") && c.aabb_min[0]<-104.73444f && c.aabb_max[0]>-104.73444f && c.aabb_min[2]<40.08485f && c.aabb_max[2]>40.08485f){CHECK(under==~0u);under=i;}}
 CHECK(under!=~0u);const auto sourceChunk=reference.chunks[under];freeScene(&reference);
 unsigned chunk=~0u;for(unsigned i=0;i<s.chunk_count;++i)if(s.chunks[i].part==pi && !memcmp(s.chunks[i].aabb_min,sourceChunk.aabb_min,6*sizeof(float))){CHECK(chunk==~0u);chunk=i;}CHECK(chunk!=~0u);

 const Vec3 eye(-104.73444f,-31.63888f,40.08485f);StreamConfig sc;sc.geometry_budget=20u<<20;sc.lod0_radius=24;sc.load_radius=24;StreamStats st;scene.preload(eye,sc,&st);
 unsigned batch=~0u;for(unsigned i=s.chunks[chunk].first_batch;i<s.chunks[chunk].first_batch+s.chunks[chunk].batch_count;++i)if(s.batches[i].lod==0 && s.materials[s.batches[i].material].type==dsf::kMatLit){batch=i;break;}
 CHECK(batch!=~0u);const auto& ch=s.chunks[chunk];if(!scene.cellBlob(ch.cell,0)){fprintf(stderr,"unloaded target %s chunk%u cell%u bounds=%.2f %.2f %.2f geometry=%u err=%s\n",map,chunk,ch.cell,ch.aabb_min[0],ch.aabb_min[1],ch.aabb_min[2],scene.geometryBytes(),loadErrorString(scene.lastBlobError()));}CHECK(scene.cellBlob(ch.cell,0));const auto& mat=s.materials[s.batches[batch].material];CHECK(mat.tex[0]!=dsf::kNoTexture && mat.tex[1]==dsf::kNoTexture);
 DrawItem items[3]={{0,chunk,0,batch,0},{0,chunk,0,batch,0},{0,chunk,0,batch,0}};DrawList dl;dl.items=items;dl.count=3;dl.capacity=3;
 // Map-local masks select the merchant foreign context; never OR masks across maps.
 memcpy(dl.display_groups,s.contexts[1].active_groups,16);
 const char* collision=!strcmp(map,"m10_02_00_00")?"h0031B2_0000":"h1127B1";int zonePart=-1;for(unsigned i=0;i<cd.part_count;++i)if(!strcmp(cd.parts[i].name,collision))zonePart=i;CHECK(zonePart>=0);
 const int ei=cd.parts[zonePart].env_index;const unsigned activeEnv=ei>=0 && unsigned(ei)<s.env_count?unsigned(ei):s.info->default_env;CHECK(activeEnv<s.env_count);
 memcpy(dl.display_groups,cd.parts[zonePart].display_groups,16);
 int ctx=scene.chunkContext(chunk,dl.display_groups);CHECK(ctx>=-1);float active[3][4];memcpy(active,s.envs[activeEnv].sh,sizeof(active));
 const auto* zone=lighting.worldZone(target);CHECK(zone && zone->src_light==24 && zone->char_light<ld.char_light_count);
 const auto& src=ld.char_lights[zone->char_light];const auto* env=ctx>=0?s.envs[s.contexts[ctx].env].sh:active;
 auto draw=[&](){spy::draws.clear();r.beginFrame();r.drawScene(scene,dl,eye,0,0,active,nullptr);r.endFrame();};draw();fprintf(stderr,"%s chunk=%u batch=%u ctx=%d draws=%u blend=%u mat=%u\n",map,chunk,batch,ctx,unsigned(spy::draws.size()),unsigned(s.materials[s.batches[batch].material].blend),unsigned(s.batches[batch].material));CHECK(spy::draws.size()==3);const auto first=spy::draws[0];
 for(const auto& gpu:spy::draws){for(int c=0;c<3;++c)for(int k=0;k<4;++k)CHECK(near(gpu.uniform[2+c][k],src.sh[c][k]+src.env_scale[c]*env[c][k]));
  for(int k=0;k<3;++k){CHECK(near(gpu.uniform[5][k],src.key_dir[k]));CHECK(near(gpu.uniform[6][k],src.key_color[k]));}
  CHECK(gpu.env[0].src[0][0]==GPU_TEXTURE0 && gpu.env[0].src[0][1]==GPU_PRIMARY_COLOR && gpu.env[0].func[0]==GPU_MODULATE && gpu.env[0].scale==GPU_TEVSCALE_2);
  for(int stage=1;stage<6;++stage)CHECK(gpu.env[stage].func[0]==GPU_REPLACE);
  CHECK(gpu.fog_mode==GPU_FOG && !gpu.alpha && gpu.cull==GPU_CULL_BACK_CCW);
 }
 // A -> different source part -> A exercises cache invalidation inside one submission.
 bool control=false;
 for(unsigned ci=0;ci<s.chunk_count && !control;++ci){
  const auto& cc=s.chunks[ci];if(cc.part==pi)continue;
  const auto* cz=lighting.worldZone(s.parts[cc.part].name);if(!cz || cz->char_light>=ld.char_light_count)continue;
  const int cx=scene.chunkContext(ci,dl.display_groups);if(cx==-2)continue;
  for(int lod=0;lod<2 && !control;++lod){if(!scene.cellBlob(cc.cell,lod))continue;
   unsigned begin=lod?cc.lod1_first_batch:cc.first_batch,count=lod?cc.lod1_batch_count:cc.batch_count;
   for(unsigned bi=begin;bi<begin+count;++bi)if(s.materials[s.batches[bi].material].type==dsf::kMatLit){
    items[1]={0,ci,0,bi,0};draw();CHECK(spy::draws.size()==3);
    CHECK(!memcmp(first.uniform+2,spy::draws[2].uniform+2,5*4*sizeof(float)));
    const auto& cs=ld.char_lights[cz->char_light];const auto* ce=cx>=0?s.envs[s.contexts[cx].env].sh:active;
    for(int c=0;c<3;++c)for(int k=0;k<4;++k)CHECK(near(spy::draws[1].uniform[2+c][k],cs.sh[c][k]+cs.env_scale[c]*ce[c][k]));
    control=true;break;
   }
  }
 }
 CHECK(control);items[1]=items[0];
 // Poison previous shader state and alternate active environments between complete draws.
 memset(spy::state.uniform,0x11,sizeof(spy::state.uniform));for(int c=0;c<3;++c)for(int k=0;k<4;++k)active[c][k]+=.13f;draw();
 for(int c=0;c<3;++c)for(int k=0;k<4;++k)CHECK(near(spy::draws[0].uniform[2+c][k],src.sh[c][k]+src.env_scale[c]*env[c][k]));
 memcpy(active,s.envs[activeEnv].sh,sizeof(active));draw();CHECK(!memcmp(first.uniform+2,spy::draws[0].uniform+2,5*4*sizeof(float)));
 const auto& fog=ld.fogs[zone->world_fog];const float begin=fog.begin,end=fog.end,density=fog.density;
 for(int i=0;i<128;++i){const float depth=settings.zfar+(settings.znear-settings.zfar)*float(i)/128;const float expected=1-density*std::clamp((depth-begin)/(end-begin),0.f,1.f);CHECK(near(first.fog.data[i],expected));}
 printf("{\"map\":\"%s\",\"part\":\"m2310B2_0000\",\"chunk\":%u,\"batch\":%u,\"context\":%d,\"material\":%u,\"texture\":\"%s\",\"uniforms\":[",map,chunk,batch,ctx,s.batches[batch].material,s.textures[mat.tex[0]].file);
 for(int j=0;j<5;++j){if(j)printf(",");printf("[%.9g,%.9g,%.9g,%.9g]",first.uniform[2+j][0],first.uniform[2+j][1],first.uniform[2+j][2],first.uniform[2+j][3]);}
 printf("],\"fog\":[%.9g,%.9g,%.9g],\"fog_rgb\":%u,\"tone\":[",begin,end,density,first.fog_color);
 lighting.update(zonePart,1);auto tone=lighting.sourceTone();
 printf("%.9g,%.9g,%.9g,%.9g],\"contrast_deferred\":%s}\n",tone.brightness[0],tone.brightness[1],tone.brightness[2],tone.saturation,tone.deferredContrast()?"true":"false");
 r.setWorldLighting(nullptr);scene.close();r.shutdown();lighting.shutdown();freeLighting(&ld);freeCollision(&cd);CHECK(spy::linear.empty() && texture_mock::live.empty());return 0;
}
int main(int argc,char**argv){if(argc!=2)return 2;texture_mock::accept_import=true;if(run(argv[1],"m10_02_00_00")||run(argv[1],"m10_01_00_00"))return 1;fprintf(stderr,"world source draw checks=%u failures=0; GPU rasterization NOT verified\n",checks);}
