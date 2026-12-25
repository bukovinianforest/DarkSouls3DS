// Scene streaming and culling with Scene's exhaustive self-check compiled in
// (DS_SCENE_SELF_CHECK): every update compares the pruned block pass with full per-cell and
// per-chunk scans, and every draw list is checked for order. This file adds an independent
// draw-list reference and a moving camera on a real scene.
// usage: scene_selfcheck_tests FIXTURE.dsm [REAL.dsm [--bridge]]
#include "engine/scene/scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>
using namespace ds;
void testStreamingQuality(const char* fixture,const char* real,const char* route);
void testStreamingLookahead(const char* fixture);
void testStreamingSaturation(const char* path,bool expect_complete);
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"scene self-check test line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
namespace {
struct Backend:SceneBackend {
    std::vector<void*> retired;std::map<void*,uint32_t> live;uint32_t used=0,capacity=~0u;bool predict=false;
    uint32_t geometryCapacity()const override{return predict?capacity-used:~uint32_t(0);}
    void* allocGeometry(uint32_t n)override {
        void* p=nullptr;
        if(uint64_t(used)+n>capacity || posix_memalign(&p,16,n))return nullptr;
        live[p]=n;used+=n;return p;
    }
    void freeGeometry(void* p)override{CHECK(live.count(p)==1);retired.push_back(p);} // freed at the next fence
    void finishFrame(){for(void* p:retired){used-=live[p];live.erase(p);free(p);}retired.clear();}
    bool acquireTexture(uint32_t)override{return true;}
    void releaseTexture(uint32_t)override{}
};
// The draw list as the exhaustive loop over all cells and one full sort produce it.
unsigned long long g_context_chunks=0,g_context_differ=0;
struct Reference {std::vector<DrawItem> items;DrawList stats;};
Reference reference(const Scene& scene,const VisParams& p,uint32_t capacity) {
    Reference out;const auto& d=scene.data();auto& s=out.stats;s.nearest_detail_fallback=-1.0f;
    const float dd2=p.draw_distance*p.draw_distance,lod2=p.lod1_distance*p.lod1_distance;
    [&] {  // a full list takes what fits, and that is sorted
    for(uint32_t ci=0;ci<d.cell_count;ci++) {
        const bool has0=scene.blobLoaded(ci,0),has1=scene.blobLoaded(ci,1);
        if(!has0 && !has1)continue;
        const auto& cell=d.cells[ci];
        for(uint32_t chi=cell.first_chunk;chi<cell.first_chunk+cell.chunk_count;chi++) {
            const auto& ch=d.chunks[chi];
            if(!(p.category_mask&(1u<<ch.category)))continue;
            const bool background=ch.category==dsf::kCatBackground;
            const auto share=[](const uint32_t* a,const uint32_t* b){return ((a[0]&b[0])|(a[1]&b[1])|(a[2]&b[2])|(a[3]&b[3]))!=0;};
            const uint32_t contexts=d.chunk_contexts?d.chunk_contexts[chi]:0;
            bool shown=!p.use_draw_groups || background || ch.category==dsf::kCatMarker || share(ch.draw_groups,p.draw_groups);
            if(contexts) {  // a chunk of the neighbour map: its groups belong to that map's namespace
                const bool own=shown;shown=false;
                for(uint32_t k=0;k<d.context_count;++k)
                    shown|=(contexts>>k&1) && (!p.use_draw_groups || share(d.contexts[k].active_groups,p.draw_groups)) && share(ch.draw_groups,d.contexts[k].source_groups);
                g_context_chunks++;g_context_differ+=own!=shown;
            }
            if(!shown){s.culled_groups++;continue;}
            const float d2=background?0.0f:distanceToAabbSq(p.eye,ch.aabb_min,ch.aabb_max);
            if(d2>dd2){s.culled_distance++;continue;}
            if(!background && !p.frustum.intersectsAabb(ch.aabb_min,ch.aabb_max)){s.culled_frustum++;continue;}
            const int lod=(has0 && (d2<=lod2 || !has1))?0:(has1?1:0);
            const uint32_t first=lod?ch.lod1_first_batch:ch.first_batch,count=lod?ch.lod1_batch_count:ch.batch_count;
            if(count==0)continue;
            s.visible_chunks++;s.lod1_chunks+=uint32_t(lod);
            const float dist=std::sqrt(d2);
            if(!background && lod==1 && !has0 && d2<=lod2) {
                ++s.detail_fallback_chunks;
                if(s.nearest_detail_fallback<0 || dist<s.nearest_detail_fallback)s.nearest_detail_fallback=dist;
            }
            for(uint32_t bi=first;bi<first+count;bi++) {
                if(out.items.size()>=capacity)return;
                const auto& b=d.batches[bi];const auto& m=d.materials[b.material];uint64_t key;
                if(m.pass==dsf::kPassBackground) {
                    const float ext=std::max(ch.aabb_max[0]-ch.aabb_min[0],ch.aabb_max[2]-ch.aabb_min[2]);
                    key=(uint64_t(0xFFFFu-uint32_t(std::min(ext,65535.0f)))<<32)|(uint64_t(b.material)<<16);
                } else if(m.pass==dsf::kPassTransparent) {
                    key=(uint64_t(m.pass)<<62)|(uint64_t(0xFFFFu-uint32_t(std::min(dist*64.0f,65535.0f)))<<32)|(uint64_t(b.material)<<16);
                } else if(p.front_to_back) {
                    key=(uint64_t(m.pass)<<62)|(uint64_t(m.blend)<<60)|(uint64_t(std::min(dist*8.0f,4095.0f))<<48)|
                        (uint64_t(std::min<uint32_t>(chi,0xFFFFFFu))<<24)|(uint64_t(m.type)<<20)|b.material;
                } else if(p.chunk_major) {
                    key=(uint64_t(m.pass)<<62)|(uint64_t(m.blend)<<60)|(uint64_t(chi)<<28)|(uint64_t(m.type)<<24)|b.material;
                } else {
                    key=(uint64_t(m.pass)<<62)|(uint64_t(m.type)<<58)|(uint64_t(m.blend)<<56)|(uint64_t(b.material)<<32)|chi;
                }
                out.items.push_back({key,chi,0,bi,0});s.triangles+=b.index_count/3; // whole batches: no cluster table is loaded
            }
        }
    }
    }();
    std::sort(out.items.begin(),out.items.end(),[](const DrawItem& a,const DrawItem& b) {
        if(a.key!=b.key)return a.key<b.key;
        return a.chunk!=b.chunk?a.chunk<b.chunk:a.batch<b.batch;
    });
    return out;
}
unsigned g_taken_over=0,g_searched=0;  // draw lists by where their chunks came from
unsigned compare(const Scene& scene,const VisParams& view,DrawList* draws) {
    unsigned items=0;
    // All three opaque orders, then a list too small for the view.
    for(int mode=0;mode<4;++mode) {
        VisParams v=view;v.chunk_major=mode==0 || mode==3;v.front_to_back=mode==2;
        const uint32_t capacity=draws->capacity;if(mode==3)draws->capacity=std::min<uint32_t>(capacity,97);
        scene.buildDrawList(v,draws);
        const Reference ref=reference(scene,v,draws->capacity);draws->capacity=capacity;
        CHECK(draws->count==ref.items.size());
        for(uint32_t i=0;i<draws->count;++i) {
            const DrawItem &got=draws->items[i],&want=ref.items[i];
            if(got.key==want.key && got.chunk==want.chunk && got.batch==want.batch)continue;
            std::fprintf(stderr,"mode %d item %u of %u: key %llx chunk %u batch %u, expected key %llx chunk %u batch %u\n",mode,i,draws->count,
                         (unsigned long long)got.key,unsigned(got.chunk),unsigned(got.batch),(unsigned long long)want.key,unsigned(want.chunk),unsigned(want.batch));
            CHECK(!"the draw list differs from the reference");
        }
        const auto& a=*draws;const auto& b=ref.stats;
        CHECK(a.visible_chunks==b.visible_chunks && a.lod1_chunks==b.lod1_chunks && a.triangles==b.triangles);
        // A list taken over from the update does not see what the update left out.
        if(!a.from_update)
            CHECK(a.culled_frustum==b.culled_frustum && a.culled_groups==b.culled_groups && a.culled_distance==b.culled_distance);
        if(!a.from_update && mode!=3)CHECK(a.culled_frustum+a.culled_groups+a.culled_distance==b.culled_frustum+b.culled_groups+b.culled_distance);
        (a.from_update?g_taken_over:g_searched)+=1;
        CHECK(a.not_loaded==0 && a.detail_fallback_chunks==b.detail_fallback_chunks);
        CHECK(a.nearest_detail_fallback==b.nearest_detail_fallback);
        items+=draws->count;
    }
    return items;
}
VisParams makeView(const Vec3& eye,float yaw,float pitch,const uint32_t* groups) {
    VisParams v;v.eye=eye;v.draw_distance=80;v.lod1_distance=24;v.category_mask=0xb;v.use_draw_groups=groups!=nullptr;
    if(groups)std::memcpy(v.draw_groups,groups,sizeof(v.draw_groups));
    v.frustum.build(eye,yaw,pitch,55.f*float(M_PI)/180,400.f/240,.15f,v.draw_distance);return v;
}
// A camera that walks, turns, looks ahead and jumps across a real map under a saturated cache.
// Scene aborts if its pruning ever disagrees with the exhaustive scans.
void testMovingCamera(const char* path,bool real) {
    Backend b;b.predict=true;Scene s;CHECK(s.open(path,&b)==LoadError::None);const auto& d=s.data();
    DrawList draws;CHECK(Scene::allocDrawList(&draws,d.batch_count));
    // Before the first update the list comes from the plain loop over all cells.
    VisParams first=makeView(Vec3(d.info->start_pos[0],d.info->start_pos[1],d.info->start_pos[2]),d.info->start_yaw,0,nullptr);
    CHECK(compare(s,first,&draws)==0);
    StreamConfig c;StreamStats stats;c.load_radius=80;c.lod0_radius=d.info->lod1_distance+16;c.check_crc=false;
    c.bytes_per_frame=0xFFFFFFFFu;c.max_async_starts=2;
    // Room for the always-loaded geometry and a fraction of what a view wants.
    uint64_t fixed=0;
    for(uint32_t i=0;i<d.cell_count;++i)if(d.cells[i].flags&dsf::kCellAlwaysLoaded)fixed+=d.cells[i].blob_size[0]+d.cells[i].blob_size[1];
    c.geometry_budget=uint32_t(fixed+(3u<<20));b.capacity=c.geometry_budget+(1u<<20);
    uint32_t seed=20261122;uint64_t items=0;unsigned frames=0,loads=0,unloads=0,resident=0,visible=0;
    for(unsigned leg=0;leg<24;++leg) {
        seed=seed*1664525u+1013904223u;const auto& from=d.cells[(seed>>8)%d.cell_count];
        seed=seed*1664525u+1013904223u;const auto& to=d.cells[(seed>>8)%d.cell_count];
        const Vec3 a((from.aabb_min[0]+from.aabb_max[0])*.5f,from.aabb_max[1]+1.6f,(from.aabb_min[2]+from.aabb_max[2])*.5f);
        Vec3 step((to.aabb_min[0]+to.aabb_max[0])*.5f-a.x,0,(to.aabb_min[2]+to.aabb_max[2])*.5f-a.z);
        const float length=std::sqrt(step.x*step.x+step.z*step.z);
        if(length>0)step=step*(.35f/length);
        for(unsigned f=0;f<45;++f,++frames) {
            const Vec3 eye(a.x+step.x*float(f),a.y,a.z+step.z*float(f));
            const float yaw=float(leg)*1.3f+float(f)*.05f;
            // Draw groups of the chunk that owns the walked cell on odd legs; none on even legs.
            const uint32_t* groups=(leg&1) && from.chunk_count?d.chunks[from.first_chunk].draw_groups:nullptr;
            VisParams view=makeView(eye,yaw,-.15f,groups);
            VisParams ahead=makeView(Vec3(eye.x+step.x*40,eye.y,eye.z+step.z*40),yaw+.3f,-.15f,groups);
            ahead.draw_distance=view.lod1_distance;ahead.frustum.build(ahead.eye,yaw+.3f,-.15f,55.f*float(M_PI)/180,400.f/240,.15f,ahead.draw_distance);
            c.visibility=leg%4==3?nullptr:&view;                 // every fourth leg streams by distance only
            c.prefetch_visibility=leg%3==1?&ahead:nullptr;
            b.finishFrame();s.updateStreaming(eye,c,&stats);
            CHECK(s.geometryBytes()<=c.geometry_budget && !stats.failed_blobs);
            loads+=stats.loads_this_frame;unloads+=stats.unloads_this_frame;
            resident+=stats.resident_visible_cells;visible+=stats.visible_cells;
            if(f%9==0)items+=compare(s,view,&draws);
        }
    }
    // On a real map: loads, evictions and budget-blocked views all occurred.
    if(real)CHECK(loads>100 && unloads>100 && items>1000 && visible>resident);
    s.close();b.finishFrame();CHECK(b.live.empty() && b.used==0);Scene::freeDrawList(&draws);
    std::printf("moving camera (%s): %u frames, %u loads, %u unloads, coverage %u/%u, %llu reference draw items equal\n",
                real?"real map, saturated cache":"fixture",frames,loads,unloads,resident,visible,(unsigned long long)items);
}
}
int main(int argc,char** argv) {
#ifndef DS_SCENE_SELF_CHECK
#error "build this test with DS_SCENE_SELF_CHECK"
#endif
    if(argc<2 || argc>4)return 2;
    testStreamingQuality(argv[1],nullptr,nullptr);
    testStreamingLookahead(argv[1]);
    testMovingCamera(argv[1],false);
    if(argc>2)testMovingCamera(argv[2],true);
    std::printf("neighbour chunks looked at %llu, the plain rule differs on %llu; lists taken over %u, searched %u\n",g_context_chunks,g_context_differ,g_taken_over,g_searched);
    CHECK(g_taken_over>100 && g_searched>100);
    if(argc>3 && !std::strcmp(argv[3],"--bridge"))testStreamingSaturation(argv[2],true); // the Burg bridge replay
    std::puts("scene self-check passed: block pruning equals the exhaustive scans; draw lists equal the reference");
}
