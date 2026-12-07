// Offline-only initial fixture generator. Never linked into the ARM game.
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/world_maps.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "gameplay/boss/taurus_source_tables.h"
#include <cstdio>
#include <cstring>
using namespace ds::gameplay;
int main(int argc,char**argv){
 if(argc==4&&!std::strcmp(argv[1],"--reset-fixture")){
  // Offline policy fixture only: a source respawnable Hollow was defeated
  // after this actual native Taurus victory. No runtime actor/flag writes.
  AsylumSaveData d;if(!AsylumSaveCodec::loadFile(argv[2],&d))return 22;ProgressionState p;
  if(!p.restore(d.progression)||!p.flag(taurus_source::kDefeated))return 23;
  const auto& npc=burg_encounter::kNpcs[0];const auto reward=p.defeatEnemy(npc.key);
  if(reward!=npc.souls||!p.enemyDefeated(npc.key))return 24;
  d.progression=p.snapshot();if(!AsylumSaveCodec::saveFile(argv[3],d))return 25;
  std::printf("OFFLINE RESET FIXTURE source_part=%s key=%u earned_souls=%u Taurus_permanent=%u native_victory_save=%s; loot not tested by this initial policy fixture\n",npc.part,npc.key,reward,taurus_source::kDefeated,argv[2]);return 0;
 }
 if(argc==3&&!std::strcmp(argv[1],"--inspect")){
  AsylumSaveData d;if(!AsylumSaveCodec::loadFile(argv[2],&d))return 20;ProgressionState p;if(!p.restore(d.progression))return 21;const auto q=p.snapshot();
  std::printf("{\"map\":%u,\"checkpoint\":%u,\"rested\":%u,\"souls\":%u,\"humanity\":%u,\"human\":%u,\"estus\":%u,\"capacity\":%u,\"levels\":[%u,%u,%u,%u],\"Rite\":%u,\"rng\":%u,\"recovery_map\":%u,\"recovery_souls\":%u,\"recovery_humanity\":%u,\"recovery_position\":[%.9g,%.9g,%.9g],\"stats\":[%u",p.currentMap(),d.checkpoint_entity,p.restedBonfire(),p.souls(),p.humanity(),unsigned(p.human()),p.quantity(201),p.estusCapacity(),p.bonfireLevel(1811960),p.bonfireLevel(1811961),p.bonfireLevel(1021960),p.bonfireLevel(1011962),unsigned(p.flag(257)),q.loot_rng,p.recoveryMap(),p.recovery().souls,p.recovery().humanity,p.recovery().position.x,p.recovery().position.y,p.recovery().position.z,q.stats.level);
  for(auto v:q.stats.values)std::printf(",%u",v);std::printf("],\"goods\":[");for(unsigned i=0;i<q.goods_count;++i)std::printf("%s[%u,%u]",i?",":"",q.goods[i],q.quantities[i]);std::printf("],\"flags\":[");for(unsigned i=0;i<q.flags_count;++i)std::printf("%s%u",i?",":"",q.flags[i]);std::printf("],\"defeated\":[");for(unsigned i=0;i<q.defeated_count;++i)std::printf("%s%u",i?",":"",q.defeated[i]);std::puts("]}");return 0;
 }
 if(argc!=4){std::fprintf(stderr,"base-source-save output normal|advanced|reject|hard-single|independent\n");return 2;}
 AsylumSaveData d;if(!AsylumSaveCodec::loadFile(argv[1],&d))return 3;
 ProgressionState p;if(!p.restore(d.progression))return 4;
 if(!std::strcmp(argv[3],"death")||!std::strcmp(argv[3],"cross-death")){
  const bool cross=!std::strcmp(argv[3],"cross-death");
  if(!p.setFlag(11810000)||!p.setFlag(11020001))return 13;
  if(BonfireController().interact(1021960,p)==BonfireController::Result::Capacity)return 14;
  for(uint32_t id:{500u,501u})if(p.quantity(id))p.consume(id,p.quantity(id));
  if(!p.add(500,2)||!p.selectConsumable(500)||!p.enterMap(cross?world_maps::Burg:world_maps::Firelink))return 15;
  auto q=p.snapshot();q.humanity=3;q.human=true;q.souls=2500;q.recovery={};q.recovery_map=q.current_map;
  if(!p.restore(q))return 16;d.progression=p.snapshot();d.checkpoint_valid=true;d.checkpoint_entity=1022960;
  const auto& c=firelink_source::kCheckpoint;d.checkpoint_position={c.x,c.y,c.z};d.checkpoint_yaw=c.yaw;
  if(!AsylumSaveCodec::saveFile(argv[2],d))return 17;
  std::printf("INITIAL DEATH FIXTURE ONLY map=%u checkpoint=1022960 souls=2500 soft=3 Human=1 hard=2 RNG=%u\n",p.currentMap(),p.snapshot().loot_rng);return 0;
 }
 const bool advanced=!std::strcmp(argv[3],"advanced"),reject=!std::strcmp(argv[3],"reject"),single=!std::strcmp(argv[3],"hard-single"),independent=!std::strcmp(argv[3],"independent");
 const uint32_t map=world_maps::checkpointMap(d.checkpoint_entity);if(map!=world_maps::Burg&&map!=world_maps::Firelink)return 5;
 if(!p.enterMap(map)||!p.setFlag(11810000)||!p.setFlag(11020001))return 6;
 const uint32_t bonfire=map==world_maps::Burg?1011962:1021960;
 if(BonfireController().interact(bonfire,p)==BonfireController::Result::Capacity)return 7;
 for(uint32_t id:{500u,501u})if(p.quantity(id))p.consume(id,p.quantity(id));
 if(!reject&&!p.add(single?500:501,single?6:3))return 8;
 if(!p.selectConsumable(reject?201:single?500:501))return 9;
 if((advanced||independent)&&(!p.add(2607,1)||!p.setFlag(257)))return 10;
 auto q=p.snapshot();q.humanity=0;q.human=false;q.recovery={};q.recovery_map=map;
 if(independent){q.kindling[3]=1;bool found=false;for(unsigned i=0;i<q.flags_count;++i)found|=q.flags[i]==11010976;if(!found)q.flags[q.flags_count++]=11010976;}
 // Seven carried charges are source-valid after leaving Firelink (10) and
 // resting at normal Burg without discarding the excess. They are not seven
 // flask items or a reinforcement level. This is initial fixture data only.
 if(map==world_maps::Burg)for(unsigned i=0;i<q.goods_count;++i)if(q.goods[i]==201)q.quantities[i]=7;
 if(!p.restore(q))return 11;d.progression=p.snapshot();
 if(!AsylumSaveCodec::saveFile(argv[2],d))return 12;
 std::printf("INITIAL FIXTURE ONLY map=%u bonfire=%u Humanity=%u hard=%u consumable=%u Human=%u rite=%u Estus=%u/%u levels=%u/%u/%u/%u checkpoint=%u RNG=%u\n",map,bonfire,p.humanity(),p.quantity(p.consumable()),p.consumable(),p.human(),p.flag(257),p.quantity(201),p.estusCapacity(),p.bonfireLevel(1811960),p.bonfireLevel(1811961),p.bonfireLevel(1021960),p.bonfireLevel(1011962),d.checkpoint_entity,p.snapshot().loot_rng);
}
