#include "visuals/bomb_fx_file.h"
#include "visuals/bomb_presentation.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include <fstream>
using namespace ds;using namespace ds::visuals;
int main(int argc,char** argv) {
    assert(argc==3);BombFxData data;
    assert(loadBombFx(argv[1],&data)==LoadError::None);
    assert(data.header->prop_vertices==672 && data.header->debris_vertices==96);
    assert(data.header->held_start>0 && data.header->held_end<1.166667f);
    assert(data.max_vertices>100 && data.max_vertices<10000);
    const unsigned size=data.byte_count;
    std::vector<uint8_t> original(data.bytes,data.bytes+size);
    freeBombFx(&data);assert(!data.bytes);
    auto write=[&](std::vector<uint8_t> b,bool crc) {
        if(crc)reinterpret_cast<BombFxHeader*>(b.data())->crc=ds::crc32(b.data()+sizeof(BombFxHeader),b.size()-sizeof(BombFxHeader));
        std::ofstream f(argv[2],std::ios::binary);f.write(reinterpret_cast<const char*>(b.data()),b.size());
    };
    auto broken=original;broken.back()^=1;write(broken,false);assert(loadBombFx(argv[2],&data)==LoadError::CrcMismatch);
    broken=original;reinterpret_cast<uint32_t*>(broken.data()+sizeof(BombFxHeader))[1]=0xffffffff;
    write(broken,true);assert(loadBombFx(argv[2],&data)==LoadError::BadReference && !data.bytes);
    broken=original;broken.resize(broken.size()-1);write(broken,false);assert(loadBombFx(argv[2],&data)!=LoadError::None);
    write(original,false);assert(loadBombFx(argv[2],&data)==LoadError::None);freeBombFx(&data);
    BombPresentation state;gameplay::ProjectilePool::Shot shots[gameplay::ProjectilePool::kCapacity]{};Vec3 sounds[BombPresentation::kCapacity];
    auto& shot=shots[0];shot.active=true;shot.spec.source_bullet=110;shot.carrier_swing=12;
    assert(state.update(shots,.1f,sounds)==0); // held/in-flight never plays explosion
    shot.detonated=true;shot.position={1,2,3};shot.time=0;
    assert(state.update(shots,.1f,sounds)==1 && sounds[0].y==2 && state.started==1);
    assert(state.update(shots,.1f,sounds)==0 && state.started==1);
    shot.active=false;assert(state.update(shots,.6f,sounds)==0);
    assert(state.instances[0].variant==0); // smoke survives combat blast expiry
    state.update(shots,3,sounds);assert(state.instances[0].variant==-1);
    shot.active=true;shot.spec.source_bullet=115;shot.carrier_swing=13;
    assert(state.update(shots,0,sounds)==1 && state.instances[0].variant==1);
    // Nine at once: the bombs of an enemy's volley beside a player's, wherever the pool holds them.
    for(unsigned i=0;i<9;++i){auto& s=shots[i*6];s=shot;s.carrier_swing=100+i;}
    assert(state.update(shots,0,sounds)==8 && state.overflow==2); // seven places were free, and eight sound
    assert(state.update(shots,0,sounds)==0); // overflow is not retried/replayed
    state=BombPresentation{};for(auto& s:shots)s={};
    assert(state.update(shots,0,sounds)==0 && !state.started && !state.overflow);
    shot.active=true;shot.spec.source_bullet=25400;shot.carrier_swing=200;
    assert(state.update(shots,.1f,sounds)==0); // NPC flight uses source prop, no blast/cue
    shot.detonated=true;assert(state.update(shots,0,sounds)==1 && state.instances[0].variant==0);
    assert(state.update(shots,0,sounds)==0); // no duplicate NPC explosion
    shot.active=false;state.update(shots,3,sounds);assert(state.instances[0].variant<0);
    shot.active=true;shot.detonated=false;shot.carrier_swing=201;
    state.update(shots,0,sounds);shot.detonated=true;
    assert(state.update(shots,0,sounds)==1); // reused projectile slot
    assert(BombPresentation::bombVariant(25401)==-1); // no unrelated projectile substitution
    state=BombPresentation{};assert(!state.started && state.instances[0].variant<0);
    printf("PASS source BFX load/CRC/ranges/truncation/reload; detonation sound once; retained visual lifetime; variants; bounded overflow; cleanup\n");
}
