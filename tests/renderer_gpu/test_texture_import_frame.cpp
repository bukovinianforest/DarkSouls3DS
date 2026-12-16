// HOST: texture imports and the frame (Renderer::beginFrame .. endFrame) on the real Renderer,
// TextureCache and Scene, with gpu_spy's model of tex3ds' VRAM staging buffer and citro3d's copy
// queue (texture_mock::t3x_files, spy::copies):
//  A. retry: a refused texture imported again by TextureCache::retryRefused (from beginFrame) into
//     VRAM; its GPU copy must run before tex3ds frees the staging buffer.
//  B. in_frame: an import requested while the frame is open neither copies inside the frame nor
//     loses the texture.
//  B2. stereo: the same request while the right eye's frame (Renderer::beginRightEye) is open.
//  C. commit: synchronous texture reads (TextureCache::load) from Scene::commitBlob in the console's
//     streaming configuration (asynchronous reader, background textures, 4 MiB texture budget),
//     without failures and with injected ones.
// usage: texture_import_frame_tests <map dir> [<map dir> ...]
#include "engine/renderer/renderer.h"
#include "engine/scene/scene.h"
#include "engine/platform/linear_memory_observer.h"
#include <tex3ds.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x01000000u;}
namespace ds {bool ScreenDither::init(){return false;} void ScreenDither::shutdown(){} void ScreenDither::begin(uint32_t,unsigned,unsigned){} bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;} bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}}
namespace ds {bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}}
using namespace ds;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);}}while(0)
// The console's observer (DS_LINEAR_OBSERVER): a complete snapshot reports `largest`.
namespace obs {inline bool complete=false;inline uint32_t largest=0;}
namespace ds {
LinearMemorySnapshot observeLinearMemory(uint32_t){LinearMemorySnapshot s;s.complete=obs::complete;s.largest=obs::largest;return s;}
bool observeLinearReleaseBlocks(const void* const*,uint32_t,uint32_t*,uint32_t){return false;}
MallocFailureSnapshot observeMallocFailure(){return {};}
LinearAllocationStats observeLinearAllocationStats(){return {};}
LinearPhaseStats markLinearPhase(uint32_t){return {};}
uint32_t observeLinearLive(LinearCallerUse*,uint32_t,LinearCallerUse* other){if(other)*other={};return 0;}
void paintMainStack(){}
StackWatermark observeMainStack(){return {};}
}
namespace {
// Asynchronous reader: jobs run between updates (complete()), as the console worker runs while the
// main thread waits for the GPU. fail_files: every texture file job reports a read failure.
struct Reader : BlobReader {
    struct Job {uint32_t cell=0;int lod=0;uint8_t* dst=nullptr;int state=0;};
    FILE* file=nullptr;const SceneData* scene=nullptr;
    Job head,queue[4];uint32_t queue_count=0;bool file_job=false,fail_files=false;
    TextureRead read;uint32_t bytes=0;bool file_ok=false;
    explicit Reader(const std::string& path):file(std::fopen(path.c_str(),"rb")){}
    ~Reader() override{if(file)std::fclose(file);}
    bool closed() const{if(head.state)return false;for(uint32_t i=0;i<queue_count;++i)if(queue[i].state)return false;return true;}
    bool submit(const SceneData* s,uint32_t c,int l,uint8_t* d,bool) override{
        if(!closed())return false;scene=s;file_job=false;queue_count=0;head=Job{c,l,d,1};return true;}
    bool submitFile(const TextureRead& r) override{
        if(!closed())return false;file_job=true;queue_count=0;read=r;head=Job{0,0,r.buffer,1};return true;}
    bool enqueue(const SceneData* s,uint32_t c,int l,uint8_t* d,bool) override{
        if(file_job||closed()||queue_count==4||s!=scene)return false;queue[queue_count++]=Job{c,l,d,1};return true;}
    void blob(Job& j){const auto& c=scene->cells[j.cell];readAt(file,c.blob_offset[j.lod],j.dst,c.blob_size[j.lod]);j.state=2;}
    void complete(){
        if(head.state==1){
            if(file_job){
                FILE* f=std::fopen(read.path,"rb");bytes=0;
                if(f){bytes=uint32_t(std::fread(read.buffer,1,read.capacity,f));const bool more=std::fgetc(f)!=EOF;std::fclose(f);file_ok=!more && bytes>0;}
                else file_ok=false;
                if(fail_files)file_ok=false;
                head.state=2;
            } else blob(head);
        }
        for(uint32_t i=0;i<queue_count;++i)if(queue[i].state==1)blob(queue[i]);
    }
    int poll() override{if(head.state==1)return 0;head.state=0;return file_job && !file_ok?-1:1;}
    int pollQueued(uint32_t i) override{if(i>=queue_count||!queue[i].state)return -1;if(queue[i].state==1)return 0;queue[i].state=0;return 1;}
    LoadError queuedError(uint32_t) const override{return LoadError::None;}
    void wait() override{complete();}
    LoadError error() const override{return file_ok?LoadError::None:LoadError::ReadFailed;}
    uint32_t fileBytes() const override{return bytes;}
};
// The renderer as the scene's backend, recording per texture the update of its last background
// import and of its last eviction (ready -> not ready after a release), and every acquire that has
// to load synchronously (commitBlob's acquire of a texture that is not ready).
struct TracingRenderer : Renderer {
    struct Sync {uint32_t texture;int update,imported,evicted,begun,failed,ready_cell,empty_cell=-1,empty_lod=-1;};
    int update=-1,ready_cell=-1;  // the cell of the last geometry Ready event: commitBlob emits it before acquiring
    unsigned null_events=0;  // Cancelled/Retire without a geometry block: nothing was requested for it
    // Where background imports run: 1 inside Scene::updateStreaming, 2 in Scene::finishTextureImport
    // (the frame boundary), 0 elsewhere; import_phase: per texture, the phase of its last one.
    int phase=0;std::vector<int> import_phase;
    std::vector<int> imported,evicted,begun,failed;std::vector<uint8_t> ready;std::vector<Sync> syncs;
    void start(uint32_t n){import_phase.assign(n,-1);imported.assign(n,-1);evicted.assign(n,-1);begun.assign(n,-1);failed.assign(n,-1);ready.assign(n,0);for(uint32_t i=0;i<n;++i)ready[i]=textures().ready(i);}
    void observe(){for(uint32_t i=0;i<ready.size();++i){const uint8_t now=textures().ready(i);if(ready[i]&&!now)evicted[i]=update;ready[i]=now;}}
    bool acquireTexture(uint32_t t) override{
        if(update>=0 && !textures().ready(t))syncs.push_back({t,update,imported[t],evicted[t],begun[t],failed[t],ready_cell,-1,-1});
        const bool ok=Renderer::acquireTexture(t);if(update>=0)observe();return ok;
    }
    void releaseTexture(uint32_t t) override{Renderer::releaseTexture(t);if(update>=0)observe();}
    void geometryEvent(ResourceOp op,uint32_t cell,int lod,void* p,uint32_t size) override{
        Renderer::geometryEvent(op,cell,lod,p,size);ready_cell=op==ResourceOp::Ready?int(cell):-1;
        null_events+=!p && (op==ResourceOp::Cancelled || op==ResourceOp::Retire);
    }
    bool beginTextureRead(uint32_t t,TextureRead* read) override{
        const bool ok=Renderer::beginTextureRead(t,read);if(ok && update>=0)begun[t]=update;return ok;
    }
    void finishTextureRead(uint32_t t,bool ok,uint32_t bytes,bool fallback) override{
        const bool was=textures().get(t)!=textures().dummy();
        Renderer::finishTextureRead(t,ok,bytes,fallback);
        if(!was && textures().get(t)!=textures().dummy() && t<import_phase.size())import_phase[t]=phase;
        if(update<0)return;
        if(ok && textures().ready(t))imported[t]=update;if(!ok)failed[t]=update;observe();
    }
};
struct World {
    TracingRenderer renderer;Scene scene;std::string dir;
    ~World(){scene.close();renderer.shutdown();}
    bool open(const std::string& map_dir,BlobReader* reader=nullptr){
        dir=map_dir;
        return renderer.init() && scene.open((map_dir+"/scene.dsm").c_str(),&renderer,reader)==LoadError::None &&
               renderer.bindScene(&scene.data(),(map_dir+"/textures").c_str(),RenderSettings());
    }
    // Textures with a file on disk, in index order.
    std::vector<uint32_t> files(uint32_t n){
        std::vector<uint32_t> out;
        for(uint32_t i=0;i<scene.data().texture_count && out.size()<n;++i){
            FILE* f=std::fopen((dir+"/textures/"+scene.data().textures[i].file+".t3x").c_str(),"rb");
            if(f){std::fclose(f);out.push_back(i);}
        }
        return out;
    }
};
void gpuModel(){texture_mock::accept_import=texture_mock::t3x_files=true;texture_mock::fail_memory=false;spy::vram_space=64u<<20;}

// A. A refused texture is imported by the next frame's retry: in VRAM, with the copy complete
// before tex3ds frees its staging buffer.
void retry(const std::string& map){
    World w;CHECK(w.open(map));
    gpuModel();
    TextureCache& c=w.renderer.textures();c.preferVram(true);
    const auto t=w.files(1);CHECK(!t.empty());if(t.empty())return;
    obs::complete=true;obs::largest=0;  // no linear block for it: refused before any SDK call
    CHECK(!c.acquire(t[0]) && c.importPending(t[0]));
    obs::largest=~0u;  // the GPU released storage
    const unsigned imports=texture_mock::stdio_imports,in_frame=spy::copies_in_frame,after_free=spy::copies_after_free;
    w.renderer.beginFrame();w.renderer.endFrame();
    const bool loaded=!c.importPending(t[0]) && c.get(t[0])!=c.dummy();
    CHECK(loaded && texture_mock::stdio_imports==imports+1);
    CHECK(spy::copies_in_frame==in_frame);      // the VRAM copy ran between frames
    CHECK(spy::copies_after_free==after_free);  // and from a live staging buffer
    std::printf("{\"case\":\"retry\",\"loaded\":%d,\"imports\":%u,\"copies_in_frame\":%u,\"copies_after_free\":%u}\n",loaded,
                texture_mock::stdio_imports-imports,spy::copies_in_frame-in_frame,spy::copies_after_free-after_free);
    c.release(t[0]);obs::complete=false;
}

// B. acquire() while the frame is open: no import and no copy inside the frame; the texture is
// ready after the next frame start.
void inFrame(const std::string& map){
    World w;CHECK(w.open(map));
    gpuModel();
    TextureCache& c=w.renderer.textures();c.preferVram(true);
    const auto t=w.files(2);CHECK(t.size()==2);if(t.size()<2)return;
    const unsigned imports=texture_mock::stdio_imports,in_frame=spy::copies_in_frame,after_free=spy::copies_after_free;
    w.renderer.beginFrame();
    const bool ready_in_frame=c.acquire(t[1]);
    w.renderer.endFrame();
    const unsigned imports_in_frame=texture_mock::stdio_imports-imports;
    w.renderer.beginFrame();w.renderer.endFrame();
    const bool loaded=!c.importPending(t[1]) && c.get(t[1])!=c.dummy();
    CHECK(!ready_in_frame && imports_in_frame==0);
    CHECK(loaded && spy::copies_in_frame==in_frame && spy::copies_after_free==after_free);
    std::printf("{\"case\":\"in_frame\",\"ready_in_frame\":%d,\"imports_in_frame\":%u,\"loaded_next_frame\":%d,"
                "\"copies_in_frame\":%u,\"copies_after_free\":%u}\n",ready_in_frame,imports_in_frame,loaded,
                spy::copies_in_frame-in_frame,spy::copies_after_free-after_free);
    c.release(t[1]);
}

// B2. stereo: the same request while the right eye's frame is open. Renderer::beginRightEye ends the
// left eye's frame and opens a second one with C3D_FrameBegin, outside beginFrame.
void stereo(const std::string& map){
    World w;CHECK(w.open(map));
    gpuModel();
    TextureCache& c=w.renderer.textures();c.preferVram(true);
    w.renderer.setStereoSlider(1.0f);CHECK(w.renderer.eyeCount()==2);
    const auto t=w.files(2);CHECK(t.size()==2);if(t.size()<2)return;
    const unsigned imports=texture_mock::stdio_imports,in_frame=spy::copies_in_frame,after_free=spy::copies_after_free;
    w.renderer.beginFrame();w.renderer.beginRightEye();
    const bool ready_in_frame=c.acquire(t[1]);
    w.renderer.endFrame();
    const unsigned imports_in_frame=texture_mock::stdio_imports-imports;
    w.renderer.beginFrame();w.renderer.beginRightEye();w.renderer.endFrame();
    const bool loaded=!c.importPending(t[1]) && c.get(t[1])!=c.dummy();
    CHECK(!ready_in_frame && imports_in_frame==0);
    CHECK(loaded && spy::copies_in_frame==in_frame && spy::copies_after_free==after_free);
    std::printf("{\"case\":\"stereo_right_eye\",\"ready_in_frame\":%d,\"imports_in_frame\":%u,\"loaded_next_frame\":%d,"
                "\"copies_in_frame\":%u,\"copies_after_free\":%u}\n",ready_in_frame,imports_in_frame,loaded,
                spy::copies_in_frame-in_frame,spy::copies_after_free-after_free);
    c.release(t[1]);w.renderer.setStereoSlider(0.0f);
}

// C. Streaming as on the console: preload (direct loads by design), then a turn on the spot and a
// walk, one update and one frame each. Synchronous reads inside updateStreaming come from
// commitBlob's acquire (TextureCache::load is the only stdio importer).
struct CommitResult {unsigned updates=0,commit_sync=0,retry_sync=0,background=0,background_failed=0,preload_direct=0,empty_blob_sync=0,
                    holes=0,loads=0;};
CommitResult commit(const std::string& map,bool fail_memory,bool fail_files){
    CommitResult r;
    Reader reader(map+"/scene.dsm");World w;CHECK(w.open(map,&reader));
    gpuModel();texture_mock::fail_memory=fail_memory;reader.fail_files=fail_files;
    TextureCache& c=w.renderer.textures();c.preferVram(true);
    const auto& d=w.scene.data();
    const Vec3 start=d.entity_count?Vec3(d.entities[0].pos[0],d.entities[0].pos[1]+1.6f,d.entities[0].pos[2]):Vec3();
    StreamConfig cfg;cfg.load_radius=80;cfg.lod0_radius=d.info->lod1_distance+16;cfg.geometry_budget=16u<<20;
    cfg.bytes_per_frame=128u<<10;cfg.max_async_starts=4;cfg.background_textures=true;
    VisParams vp;cfg.visibility=&vp;StreamStats st;
    auto aim=[&](const Vec3& eye,float yaw){
        vp=VisParams();vp.eye=eye;vp.draw_distance=80;vp.lod1_distance=d.info->lod1_distance;vp.use_draw_groups=false;
        vp.frustum.build(eye,yaw,-0.12f,55.0f*float(M_PI)/180.0f,400.0f/240.0f,0.3f,80.0f);
    };
    aim(start,0);
    unsigned before=c.loadStats().direct;w.scene.preload(start,cfg,&st);r.preload_direct=c.loadStats().direct-before;
    w.renderer.start(d.texture_count);
    const unsigned background0=c.loadStats().background;
    // Cell LODs with no blob: beginLoad commits them at once, with no geometry or texture read.
    std::vector<std::pair<uint32_t,int>> empty;
    for(uint32_t i=0;i<d.cell_count;++i)for(int l=0;l<2;++l)if(!d.cells[i].blob_size[l]&&d.cells[i].texref_count)empty.push_back({i,l});
    for(unsigned u=0;u<600;++u){
        const float yaw=u<240?2.0f*float(M_PI)*float(u)/240.0f:0.0f;
        const Vec3 eye=u<240?start:start+Vec3(0,0,0.15f*float(u-240));
        aim(eye,yaw);
        w.renderer.update=int(u);
        unsigned imports=texture_mock::stdio_imports;
        std::vector<uint8_t> was(empty.size());for(size_t k=0;k<empty.size();++k)was[k]=w.scene.blobLoaded(empty[k].first,empty[k].second);
        const size_t syncs0=w.renderer.syncs.size();
        w.scene.updateStreaming(eye,cfg,&st);
        r.commit_sync+=texture_mock::stdio_imports-imports;
        r.holes+=st.visible_cells-st.resident_visible_cells;r.loads+=st.loads_this_frame;
        for(size_t e=syncs0;e<w.renderer.syncs.size();++e)
            for(size_t k=0;k<empty.size();++k){
                if(was[k]||!w.scene.blobLoaded(empty[k].first,empty[k].second))continue;
                const auto& cell=d.cells[empty[k].first];bool refs=false;
                for(uint32_t j=0;j<cell.texref_count;++j)refs|=d.texrefs[cell.first_texref+j]==w.renderer.syncs[e].texture;
                if(refs){w.renderer.syncs[e].empty_cell=int(empty[k].first);w.renderer.syncs[e].empty_lod=empty[k].second;++r.empty_blob_sync;break;}
            }
        reader.complete();
        imports=texture_mock::stdio_imports;
        w.renderer.beginFrame();w.renderer.endFrame();
        r.retry_sync+=texture_mock::stdio_imports-imports;
        ++r.updates;
    }
    r.background=c.loadStats().background-background0;
    if(!fail_memory && !fail_files)
        for(const auto& e:w.renderer.syncs)
            std::printf("{\"case\":\"commit_sync\",\"map\":\"%s\",\"texture\":%u,\"update\":%d,\"background_import_update\":%d,\"eviction_update\":%d,"
                        "\"read_begun_update\":%d,\"read_failed_update\":%d,\"ready_event_cell\":%d,"
                        "\"empty_blob_commit\":{\"cell\":%d,\"lod\":%d}}\n",
                        map.substr(map.find_last_of('/')+1).c_str(),e.texture,e.update,e.imported,e.evicted,e.begun,e.failed,
                        e.ready_cell,e.empty_cell,e.empty_lod);
    w.renderer.update=-1;
    std::printf("{\"case\":\"commit\",\"map\":\"%s\",\"fail_memory\":%d,\"fail_files\":%d,\"updates\":%u,\"preload_direct\":%u,"
                "\"background_imports\":%u,\"commit_sync_reads\":%u,\"empty_blob_sync_reads\":%u,\"retry_sync_reads\":%u,\"copies_after_free\":%u,"
                "\"hole_cell_updates\":%u,\"loads\":%u}\n",
                map.substr(map.find_last_of('/')+1).c_str(),fail_memory,fail_files,r.updates,r.preload_direct,r.background,
                r.commit_sync,r.empty_blob_sync,r.retry_sync,spy::copies_after_free,r.holes,r.loads);
    texture_mock::fail_memory=false;
    return r;
}
// D. A cell LOD without a blob reads its textures in the background before it commits, as a blob's
// cell does: no synchronous read inside updateStreaming. Cancelled during such a read, it leaves no
// geometry event (nothing was requested) and nothing resident. The cells covering the point load
// their coarse LOD too; a texture only this cell references among them marks its own read.
void emptyBlob(const std::string& map){
    Reader reader(map+"/scene.dsm");World w;CHECK(w.open(map,&reader));
    gpuModel();TextureCache& c=w.renderer.textures();c.preferVram(true);
    const auto& d=w.scene.data();
    StreamConfig cfg;cfg.load_radius=0;cfg.lod0_radius=-1;cfg.unload_margin=0;cfg.geometry_budget=16u<<20;
    cfg.bytes_per_frame=128u<<10;cfg.background_textures=true;StreamStats st;
    const Vec3 far(1e5f,0,1e5f);
    w.scene.preload(far,cfg,&st);  // the always-loaded cells, with direct texture loads by design
    auto inside=[](const dsf::Cell& e,float x,float z){return x>=e.aabb_min[0]&&x<=e.aabb_max[0]&&z>=e.aabb_min[2]&&z<=e.aabb_max[2];};
    auto refs=[&](const dsf::Cell& e,uint32_t t){for(uint32_t k=0;k<e.texref_count;++k)if(d.texrefs[e.first_texref+k]==t)return true;return false;};
    int cell=-1;uint32_t mark=0;Vec3 at;
    for(uint32_t i=0;i<d.cell_count && cell<0;++i){
        const auto& e=d.cells[i];
        if(e.blob_size[1]||!e.texref_count||(e.flags&(dsf::kCellAlwaysLoaded|dsf::kCellRequiredCoverage)))continue;
        for(int s=0;s<25 && cell<0;++s){
            const float x=e.aabb_min[0]+(e.aabb_max[0]-e.aabb_min[0])*(0.1f+0.2f*float(s%5));
            const float z=e.aabb_min[2]+(e.aabb_max[2]-e.aabb_min[2])*(0.1f+0.2f*float(s/5));
            for(uint32_t k=0;k<e.texref_count && cell<0;++k){
                const uint32_t t=d.texrefs[e.first_texref+k];
                if(c.ready(t))continue;
                bool unique=true;
                for(uint32_t j=0;j<d.cell_count && unique;++j)
                    if(j!=i && !(d.cells[j].flags&dsf::kCellAlwaysLoaded) && inside(d.cells[j],x,z) && refs(d.cells[j],t))unique=false;
                if(unique){cell=int(i);mark=t;at=Vec3(x,(e.aabb_min[1]+e.aabb_max[1])*0.5f,z);}
            }
        }
    }
    CHECK(cell>=0);if(cell<0)return;
    const auto& e=d.cells[cell];
    w.renderer.start(d.texture_count);
    const unsigned imports=texture_mock::stdio_imports;
    int u=0;bool pending=false;
    for(;u<200 && !pending && !w.scene.blobLoaded(cell,1);++u){
        w.renderer.update=u;w.scene.updateStreaming(at,cfg,&st);
        pending=w.renderer.begun[mark]==u;  // its read is in flight: not completed
        if(!pending)reader.complete();
    }
    pending=pending && !w.scene.blobLoaded(cell,1);
    CHECK(pending && texture_mock::stdio_imports==imports);
    // Cancelled: unwanted while its texture is read, freed once the reader returns.
    w.renderer.update=u++;w.scene.updateStreaming(far,cfg,&st);reader.complete();
    w.renderer.update=u++;w.scene.updateStreaming(far,cfg,&st);
    const bool cancelled=!w.scene.blobLoaded(cell,1) && !st.loading && !c.ready(mark);
    CHECK(cancelled && w.renderer.null_events==0 && texture_mock::stdio_imports==imports);
    // Committed: every missing texture read in the background first.
    const int back=u;
    for(;u<back+400 && !w.scene.blobLoaded(cell,1);++u){w.renderer.update=u;w.scene.updateStreaming(at,cfg,&st);reader.complete();}
    bool ready=true;for(uint32_t k=0;k<e.texref_count;++k)ready&=c.ready(d.texrefs[e.first_texref+k]);
    CHECK(w.scene.blobLoaded(cell,1) && ready && texture_mock::stdio_imports==imports && w.renderer.syncs.empty());
    std::printf("{\"case\":\"empty_blob\",\"map\":\"%s\",\"cell\":%d,\"textures\":%u,\"marker_texture\":%u,"
                "\"pending_with_marker_read\":%d,\"cancelled\":%d,\"null_geometry_events\":%u,\"committed_after_updates\":%d,"
                "\"sync_reads\":%u,\"commit_sync_acquires\":%zu}\n",
                map.substr(map.find_last_of('/')+1).c_str(),cell,e.texref_count,mark,pending,cancelled,w.renderer.null_events,
                w.scene.blobLoaded(cell,1)?u-back:-1,texture_mock::stdio_imports-imports,w.renderer.syncs.size());
    w.renderer.update=-1;
}

// E. A texture refused while its background read runs (acquire from another commit, memory short):
// the finished read must not import it under the refusal, or retryRefused imports it a second time
// over the live texture.
void refusedDuringRead(const std::string& map){
    World w;CHECK(w.open(map));
    gpuModel();TextureCache& c=w.renderer.textures();c.preferVram(true);
    const auto t=w.files(3);CHECK(t.size()==3);if(t.size()<3)return;
    TextureRead read;CHECK(c.beginBackgroundRead(t[2],&read));
    FILE* f=std::fopen(read.path,"rb");uint32_t bytes=0;
    if(f){bytes=uint32_t(std::fread(read.buffer,1,read.capacity,f));std::fclose(f);}
    obs::complete=true;obs::largest=0;
    CHECK(!c.acquire(t[2]) && c.importPending(t[2]));
    obs::largest=~0u;
    const unsigned imports=texture_mock::stdio_imports+texture_mock::memory_imports;
    const uint32_t resident=c.residentCount(),bytes0=c.residentBytes();
    c.finishBackgroundRead(t[2],bytes>0,bytes);
    w.renderer.beginFrame();w.renderer.endFrame();
    const unsigned n=texture_mock::stdio_imports+texture_mock::memory_imports-imports;
    const bool loaded=!c.importPending(t[2]) && c.get(t[2])!=c.dummy();
    CHECK(loaded && n==1 && c.residentCount()==resident+1 && c.residentBytes()==bytes0+w.scene.data().textures[t[2]].gpu_bytes);
    std::printf("{\"case\":\"refused_during_read\",\"loaded\":%d,\"imports\":%u,\"resident_added\":%u}\n",loaded,n,
                c.residentCount()-resident);
    c.release(t[2]);obs::complete=false;
}
// Stage 1 (StreamConfig::defer_texture_imports) together with the empty-blob background reads, the
// between-frames import rule and the refused-read rule. A frame as GameRuntime runs it: the update,
// then the deferred import before beginFrame, the reader working while the frame is built.
struct Combined {
    Reader reader;World w;StreamConfig cfg;StreamStats st;int cell=-1;uint32_t mark=0;Vec3 at,far{1e5f,0,1e5f};int u=0;
    explicit Combined(const std::string& map):reader(map+"/scene.dsm"){
        CHECK(w.open(map,&reader));gpuModel();w.renderer.textures().preferVram(true);
        cfg.load_radius=0;cfg.lod0_radius=-1;cfg.unload_margin=0;cfg.geometry_budget=16u<<20;cfg.bytes_per_frame=128u<<10;
        cfg.background_textures=true;cfg.defer_texture_imports=true;  // runtime_preload.cpp
        w.scene.preload(far,cfg,&st);  // the always-loaded cells, with direct texture loads by design
        find();w.renderer.start(w.scene.data().texture_count);
    }
    // As emptyBlob(): a cell whose LOD 1 has no blob, at a point where one of its missing textures
    // (mark) belongs to no other cell wanted there, so that texture's read is this LOD's.
    void find(){
        const auto& d=w.scene.data();TextureCache& c=w.renderer.textures();
        auto inside=[](const dsf::Cell& e,float x,float z){return x>=e.aabb_min[0]&&x<=e.aabb_max[0]&&z>=e.aabb_min[2]&&z<=e.aabb_max[2];};
        auto refs=[&](const dsf::Cell& e,uint32_t t){for(uint32_t k=0;k<e.texref_count;++k)if(d.texrefs[e.first_texref+k]==t)return true;return false;};
        for(uint32_t i=0;i<d.cell_count && cell<0;++i){
            const auto& e=d.cells[i];
            if(e.blob_size[1]||!e.texref_count||(e.flags&(dsf::kCellAlwaysLoaded|dsf::kCellRequiredCoverage)))continue;
            for(int s=0;s<25 && cell<0;++s){
                const float x=e.aabb_min[0]+(e.aabb_max[0]-e.aabb_min[0])*(0.1f+0.2f*float(s%5));
                const float z=e.aabb_min[2]+(e.aabb_max[2]-e.aabb_min[2])*(0.1f+0.2f*float(s/5));
                for(uint32_t k=0;k<e.texref_count && cell<0;++k){
                    const uint32_t t=d.texrefs[e.first_texref+k];
                    if(c.ready(t))continue;
                    bool unique=true;
                    for(uint32_t j=0;j<d.cell_count && unique;++j)
                        if(j!=i && !(d.cells[j].flags&dsf::kCellAlwaysLoaded) && inside(d.cells[j],x,z) && refs(d.cells[j],t))unique=false;
                    if(unique){cell=int(i);mark=t;at=Vec3(x,(e.aabb_min[1]+e.aabb_max[1])*0.5f,z);}
                }
            }
        }
        CHECK(cell>=0);
    }
    void update(const Vec3& eye){w.renderer.update=u++;w.renderer.phase=1;w.scene.updateStreaming(eye,cfg,&st);w.renderer.phase=0;}
    // boundary: the runtime's finishTextureImport() call; without it a later update imports.
    void frame(bool boundary=true){
        if(boundary && w.scene.textureImportReady()){w.renderer.waitGpu();w.renderer.phase=2;w.scene.finishTextureImport(&st);w.renderer.phase=0;}
        w.renderer.beginFrame();reader.complete();w.renderer.endFrame();
    }
    // Runs update+frame at the cell until its LOD 1 is resident (or limit updates): the update count.
    int commitAt(int limit,bool boundary=true){
        const int u0=u;
        while(u-u0<limit && !w.scene.blobLoaded(uint32_t(cell),1)){update(at);frame(boundary);}
        return w.scene.blobLoaded(uint32_t(cell),1)?u-u0:-1;
    }
    // Updates at the cell until the mark texture's read is in flight (started this update): its
    // reader job is not completed yet.
    bool markInFlight(int limit){
        for(int k=0;k<limit && !w.scene.blobLoaded(uint32_t(cell),1);++k){
            update(at);
            if(w.renderer.begun[mark]==u-1)return true;
            frame();
        }
        return false;
    }
    unsigned importsOf(uint32_t t){
        TextureCache& c=w.renderer.textures();if(c.get(t)==c.dummy())return 0;
        unsigned n=0;for(const C3D_Tex* p:texture_mock::imported)n+=p==c.get(t);return n;
    }
    // Every loaded slot counted once in the cache's resident totals: a second import of a loaded
    // slot (adopt twice) breaks it.
    bool residentConsistent(){
        TextureCache& c=w.renderer.textures();const auto& d=w.scene.data();uint32_t n=0;uint64_t b=0;
        for(uint32_t i=0;i<d.texture_count;++i)if(c.get(i)!=c.dummy()){++n;b+=d.textures[i].gpu_bytes;}
        return n==c.residentCount() && b==c.residentBytes();
    }
    bool frameSafe(unsigned in_frame0,unsigned after_free0){
        return spy::copies_in_frame==in_frame0 && spy::copies_after_free==after_free0 &&
               w.renderer.textures().importStats().refusals_in_frame==0;
    }
};

// F. Empty blob -> background read -> deferred import -> commit, with the runtime's boundary call
// (the import runs in finishTextureImport, between frames) and without it (a later update imports:
// the pending read does not wait for a call that never comes).
void combinedCommit(const std::string& map,bool boundary){
    Combined k(map);if(k.cell<0)return;
    const unsigned stdio0=texture_mock::stdio_imports,in_frame0=spy::copies_in_frame,after_free0=spy::copies_after_free;
    bool deferred=false;int updates=0;
    for(;updates<400 && !k.w.scene.blobLoaded(uint32_t(k.cell),1);++updates){
        k.update(k.at);
        deferred|=k.w.scene.textureImportReady() && k.w.renderer.begun[k.mark]>=0 && k.w.renderer.import_phase[k.mark]<0;
        k.frame(boundary);
    }
    const bool committed=k.w.scene.blobLoaded(uint32_t(k.cell),1);
    // The other cells wanted at the point finish too: no pending read waits forever.
    int settle=0;
    for(;settle<400 && (settle<3 || k.st.loading);++settle){k.update(k.at);k.frame(boundary);}
    const int phase=k.w.renderer.import_phase[k.mark];
    CHECK(committed && updates<400 && !k.st.loading);  // no starved pending read
    CHECK(deferred && phase==(boundary?2:1));         // the mark's import waited for the boundary (or the next update)
    CHECK(texture_mock::stdio_imports==stdio0 && k.w.renderer.syncs.empty());  // nothing read synchronously
    CHECK(k.importsOf(k.mark)==1 && k.w.renderer.evicted[k.mark]<0 && k.residentConsistent());
    CHECK(k.frameSafe(in_frame0,after_free0));
    std::printf("{\"case\":\"combined_commit\",\"boundary_call\":%d,\"cell\":%d,\"mark\":%u,\"deferred\":%d,\"mark_import_phase\":\"%s\","
                "\"committed_after_updates\":%d,\"idle_after_more_updates\":%d,\"mark_imports\":%u,\"sync_reads\":%u,\"copies_in_frame\":%u,\"copies_after_free\":%u,"
                "\"refusals_in_frame\":%u,\"resident_consistent\":%d}\n",boundary,k.cell,k.mark,deferred,
                phase==2?"finishTextureImport":phase==1?"updateStreaming":"none",committed?updates:-1,
                k.st.loading?-1:settle,k.importsOf(k.mark),
                texture_mock::stdio_imports-stdio0,spy::copies_in_frame-in_frame0,spy::copies_after_free-after_free0,
                k.w.renderer.textures().importStats().refusals_in_frame,k.residentConsistent());
}

// G. Cancelled or unloaded while its mark's import waits for the boundary: the read buffer is
// returned without an import or a geometry event, nothing stays in flight, and coming back
// commits with one import of the mark.
void combinedCancel(const std::string& map,bool unload){
    Combined k(map);if(k.cell<0)return;
    TextureCache& c=k.w.renderer.textures();
    const unsigned stdio0=texture_mock::stdio_imports,in_frame0=spy::copies_in_frame,after_free0=spy::copies_after_free;
    CHECK(k.markInFlight(400));
    k.reader.complete();          // the file is read
    k.update(k.at);               // its import waits for the boundary
    const bool waiting=k.w.scene.textureImportReady() && k.w.renderer.import_phase[k.mark]<0;
    CHECK(waiting);
    if(unload)k.w.scene.unloadAll();  // reloads the always-loaded cells afterwards
    const bool gone=!k.w.scene.textureImportReady() || !unload;
    // Unwanted: cancelled before any import. Then until nothing is in flight (bounded).
    int idle=0;
    for(;idle<400 && (idle<2 || k.st.loading);++idle){k.update(k.far);k.frame();}
    const bool clean=gone && !k.w.scene.textureImportReady() && !k.st.loading && !k.w.scene.blobLoaded(uint32_t(k.cell),1) &&
                     c.get(k.mark)==c.dummy() && !c.importPending(k.mark) && k.w.renderer.null_events==0;
    TextureRead probe;const bool buffer_free=c.beginBackgroundRead(k.mark,&probe);  // the single read buffer was returned
    if(buffer_free)c.finishBackgroundRead(k.mark,false,0);
    CHECK(clean && buffer_free);
    const int back=k.commitAt(400);
    CHECK(back>0 && k.importsOf(k.mark)==1 && k.residentConsistent() && texture_mock::stdio_imports==stdio0);
    CHECK(k.frameSafe(in_frame0,after_free0));
    std::printf("{\"case\":\"combined_cancel\",\"via\":\"%s\",\"import_waiting\":%d,\"clean\":%d,\"idle_after_updates\":%d,\"read_buffer_returned\":%d,"
                "\"null_geometry_events\":%u,\"recommit_updates\":%d,\"mark_imports\":%u,\"sync_reads\":%u,\"resident_consistent\":%d}\n",
                unload?"unloadAll":"unwanted",waiting,clean,idle,buffer_free,k.w.renderer.null_events,back,k.importsOf(k.mark),
                texture_mock::stdio_imports-stdio0,k.residentConsistent());
}

// H. Refused while its read is in flight (another commit's acquire, linear memory short): the
// deferred import drops the file, the LOD still commits (with the fallback), and retryRefused
// imports the texture once, between frames, when memory returns.
void combinedRefused(const std::string& map){
    Combined k(map);if(k.cell<0)return;
    TextureCache& c=k.w.renderer.textures();
    const unsigned in_frame0=spy::copies_in_frame,after_free0=spy::copies_after_free;
    CHECK(k.markInFlight(400));
    obs::complete=true;obs::largest=0;
    CHECK(!c.acquire(k.mark) && c.importPending(k.mark));
    k.reader.complete();
    bool dropped=false;
    for(int n=0;n<8 && !k.w.scene.blobLoaded(uint32_t(k.cell),1);++n){  // memory stays short
        k.update(k.at);
        const bool waiting=k.w.scene.textureImportReady();
        k.frame();
        dropped|=waiting && c.get(k.mark)==c.dummy() && c.importPending(k.mark);
    }
    const bool committed=k.w.scene.blobLoaded(uint32_t(k.cell),1);
    const bool none_while_short=c.get(k.mark)==c.dummy() && k.w.renderer.import_phase[k.mark]<0;  // neither imported nor retried
    CHECK(committed && dropped && none_while_short);
    obs::largest=~0u;              // the GPU released storage
    for(int n=0;n<6;++n){k.update(k.at);k.frame();}
    const bool loaded=c.get(k.mark)!=c.dummy() && !c.importPending(k.mark);
    CHECK(loaded && k.importsOf(k.mark)==1 && k.residentConsistent() && k.frameSafe(in_frame0,after_free0));
    std::printf("{\"case\":\"combined_refused\",\"committed_with_fallback\":%d,\"read_dropped\":%d,\"mark_imported_while_short\":%d,"
                "\"loaded_after_retry\":%d,\"mark_imports\":%u,\"resident_consistent\":%d,\"copies_in_frame\":%u,\"copies_after_free\":%u}\n",
                committed,dropped,!none_while_short,loaded,k.importsOf(k.mark),k.residentConsistent(),
                spy::copies_in_frame-in_frame0,spy::copies_after_free-after_free0);
    c.release(k.mark);obs::complete=false;
}
}  // namespace

