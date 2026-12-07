#include "visuals/visual_zone.h"
#include <cstdio>
#include <cstring>
#include <string>
using namespace ds;
static int checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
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
 w.shutdown();CHECK(visuals::visualPartBelow(w,{0,2,0})==-1);
 if(argc==2){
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
