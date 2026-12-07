// Offline INITIAL fixtures only. Never linked into the game or native driver.
#include "gameplay/progression/progression_state.h"
#include <cstdio>
#include <cstdlib>
using namespace ds::gameplay;
int main(int argc,char** argv){
    if(argc!=3)return 2;
    AsylumSaveData save;if(!AsylumSaveCodec::loadFile(argv[1],&save))return 3;
    ProgressionState state;if(!state.restore(save.progression) || save.checkpoint_entity!=1012962 || state.flag(11010901) || state.souls()!=0)return 4;
    const auto seed=state.snapshot().loot_rng;
    if(state.addSouls(300)!=300)return 5; // prior earned/rested initial history, explicitly documented
    save.progression=state.snapshot();if(!AsylumSaveCodec::saveFile(argv[2],save))return 6;
    AsylumSaveData verify;if(!AsylumSaveCodec::loadFile(argv[2],&verify) || verify.progression.souls!=300 || verify.progression.loot_rng!=seed)return 7;
    std::printf("INITIAL_FIXTURE_ONLY souls=0->300 checkpoint=%u RNG=%u source_boss_alive=1 production_codec_unchanged=1 runtime_state_writes=0\n",save.checkpoint_entity,seed);
}