int main(int argc,char** argv){
    if(argc<2){std::fprintf(stderr,"usage: texture_import_frame_tests <map dir> [<map dir> ...]\n");return 2;}
    std::setvbuf(stdout,nullptr,_IOLBF,0);
    if(argc==3 && !std::strcmp(argv[1],"--combined")){  // only the stage 1 x texture-import-lifetime intersection
        retry(argv[2]);inFrame(argv[2]);refusedDuringRead(argv[2]);
        combinedCommit(argv[2],true);combinedCommit(argv[2],false);
        combinedCancel(argv[2],false);combinedCancel(argv[2],true);
        combinedRefused(argv[2]);
        CHECK(spy::linear.empty() && spy::copies.empty());
        std::printf("%u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if(argc==3 && !std::strcmp(argv[1],"--stereo")){  // only the stereo x texture-import-lifetime intersection
        inFrame(argv[2]);stereo(argv[2]);
        CHECK(spy::linear.empty() && spy::copies.empty());
        std::printf("%u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    retry(argv[1]);
    inFrame(argv[1]);
    refusedDuringRead(argv[1]);
    emptyBlob(argv[1]);
    for(int i=1;i<argc;++i){
        const CommitResult ok=commit(argv[i],false,false),memory=commit(argv[i],true,false),files=commit(argv[i],false,true);
        CHECK(ok.updates==600);
        CHECK(ok.commit_sync==0);  // without a failure every texture of a commit was read in the background
        // Injected failures of a background read leave the texture to commitBlob's synchronous load.
        if(memory.background_failed==0 && ok.background)CHECK(memory.commit_sync>0);
        if(ok.background)CHECK(files.commit_sync>0);
    }
    CHECK(spy::linear.empty() && spy::copies.empty());  // every staging and geometry block released
    std::printf("%u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
