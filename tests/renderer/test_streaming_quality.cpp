#include "engine/scene/scene.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
using namespace ds;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"stream quality line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
void checkStreamingFarOwnership(const Scene& scene,uint32_t i) {
    const auto& cell=scene.data().cells[i];
    bool background=(cell.flags&dsf::kCellAlwaysLoaded) && cell.chunk_count;
    for(uint32_t j=cell.first_chunk;j<cell.first_chunk+cell.chunk_count;++j)
        background=background && scene.data().chunks[j].category==dsf::kCatBackground;
    // Existing Scene::wanted releases only the redundant coarse copy of a
    // committed pure background. Mixed/world cells must retain their fallback.
    if(background && scene.blobLoaded(i,0))CHECK(!scene.blobLoaded(i,1));
    else CHECK(scene.blobLoaded(i,1));
}
namespace {
struct Backend:SceneBackend {
    bool fail=false;unsigned attempts=0;uint32_t capacity=0xffffffffu,used=0;bool defer=false;std::vector<void*> retired;std::map<void*,uint32_t> live;std::map<uint32_t,int> refs;
    bool readiness_wait=false,predict_capacity=false;uint32_t largest=~0u;unsigned wait_events=0,pressure_events=0,skip_events=0,sdk_refusals=0;
    bool geometryPendingRelease(uint32_t,int,uint32_t)const override{return readiness_wait;}
    uint32_t geometryCapacity()const override{return predict_capacity?std::min(largest,capacity-used):~uint32_t(0);}
    void geometryEvent(ResourceOp op,uint32_t,int,void*,uint32_t)override{
        if(op==ResourceOp::Deferred)++wait_events;
        if(op==ResourceOp::CapacityPressure)++pressure_events;
        if(op==ResourceOp::CapacitySkipped)++skip_events;
    }
    void* allocGeometry(uint32_t n)override{++attempts;if(fail || n>largest || uint64_t(used)+n>capacity){++sdk_refusals;return nullptr;}void* p=nullptr;
        if(posix_memalign(&p,16,n))return nullptr;
        live[p]=n;used+=n;return p;}
    void release(void* p){const auto it=live.find(p);CHECK(it!=live.end());used-=it->second;live.erase(it);free(p);}
    void freeGeometry(void* p)override{CHECK(live.count(p)==1);if(defer)retired.push_back(p);else release(p);}
    void finishFrame(){for(void* p:retired)release(p);retired.clear();}
    bool acquireTexture(uint32_t t)override{++refs[t];return true;}
    void releaseTexture(uint32_t t)override{CHECK(refs[t]>0);--refs[t];}
    void clean()const{CHECK(live.empty() && used==0 && retired.empty());for(const auto& r:refs)CHECK(r.second==0);}
};
}
void testStreamingQuality(const char* fixture,const char* real,const char* route) {
    Backend b;
    {
        // Complete but fragmented capacity must also gate radius-only coarse
        // prefetch (no view pointer / resident detail). Aggregate free alone
        // cannot authorize a request. Recovery must remain retryable.
        Scene s;CHECK(s.open(fixture,&b)==LoadError::None);StreamConfig c;StreamStats stats;
        c.load_radius=c.lod0_radius=200;b.predict_capacity=true;b.largest=16;
        for(unsigned frame=0;frame<31;++frame)s.updateStreaming({0,2,0},c,&stats);
        CHECK(b.attempts==0 && b.sdk_refusals==0 && b.skip_events>0 && stats.failed_blobs==0);
        b.largest=~0u;
        for(unsigned frame=0;frame<100;++frame)s.updateStreaming({0,2,0},c,&stats);
        CHECK(stats.loaded_blobs[0]==s.data().cell_count);
    }
    b.clean();b.attempts=0;b.predict_capacity=false;
    {
        Scene s;CHECK(s.open(fixture,&b)==LoadError::None);StreamConfig c;StreamStats stats;
        c.load_radius=c.lod0_radius=200;c.bytes_per_frame=128<<10;
        b.readiness_wait=true;s.updateStreaming({0,2,0},c,&stats);
        CHECK(b.wait_events==1 && b.attempts==0 && s.geometryBytes()==0);
        CHECK(stats.failed_blobs==0 && s.lastBlobError()==LoadError::None);
        b.readiness_wait=false;
        for(unsigned frame=0;frame<100;++frame)s.updateStreaming({0,2,0},c,&stats);
        CHECK(b.attempts>0 && stats.failed_blobs==0 && stats.loaded_blobs[0]==s.data().cell_count);
    }
    b.clean();b.attempts=0;
    {
        Scene s;CHECK(s.open(fixture,&b)==LoadError::None);StreamConfig c;StreamStats stats;
        c.load_radius=c.lod0_radius=200;c.bytes_per_frame=128<<10;
        b.fail=true;s.updateStreaming({0,2,0},c,&stats);
        CHECK(b.attempts==1 && stats.failed_blobs==0 && s.lastBlobError()==LoadError::OutOfMemory);
        b.fail=false;
        for(int i=0;i<100;++i)s.updateStreaming({0,2,0},c,&stats);
        CHECK(stats.failed_blobs==0 && stats.loaded_blobs[0]==s.data().cell_count);
        // No repeated allocations at rest, and all texture references are balanced on unload.
        const auto attempts=b.attempts;
        for(int i=0;i<20;++i)s.updateStreaming({0,2,0},c,&stats);
        CHECK(b.attempts==attempts);
        // Exercise both branches of the inherited pure-background policy.
        // Synthetic metadata only: a mixed cell must regain/retain its far
        // copy; returning to pure background must release just that copy.
        unsigned backgrounds=0;
        for(uint32_t i=0;i<s.data().cell_count;++i) {
            const auto& cell=s.data().cells[i];
            if(!(cell.flags&dsf::kCellAlwaysLoaded) || !cell.chunk_count)continue;
            bool pure=true;for(uint32_t j=cell.first_chunk;j<cell.first_chunk+cell.chunk_count;++j)
                pure=pure && s.data().chunks[j].category==dsf::kCatBackground;
            if(!pure)continue;++backgrounds;
            CHECK(s.blobLoaded(i,0) && !s.blobLoaded(i,1));
            auto& chunk=const_cast<dsf::Chunk&>(s.data().chunks[cell.first_chunk]);
            const auto category=chunk.category;chunk.category=dsf::kCatMapPiece;
            for(int f=0;f<20;++f)s.updateStreaming({0,2,0},c,&stats);
            CHECK(s.blobLoaded(i,0) && s.blobLoaded(i,1));checkStreamingFarOwnership(s,i);
            chunk.category=category;
            for(int f=0;f<20;++f)s.updateStreaming({0,2,0},c,&stats);
            CHECK(s.blobLoaded(i,0) && !s.blobLoaded(i,1));checkStreamingFarOwnership(s,i);
        }
        CHECK(backgrounds>0);
    }
    b.clean();
    // A cache that fits all far geometry and one room's detail, with both rooms still wanted.
    // Exercise horizontal movement and overlapping floors without changing any real map data.
    for(bool stacked:{false,true}) {
        Scene s;CHECK(s.open(fixture,&b)==LoadError::None);
        StreamConfig c;StreamStats stats;c.load_radius=c.lod0_radius=200;c.max_async_starts=1;
        uint32_t base=0,room_a=0,room_b=0;
        for(uint32_t i=0;i<s.data().cell_count;++i) {
            auto& cell=const_cast<dsf::Cell&>(s.data().cells[i]);
            base+=cell.blob_size[1];
            if(cell.flags & dsf::kCellAlwaysLoaded)base+=cell.blob_size[0];
            else if(cell.aabb_min[0]>20) {
                room_b+=cell.blob_size[0];
                if(stacked)for(int k=0;k<3;++k) {
                    const float delta=k==0 ? -40.0f : (k==1 ? 12.0f : 0.0f);
                    cell.aabb_min[k]+=delta;cell.aabb_max[k]+=delta;
                }
            } else room_a+=cell.blob_size[0];
        }
        CHECK(room_a>0 && room_b>0);
        c.geometry_budget=base+std::max(room_a,room_b);
        for(unsigned pass=0;pass<12;++pass) {
            const bool upper=pass%2;
            const Vec3 eye=upper ? (stacked ? Vec3(0,14,0) : Vec3(40,2,0)) : Vec3(0,2,0);
            // Bounded one-victim updates must converge; no sector loses its only geometry.
            for(unsigned f=0;f<100;++f) {
                s.updateStreaming(eye,c,&stats);
                CHECK(s.geometryBytes()<=c.geometry_budget && stats.unloads_this_frame<=1);
            }
            for(uint32_t i=0;i<s.data().cell_count;++i) {
                const auto& cell=s.data().cells[i];
                checkStreamingFarOwnership(s,i);
                if((cell.flags & dsf::kCellAlwaysLoaded) ||
                   distanceToAabbSq(eye,cell.aabb_min,cell.aabb_max)<4)
                    CHECK(s.blobLoaded(i,0));
            }
            const auto attempts=b.attempts;
            for(unsigned f=0;f<20;++f)s.updateStreaming(eye,c,&stats);
            CHECK(attempts==b.attempts);
        }
    }
    b.clean();
    // The nominal geometry budget can exceed the backend's allocatable linear memory.
    // A nearer room must replace less useful detail even when the logical budget is not full.
    for(bool predicted:{false,true})for(bool deferred:{false,true}) {
      b.defer=deferred;b.predict_capacity=predicted;b.sdk_refusals=b.pressure_events=b.skip_events=0;
      {
        Scene s;CHECK(s.open(fixture,&b)==LoadError::None);
        StreamConfig c;StreamStats stats;c.load_radius=c.lod0_radius=200;
        c.max_async_starts=1;c.bytes_per_frame=128<<10;
        uint32_t base=0,room_a=0,room_b=0;
        for(uint32_t i=0;i<s.data().cell_count;++i) {
            const auto& cell=s.data().cells[i];base+=cell.blob_size[1];
            if(cell.flags & dsf::kCellAlwaysLoaded)base+=cell.blob_size[0];
            else if(cell.aabb_min[0]>20)room_b+=cell.blob_size[0];
            else room_a+=cell.blob_size[0];
        }
        CHECK(room_a>0 && room_b>0);
        c.geometry_budget=base+room_a+room_b;
        b.capacity=base+std::max(room_a,room_b);
        for(int f=0;f<100;++f){b.finishFrame();s.updateStreaming({0,2,0},c,&stats);}
        unsigned needed=0;
        for(uint32_t i=0;i<s.data().cell_count;++i) {
            const auto& cell=s.data().cells[i];
            if(!(cell.flags & dsf::kCellAlwaysLoaded) && cell.aabb_min[0]<=20)
                CHECK(s.blobLoaded(i,0));
        }
        for(int f=0;f<100;++f) {
            b.finishFrame();s.updateStreaming({40,2,0},c,&stats);
            CHECK(stats.failed_blobs==0 && stats.unloads_this_frame<=1);
            CHECK(s.geometryBytes()<=b.capacity);
        }
        for(uint32_t i=0;i<s.data().cell_count;++i) {
            const auto& cell=s.data().cells[i];checkStreamingFarOwnership(s,i);
            if(!(cell.flags & dsf::kCellAlwaysLoaded) && cell.aabb_min[0]>20) {
                ++needed;CHECK(s.blobLoaded(i,0));
            }
        }
        CHECK(needed>0);
        if(predicted)CHECK(b.sdk_refusals==0 && b.pressure_events>0 && b.skip_events>0);
        else CHECK(b.sdk_refusals>0); // unknown capacity retains actual allocator/failure coverage
        std::printf("backend-pressure recovery passed: nominal %u, physical capacity %u, deferred=%d predicted=%d SDK_refusals=%u pressure=%u optional_skips=%u\n",
                    c.geometry_budget,b.capacity,int(deferred),int(predicted),b.sdk_refusals,b.pressure_events,b.skip_events);
      }
      b.finishFrame();b.clean();
    }
    b.defer=false;b.predict_capacity=false;b.capacity=0xffffffffu;
    // The camera can look into the farther room while the nearer room remains
    // inside the load radius. Admission must follow the same frustum/MSB masks
    // as drawing, rather than leaving visible walls permanently on coarse LOD.
    for(bool groups:{false,true}) {
      b.defer=true;
      {
        Scene s;CHECK(s.open(fixture,&b)==LoadError::None);
        StreamConfig c;StreamStats stats;c.load_radius=c.lod0_radius=200;
        c.max_async_starts=1;c.bytes_per_frame=128<<10;
        uint32_t base=0,room_a=0,room_b=0;
        for(uint32_t i=0;i<s.data().cell_count;++i) {
            const auto& cell=s.data().cells[i];base+=cell.blob_size[1];
            if(cell.flags & dsf::kCellAlwaysLoaded)base+=cell.blob_size[0];
            else if(cell.aabb_min[0]>20)room_b+=cell.blob_size[0];
            else room_a+=cell.blob_size[0];
        }
        CHECK(room_a>0 && room_b>0);
        c.geometry_budget=b.capacity=base+std::max(room_a,room_b);
        VisParams view;view.draw_distance=200;view.lod1_distance=80;
        view.use_draw_groups=groups;c.visibility=&view;
        DrawList draws;CHECK(Scene::allocDrawList(&draws,s.data().batch_count));
        for(unsigned pass=0;pass<12;++pass) {
            const bool far_room=pass%2==0;
            view.eye=groups ? Vec3(20,6,20) : Vec3(8,2,4);
            const Vec3 target=groups ? Vec3(20,0,0) : (far_room ? Vec3(40,0,0) : Vec3(0,0,0));
            const Vec3 f=normalize(target-view.eye),r=normalize(cross(f,Vec3(0,1,0))),u=cross(r,f);
            view.frustum.buildBasis(view.eye,f,r,u,groups ? 2.2f : .5f,400.f/240.f,.15f,200);
            view.draw_groups[0]=far_room ? 2 : 1;
            for(unsigned frame=0;frame<100;++frame) {
                b.finishFrame();s.updateStreaming(view.eye,c,&stats);
                CHECK(s.geometryBytes()<=c.geometry_budget && !stats.failed_blobs);
                CHECK(stats.unloads_this_frame<=1);
                if(pass || frame==99)for(uint32_t i=0;i<s.data().cell_count;++i)
                    checkStreamingFarOwnership(s,i); // never evict the only drawable copy
            }
            unsigned needed=0;
            for(uint32_t i=0;i<s.data().cell_count;++i) {
                const auto& cell=s.data().cells[i];
                if(!(cell.flags & dsf::kCellAlwaysLoaded) && (cell.aabb_min[0]>20)==far_room) {
                    ++needed;CHECK(s.blobLoaded(i,0));
                }
            }
            CHECK(needed>0);s.buildDrawList(view,&draws);
            CHECK(draws.visible_chunks>1 && draws.detail_fallback_chunks==0);
            const auto attempts=b.attempts;
            for(unsigned frame=0;frame<20;++frame) {
                b.finishFrame();s.updateStreaming(view.eye,c,&stats);
                CHECK(!stats.loads_this_frame && !stats.unloads_this_frame);
            }
            CHECK(attempts==b.attempts);
        }
        Scene::freeDrawList(&draws);
        std::printf("view-priority streaming passed: camera turns/draw groups=%d, deferred GPU frees, stable cache\n",int(groups));
      }
      b.finishFrame();b.clean();
    }
    b.defer=false;b.capacity=0xffffffffu;
    if(!real || !route)return;
    {
        Scene s;CHECK(s.open(real,&b)==LoadError::None);StreamConfig c;StreamStats stats;
        c.lod0_radius=s.data().info->lod1_distance+16;
        std::ifstream csv(route);CHECK(csv.good());std::string line;std::getline(csv,line);
        unsigned frames=0,hot_fallback=0;bool first=true;
        while(std::getline(csv,line)) {
            std::stringstream row(line);std::string word;std::vector<std::string> f;
            while(std::getline(row,word,','))f.push_back(word);
            CHECK(f.size()>=26);
            Vec3 eye(std::stof(f[21]),std::stof(f[22]),std::stof(f[23]));
            if(first){auto pre=c;pre.lod0_radius=16;s.preload(eye,pre,&stats);first=false;}
            s.updateStreaming(eye,c,&stats);
            CHECK(s.geometryBytes()<=c.geometry_budget && stats.failed_blobs==0);
            CHECK(stats.unloads_this_frame<=unsigned(c.max_async_starts)+2*s.data().cell_count);
            for(uint32_t i=0;i<s.data().chunk_count;++i) {
                const auto& ch=s.data().chunks[i];
                if(ch.category==dsf::kCatMapPiece && ch.batch_count &&
                   distanceToAabbSq(eye,ch.aabb_min,ch.aabb_max)<9 &&
                   !s.blobLoaded(ch.cell,0) && s.blobLoaded(ch.cell,1))++hot_fallback;
            }
            ++frames;
        }
        CHECK(frames>100 && hot_fallback==0);
        // Settled cache must not oscillate or leak references.
        const auto attempts=b.attempts;
        for(int f=0;f<100;++f)s.updateStreaming({1.35f,199.60f,28.81f},c,&stats);
        const auto settled=b.attempts;
        for(int f=0;f<100;++f)s.updateStreaming({1.35f,199.60f,28.81f},c,&stats);
        CHECK(b.attempts==settled && settled>=attempts);
        std::printf("real route streaming: %u frames, %u close-detail fallback chunks, budget unchanged\n",frames,hot_fallback);
    }
    b.clean();std::puts("stream quality passed: transient allocation retry, close detail, steady cache, ownership");
}

