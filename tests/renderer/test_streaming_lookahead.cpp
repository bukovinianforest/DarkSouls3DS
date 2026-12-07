#include "engine/scene/scene.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace ds;
void checkStreamingFarOwnership(const Scene&,uint32_t);
#define CHECK(c) do { if(!(c)) { std::fprintf(stderr,"lookahead line %d: %s\n",__LINE__,#c); std::exit(1); } } while(0)
namespace {
struct Backend:SceneBackend {
    unsigned allocations=0;
    void* allocGeometry(uint32_t size) override { ++allocations; void* p=nullptr; return posix_memalign(&p,16,size) ? nullptr : p; }
    void freeGeometry(void* p) override { free(p); }
    bool acquireTexture(uint32_t) override { return true; }
    void releaseTexture(uint32_t) override {}
};
VisParams view(float x) {
    VisParams v; v.eye={x,2,8}; v.draw_distance=v.lod1_distance=24; v.use_draw_groups=false;
    const Vec3 f=normalize(Vec3(0,-2,-8)),r=normalize(cross(f,{0,1,0})),u=cross(r,f);
    v.frustum.buildBasis(v.eye,f,r,u,1,400.f/240.f,.15f,24);
    return v;
}
}
void testStreamingLookahead(const char* fixture) {
    for(bool enough:{false,true}) {
        Backend backend; Scene scene; CHECK(scene.open(fixture,&backend)==LoadError::None);
        uint32_t base=0,a=0,b=0;
        for(uint32_t i=0;i<scene.data().cell_count;++i) {
            const auto& c=scene.data().cells[i];base+=c.blob_size[1];
            if(c.flags&dsf::kCellAlwaysLoaded)base+=c.blob_size[0];
            else if(c.aabb_min[0]>20)b+=c.blob_size[0];else a+=c.blob_size[0];
        }
        CHECK(a && b);
        StreamConfig config;config.load_radius=config.lod0_radius=16;config.max_async_starts=1;
        config.geometry_budget=base+(enough ? a+b : std::max(a,b));
        VisParams current=view(0),future=view(40);
        config.visibility=&current;config.prefetch_visibility=&future;
        StreamStats stats;
        for(int frame=0;frame<100;++frame) {
            scene.updateStreaming(current.eye,config,&stats);
            CHECK(scene.geometryBytes()<=config.geometry_budget && !stats.failed_blobs && stats.unloads_this_frame<=1);
        }
        for(uint32_t i=0;i<scene.data().cell_count;++i) {
            const auto& c=scene.data().cells[i];checkStreamingFarOwnership(scene,i);
            if((c.flags&dsf::kCellAlwaysLoaded) || enough || c.aabb_min[0]<=20)CHECK(scene.blobLoaded(i,0));
        }
        const auto allocations=backend.allocations;
        for(int frame=0;frame<20;++frame)scene.updateStreaming(current.eye,config,&stats);
        CHECK(backend.allocations==allocations);
        // Future geometry can exceed the current radius, but must never displace
        // current detail. Once it becomes current, the same bounded jobs converge.
        std::swap(current,future);
        for(int frame=0;frame<100;++frame)scene.updateStreaming(current.eye,config,&stats);
        for(uint32_t i=0;i<scene.data().cell_count;++i) {
            const auto& c=scene.data().cells[i];checkStreamingFarOwnership(scene,i);
            if(!(c.flags&dsf::kCellAlwaysLoaded) && c.aabb_min[0]>20)CHECK(scene.blobLoaded(i,0));
        }
    }
    {
        // Both rooms stay on screen and only one fits in detail. Walking towards the other room
        // must not swap their LODs: visible detail never displaces other visible detail.
        Backend backend; Scene scene; CHECK(scene.open(fixture,&backend)==LoadError::None);
        uint32_t base=0,a=0,b=0;
        for(uint32_t i=0;i<scene.data().cell_count;++i) {
            const auto& c=scene.data().cells[i];base+=c.blob_size[1];
            if(c.flags&dsf::kCellAlwaysLoaded)base+=c.blob_size[0];
            else if(c.aabb_min[0]>20)b+=c.blob_size[0];else a+=c.blob_size[0];
        }
        StreamConfig config;config.load_radius=config.lod0_radius=200;config.max_async_starts=1;
        config.geometry_budget=base+std::max(a,b);
        const auto overview=[](float x) {
            VisParams v;v.eye={x,60,0};v.draw_distance=v.lod1_distance=200;v.use_draw_groups=false;
            const Vec3 f(0,-1,0),r(1,0,0),u=cross(r,f);
            v.frustum.buildBasis(v.eye,f,r,u,2.0f,400.f/240.f,.15f,200);
            return v;
        };
        VisParams view_a=overview(0),view_b=overview(40);
        StreamStats stats;config.visibility=&view_a;
        for(int frame=0;frame<200;++frame)scene.updateStreaming(view_a.eye,config,&stats);
        std::vector<uint32_t> detail;unsigned waiting=0;
        for(uint32_t i=0;i<scene.data().cell_count;++i) {
            if(scene.data().cells[i].flags&dsf::kCellAlwaysLoaded)continue;
            if(scene.blobLoaded(i,0))detail.push_back(i);else ++waiting;
        }
        CHECK(!detail.empty() && waiting);
        config.visibility=&view_b;
        for(int frame=0;frame<200;++frame) {
            scene.updateStreaming(view_b.eye,config,&stats);
            for(uint32_t cell:detail)CHECK(scene.blobLoaded(cell,0));
        }
        config.visibility=nullptr;
    }
    Backend backend; Scene scene; CHECK(scene.open(fixture,&backend)==LoadError::None);
    StreamConfig config;config.load_radius=config.lod0_radius=200;StreamStats stats;
    scene.preload({20,8,20},config,&stats);
    VisParams v;v.eye={20,8,20};v.draw_distance=v.lod1_distance=200;v.use_draw_groups=false;
    const Vec3 f=normalize(Vec3(0,-8,-20)),r=normalize(cross(f,{0,1,0})),u=cross(r,f);
    v.frustum.buildBasis(v.eye,f,r,u,2.5f,400.f/240.f,.15f,200);
    DrawList original,depth;CHECK(Scene::allocDrawList(&original,scene.data().batch_count));
    CHECK(Scene::allocDrawList(&depth,scene.data().batch_count));
    for(bool transparent:{false,true}) {
        if(transparent)for(uint32_t i=0;i<scene.data().material_count;++i) {
            auto& m=const_cast<dsf::Material&>(scene.data().materials[i]);
            if(m.pass!=dsf::kPassBackground)m.pass=dsf::kPassTransparent;
        }
        v.front_to_back=false;scene.buildDrawList(v,&original);
        v.front_to_back=true;scene.buildDrawList(v,&depth);
        CHECK(original.count>1 && original.count==depth.count && original.triangles==depth.triangles);
        std::vector<uint64_t> a,b;
        for(uint32_t i=0;i<original.count;++i) {
            const auto& x=original.items[i];const auto& y=depth.items[i];
            a.push_back((uint64_t(x.chunk)<<32)|x.batch);b.push_back((uint64_t(y.chunk)<<32)|y.batch);
            if(transparent)CHECK(x.key==y.key && x.chunk==y.chunk && x.batch==y.batch);
        }
        std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());CHECK(a==b);
    }
    Scene::freeDrawList(&original);Scene::freeDrawList(&depth);
    std::puts("lookahead passed: current-view priority, bounded prefetch, stable cache; opaque depth order retains every draw and transparency order");
}
