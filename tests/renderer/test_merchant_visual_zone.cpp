#include "engine/scene/scene.h"
#include "visuals/visual_zone.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/progression/burg_source_tables.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
using namespace ds;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);}}while(0)
struct Backend final:SceneBackend {
    unsigned live=0;
    void* allocGeometry(uint32_t n)override{void* p=nullptr;if(posix_memalign(&p,16,n))return nullptr;++live;return p;}
    void freeGeometry(void* p)override{if(p)--live;free(p);}
    bool acquireTexture(uint32_t)override{return true;}
    void releaseTexture(uint32_t)override{}
};
int main(int argc,char**argv){
    if(argc!=2)return 2;
    const std::string root=argv[1];
    CollisionData data;CHECK(loadCollision((root+"/collision.dsc").c_str(),&data)==LoadError::None);
    CollisionWorld world;CHECK(world.init(&data));
    gameplay::MapFallTriggers falls;CHECK(falls.bind(world,gameplay::burg_source::kFallParts));
    const Vec3 feet(-104.6249695f,-33.6038666f,41.5988579f);
    const uint32_t before=crc32(data.vertices,data.vertex_count*3*sizeof(float));
    RayHit support;CHECK(world.raycastDown(feet+Vec3(0,2.1f,0),80,&support));
    CHECK(!std::strcmp(data.parts[support.part].name,"h7800B1"));
    const int zone=visuals::visualPartBelow(world,feet+Vec3(0,1.6f,0));
    std::printf("recorded support=%s y=%.7f visual_zone=%s\n",data.parts[support.part].name,support.point.y,zone<0?"NONE":data.parts[zone].name);
    CHECK(zone>=0 && !std::strcmp(data.parts[zone].name,"h1127B1"));
    CHECK(crc32(data.vertices,data.vertex_count*3*sizeof(float))==before);
    RayHit after;CHECK(world.raycastDown(feet+Vec3(0,2.1f,0),80,&after));
    CHECK(after.part==support.part && after.point.y==support.point.y);
    // Unknown unmarked floors must still retain the previous zone. A future
    // nonempty exit binding must not silently discard its authored display mask.
    auto& overlay=const_cast<dsf::CollPart&>(data.parts[support.part]);
    char name[sizeof(overlay.name)];std::memcpy(name,overlay.name,sizeof(name));
    const uint32_t source_flags=overlay.flags;overlay.flags=0;
    std::strcpy(overlay.name,"unknown_ramp");
    CHECK(visuals::visualPartBelow(world,feet+Vec3(0,1.6f,0))==-1);
    std::memcpy(overlay.name,name,sizeof(name));overlay.flags=source_flags;overlay.display_groups[0]=1;
    CHECK(visuals::visualPartBelow(world,feet+Vec3(0,1.6f,0))==int(support.part));
    overlay.display_groups[0]=0;
    for(unsigned i=0;i<8;++i)CHECK(visuals::visualPartBelow(world,feet+Vec3(0,1.6f,0))==zone);
    Backend backend;
    {
        Scene scene;CHECK(scene.open((root+"/scene.dsm").c_str(),&backend)==LoadError::None);
        VisParams view;view.eye={-103.65038f,-31.87138f,43.26253f};view.draw_distance=80;
        view.lod1_distance=scene.data().info->lod1_distance;view.category_mask=0xB;
        view.use_draw_groups=zone>=0;if(zone>=0)std::memcpy(view.draw_groups,data.parts[zone].display_groups,sizeof(view.draw_groups));
        view.frustum.build(view.eye,.529921f,-.12f,55.f*3.14159265f/180,400.f/240.f,.15f,80);
        StreamConfig cfg;cfg.geometry_budget=14924080;cfg.visibility=&view;
        StreamStats stats;scene.preload(view.eye,cfg,&stats);
        for(int i=0;i<160;++i)scene.updateStreaming(view.eye,cfg,&stats);
        DrawList list;CHECK(Scene::allocDrawList(&list,scene.data().batch_count));scene.buildDrawList(view,&list);
        bool exterior=false,tunnel=false;unsigned lod=99;
        for(uint32_t i=0;i<list.count;++i){const auto& d=list.items[i];
            const char* part=scene.data().parts[scene.data().chunks[d.chunk].part].name;
            if(!std::strcmp(part,"m2430B1")){exterior=true;lod=scene.data().batches[d.batch].lod;}
            if(!std::strcmp(part,"m2341B1"))tunnel=true;
        }
        std::printf("production Scene: exterior733=%u lod=%u tunnel727=%u draws=%u triangles=%u geometry=%u failed=%u\n",unsigned(exterior),lod,unsigned(tunnel),list.count,list.triangles,scene.geometryBytes(),stats.failed_blobs);
        CHECK(!exterior);CHECK(tunnel);CHECK(!stats.failed_blobs);
        Scene::freeDrawList(&list);scene.close();CHECK(backend.live==0);
    }
    world.shutdown();freeCollision(&data);
    CHECK(visuals::visualPartBelow(world,feet)==-1);
    std::printf("checks=%u failures=%u\n",checks,failures);return failures?1:0;
}
