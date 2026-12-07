// Offline-only source-valid fixture builder and read-only inspector. Never linked to ARM.
#include "gameplay/progression/progression_state.h"
#include "gameplay/combat/equipment_combat.h"
#include <cstdio>
#include <cstring>
using namespace ds::gameplay;
int main(int argc,char**argv){
 if(argc<3)return 2;AsylumSaveData d;if(!AsylumSaveCodec::loadFile(argv[2],&d))return 3;ProgressionState p;if(!p.restore(d.progression))return 4;
 if(argc==5 && !std::strcmp(argv[1],"copy-native-stats")) {
  AsylumSaveData target;if(!AsylumSaveCodec::loadFile(argv[3],&target))return 30;
  ProgressionState q;if(!q.restore(target.progression))return 31;auto snapshot=q.snapshot();snapshot.stats=p.stats();
  if(!q.restore(snapshot))return 32;target.progression=q.snapshot();
  AsylumSaveData existing;
  if(AsylumSaveCodec::loadPrimaryFile(argv[4],&existing)) {
   uint8_t before[AsylumSaveCodec::kMaxEncodedBytes],after[AsylumSaveCodec::kMaxEncodedBytes];
   const auto n=AsylumSaveCodec::encode(existing,before,sizeof before),m=AsylumSaveCodec::encode(target,after,sizeof after);
   if(!n || n!=m || std::memcmp(before,after,n))return 34;
   std::printf("Existing byte-identical initial stat fixture reused without writing %s\n",argv[4]);
  } else if(!AsylumSaveCodec::saveFile(argv[4],target))return 33;
  std::printf("OFFLINE initial stat transfer ONLY from actual native levelup %s: level=%u STR=%u DEX=%u; target world/inventory/flags unchanged; no in-run state writes\n",argv[2],p.stats().level,p.stats().get(Attribute::Strength),p.stats().get(Attribute::Dexterity));return 0;
 }
 if(!std::strcmp(argv[1],"inspect")){
  auto q=p.snapshot();std::printf("{\"version\":%u,\"map\":%u,\"checkpoint\":%u,\"souls\":%u,\"rng\":%u,\"active\":[%u,%u],\"slots\":[",q.version,p.currentMap(),d.checkpoint_entity,p.souls(),q.loot_rng,p.activeHand(false),p.activeHand(true));
  for(unsigned i=0;i<10;++i)std::printf("%s%u",i?",":"",p.equipped(EquipmentSlot(i)));
  std::printf("],\"weight\":%.6f,\"max_load\":%.6f,\"max_hp\":%.6f,\"roll\":%u,\"stats\":[%u",equippedWeight(p),equippedMaxLoad(p),equippedMaxHealth(p),equippedWeightClass(p),q.stats.level);for(auto v:q.stats.values)std::printf(",%u",v);
  std::printf("],\"goods\":[");for(unsigned i=0;i<q.goods_count;++i)std::printf("%s[%u,%u]",i?",":"",q.goods[i],q.quantities[i]);std::puts("]}");return 0;
 }
 if(argc!=4)return 5;
 for(uint32_t id:{201000u,203000u,1456000u,1200000u,2000000u})if(!p.quantity(ItemKind::Weapon,id)&&!p.add(inventoryKey(ItemKind::Weapon,id),id==2000000?30:1))return 6;
 for(uint32_t id:{100u,111u,147u})if((id!=147 || std::strcmp(argv[1],"ring")) && !p.quantity(ItemKind::Accessory,id)&&!p.add(inventoryKey(ItemKind::Accessory,id),1))return 7;
 if(!std::strcmp(argv[1],"naked"))for(unsigned i=4;i<8;++i)if(!p.equip(EquipmentSlot(i),0))return 8;
 if(!std::strcmp(argv[1],"bow")){if(!p.equipHand(false,1200000))return 9;}
 if(!std::strcmp(argv[1],"menu")){
  if(p.addSouls(10000)!=10000)return 10;
  if(!p.setFlag(11810000)||!p.setFlag(11020001)||BonfireController().interact(1021960,p)==BonfireController::Result::Capacity)return 12;
 }
 if(!std::strcmp(argv[1],"map-burg") && !p.enterMap(1001))return 13;
 d.progression=p.snapshot();if(!AsylumSaveCodec::saveFile(argv[3],d))return 11;
 std::printf("INITIAL_ONLY %s: source inventory fixtures (rings100/111 not natural acquisition evidence); no runtime mutation; map=%u checkpoint=%u level=%u STR=%u DEX=%u\n",argv[1],p.currentMap(),d.checkpoint_entity,p.stats().level,p.stats().get(Attribute::Strength),p.stats().get(Attribute::Dexterity));return 0;
}