// Reuses the same deferred Backend above; the delayed reader mirrors the
// existing background-streaming ownership mock, with actual DSM reads/CRC.
namespace {
struct SaturationReader:BlobReader {
    FILE* file;const SceneData* scene=nullptr;uint8_t* dst=nullptr;
    uint32_t cell=0;int lod=0,left=0;bool busy=false,crc=true;
    unsigned jobs=0,waits=0;LoadError result=LoadError::None;
    explicit SaturationReader(const char* path):file(std::fopen(path,"rb")){CHECK(file);}
    ~SaturationReader(){CHECK(!busy);std::fclose(file);}
    bool submit(const SceneData* s,uint32_t c,int l,uint8_t* d,bool check)override {
        CHECK(!busy);scene=s;cell=c;lod=l;dst=d;crc=check;left=3;busy=true;++jobs;return true;
    }
    void finish(){const auto& c=scene->cells[cell];result=readAt(file,c.blob_offset[lod],dst,c.blob_size[lod]);
        if(result==LoadError::None)result=validateCellBlob(*scene,cell,lod,dst,c.blob_size[lod],crc);left=0;}
    int poll()override {CHECK(busy);if(left && --left)return 0;if(left==0)finish();busy=false;return result==LoadError::None?1:-1;}
    void wait()override {++waits;if(busy)finish();}
    LoadError error()const override{return result;}
};
VisParams bridgeView(bool approach,float turn=0) {
    VisParams v;v.eye=approach?Vec3(-22.088f,11.351f,102.602f):Vec3(-19.01f,11.36f,97.31f);
    v.draw_distance=80;v.lod1_distance=24;v.category_mask=0xb;
    v.draw_groups[0]=v.draw_groups[1]=v.draw_groups[2]=0;v.draw_groups[3]=1u<<(approach?20:17);
    v.frustum.build(v.eye,-.5235988f+turn,-.12f,55.f*float(M_PI)/180,400.f/240,.15f,80);return v;
}
struct Coverage {uint64_t bytes=0;unsigned cells=0,resident=0,chunks=0,drawn=0;};
Coverage coverage(const Scene& s,const VisParams& v,const DrawList& draws,std::vector<unsigned>* ids=nullptr) {
    Coverage out;std::vector<bool> needed(s.data().cell_count);
    for(uint32_t i=0;i<s.data().cell_count;++i)if(s.data().cells[i].flags&dsf::kCellAlwaysLoaded) {
        const auto& c=s.data().cells[i];out.bytes+=c.blob_size[0]?c.blob_size[0]:c.blob_size[1];
    }
    for(uint32_t i=0;i<s.data().chunk_count;++i) {
        const auto& c=s.data().chunks[i];if(c.category==dsf::kCatBackground || !(v.category_mask&(1u<<c.category)))continue;
        if(v.use_draw_groups && !((c.draw_groups[0]&v.draw_groups[0])|(c.draw_groups[1]&v.draw_groups[1])|
            (c.draw_groups[2]&v.draw_groups[2])|(c.draw_groups[3]&v.draw_groups[3])))continue;
        if(distanceToAabbSq(v.eye,c.aabb_min,c.aabb_max)>v.draw_distance*v.draw_distance || !v.frustum.intersectsAabb(c.aabb_min,c.aabb_max))continue;
        if(!c.batch_count && !c.lod1_batch_count)continue; // its model is a live object (the lever of the gate)
        needed[c.cell]=true;++out.chunks;
        bool drawn=false;for(unsigned j=0;j<draws.count;++j)drawn|=draws.items[j].chunk==i;
        if(drawn)++out.drawn;
    }
    for(unsigned i=0;i<needed.size();++i)if(needed[i]) {
        const auto& c=s.data().cells[i];++out.cells;if(ids)ids->push_back(i);
        out.bytes+=c.blob_size[1]?c.blob_size[1]:c.blob_size[0];
        if(s.blobLoaded(i,0)||s.blobLoaded(i,1))++out.resident;
    }
    return out;
}
}
void testStreamingSaturation(const char* path,bool expect_complete) {
    Backend b;b.defer=true;b.predict_capacity=true;
    // Conservative lower bound of the previous native cap: its committed
    // payload already occupied8504416B. No production budget is raised.
    StreamConfig c;c.geometry_budget=8504416;c.bytes_per_frame=128<<10;c.max_async_starts=2;
    b.capacity=c.geometry_budget+(2u<<20);SaturationReader reader(path);Scene s;CHECK(s.open(path,&b,&reader)==LoadError::None);
    DrawList draws;CHECK(Scene::allocDrawList(&draws,s.data().batch_count));StreamStats stats;
    VisParams v=bridgeView(true);c.visibility=&v;c.lod0_radius=16;s.preload(v.eye,c,&stats);b.finishFrame();
    c.lod0_radius=s.data().info->lod1_distance+16;
    uint32_t tower=~0u;
    for(unsigned i=0;i<s.data().chunk_count;++i) {
        const auto& ch=s.data().chunks[i];
        if(!std::strcmp(s.data().parts[ch.part].name,"m3001B1") && ch.aabb_max[1]>35)tower=i;
    }
    CHECK(tower!=~0u);
    unsigned peak_missing=0;
    for(unsigned pass=0;pass<4;++pass) {
        v=bridgeView(pass==0,pass==2?.6f:0);
        for(unsigned f=0;f<260;++f) {
            b.finishFrame();s.buildDrawList(v,&draws);
            std::vector<const void*> gpu;
            for(unsigned j=0;j<draws.count;++j) {
                const auto& ch=s.data().chunks[draws.items[j].chunk];
                const auto& batch=s.data().batches[draws.items[j].batch];gpu.push_back(s.cellBlob(ch.cell,batch.lod));
            }
            s.updateStreaming(v.eye,c,&stats);
            // Every submitted GPU pointer remains allocated until next fence,
            // including geometry logically retired by the current update.
            for(const void* p:gpu)CHECK(!p || b.live.count(const_cast<void*>(p)));
            CHECK(s.geometryBytes()<=c.geometry_budget && !stats.failed_blobs);
        }
        s.buildDrawList(v,&draws);const auto need=coverage(s,v,draws);peak_missing=std::max(peak_missing,need.cells-need.resident);
        const auto& t=s.data().chunks[tower];unsigned td=0;for(unsigned i=0;i<draws.count;++i)td+=draws.items[i].chunk==tower;
        std::printf("bridge replay pass=%u required=%llu budget=%u visible_cells=%u resident=%u chunks=%u drawn=%u tower_chunk=%u cell=%u resident=%u/%u draws=%u jobs=%u logical=%u physical=%u\n",
            pass,(unsigned long long)need.bytes,c.geometry_budget,need.cells,need.resident,need.chunks,need.drawn,tower,t.cell,
            unsigned(s.blobLoaded(t.cell,0)),unsigned(s.blobLoaded(t.cell,1)),td,reader.jobs,s.geometryBytes(),b.used);
        if(expect_complete){CHECK(need.bytes<=c.geometry_budget);CHECK(need.cells==need.resident && need.chunks==need.drawn);CHECK(td);}
        const auto jobs=reader.jobs;
        for(unsigned f=0;f<40;++f){b.finishFrame();s.updateStreaming(v.eye,c,&stats);}
        CHECK(reader.jobs==jobs); // stationary admission cannot oscillate
        // Short turn and back, below the coarse-retention horizon. No old
        // visible coarse copy may disappear during this reversal.
        std::vector<unsigned> coarse;
        std::vector<unsigned> needed;coverage(s,v,draws,&needed);
        for(unsigned i:needed)if(s.blobLoaded(i,1))coarse.push_back(i);
        auto pulse=bridgeView(false,-.5f);c.visibility=&pulse;
        for(unsigned f=0;f<6;++f){b.finishFrame();s.updateStreaming(pulse.eye,c,&stats);}
        for(unsigned i:coarse)CHECK(s.blobLoaded(i,1));
        c.visibility=&v;
    }
    if(!expect_complete)CHECK(peak_missing>0);
    // A large turn initiates a different asynchronous read. Closing the map
    // must join it before the destination can be logically retired/freed.
    v=bridgeView(false,2.4f);
    for(unsigned i=0;i<60 && !reader.busy;++i){b.finishFrame();s.updateStreaming(v.eye,c,&stats);}
    const bool pending=reader.busy;if(expect_complete)CHECK(pending);s.close();CHECK(!reader.busy);b.finishFrame();b.clean();Scene::freeDrawList(&draws);
    CHECK(!b.sdk_refusals);
    std::printf("saturation replay complete=%u peak_missing=%u pending_close=%u reader_waits=%u GPU ownership/texture release PASS\n",unsigned(expect_complete),peak_missing,unsigned(pending),reader.waits);
}
