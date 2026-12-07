#include "engine/renderer/texture_cache.h"
#include "engine/platform/linear_memory_observer.h"
#include "engine/assets/scene_file.h"
#include <tex3ds.h>
#include <filesystem>
#include <string>
#include <cstdio>
#include <cstring>
#include <unistd.h>
static unsigned checks=0,failures=0;
// Observer of the console build (DS_LINEAR_OBSERVER): complete snapshots report linear_limit as the
// largest block; allocation failures are those the mocks record.
namespace texture_mock {inline bool observer_complete=false;inline uint32_t malloc_failures=0;}
namespace ds {
LinearMemorySnapshot observeLinearMemory(uint32_t){LinearMemorySnapshot s;s.complete=texture_mock::observer_complete;s.largest=s.complete?texture_mock::linear_limit:0;return s;}
MallocFailureSnapshot observeMallocFailure(){MallocFailureSnapshot s;s.sequence=texture_mock::malloc_failures;return s;}
LinearAllocationStats observeLinearAllocationStats(){LinearAllocationStats s;s.failures=texture_mock::linear_failures;return s;}
}
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s (live=%zu)\n",__LINE__,#x,texture_mock::live.size());}}while(0)
// A converted map's texture through its real file and header (texture_mock::real_t3x): the refusal
// cycle small block -> pending -> storage released -> import -> ready -> unload, the diagnostics of
// each step, an import that fails inside the SDK (backoff), unload while pending, and a reload.
static void convertedTextureCycle(const char* map_dir){
 ds::SceneData scene;
 CHECK(ds::loadScene((std::string(map_dir)+"/scene.dsm").c_str(),&scene)==ds::LoadError::None);
 if(!scene.texture_count)return;
 const std::string dir=std::string(map_dir)+"/textures";
 uint32_t pick=0;  // the largest texture with a stored (uncompressed) file: the mock checks every texel byte
 for(uint32_t i=0;i<scene.texture_count;++i){
    const auto& t=scene.textures[i];FILE* f=std::fopen((dir+"/"+t.file+".t3x").c_str(),"rb");if(!f)continue;
    uint8_t h[5];bool stored=std::fread(h,5,1,f)==1 && !std::fseek(f,long((h[0]|h[1]<<8)*12),SEEK_CUR) && std::fgetc(f)==0;
    std::fclose(f);if(stored && t.gpu_bytes>scene.textures[pick].gpu_bytes)pick=i;
 }
 const auto& e=scene.textures[pick];
 std::printf("converted texture: id=%u file=%s %ux%u format=%u mips=%u gpu_bytes=%u\n",pick,e.file,e.width,e.height,
             e.gpu_format,e.mip_levels,e.gpu_bytes);
 texture_mock::real_t3x=true;texture_mock::vram_space=0;
 for(unsigned mode=0;mode<2;++mode){  // 0: complete observation (the console build), 1: none (an SDK attempt fails)
    ds::TextureCache c;CHECK(c.init(&scene,dir.c_str(),8u<<20));c.preferVram(false);
    texture_mock::observer_complete=mode==0;texture_mock::linear_limit=e.gpu_bytes-1;  // one byte short
    const unsigned calls=texture_mock::calls;
    CHECK(!c.acquire(pick));CHECK(c.importPending(pick) && c.failedCount()==0 && c.get(pick)==c.dummy());
    auto st=c.importStats();
    CHECK(st.pending==1 && st.refusals_observed==unsigned(mode==0) && st.refusals_attempted==unsigned(mode==1));
    CHECK(c.refusalEventCount()==1);
    const auto ev=c.refusalEvent(0);
    CHECK(ev.id==pick && ev.request==e.gpu_bytes && ev.pending==1 && ev.attempts==0 && ev.observed==(mode==0));
    CHECK(ev.reason==(mode==0?ds::TextureCache::kRefusedObserved:ds::TextureCache::kRefusedAllocation));
    CHECK(ev.largest==(mode==0?e.gpu_bytes-1:0u));
    for(unsigned frame=0;frame<30;++frame)c.retryRefused();  // the heap does not change
    st=c.importStats();
    // observed: no SDK call while the block is short; unobserved: retries after 8 and 16 frames
    CHECK(texture_mock::calls-calls==(mode==0?0u:3u));CHECK(st.pending==1 && st.oldest_pending==30);
    texture_mock::linear_limit=~0u;  // the GPU released storage
    unsigned frames=0;while(c.importPending(pick) && frames<300){c.retryRefused();++frames;}
    CHECK(!c.importPending(pick) && c.get(pick)!=c.dummy() && c.get(pick)->width==e.width && c.get(pick)->height==e.height);
    CHECK(c.get(pick)->size==e.gpu_bytes && c.residentBytes()==e.gpu_bytes);  // header, mip chain and accounting agree
    st=c.importStats();
    CHECK(st.recovered==1 && st.pending==0 && st.oldest_pending==0 && st.terminal==0);
    CHECK(st.max_recovery==30+frames && frames<=(mode==0?1u:32u));
    std::printf("converted texture %s: ready %u frames after the release, episode %u frames, retries %u, SDK attempts %u\n",
                mode?"(unobserved)":"(observed)",frames,st.max_recovery,st.retries,texture_mock::calls-calls);
    c.release(pick);  // unload: unreferenced, cached under the budget
    CHECK(c.residentCount()==1);c.shutdown();CHECK(texture_mock::live.empty() && c.residentBytes()==0);
 }
 {  // unload while pending ends the episode; the reloaded map imports the same texture afresh
    ds::TextureCache c;CHECK(c.init(&scene,dir.c_str()));texture_mock::observer_complete=true;texture_mock::linear_limit=e.gpu_bytes/2;
    CHECK(!c.acquire(pick) && c.importPending(pick));c.release(pick);
    auto st=c.importStats();CHECK(st.pending==0 && st.recovered==0 && st.oldest_pending==0 && c.refusedCount()==0);
    texture_mock::linear_limit=~0u;for(unsigned frame=0;frame<10;++frame)c.retryRefused();
    CHECK(c.residentCount()==0 && c.importRetries()==0);  // nothing is retried for an unreferenced texture
    c.shutdown();CHECK(texture_mock::live.empty());
    ds::TextureCache d;CHECK(d.init(&scene,dir.c_str()));st=d.importStats();
    CHECK(st.pending==0 && st.refusals_observed==0 && st.retries==0 && d.refusalEventCount()==0);
    CHECK(d.acquire(pick) && d.get(pick)->size==e.gpu_bytes);d.release(pick);d.shutdown();CHECK(texture_mock::live.empty());
 }
 {  // several pending textures recover one per frame: the delay is the texture's, coverage keeps the fallback
    ds::TextureCache c;CHECK(c.init(&scene,dir.c_str(),64u<<20));texture_mock::observer_complete=true;texture_mock::linear_limit=0;
    uint32_t taken[8],n=0;
    for(uint32_t i=0;i<scene.texture_count && n<8;++i){
        FILE* f=std::fopen((dir+"/"+scene.textures[i].file+".t3x").c_str(),"rb");if(!f)continue;std::fclose(f);
        CHECK(!c.acquire(i));taken[n++]=i;
    }
    CHECK(c.importStats().pending==n);texture_mock::linear_limit=~0u;
    unsigned frames=0;while(c.refusedCount() && frames<100){c.retryRefused();++frames;}
    CHECK(frames==n && c.importStats().recovered==n && c.failedCount()==0);
    std::printf("converted textures: %u pending imports ready %u frames after the release\n",n,frames);
    for(uint32_t k=0;k<n;++k)c.release(taken[k]);
    c.shutdown();CHECK(texture_mock::live.empty());
 }
 // a refusal ring keeps the last 8 events
 {
    ds::TextureCache c;CHECK(c.init(&scene,dir.c_str()));texture_mock::observer_complete=true;texture_mock::linear_limit=0;
    for(unsigned k=0;k<12;++k){CHECK(!c.acquire(pick));c.release(pick);}
    CHECK(c.refusalEventCount()==8 && c.refusalEventsOverwritten()==4 && c.importStats().refusals_observed==12);
    c.shutdown();CHECK(c.refusalEventCount()==0);
 }
 texture_mock::real_t3x=false;texture_mock::observer_complete=false;texture_mock::linear_limit=~0u;
 ds::freeScene(&scene);
}

