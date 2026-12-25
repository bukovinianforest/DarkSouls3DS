#include "visuals/visual_zone.h"
#include <cstdio>
#include <cstring>
#include <string>
using namespace ds;
static int checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
// The triangle tree and the world's grid give the same part over points of a whole converted map (runtime_view.cpp asks
// the tree on the maps without a hand-written module).
static void sameOverMap(const std::string& folder,const char* map) {
 CollisionData data;CollisionBvh bvh;CollisionWorld world;CollisionQuery query;CollisionQueryConfig config;config.broad_phase=CollisionBroadPhase::Bvh;
 if(loadCollision((folder+"/collision.dsc").c_str(),&data)!=LoadError::None)return;
 if(loadCollisionBvh((folder+"/collision.bvh").c_str(),data,&bvh)==LoadError::None) {
  config.bvh=&bvh;CHECK(world.init(&data) && query.init(&world,config));
  unsigned seed=1,asked=0,other=0,found=0;
  const auto random=[&]{seed=seed*1103515245u+12345u;return float((seed>>16)&32767)/32767.f;};
  for(int i=0;i<4000;++i) {
   const auto& t=data.triangles[uint32_t(random()*float(data.triangle_count-1))];
   const float* a=data.vertices+3*size_t(t.v[0]),*b=data.vertices+3*size_t(t.v[1]);const float k=random();
   const Vec3 at(a[0]+(b[0]-a[0])*k+(random()-.5f),a[1]+(b[1]-a[1])*k+random()*3,a[2]+(b[2]-a[2])*k+(random()-.5f));
   const int grid=visuals::visualPartBelow(world,at),tree=visuals::visualPartBelow(query,data,at);
   ++asked;found+=grid>=0;other+=grid!=tree;
  }
  printf("%s tree against grid: %u points, %u over a zone, %u different\n",map,asked,found,other);
  CHECK(other==0);
  query.shutdown();world.shutdown();
 }
 freeCollisionBvh(&bvh);freeCollision(&data);
}
int main(int argc,char**argv){
 dsf::CollPart p{};
 for(unsigned f=0;f<256;++f){p.flags=dsf::kCollPartSourceFilter|(f<<8);p.display_groups[0]=0;
  CHECK(visuals::zoneOverlay(p)==(f==9||f==16||f==20||f==23));
  p.display_groups[0]=1;CHECK(visuals::zoneOverlay(p)==(f==9||f==16));}
 p={};CHECK(!visuals::zoneOverlay(p));p.flags=dsf::kCollPartObject;CHECK(visuals::zoneOverlay(p));
 CollisionData d;dsf::CollisionInfo info{};info.grid_origin[0]=info.grid_origin[1]=-10;info.grid_cell=20;info.grid_nx=info.grid_nz=1;
 float vertices[]={-2,1,-2,2,1,-2,0,1,2,-2,0,-2,2,0,-2,0,0,2,-2,-2,-2,2,-2,-2,0,-2,2};
 dsf::CollTriangle tri[]={{{0,1,2},0,0,1},{{3,4,5},1,0,1},{{6,7,8},2,0,1}};
 dsf::CollPart parts[3]{};parts[0].flags=4|(20<<8);parts[1].flags=4|(8<<8);parts[1].display_groups[0]=2;parts[2].display_groups[0]=4;
 uint32_t offsets[]={0,3},indices[]={0,1,2};d.info=&info;d.vertices=vertices;d.vertex_count=9;d.triangles=tri;d.triangle_count=3;d.parts=parts;d.part_count=3;d.grid_offsets=offsets;d.grid_indices=indices;d.grid_index_count=3;
 CollisionWorld w;CHECK(w.init(&d));CHECK(visuals::visualPartBelow(w,{0,2,0})==1);
 parts[0].flags=0;CHECK(visuals::visualPartBelow(w,{0,2,0})==-1); // real unknown floor blocks basement
 parts[0].display_groups[0]=8;CHECK(visuals::visualPartBelow(w,{0,2,0})==0);
 parts[0].flags=4|(9<<8);CHECK(visuals::visualPartBelow(w,{0,2,0})==1); // nonempty water also overlay
 parts[1].display_groups[0]=0;CHECK(visuals::visualPartBelow(w,{0,2,0})==-1);
 // Water lying on its floor to the millimetre (m10_00 h7100B0 over h0050B0): the floor, not the storey below it.
 parts[1].display_groups[0]=2;for(int v:{1,4,7})vertices[v]=.0005f;
 CHECK(visuals::visualPartBelow(w,{0,2,0})==1);
 for(int v:{1,4,7})vertices[v]=0;
 CHECK(visuals::visualPartBelow(w,{0,2,0})==1);
 w.shutdown();CHECK(visuals::visualPartBelow(w,{0,2,0})==-1);
 if(argc==2){
  for(const char* map:{"m10_00_00_00","m10_03_00_00","m11_00_00_00","m12_00_00_00","m12_00_00_01","m12_01_00_00","m13_00_00_00","m13_01_00_00","m13_02_00_00",
                       "m14_00_00_00","m14_01_00_00","m15_00_00_00","m15_01_00_00","m16_00_00_00","m17_00_00_00","m18_00_00_00"})
   sameOverMap(std::string(argv[1])+"/maps/"+map,map);
  struct Case{const char* map;Vec3 feet;const char* expected;};
  const Case cases[]={
   {"m18_01_00_00",{3.8490f,199.8937f,57.3900f},nullptr},
   {"m10_02_00_00",{-104.8431854f,-33.7849007f,43.2969933f},"h0031B2_0000"},
   {"m10_01_00_00",{-104.6249695f,-33.6038666f,41.5988579f},"h1127B1"}};
  for(const auto& c:cases){CollisionData data;CollisionWorld world;std::string root=std::string(argv[1])+"/maps/"+c.map;
   CHECK(loadCollision((root+"/collision.dsc").c_str(),&data)==LoadError::None);CHECK(world.init(&data));
   const auto before=crc32(data.vertices,data.vertex_count*12);int zone=visuals::visualPartBelow(world,c.feet+Vec3(0,1.6f,0));
   CHECK(zone>=0);if(zone>=0){CHECK(!visuals::zoneOverlay(data.parts[zone]));if(c.expected)CHECK(!strcmp(data.parts[zone].name,c.expected));
    printf("%s initial zone=%s env=%d\n",c.map,data.parts[zone].name,data.parts[zone].env_index);}
   CHECK(before==crc32(data.vertices,data.vertex_count*12));world.shutdown();freeCollision(&data);
  }
 }
 printf("checks=%d failures=%d\n",checks,failures);return failures?1:0;
}
