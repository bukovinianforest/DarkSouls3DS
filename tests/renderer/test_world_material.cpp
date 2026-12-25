#include "engine/renderer/world_material.h"
#include "engine/assets/scene_file.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>
#include <cstring>
#include <cstddef>
using namespace ds;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"world material line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(int argc,char** argv) {
    // Firelink m2300B2 _Alp fades by source vertex alpha, including RGB diffuse.
    CHECK(worldVertexOpacity(dsf::kMatLit, dsf::kBlendAlpha));
    CHECK(worldVertexOpacity(dsf::kMatLightmap, dsf::kBlendAlpha));
    // m2310B2 ordinary floor has zero alpha; multilayer alpha is a mix weight.
    CHECK(!worldVertexOpacity(dsf::kMatLit, dsf::kBlendOpaque));
    CHECK(!worldVertexOpacity(dsf::kMatLightmapBlend2, dsf::kBlendAlpha));
    // Burg M[D][L]_Edge/M_3Ivy[DSB][L]_Edge cut out by source vertex alpha.
    CHECK(worldVertexOpacity(dsf::kMatLightmap, dsf::kBlendAlphaTest));
    CHECK(worldVertexOpacity(dsf::kMatLit, dsf::kBlendAlphaTest));
    CHECK(!worldVertexOpacity(dsf::kMatLightmapBlend2, dsf::kBlendAlphaTest));
    CHECK(!worldVertexOpacity(dsf::kMatLightmap, dsf::kBlendOpaque));
    CHECK(!worldVertexOpacity(dsf::kMatLit, dsf::kBlendAdd));
    CHECK(worldVertexOpacity(dsf::kMatUnlit, dsf::kBlendOpaque));
    // Model the documented fixed-function clamp after each stage. These are
    // numerical contracts, not a replacement for actual PICA framebuffer tests.
    for(int g=0;g<=160;++g)for(int v=0;v<=255;++v) {
        const float gain=g*.1f,x=v/255.f;
        const auto stages=unlitGainStages(gain);
        const float a=std::min(1.f,x*(stages.factor/255.f)*4);
        const float result=std::min(1.f,a*(stages.scale16?4:2));
        const float expected=std::min(1.f,x*gain);
        CHECK(std::fabs(result-expected)<=8.f/255.f+1e-6f);
    }
    for(int i=1;i<argc;++i) {
        SceneData s;CHECK(loadScene(argv[i],&s)==LoadError::None);
        // Ground that grows into its neighbour has a second layer; without a lightmap of its own it gets the black one.
        unsigned layered=0,grown=0;
        for(unsigned j=0;j<s.material_count;++j)if(s.materials[j].type==dsf::kMatLightmapBlend2) {
            for(uint16_t t:s.materials[j].tex)CHECK(t<s.texture_count);
            const char* light=s.textures[s.materials[j].tex[1]].file;
            ++layered;grown+=!std::strcmp(light,"__black") || std::strstr(light,"lit_none"); // the second: with the game's light baked in
        }
        std::printf("%s: %u of %u materials with two layers, %u of them without a lightmap\n",argv[i],layered,unsigned(s.material_count),grown);
        if(std::strstr(argv[i],"m14_00") || std::strstr(argv[i],"m13_02"))CHECK(grown);
        const auto material_offset=reinterpret_cast<const uint8_t*>(s.materials)-s.meta;
        for(unsigned j=0;j<s.material_count;++j)if(s.materials[j].type==dsf::kMatUnlit) {
            for(float bad:{-1.f,17.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
                std::vector<uint8_t> bytes(s.meta,s.meta+s.meta_size);
                std::memcpy(bytes.data()+material_offset+j*sizeof(dsf::Material)+offsetof(dsf::Material,lightmap_scale),&bad,4);
                auto* h=reinterpret_cast<dsf::FileHeader*>(bytes.data());
                h->meta_crc32=crc32(bytes.data()+sizeof(*h),h->meta_end-sizeof(*h));
                SceneData rejected;CHECK(parseScene(bytes.data(),s.meta_size,s.file_size,&rejected)==LoadError::BadReference);
            }
        }
        freeScene(&s);
    }
    std::printf("world materials: %u checks passed\n",checks);
}
