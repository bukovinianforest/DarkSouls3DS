// Real DSM + Renderer submission through the GPU call spy: per-draw combiner
// alpha, alpha test and blend state for every ordered pair of world material
// families. The spy does not rasterize; the alpha arithmetic below follows the
// Azahar/Citra 8-bit TEV model (a*b/255) and is not a PICA hardware proof.
#include "engine/renderer/renderer.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <tex3ds.h>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x02000000u;}
namespace ds {bool ScreenDither::init(){return false;} void ScreenDither::shutdown(){} void ScreenDither::begin(uint32_t,unsigned,unsigned){} bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;} bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}}
namespace ds {bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}}
using namespace ds;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);return 1;}}while(0)

enum Family {kOpaqueZeroAlpha,kTestVertexOpacity,kTestTextureOnly,kAlphaBlend,kBlend2,kUnlit,kFamilies};
static const char* kNames[kFamilies]={"opaque_zero_vertex_alpha","alpha_test_vertex_opacity","alpha_test_vertex_alpha_255",
    "alpha_blend","blend2_layer_weight","unlit"};
struct Pick {bool found=false;uint32_t chunk=0,batch=0;int min_alpha=256;};

// Minimum vertex alpha over the vertices the batch's indices reference (chunks share vertex groups).
static int minVertexAlpha(const uint8_t* blob,const dsf::Batch& b){
    const auto* idx=reinterpret_cast<const uint16_t*>(blob+b.index_offset);int lo=256;
    for(uint32_t i=0;i<b.index_count;++i){const int a=blob[b.vertex_offset+idx[i]*dsf::kVertexStride[b.vertex_format]+15];if(a<lo)lo=a;}
    return lo;
}
static int familyOf(const dsf::Material& m,int min_alpha){
    if(m.type==dsf::kMatLightmapBlend2)return kBlend2;
    if(m.type==dsf::kMatUnlit)return kUnlit;
    if(m.blend==dsf::kBlendOpaque && min_alpha==0)return kOpaqueZeroAlpha;
    if(m.blend==dsf::kBlendAlphaTest)return min_alpha==0?kTestVertexOpacity:(min_alpha==255?kTestTextureOnly:-1);
    if(m.blend==dsf::kBlendAlpha)return kAlphaBlend;
    return -1;
}
// Expected source contract: vertex alpha multiplies diffuse alpha for alpha blends and alpha tests
// (DSR FRPG_Phn_DifSpcBmp___Lit*: discard if ref >= gSMP_0.w * COLOR0.w); Blend2 keeps it as a weight.
static bool expectsVertexOpacity(int f){return f==kTestVertexOpacity||f==kTestTextureOnly||f==kAlphaBlend||f==kUnlit;}

static double byte(double x){return std::floor(std::fmin(1.0,std::fmax(0.0,x))*255.0+.5)/255.0;}
// Alpha half of the six recorded stages. Lightmap/diffuse2 alpha are 1 (ETC1).
static double combinerAlpha(const spy::State& g,double tex0,double primary){
    double prev=0;
    for(int stage=0;stage<6;++stage){const auto& e=g.env[stage];double a[3];
        for(int j=0;j<3;++j){const int s=e.src[1][j];
            a[j]=s==GPU_TEXTURE0?tex0:s==GPU_PRIMARY_COLOR?primary:s==GPU_PREVIOUS?prev:(s==GPU_TEXTURE1||s==GPU_TEXTURE2)?1.0:
                 s==GPU_CONSTANT?double(e.color>>24)/255.0:-1.0;}
        double v=-1;
        if(e.func[1]==GPU_REPLACE)v=a[0];else if(e.func[1]==GPU_MODULATE)v=a[0]*a[1];
        if(v<0)return -1;  // an unmodelled source/function fails the caller's checks
        prev=byte(v);
    }
    return prev;
}

static int checkDraw(const spy::State& g,int f,const dsf::Material& m){
    // Every world setup reads diffuse and primary alpha in stage 0.
    CHECK(g.env[0].src[1][0]==GPU_TEXTURE0 && g.env[0].src[1][1]==GPU_PRIMARY_COLOR);
    CHECK(g.env[0].func[1]==(expectsVertexOpacity(f)?GPU_MODULATE:GPU_REPLACE));
    // Alpha test and blend follow the material's own blend mode, never the previous draw.
    CHECK(g.alpha==(m.blend==dsf::kBlendAlphaTest));
    if(g.alpha)CHECK(g.cutoff==127);
    // The spy keeps the six C3D_AlphaBlend arguments: [2]/[3] are the colour source/destination factors.
    if(m.blend==dsf::kBlendAlpha)CHECK(g.blend[2]==GPU_SRC_ALPHA && g.blend[3]==GPU_ONE_MINUS_SRC_ALPHA);
    else if(m.blend==dsf::kBlendAdd)CHECK(g.blend[2]==GPU_SRC_ALPHA && g.blend[3]==GPU_ONE);
    else CHECK(g.blend[2]==GPU_ONE && g.blend[3]==GPU_ZERO);
    // Control values: 0, 255 and ETC1A4/vertex values on both sides of cutoff 127.
    static const int pairs[][2]={{0,255},{255,0},{255,255},{119,255},{136,255},{255,127},{255,128},{136,240},{136,238},{0,0}};
    for(const auto& p:pairs){
        const double t=p[0]/255.0,v=p[1]/255.0,out=combinerAlpha(g,t,v);CHECK(out>=0);
        const double expected=expectsVertexOpacity(f)?byte(t*v):t;
        CHECK(std::fabs(out-expected)<1e-9);
        if(g.alpha){const bool pass=std::lround(out*255)>g.cutoff;
            const bool source=std::lround((expectsVertexOpacity(f)?byte(t*v):t)*255)>127;CHECK(pass==source);}
    }
    return 0;
}

