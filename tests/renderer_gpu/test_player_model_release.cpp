// HOST: the models the player changes while a map runs (weapon_rig.cpp, weapon_pack_gpu.cpp) on the real Renderer with
// gpu_spy's texture model: what a bow, crossbow, whip or pack armour piece loaded is given back when it is taken off, frame by
// frame as the runtime does it, and nothing is left after the map.
// usage: player_model_release_tests <bundle root>   (chars/c0000 with we_<model>.dsa, ar_<id>.dsa and their textures)
#include "runtime/actor_integration.h"
#include "engine/renderer/renderer.h"
#include "engine/platform/linear_memory_observer.h"
#include <tex3ds.h>
#include <cstdio>
#include <new>
#include <string>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x01000000u;}
namespace ds {
bool ScreenDither::init(){return false;} void ScreenDither::shutdown(){} void ScreenDither::begin(uint32_t,unsigned,unsigned){}
bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;} bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}
bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}
}
namespace ds::app {void logf(const char*,...){}}
using namespace ds;using namespace ds::runtime;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char** argv){
    if(argc!=2){std::fprintf(stderr,"usage: player_model_release_tests <bundle root>\n");return 2;}
    Renderer r;CHECK(r.init());
    texture_mock::t3x_files=true;texture_mock::accept_import=true;
    // Only the player's slots of Actors are used; its other members are never constructed.
    Actors* A=static_cast<Actors*>(std::calloc(1,sizeof(Actors)));if(!A)return 2;
    new(&A->weapon_packs) WeaponPackResidency();
    A->weapon_packs.configure((std::string(argv[1])+"/maps/m10_01_00_00/chars/c0000").c_str(),WeaponPackAllocator());
    A->weapon_packs_active=true;
    const size_t base=texture_mock::live.size(),blocks=spy::linear.size();
    const auto textures=[&]{return texture_mock::live.size()-base;};
    // A frame of the runtime: what the last one released is freed after beginFrame, then the hands or the body change.
    const auto hold=[&](uint32_t right,uint32_t left){releasePlayerWeaponPackGpu(A,&r,false);syncPlayerWeaponRigs(A,&r,right,left);};
    const auto wear=[&](uint32_t chest){const uint32_t armor[4]={0,chest,0,0};releasePlayerWeaponPackGpu(A,&r,false);CHECK(syncPlayerArmorPacks(A,&r,armor));};
    constexpr uint32_t kSword=202000;
    // Every weapon with a model of its own, one of each model, three times in the right hand and once in the left.
    unsigned models=0;uint32_t bow=0,whip=0;
    for(const auto& e:gameplay::combat_source::kEquipment) {
        const uint16_t model=gameplay::weaponRigModel(e.id);if(!model)continue;
        (e.motion==gameplay::combat_source::kWhipMotion?whip:bow)=e.id;
        ++models;uint32_t held=0;
        for(int i=0;i<3;++i) {
            hold(e.id,0);held=A->weapon_rigs[0].data.texture_count;
            CHECK(held && textures()==held && spy::linear.size()==blocks+1);
            hold(kSword,0);CHECK(textures()==held);         // the last frame may still draw it
            hold(kSword,0);CHECK(textures()==0 && spy::linear.size()==blocks);
        }
        hold(kSword,e.id);CHECK(textures()==held);hold(kSword,0);hold(kSword,0);
        if(textures() || spy::linear.size()!=blocks)std::fprintf(stderr,"  weapon %u (we_%04u.dsa): %zu textures left\n",unsigned(e.id),unsigned(model),textures());
        CHECK(textures()==0 && spy::linear.size()==blocks);
    }
    CHECK(models>=10 && bow && whip);
    // One bending weapon for another, and the hands full when the map ends.
    for(int i=0;i<3;++i){hold(bow,0);hold(whip,0);}
    CHECK(textures()==2);hold(whip,whip);hold(whip,whip);CHECK(textures()==2);
    releasePlayerWeaponPackGpu(A,&r,true);CHECK(textures()==0 && spy::linear.size()==blocks);
    // Chest pieces with few and with many textures, in both orders: more textures than the piece before must not be read
    // from its arrays (AddressSanitizer), fewer must not leave the rest behind.
    uint32_t few=0,many=0,few_n=~0u,many_n=0;
    for(const auto& p:gameplay::player_body_source::kPieces) {
        const uint32_t id=gameplay::player_body_source::packArmor(p.id);if(!id)continue;
        CharacterData c;char file[24];std::snprintf(file,sizeof(file),"/ar_%lu.dsa",(unsigned long)id);
        if(loadCharacter((std::string(argv[1])+"/chars/c0000"+file).c_str(),&c)!=LoadError::None)continue;
        if(c.texture_count<few_n){few=id;few_n=c.texture_count;}
        if(c.texture_count>many_n){many=id;many_n=c.texture_count;}
        freeCharacter(&c);
    }
    CHECK(few_n>=1 && many_n>few_n);
    for(const auto& [first,second]:{std::pair(many,few),std::pair(few,many)}) {
        const uint32_t n1=first==many?many_n:few_n,n2=first==many?few_n:many_n;
        wear(first);CHECK(textures()==n1);wear(second);CHECK(textures()==n1+n2);
        wear(second);CHECK(textures()==n2);
        wear(0);wear(0);
        if(textures())std::fprintf(stderr,"  armour %lu -> %lu -> nothing: %zu textures left\n",(unsigned long)first,(unsigned long)second,textures());
        CHECK(textures()==0 && spy::linear.size()==blocks);
    }
    wear(many);releasePlayerWeaponPackGpu(A,&r,true);CHECK(textures()==0 && spy::linear.size()==blocks);
    std::printf("models=%u armour textures %u and %u\n",models,few_n,many_n);
    A->weapon_packs.~WeaponPackResidency();std::free(A);r.shutdown();
    CHECK(spy::linear.empty() && texture_mock::live.empty());
    std::printf("%u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
