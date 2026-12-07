// Offline-only source-valid initial inventory/checkpoint fixture, never ARM-linked.
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/world_maps.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace ds::gameplay;
int main(int argc,char** argv){
    if(argc!=5)return 2;
    AsylumSaveData d;ProgressionState p;
    if(std::strcmp(argv[1],"new")){
        if(!AsylumSaveCodec::loadFile(argv[1],&d) || !p.restore(d.progression))return 3;
    }else p.newGame(73);
    const auto map=unsigned(std::strtoul(argv[3],nullptr,10));
    const auto key=unsigned(std::strtoul(argv[4],nullptr,10));
    if(!p.enterMap(map) || !p.initializeKnightEquipment() || (key&&!p.add(key,1)))return 4;
    if(d.checkpoint_valid && world_maps::checkpointMap(d.checkpoint_entity)!=map)d.checkpoint_valid=false;
    d.progression=p.snapshot();
    if(!AsylumSaveCodec::saveFile(argv[2],d))return 5;
    std::printf("OFFLINE INITIAL FIXTURE map=%u key=%u quantity=%u checkpoint=%u RNG=%u codec=%u/%u; no runtime writes\n",map,key,p.quantity(key),d.checkpoint_valid?d.checkpoint_entity:0,p.snapshot().loot_rng,AsylumSaveCodec::kVersion,p.snapshot().version);
}
