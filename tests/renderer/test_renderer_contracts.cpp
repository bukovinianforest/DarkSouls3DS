#include "engine/renderer/draw_ranges.h"
#include "engine/renderer/render_debug.h"
#include "visuals/asylum_visibility.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace ds;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
void testStreamingQuality(const char* fixture,const char* real,const char* route);
void testStreamingLookahead(const char* fixture);
int main(int argc,char** argv) {
    dsf::Batch batch{};dsf::Chunk chunk{};dsf::Cell cell{};dsf::Material material{};
    SceneData s;s.batches=&batch;s.batch_count=1;s.chunks=&chunk;s.chunk_count=1;
    s.cells=&cell;s.cell_count=1;s.materials=&material;s.material_count=1;
    batch.vertex_count=3;batch.index_count=3;batch.index_offset=72;cell.vertex_bytes[0]=72;cell.blob_size[0]=78;chunk.batch_count=1;
    DrawItem item{};CHECK(validSceneDraw(s,item,64));
    item.batch=1;CHECK(!validSceneDraw(s,item,64));item.batch=0;
    item.runs=1;CHECK(validSceneDraw(s,item,64) && !validSceneDraw(s,item,0));  // a run needs a run length
    item.first=1;CHECK(!validSceneDraw(s,item,64));item.first=item.runs=0;       // and has to start inside the batch
    item.chunk=1;CHECK(!validSceneDraw(s,item,64));item.chunk=0;
    batch.vertex_offset=1;CHECK(!validSceneDraw(s,item,64));batch.vertex_offset=0;
    batch.index_offset=73;CHECK(!validSceneDraw(s,item,64));
    batch.index_offset=74;CHECK(!validSceneDraw(s,item,64));batch.index_offset=72;
    cell.vertex_bytes[0]=80;CHECK(!validSceneDraw(s,item,64));
    cell.vertex_bytes[0]=64;CHECK(!validSceneDraw(s,item,64)); // vertices must not overlap index storage
    cell.vertex_bytes[0]=72;
    batch.vertex_count=4;CHECK(!validSceneDraw(s,item,64));batch.vertex_count=3;
    batch.index_count=std::numeric_limits<uint32_t>::max();CHECK(!validSceneDraw(s,item,64));batch.index_count=3;
    batch.vertex_offset=0xfffffff0u;CHECK(!validSceneDraw(s,item,64));batch.vertex_offset=0;
    batch.material=1;CHECK(!validSceneDraw(s,item,64));batch.material=0;
    batch.lod=2;CHECK(!validSceneDraw(s,item,64));batch.lod=0;
    batch.vertex_format=dsf::kVfCount;CHECK(!validSceneDraw(s,item,64));batch.vertex_format=dsf::kVfLightmap;
    chunk.first_batch=1;CHECK(!validSceneDraw(s,item,64));chunk.first_batch=0;
    batch.lod=1;CHECK(!validSceneDraw(s,item,64));chunk.lod1_batch_count=1;cell.blob_size[1]=78;cell.vertex_bytes[1]=72;
    CHECK(validSceneDraw(s,item,64));
    visuals::AsylumVisualFlags flags;
    CHECK(visuals::asylumStaticObjectHidden(1811211,flags));
    CHECK(visuals::asylumStaticObjectHidden(1811201,flags));
    CHECK(!visuals::asylumStaticObjectHidden(1811210,flags));
    CHECK(!visuals::asylumStaticObjectHidden(1811200,flags));
    CHECK(!visuals::asylumStaticObjectHidden(1811202,flags));
    CHECK(visuals::asylumStaticObjectHidden(1811217,flags));
    flags.oscar_wall_broken=true;flags.arena_floor_broken=true;flags.boulder_finished=true;
    CHECK(visuals::asylumStaticObjectHidden(1811210,flags));
    CHECK(visuals::asylumStaticObjectHidden(1811212,flags));
    CHECK(visuals::asylumStaticObjectHidden(1811200,flags));
    CHECK(visuals::asylumStaticObjectHidden(1811202,flags));
    CHECK(!visuals::asylumStaticObjectHidden(1811217,flags));
    CHECK(!visuals::asylumStaticObjectHidden(1811700,flags));
    flags.cp1_passed=true;CHECK(visuals::asylumStaticObjectHidden(1811700,flags));
    CHECK(!visuals::asylumStaticObjectHidden(1811110,flags));
    RenderDebugSettings debug;CHECK(debug.mode==RenderDebugMode::Normal && !debug.no_cull && !debug.no_fog && !debug.no_lightmap);
    for(uint32_t i=0;i<1000;++i) {
        const auto c=renderDebugColor(i);CHECK(c==renderDebugColor(i));CHECK((c>>24)==255);
        CHECK((c&255)>=64 && (c&255)<=191);
    }
    if(argc>1) {
        SceneData real;CHECK(loadScene(argv[1],&real)==LoadError::None);uint32_t draws=0;
        for(uint32_t ci=0;ci<real.chunk_count;++ci)for(unsigned lod=0;lod<2;++lod) {
            const auto& ch=real.chunks[ci];const auto first=lod ? ch.lod1_first_batch : ch.first_batch;
            const auto count=lod ? ch.lod1_batch_count : ch.batch_count;
            for(uint32_t bi=first;bi<first+count;++bi){DrawItem draw{};draw.chunk=ci;draw.batch=bi;CHECK(validSceneDraw(real,draw,0));++draws;}
        }
        std::printf("real scene: %u valid GPU draw ranges across both LODs\n",draws);freeScene(&real);
    }
    std::puts("renderer contracts passed: ranges, overflow, alignment, LOD ownership, diagnostic defaults");
    if(argc>2) {
        testStreamingQuality(argv[2],argc>1 ? argv[1] : nullptr,argc>3 ? argv[3] : nullptr);
        testStreamingLookahead(argv[2]);
    }
}