static int run(const std::string& root,const char* map){
    Renderer r;Scene scene;CHECK(r.init());
    const std::string dir=root+"/maps/"+map;CHECK(scene.open((dir+"/scene.dsm").c_str(),&r)==LoadError::None);
    const auto& s=scene.data();RenderSettings settings;CHECK(r.bindScene(&s,(dir+"/textures").c_str(),settings));
    // Stream around an alpha-test batch whose source vertex alpha is zero: read its bytes directly.
    Pick picks[kFamilies];
    std::FILE* f=std::fopen((dir+"/scene.dsm").c_str(),"rb");CHECK(f);
    Vec3 eye;bool have_eye=false;
    for(uint32_t ci=0;ci<s.chunk_count && !have_eye;++ci){const auto& ch=s.chunks[ci];const auto& cell=s.cells[ch.cell];
        bool candidate=false;for(uint32_t bi=ch.first_batch;bi<ch.first_batch+ch.batch_count;++bi){const auto& m=s.materials[s.batches[bi].material];
            candidate|=m.blend==dsf::kBlendAlphaTest && (m.type==dsf::kMatLightmap||m.type==dsf::kMatLit);}
        if(!candidate || !cell.blob_size[0])continue;
        std::string blob(cell.blob_size[0],'\0');CHECK(std::fseek(f,long(cell.blob_offset[0]),SEEK_SET)==0);
        CHECK(std::fread(&blob[0],1,blob.size(),f)==blob.size());
        for(uint32_t bi=ch.first_batch;bi<ch.first_batch+ch.batch_count;++bi){const auto& b=s.batches[bi];const auto& m=s.materials[b.material];
            if(m.blend==dsf::kBlendAlphaTest && (m.type==dsf::kMatLightmap||m.type==dsf::kMatLit) &&
               minVertexAlpha(reinterpret_cast<const uint8_t*>(blob.data()),b)==0){
                eye=Vec3((ch.aabb_min[0]+ch.aabb_max[0])*.5f,(ch.aabb_min[1]+ch.aabb_max[1])*.5f,(ch.aabb_min[2]+ch.aabb_max[2])*.5f);have_eye=true;break;}}
    }
    std::fclose(f);CHECK(have_eye);
    StreamConfig sc;sc.geometry_budget=20u<<20;StreamStats st;
    for(float radius:{24.f,48.f,96.f}){
        sc.lod0_radius=sc.load_radius=radius;scene.preload(eye,sc,&st);
        for(uint32_t ci=0;ci<s.chunk_count;++ci){const auto& ch=s.chunks[ci];const uint8_t* blob=scene.cellBlob(ch.cell,0);if(!blob)continue;
            for(uint32_t bi=ch.first_batch;bi<ch.first_batch+ch.batch_count;++bi){const auto& b=s.batches[bi];
                const int lo=minVertexAlpha(blob,b),fam=familyOf(s.materials[b.material],lo);
                if(fam>=0 && !picks[fam].found){picks[fam].found=true;picks[fam].chunk=ci;picks[fam].batch=bi;picks[fam].min_alpha=lo;}}}
        bool all=true;for(const auto& p:picks)all&=p.found;if(all)break;
    }
    for(int i=0;i<kFamilies;++i){if(!picks[i].found)std::fprintf(stderr,"%s: no %s batch loaded\n",map,kNames[i]);CHECK(picks[i].found);
        CHECK(scene.cellBlob(s.chunks[picks[i].chunk].cell,0));}
    DrawItem items[2]{};DrawList dl;dl.items=items;dl.capacity=2;dl.count=2;
    const float sh[3][4]={{.2f,.1f,.1f,.5f},{.2f,.1f,.1f,.5f},{.2f,.1f,.1f,.5f}};
    // Every ordered pair, inside one submission: the second draw must not inherit the first's alpha state.
    for(int a=0;a<kFamilies;++a)for(int b=0;b<kFamilies;++b){
        items[0]={0,picks[a].chunk,0,picks[a].batch,0};items[1]={0,picks[b].chunk,0,picks[b].batch,0};  // whole batches
        spy::draws.clear();r.beginFrame();r.drawScene(scene,dl,eye,0,0,sh,nullptr);r.endFrame();
        CHECK(spy::draws.size()==2);
        if(checkDraw(spy::draws[0],a,s.materials[s.batches[picks[a].batch].material])||
           checkDraw(spy::draws[1],b,s.materials[s.batches[picks[b].batch].material])){
            std::fprintf(stderr,"%s: pair %s -> %s\n",map,kNames[a],kNames[b]);return 1;}
    }
    std::printf("{\"map\":\"%s\",\"families\":[",map);
    for(int i=0;i<kFamilies;++i){const auto& p=picks[i];const auto& m=s.materials[s.batches[p.batch].material];
        std::printf("%s{\"family\":\"%s\",\"chunk\":%u,\"batch\":%u,\"material\":%u,\"mtd\":\"%s\",\"type\":%u,\"blend\":%u,\"min_vertex_alpha\":%d}",
            i?",":"",kNames[i],p.chunk,p.batch,s.batches[p.batch].material,m.name,m.type,m.blend,p.min_alpha);}
    std::printf("]}\n");
    scene.close();r.shutdown();CHECK(spy::linear.empty() && texture_mock::live.empty());return 0;
}
int main(int argc,char**argv){
    if(argc!=2)return 2;
    texture_mock::accept_import=true;
    if(run(argv[1],"m10_01_00_00"))return 1;
    std::fprintf(stderr,"alpha state transitions checks=%u failures=0; GPU rasterization NOT verified\n",checks);
}
