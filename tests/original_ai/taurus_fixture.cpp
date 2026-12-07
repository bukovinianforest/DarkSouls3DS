// Development INITIAL state only. Never linked into the game or called during acceptance.
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/burg_source_tables.h"
#include <cstdio>
using namespace ds::gameplay;
int main(int argc,char**argv){if(argc!=2)return 2;ProgressionState p;p.newGame(7);
 if(!p.initializeKnightEquipment() || p.awardLot(1082)!=ProgressionState::LotResult::Awarded)return 3;
 p.setFlag(16);p.setFlag(11810000);p.enterMap(1001);BonfireController().interact(burg_source::kBonfire,p);
 AsylumSaveData s;s.progression=p.snapshot();s.checkpoint_valid=true;s.checkpoint_entity=burg_source::kCheckpoint;s.checkpoint_position={.025058f,-10.02f,59.302578f};
 if(!AsylumSaveCodec::saveFile(argv[1],s))return 4;
 printf("INITIAL fixture only: source Knight weapon=%u shield=%u Estus=%u/%u checkpoint=%u Taurus defeated=%u\n",p.weapon(),p.shield(),p.quantity(201),p.estusCapacity(),s.checkpoint_entity,unsigned(p.flag(11010901)));return 0;}
