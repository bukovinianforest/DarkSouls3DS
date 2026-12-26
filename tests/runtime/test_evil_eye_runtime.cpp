// Ring of the Evil Eye on the runtime's actor list (native 0x32D6F0): every death seen while the player lives gives +30 HP.
#include "actor_integration.h"
#include <cassert>
#include <cstdio>
#include <memory>
using namespace ds;using namespace ds::gameplay;using namespace ds::runtime;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
int main() {
    auto A=std::make_unique<Actors>();
    ProgressionState p;CHECK(p.initializeKnightEquipment());
    CHECK(p.add(inventoryKey(ItemKind::Accessory,142),1));
    const float dt=1.f/30;
    A->actor_count=3;A->actors[2].dead=true;                      // dead from the start of the map (a save): never a death of this run
    CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==0);
    // without the ring nothing is given, but the deaths are still seen once
    A->actors[0].dead=true;CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==0);
    CHECK(p.equip(EquipmentSlot::Ring1,142));
    CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==0);           // the one that died before the ring is not counted again
    A->actors[1].dead=true;CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==30.f);
    CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==0);           // once per death
    // two at once, a script's kill (no fight) and a gargoyle count the same
    A->actors[0].dead=false;A->actors[1].dead=false;CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==0);   // revived: alive again
    A->actors[0].dead=A->actors[1].dead=true;A->gargoyles[1].dead=false;
    CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==60.f);
    A->gargoyles[1].dead=true;CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==30.f);
    // the player's own death takes nothing back and gives nothing
    A->actors[0].dead=false;sweepDeathsForEvilEye(A.get(),p,true,dt);A->actors[0].dead=true;
    CHECK(sweepDeathsForEvilEye(A.get(),p,false,dt)==0);
    // a drain weapon (Butcher Knife 703000) hit opens state 199 for 0.5 s without the ring
    CHECK(p.equip(EquipmentSlot::Ring1,0));A->actors[0].dead=false;sweepDeathsForEvilEye(A.get(),p,true,dt);
    CHECK(A->evil_eye.hit(703000));A->actors[0].dead=true;CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==30.f);
    A->actors[0].dead=false;for(unsigned i=0;i<16;++i)sweepDeathsForEvilEye(A.get(),p,true,dt);
    A->actors[0].dead=true;CHECK(sweepDeathsForEvilEye(A.get(),p,true,dt)==0);
    std::printf("evil eye runtime: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
