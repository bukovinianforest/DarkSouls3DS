#include "engine/scene/scene.h"
#include <map>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <algorithm>
using namespace ds;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"stream-owner %d %s\n",__LINE__,#x);std::exit(1);}}while(0)
void testStreamingQuality(const char*,const char*,const char*);
struct Backend:SceneBackend {
    uint32_t largest=~0u,refusals=0,skipped=0;std::map<void*,uint32_t> live;std::vector<void*> retired;
    uint32_t geometryCapacity()const override{return largest;}
    void* allocGeometry(uint32_t n)override{if(n>largest){++refusals;return nullptr;}void* p=nullptr;if(posix_memalign(&p,16,n))return nullptr;live[p]=n;return p;}
    void freeGeometry(void* p)override{CHECK(live.count(p));retired.push_back(p);}
    void fence(){for(void* p:retired){live.erase(p);free(p);}retired.clear();}
    bool acquireTexture(uint32_t)override{return true;}
    void releaseTexture(uint32_t)override{}
    void geometryEvent(ResourceOp op,uint32_t,int,void*,uint32_t)override{skipped+=op==ResourceOp::CapacitySkipped;}
};
int main(int argc,char** argv){
    CHECK(argc==4);testStreamingQuality(argv[1],nullptr,nullptr);
    for(int variant=0;variant<2;++variant) {
        Backend backend;
        {
            Scene scene;CHECK(scene.open(argv[2+variant],&backend)==LoadError::None);
            StreamConfig c;StreamStats stats;c.load_radius=c.lod0_radius=0;c.geometry_budget=20u<<20;c.bytes_per_frame=128<<10;
            // Load the normal always-loaded background before introducing the
            // measured streaming fragmentation. This is a HOST allocator model.
            for(unsigned f=0;f<200;++f){backend.fence();scene.updateStreaming({2000,0,2000},c,&stats);}
            backend.largest=145664;c.load_radius=0;c.lod0_radius=0;
            const Vec3 eye(-15.5253162f,-28.5478256f,81.5028915f);
            for(unsigned f=0;f<600;++f){backend.fence();scene.updateStreaming(eye,c,&stats);CHECK(!stats.failed_blobs);}
            unsigned target=0,loaded=0;
            for(uint32_t ci=0;ci<scene.data().cell_count;++ci) {
                const auto& cell=scene.data().cells[ci];bool selected=false;
                for(uint32_t j=cell.first_chunk;j<cell.first_chunk+cell.chunk_count;++j) {
                    const auto& ch=scene.data().chunks[j];
                    // Original cell112's one source chunk, retained exactly by packing.
                    selected|=ch.aabb_min[0]==-16.43242835998535f && ch.aabb_max[2]==101.35888671875f;
                }
                if(selected){++target;loaded+=scene.blobLoaded(ci,1);}
            }
            std::printf("Burg request variant=%d target=%u loaded=%u largest=%u refusals=%u skipped=%u resident=%u\n",variant,target,loaded,backend.largest,backend.refusals,backend.skipped,scene.geometryBytes());
            CHECK(target>0 && !backend.refusals);CHECK(variant?loaded==target:loaded==0);
        }
        backend.fence();CHECK(backend.live.empty());
    }
    std::puts("owner streaming fragment admission / payload coverage / GPU deferred ownership PASS");
}
