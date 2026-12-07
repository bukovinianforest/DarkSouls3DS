#include "engine/scene/scene.h"
#include "lighting/preview/lighting_views.h"
#include "visuals/visual_zone.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>
using namespace ds;
#define CHECK(c) do {if(!(c)){std::fprintf(stderr,"visual view line %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
struct Backend:SceneBackend {
    unsigned allocations=0;
    void* allocGeometry(uint32_t n)override{++allocations;void* p=nullptr;return posix_memalign(&p,16,n)?nullptr:p;}
    void freeGeometry(void* p)override{free(p);}
    bool acquireTexture(uint32_t)override{return true;}
    void releaseTexture(uint32_t)override{}
};
int main(int argc,char** argv) {
    CHECK(argc==2);const std::filesystem::path map=argv[1];
    CollisionData collision;CHECK(loadCollision((map/"collision.dsc").c_str(),&collision)==LoadError::None);
    CollisionWorld world;CHECK(world.init(&collision));
    Backend backend;
    {
        Scene scene;CHECK(scene.open((map/"scene.dsm").c_str(),&backend)==LoadError::None);
        StreamConfig config;config.geometry_budget=20u<<20;config.lod0_radius=scene.data().info->lod1_distance+16;
        DrawList baseline,depth;CHECK(Scene::allocDrawList(&baseline,scene.data().batch_count));
        CHECK(Scene::allocDrawList(&depth,scene.data().batch_count));
        StreamStats stats;
        for(int pass=0;pass<2;++pass)for(int j=0;j<preview::viewCount();++j) {
            const int index=pass ? preview::viewCount()-j-1 : j;const auto& source=preview::view(index);
            VisParams view;view.eye={source.eye[0],source.eye[1],source.eye[2]};
            view.lod1_distance=scene.data().info->lod1_distance;view.chunk_major=true;
            view.category_mask=0xF&~(1u<<dsf::kCatMarker);
            const Vec3 anchor(source.anchor[0],source.anchor[1]+1.6f,source.anchor[2]);
            const int part=visuals::visualPartBelow(world,anchor,true);CHECK(part>=0);
            memcpy(view.draw_groups,collision.parts[part].display_groups,sizeof(view.draw_groups));
            float yaw,pitch;preview::lookAngles(view.eye,{source.look[0],source.look[1],source.look[2]},&yaw,&pitch);
            view.frustum.build(view.eye,yaw,pitch,55.f*3.14159265f/180,400.f/240.f,.15f,80);
            config.visibility=&view;scene.preload(view.eye,config,&stats);
            for(int frame=0;frame<90;++frame)scene.updateStreaming(view.eye,config,&stats);
            CHECK(!stats.failed_blobs && scene.geometryBytes()<=config.geometry_budget);
            scene.buildDrawList(view,&baseline);
            if(baseline.detail_fallback_chunks)std::fprintf(stderr,"unresolved view %s fallback=%u nearest=%.3f\n",source.id,baseline.detail_fallback_chunks,baseline.nearest_detail_fallback);
            CHECK(baseline.visible_chunks>0 && !baseline.detail_fallback_chunks);
            view.front_to_back=true;scene.buildDrawList(view,&depth);
            CHECK(depth.count==baseline.count && depth.triangles==baseline.triangles);
            std::vector<uint64_t> a,b,ta,tb;
            for(uint32_t i=0;i<baseline.count;++i) {
                const auto&x=baseline.items[i];const auto&y=depth.items[i];
                const auto px=(uint64_t(x.chunk)<<32)|x.batch,py=(uint64_t(y.chunk)<<32)|y.batch;
                a.push_back(px);b.push_back(py);
                if(scene.data().materials[scene.data().batches[x.batch].material].pass==dsf::kPassTransparent)ta.push_back(px);
                if(scene.data().materials[scene.data().batches[y.batch].material].pass==dsf::kPassTransparent)tb.push_back(py);
            }
            std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());CHECK(a==b && ta==tb);
            const unsigned before=backend.allocations;
            for(int frame=0;frame<20;++frame)scene.updateStreaming(view.eye,config,&stats);
            CHECK(before==backend.allocations);
            std::printf("pass=%d view=%s part=%s draws=%u triangles=%u bytes=%u fallback=0\n",pass,source.id,collision.parts[part].name,baseline.count,baseline.triangles,scene.geometryBytes());
        }
        Scene::freeDrawList(&baseline);Scene::freeDrawList(&depth);
    }
    world.shutdown();freeCollision(&collision);
    std::puts("PASS: all fixed Full views in both cache-history directions; identical geometry and transparency order");
}