int main(int argc,char** argv){
 char temp[]="/tmp/ds-texture-life-XXXXXX";if(!mkdtemp(temp))return 2;
 const auto file=std::filesystem::path(temp)/"fixture.t3x";
 {FILE* f=std::fopen(file.c_str(),"wb");if(!f)return 2;const uint16_t dims[]={8,8};std::fwrite(dims,sizeof(dims),1,f);std::fclose(f);}
 for(unsigned cycle=0;cycle<24;++cycle) {
    ds::SceneData scene;dsf::TextureEntry textures[2]{};scene.textures=textures;scene.texture_count=2;
    for(auto& t:textures){std::snprintf(t.file,sizeof(t.file),"fixture");t.width=t.height=8;t.gpu_bytes=256;}
    ds::ResourceTrace trace;ds::TextureCache cache;cache.setTrace(&trace);CHECK(cache.init(&scene,temp,cycle%3==0?256:4096));
    CHECK(cache.acquire(0));CHECK(cache.acquire(1));CHECK(cache.residentCount()==2);
    CHECK(trace.totals(ds::ResourceOwner::Texture).live==768);
    cache.release(0);cache.release(1); // may queue deferred eviction; otherwise intentionally cached
    if(cycle%2==0)scene=ds::SceneData(); // exact Scene::close -> freeScene metadata reset
    cache.shutdown();CHECK(cache.residentCount()==0 && cache.residentBytes()==0);
    CHECK(trace.totals(ds::ResourceOwner::Texture).live==0);
    CHECK(trace.totals(ds::ResourceOwner::Texture).deferred==0);
    CHECK(trace.totals(ds::ResourceOwner::Texture).allocations==trace.totals(ds::ResourceOwner::Texture).frees);
    CHECK(texture_mock::live.empty());cache.shutdown();CHECK(texture_mock::live.empty());
    texture_mock::cleanup(); // allow baseline failure reporting without a secondary sanitizer leak
 }
 // Same texture bytes/descriptor, explicit GPU-only storage preference. A failed
 // partial VRAM import must rewind and use the original linear owner once.
 for(unsigned mode=0;mode<3;++mode){
    ds::SceneData s;dsf::TextureEntry t{};s.textures=&t;s.texture_count=1;
    std::snprintf(t.file,sizeof(t.file),"fixture");t.width=t.height=8;t.gpu_bytes=256;
    ds::TextureCache c;texture_mock::vram_space=mode==2?0:4096;texture_mock::fail_vram=mode==1;
    const auto attempts=texture_mock::vram_attempts;CHECK(c.init(&s,temp));c.preferVram(true);
    CHECK(c.acquire(0));CHECK(c.get(0)->width==8 && c.get(0)->height==8 && c.failedCount()==0);
    CHECK(c.vramLoads()==unsigned(mode==0));CHECK(c.vramFallbacks()==unsigned(mode==1));
    CHECK(texture_mock::vram_attempts-attempts==unsigned(mode!=2));
    c.shutdown();CHECK(texture_mock::live.empty());CHECK(c.vramLoads()==0 && c.vramFallbacks()==0);
 }
 texture_mock::vram_space=0;texture_mock::fail_vram=false;
 // A stdio decoder failure can recover via the same SDK memory importer. Its
 // temporary linear source is bounded by the cache budget and always released.
 for(unsigned mode=0;mode<6;++mode){
    ds::SceneData s;dsf::TextureEntry t{};s.textures=&t;s.texture_count=1;
    std::snprintf(t.file,sizeof(t.file),"fixture");t.width=t.height=8;t.gpu_bytes=256;
    ds::TextureCache c;texture_mock::fail_stdio=true;texture_mock::vram_space=4096;
    texture_mock::fail_source=mode==1;texture_mock::fail_memory=mode==2;texture_mock::fail_vram=mode==3;
    CHECK(c.init(&s,temp,mode==4?3:4096));c.preferVram(mode!=5);
    const bool success=mode==0 || mode==3;CHECK(c.acquire(0)==success);
    // No linear block for the source copy is memory, not a bad file: refused, not failed.
    CHECK(c.failedCount()==unsigned(!success && mode!=1));CHECK(c.importPending(0)==(mode==1));
    CHECK(texture_mock::sources.empty());
    CHECK(c.importRecoveryCount()==unsigned(mode!=5));
    if(mode!=5){CHECK(c.importRecovery(0).id==0);CHECK(c.importRecovery(0).recovered==success);}
    c.shutdown();CHECK(texture_mock::live.empty() && texture_mock::sources.empty());
    CHECK(c.importRecoveryCount()==0 && c.refusedCount()==0);
 }
 texture_mock::fail_stdio=texture_mock::fail_memory=texture_mock::fail_source=texture_mock::fail_vram=false;
 texture_mock::vram_space=0;
 // Bounded recovery diagnostics retain the last eight unique imports and report
 // overwrites explicitly; they do not allocate an unbounded event list.
 {
    ds::SceneData s;dsf::TextureEntry entries[10]{};s.textures=entries;s.texture_count=10;
    for(auto& e:entries){std::snprintf(e.file,sizeof(e.file),"fixture");e.width=e.height=8;e.gpu_bytes=256;}
    ds::TextureCache c;CHECK(c.init(&s,temp));c.preferVram(true);texture_mock::fail_stdio=true;
    for(unsigned i=0;i<10;++i)CHECK(c.acquire(i));
    CHECK(c.importRecoveryCount()==8 && c.importRecoveryOverwritten()==2);
    for(unsigned i=0;i<8;++i){CHECK(c.importRecovery(i).id==i+2);CHECK(c.importRecovery(i).recovered);}
    c.shutdown();CHECK(texture_mock::live.empty() && texture_mock::sources.empty());texture_mock::fail_stdio=false;
 }
 // Background load: the file arrives from another thread, decoding happens here, acquire reuses it.
 for(unsigned mode=0;mode<5;++mode){
    ds::SceneData s;dsf::TextureEntry t[2]{};s.textures=t;s.texture_count=2;
    for(auto& e:t){std::snprintf(e.file,sizeof(e.file),"fixture");e.width=e.height=8;e.gpu_bytes=256;e.kind=dsf::kTexDiffuse;}
    ds::TextureCache c;texture_mock::vram_space=4096;CHECK(c.init(&s,temp,mode==3?256:4096));c.preferVram(true);
    if(mode==4)c.setStyleVariant("psx");
    ds::TextureRead read,second;CHECK(c.beginBackgroundRead(0,&read));
    CHECK(read.path && read.buffer && read.capacity>=4);
    CHECK((read.fallback!=nullptr)==(mode==4));
    CHECK(!c.beginBackgroundRead(1,&second)); // one read at a time
    const uint16_t dims[]={8,8};std::memcpy(read.buffer,dims,sizeof(dims));
    if(mode==1){c.finishBackgroundRead(0,false,0,false);CHECK(c.residentCount()==0 && c.failedCount()==0);}
    else if(mode==2){texture_mock::fail_memory=true;c.finishBackgroundRead(0,true,4,false);texture_mock::fail_memory=false;
        CHECK(c.residentCount()==0 && c.failedCount()==0);}
    else {
        c.finishBackgroundRead(0,true,4,mode==4);
        CHECK(c.residentCount()==1 && c.get(0)->width==8 && c.failedCount()==0);
        CHECK(c.loadStats().background==1 && c.loadStats().direct==0 && c.vramLoads()==1);
        CHECK(c.missingStyleTextures()==unsigned(mode==4));
        CHECK(!c.beginBackgroundRead(0,&second)); // already resident
    }
    if(mode==3) { // Not referenced yet, so the budget may reclaim it; acquire then loads it again.
        CHECK(c.acquire(1));CHECK(c.residentCount()==1);c.flushDeferred();
        CHECK(c.acquire(0));CHECK(c.loadStats().direct==2);c.release(1);
    } else {
        CHECK(c.acquire(0));CHECK(c.get(0)->width==8);
        CHECK(c.loadStats().direct==unsigned(mode==1||mode==2));
    }
    c.release(0);
    if(mode==0){CHECK(c.beginBackgroundRead(1,&read));} // shutdown frees a read that never finished
    c.shutdown();CHECK(texture_mock::live.empty() && texture_mock::sources.empty());
    CHECK(c.loadStats().background==0 && c.loadStats().direct==0);
    texture_mock::cleanup();
 }
 texture_mock::vram_space=0;
 // A supported texture whose import finds no linear block for its texels is refused, not failed:
 // it binds the fallback, and the same texture imports once the block exists, without a reload
 // of the map. Only the existing reference counts; retries neither add nor drop references.
 for(unsigned mode=0;mode<2;++mode){ // 0: complete observation (no SDK call while it cannot fit), 1: none
    ds::SceneData s;dsf::TextureEntry t{};s.textures=&t;s.texture_count=1;
    std::snprintf(t.file,sizeof(t.file),"fixture");t.width=t.height=8;t.gpu_bytes=256;
    ds::TextureCache c;CHECK(c.init(&s,temp));c.preferVram(mode==0);texture_mock::vram_space=0;
    texture_mock::observer_complete=mode==0;texture_mock::linear_limit=128;
    const unsigned calls=texture_mock::calls;
    CHECK(!c.acquire(0));CHECK(c.failedCount()==0 && c.importPending(0) && c.refusedCount()==1);
    CHECK(c.get(0)==c.dummy() && c.residentCount()==0);
    CHECK(texture_mock::calls-calls==unsigned(mode==1)); // observed short: no import attempted
    CHECK(!c.acquire(0));CHECK(texture_mock::calls-calls==unsigned(mode==1)); // a second reference does not retry
    ds::TextureRead read;CHECK(!c.beginBackgroundRead(0,&read)); // the retry owns a refused texture
    for(unsigned frame=0;frame<300;++frame)c.retryRefused(); // the heap does not change
    // Without an observation each attempt doubles the interval: 8+16+32+64+128 frames, not 300 opens.
    CHECK(texture_mock::calls-calls==(mode==0?0u:6u));CHECK(c.importPending(0) && c.failedCount()==0);
    texture_mock::linear_limit=~0u; // completion released storage
    unsigned frames=0;while(c.importPending(0) && frames<300){c.retryRefused();++frames;}
    CHECK(!c.importPending(0) && c.residentCount()==1 && c.get(0)!=c.dummy() && c.get(0)->width==8);
    CHECK(frames<=(mode==0?1u:256u));CHECK(c.importRetries()>=1 && c.refusedCount()==0);
    c.release(0);c.release(0);c.release(0); // the third is ignored: two references were taken
    c.shutdown();CHECK(texture_mock::live.empty() && texture_mock::sources.empty());
    texture_mock::cleanup();
 }
 texture_mock::observer_complete=false;texture_mock::linear_limit=~0u;
 // Refused while referenced, then every reference dropped: nothing is retried for an unreferenced
 // texture, and the next acquire is a fresh import. Shutdown with a refusal pending frees nothing twice.
 {
    ds::SceneData s;dsf::TextureEntry t{};s.textures=&t;s.texture_count=1;
    std::snprintf(t.file,sizeof(t.file),"fixture");t.width=t.height=8;t.gpu_bytes=256;
    ds::TextureCache c;CHECK(c.init(&s,temp));texture_mock::observer_complete=true;texture_mock::linear_limit=128;
    CHECK(!c.acquire(0));c.release(0);CHECK(!c.importPending(0) && c.refusedCount()==0);
    texture_mock::linear_limit=~0u;for(unsigned frame=0;frame<20;++frame)c.retryRefused();
    CHECK(c.residentCount()==0 && c.importRetries()==0);
    CHECK(c.acquire(0) && c.residentCount()==1);c.release(0);
    c.shutdown();
    ds::TextureCache d;CHECK(d.init(&s,temp));texture_mock::linear_limit=128;CHECK(!d.acquire(0) && d.importPending(0));d.shutdown();
    CHECK(texture_mock::live.empty() && d.refusedCount()==0);
    texture_mock::observer_complete=false;texture_mock::linear_limit=~0u;texture_mock::cleanup();
 }
 // Missing, undecodable and wrong-size files fail once: no refusal, no retry, no new attempt.
 {
    const auto bad=std::filesystem::path(temp)/"corrupt.t3x";
    {FILE* f=std::fopen(bad.c_str(),"wb");if(!f)return 2;std::fputc(7,f);std::fclose(f);}
    for(unsigned mode=0;mode<3;++mode){
        ds::SceneData s;dsf::TextureEntry t{};s.textures=&t;s.texture_count=1;
        std::snprintf(t.file,sizeof(t.file),"%s",mode==0?"missing":mode==1?"corrupt":"fixture");
        t.width=t.height=mode==2?16:8;t.gpu_bytes=mode==2?1024:256;
        ds::TextureCache c;CHECK(c.init(&s,temp));c.preferVram(true);texture_mock::observer_complete=true;
        CHECK(!c.acquire(0));CHECK(c.failedCount()==1 && !c.importPending(0) && c.refusedCount()==0);
        const unsigned calls=texture_mock::calls,memory=texture_mock::memory_attempts;
        for(unsigned frame=0;frame<300;++frame)c.retryRefused();
        CHECK(!c.acquire(0));CHECK(texture_mock::calls==calls && texture_mock::memory_attempts==memory);
        CHECK(c.importRetries()==0 && c.get(0)==c.dummy());
        c.release(0);c.release(0);c.shutdown();CHECK(texture_mock::live.empty() && texture_mock::sources.empty());
    }
    texture_mock::observer_complete=false;
 }
 // Partially acquired cache: fallback creation fails, cleanup remains safe after metadata reset.
 ds::SceneData scene;scene.texture_count=2;ds::TextureCache cache;
 texture_mock::fail_at=texture_mock::calls+1;CHECK(!cache.init(&scene,temp));scene={};cache.shutdown();CHECK(texture_mock::live.empty());
 ds::ResourceTrace trace;
 for(unsigned i=0;i<800;++i){
    ds::ResourceEvent e;e.size=256u<<10;e.address=0x1000;e.id=i;
    e.op=ds::ResourceOp::Allocated;trace.record(e);
    e.op=ds::ResourceOp::Retire;trace.record(e);
    CHECK(trace.totals(ds::ResourceOwner::Geometry).deferred==e.size);
    e.op=ds::ResourceOp::Released;trace.record(e);
 }
 CHECK(trace.count()==ds::ResourceTrace::kCapacity);CHECK(trace.overwritten()==2400-trace.count());
 CHECK(trace.at(0).serial==trace.overwritten()+1);CHECK(trace.at(trace.count()-1).serial==2400);
 CHECK(trace.totals(ds::ResourceOwner::Geometry).live==0 && trace.totals(ds::ResourceOwner::Geometry).deferred==0);
 CHECK(trace.totals(ds::ResourceOwner::Geometry).peak==256u<<10);
 trace.clear();CHECK(trace.count()==0 && trace.totals(ds::ResourceOwner::Geometry).peak==0);
 std::filesystem::remove_all(temp);
 if(argc>1)convertedTextureCycle(argv[1]);
 std::printf("Texture cache lifecycle: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
