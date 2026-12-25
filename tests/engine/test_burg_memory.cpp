// Controlled host allocator model, not the physical linear-heap layout or a GPU benchmark.
// Exercise the unchanged Scene retry/ownership contract with the real Burg metadata/blob.
#include "engine/scene/scene.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>
using namespace ds;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
struct DeferredPool:SceneBackend {
    static constexpr uint32_t capacity=32u<<20;
    struct Block{uint32_t size;bool pending=false,tracked=false;};
    std::map<uint32_t,Block> blocks;
    std::map<uint32_t,int> refs;
    uint8_t* memory=static_cast<uint8_t*>(std::aligned_alloc(16,capacity));
    ResourceTrace trace;
    unsigned attempts=0,failed=0;
    uint32_t failed_size=0,failed_free=0,failed_largest=0;
    int fail_cell=-1,current_cell=-1,current_lod=-1,last_failed_cell=-1,last_failed_lod=-1;
    ~DeferredPool(){std::free(memory);}
    uint32_t freeBytes()const{uint32_t used=0;for(const auto& b:blocks)used+=b.second.size;return capacity-used;}
    uint32_t largest()const{uint32_t end=0,result=0;for(const auto& b:blocks){result=std::max(result,b.first-end);end=b.first+b.second.size;}return std::max(result,capacity-end);}
    uint32_t deferredBytes()const{uint32_t bytes=0;for(const auto& b:blocks)if(b.second.pending)bytes+=b.second.size;return bytes;}
    void* allocGeometry(uint32_t bytes)override {
        ++attempts;bytes=(bytes+15u)&~15u;uint32_t at=0;
        if(fail_cell>=0 && current_cell==fail_cell && current_lod==0){++failed;failed_size=bytes;failed_free=freeBytes();failed_largest=largest();return nullptr;}
        for(const auto& b:blocks){if(b.first-at>=bytes)break;at=b.first+b.second.size;}
        if(capacity-at<bytes){++failed;failed_size=bytes;failed_free=freeBytes();failed_largest=largest();return nullptr;}
        CHECK(!blocks.count(at));blocks[at]={bytes,false};return memory+at;
    }
    void freeGeometry(void* p)override{const auto at=uint32_t(static_cast<uint8_t*>(p)-memory);auto b=blocks.find(at);CHECK(b!=blocks.end());if(b!=blocks.end()){CHECK(!b->second.pending);b->second.pending=true;}}
    void geometryEvent(ResourceOp op,uint32_t cell,int lod,void* p,uint32_t bytes)override {
        if(op==ResourceOp::Request){current_cell=int(cell);current_lod=lod;}
        if(op==ResourceOp::Failed){last_failed_cell=int(cell);last_failed_lod=lod;}
        ResourceEvent e;e.op=op;e.id=cell;e.lod=int8_t(lod);e.size=(bytes+15u)&~15u;e.address=reinterpret_cast<uintptr_t>(p);
        trace.record(e);
        if(op==ResourceOp::Allocated)blocks.at(uint32_t(static_cast<uint8_t*>(p)-memory)).tracked=true;
    }
    void fence(){for(auto b=blocks.begin();b!=blocks.end();)if(b->second.pending){
        // Synthetic pins are external to the Scene trace.
        if(b->second.tracked) {ResourceEvent e;e.op=ResourceOp::Released;e.size=b->second.size;
            e.address=reinterpret_cast<uintptr_t>(memory+b->first);trace.record(e);}
        b=blocks.erase(b);
    }else ++b;}
    bool acquireTexture(uint32_t id)override{++refs[id];return true;}
    void releaseTexture(uint32_t id)override{auto r=refs.find(id);CHECK(r!=refs.end()&&r->second>0);if(r!=refs.end()&&!--r->second)refs.erase(r);}
};
int main(int argc,char**argv) {
    if(argc!=2)return 2;
    DeferredPool pool;CHECK(pool.memory);if(!pool.memory)return 1;
    // Recreate the recorded emulator free-total/largest/request tuple exactly.
    // This is a controlled pool layout, not a claim to reproduce the historical allocator tree.
    const uint32_t holes[]={1207216,1075008,1075008,1074992};
    void* hole_ptr[4]{};void* pins_exact[4]{};
    for(unsigned i=0;i<4;++i){hole_ptr[i]=pool.allocGeometry(holes[i]);pins_exact[i]=pool.allocGeometry(16);}
    void* tail=pool.allocGeometry(pool.freeBytes());CHECK(tail);
    for(void* h:hole_ptr)pool.freeGeometry(h);
    pool.fence();CHECK(pool.freeBytes()==4432224);CHECK(pool.largest()==1207216);
    CHECK(!pool.allocGeometry(1248896));CHECK(pool.failed_free==4432224 && pool.failed_largest==1207216);
    for(unsigned i=0;i<3;++i)pool.freeGeometry(pins_exact[i]);
    CHECK(pool.deferredBytes()==48);CHECK(!pool.allocGeometry(1248896));
    pool.fence();void* recovered=pool.allocGeometry(1248896);CHECK(recovered);
    CHECK(pool.largest()>=1248896);pool.freeGeometry(recovered);
    pool.freeGeometry(pins_exact[3]);pool.freeGeometry(tail);pool.fence();CHECK(pool.blocks.empty());
    std::printf("Historical tuple model: request=1248896 total_free=4432224 largest=1207216; three deferred separators, fence, successful retry\n");
    Scene scene;CHECK(scene.open(argv[1],&pool)==LoadError::None);if(!scene.isOpen())return 1;
    CHECK(scene.data().cell_count>0);
    // Exercise the validated source bundle's actual request. Its payload size
    // may change on a deterministic asset rebuild; fragmentation behaviour must
    // remain identical for any background larger than the one-MiB holes.
    const auto background_bytes=scene.data().cells[0].blob_size[0];
    // The required coverage (kCellRequiredCoverage, LOD1) is read before the background.
    unsigned required_blobs=0;for(uint32_t i=0;i<scene.data().cell_count;++i)required_blobs+=bool(scene.data().cells[i].flags&dsf::kCellRequiredCoverage);
    const uint32_t required=scene.requiredCoverageBytes();
    std::printf("required coverage: %u cells, %u bytes\n",required_blobs,required);
    CHECK(background_bytes>(1u<<20) && background_bytes<=(4u<<20));
    StreamConfig cfg;cfg.load_radius=cfg.lod0_radius=cfg.unload_margin=0;cfg.geometry_budget=4u<<20;
    StreamStats stats;const Vec3 eye(-47.77f,-21.79f,35.62f);
    for(unsigned cycle=0;cycle<4;++cycle) {
        void* pins[32]{};
        for(auto& p:pins){p=pool.allocGeometry(1u<<20);CHECK(p);}
        for(unsigned i=1;i<32;i+=2)pool.freeGeometry(pins[i]);
        pool.fence();
        CHECK(pool.freeBytes()==16u<<20);CHECK(pool.largest()==1u<<20);
        const unsigned first_attempt=pool.attempts;
        scene.preload(eye,cfg,&stats);
        CHECK(pool.attempts==first_attempt+1+required_blobs);CHECK(stats.failed_blobs==0);
        CHECK(scene.lastBlobError()==LoadError::OutOfMemory);CHECK(!scene.blobLoaded(0,0));
        CHECK(pool.failed_size==background_bytes);CHECK(pool.failed_free==(16u<<20)-required);CHECK(pool.failed_largest==1u<<20);
        // Repeated frames are bounded and do not blacklist valid source data.
        for(unsigned frame=0;frame<20;++frame){const auto attempts=pool.attempts;scene.updateStreaming(eye,cfg,&stats);CHECK(pool.attempts<=attempts+1);CHECK(stats.failed_blobs==0);}
        for(unsigned i=0;i<32;i+=2)pool.freeGeometry(pins[i]);
        CHECK(pool.deferredBytes()==16u<<20);CHECK(pool.freeBytes()==(16u<<20)-required);
        scene.updateStreaming(eye,cfg,&stats);CHECK(!scene.blobLoaded(0,0));
        pool.fence();CHECK(pool.freeBytes()==DeferredPool::capacity-required);
        scene.preload(eye,cfg,&stats);CHECK(scene.blobLoaded(0,0));CHECK(stats.failed_blobs==0);
        CHECK(scene.geometryBytes()<=cfg.geometry_budget);CHECK(pool.failed_size==background_bytes);
        const auto resident=scene.geometryBytes();CHECK(resident>0);
        scene.unloadAll();CHECK(scene.geometryBytes()==0);CHECK(pool.refs.empty());
        CHECK(pool.deferredBytes()==resident);CHECK(pool.freeBytes()<DeferredPool::capacity);
        CHECK(pool.trace.totals(ResourceOwner::Geometry).live==0);
        CHECK(pool.trace.totals(ResourceOwner::Geometry).deferred==resident);
        pool.fence();CHECK(pool.freeBytes()==DeferredPool::capacity);
        CHECK(pool.trace.totals(ResourceOwner::Geometry).deferred==0);
        CHECK(pool.trace.totals(ResourceOwner::Geometry).allocations==pool.trace.totals(ResourceOwner::Geometry).frees);
        std::printf("Burg source allocation model cycle=%u request=%u free_at_failure=%u largest=%u recovered_resident=%u\n",cycle,pool.failed_size,pool.failed_free,pool.failed_largest,resident);
    }
    // Join the physical M7.5 failure identity to actual converted bounds, then
    // inject a transient backend failure only for that owner. The fragmented
    // pool test above is separate; this does not recreate the 3DS allocator tree.
    CHECK(scene.data().cell_count>17);
    if(scene.data().cell_count>17) {
        const auto& cell=scene.data().cells[17];CHECK(cell.blob_size[0]>0 && cell.chunk_count>0);
        const Vec3 target((cell.aabb_min[0]+cell.aabb_max[0])*.5f,0,(cell.aabb_min[2]+cell.aabb_max[2])*.5f);
        cfg.geometry_budget=DeferredPool::capacity;
        for(unsigned cycle=0;cycle<4;++cycle) {
            pool.fail_cell=17;pool.last_failed_cell=-1;scene.preload(target,cfg,&stats);
            CHECK(pool.last_failed_cell==17 && pool.last_failed_lod==0);CHECK(!scene.blobLoaded(17,0));CHECK(scene.lastBlobError()==LoadError::OutOfMemory);
            CHECK(pool.failed_size==((cell.blob_size[0]+15u)&~15u));CHECK(stats.failed_blobs==0);
            for(unsigned frame=0;frame<16;++frame){const auto attempts=pool.attempts;scene.updateStreaming(target,cfg,&stats);CHECK(pool.attempts<=attempts+1);CHECK(!scene.blobLoaded(17,0));}
            pool.fail_cell=-1;scene.preload(target,cfg,&stats);CHECK(scene.blobLoaded(17,0));CHECK(stats.failed_blobs==0);
            const auto attempts=pool.attempts;scene.preload(target,cfg,&stats);CHECK(pool.attempts==attempts);
            scene.unloadAll();CHECK(scene.geometryBytes()==0 && pool.refs.empty());pool.fence();CHECK(pool.blocks.empty());
            CHECK(pool.trace.totals(ResourceOwner::Geometry).live==0 && pool.trace.totals(ResourceOwner::Geometry).deferred==0);
            CHECK(pool.trace.totals(ResourceOwner::Geometry).allocations==pool.trace.totals(ResourceOwner::Geometry).frees);
            std::printf("M7.5 physical owner retry cycle=%u cell=17 LOD=0 request=%u chunks=%u bounds=(%.5f %.5f %.5f)-(%.5f %.5f %.5f)\n",cycle,cell.blob_size[0],cell.chunk_count,cell.aabb_min[0],cell.aabb_min[1],cell.aabb_min[2],cell.aabb_max[0],cell.aabb_max[1],cell.aabb_max[2]);
        }
    }
    scene.close();pool.fence();CHECK(pool.blocks.empty());CHECK(pool.refs.empty());
    std::printf("Burg memory model: %u checks, %u failures (synthetic heap; not physical root-cause proof)\n",checks,failures);return failures?1:0;
}
