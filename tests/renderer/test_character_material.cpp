#include "engine/renderer/character_material.h"
#include "engine/anim/character.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <vector>
using namespace ds;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
int main(int argc,char** argv) {
    const float sh[3][4]={{-.2f,.3f,.4f,.8f},{.2f,-.3f,.4f,.7f},{.2f,.3f,-.4f,.6f}},key[3]={.2f,.3f,.4f};
    auto light=characterMaterialLight(sh,key,1);
    CHECK(!std::memcmp(sh,light.sh,sizeof(sh)));CHECK(!std::memcmp(key,light.key,sizeof(key)));
    for(float gain:{0.f,.5f,.7f,.8f,1.f,1.1f}) {
        light=characterMaterialLight(sh,key,gain);
        for(int c=0;c<3;++c) {
            for(int k=0;k<4;++k)CHECK(light.sh[c][k]==sh[c][k]*gain);
            CHECK(light.key[c]==key[c]*gain);
        }
        const auto noKey=characterMaterialLight(sh,nullptr,gain);
        CHECK(noKey.key[0]==0 && noKey.key[1]==0 && noKey.key[2]==0);
    }
    // A gain after saturation would give .5 here instead of .8, losing source light detail.
    const float bright[3][4]={{0,0,0,1.6f},{0,0,0,1.6f},{0,0,0,1.6f}};
    CHECK(characterMaterialLight(bright,nullptr,.5f).sh[0][3]==.8f);
    // No state leaks between differently shaded materials/characters.
    light=characterMaterialLight(sh,key,.5f);light=characterMaterialLight(sh,key,1);
    CHECK(!std::memcmp(sh,light.sh,sizeof(sh)));
    for(int i=1;i<argc;++i) {
        CharacterData c;CHECK(loadCharacter(argv[i],&c)==LoadError::None);
        unsigned gains=0;
        for(unsigned m=0;m<c.material_count;++m) {
            CHECK(std::isfinite(c.materials[m].lightmap_scale) && c.materials[m].lightmap_scale>=0);
            gains+=c.materials[m].lightmap_scale!=1;
        }
        std::printf("%s: %u materials, %u source gains\n",argv[i],c.material_count,gains);
        std::vector<uint8_t> original(c.data,c.data+c.size);
        const auto material_offset=reinterpret_cast<const uint8_t*>(c.materials)-c.data;
        for(float bad:{-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
            auto bytes=original;std::memcpy(bytes.data()+material_offset+offsetof(dsf::Material,lightmap_scale),&bad,4);
            auto* header=reinterpret_cast<dsf::FileHeader*>(bytes.data());
            header->meta_crc32=crc32(bytes.data()+sizeof(*header),header->meta_end-sizeof(*header));
            CharacterData rejected;CHECK(parseCharacter(bytes.data(),uint32_t(bytes.size()),&rejected)==LoadError::BadReference);
        }
        freeCharacter(&c);
    }
    std::printf("character materials: %u checks passed\n",checks);
}
