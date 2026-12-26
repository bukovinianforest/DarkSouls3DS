#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/evil_eye.h"
#include "gameplay/character/player_appearance.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"
#include "ui/ui_catalog.h"
#include "gameplay/testing/equipment_input.h"
#include "gameplay/testing/queued_button_tap.h"
#include "gameplay/core/fixed_step.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
using namespace ds::gameplay;
unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
bool near(float a,float b,float e=.001f){return std::fabs(a-b)<e;}
static void menuSchedules(){
 for(unsigned schedule=0;schedule<7;++schedule){
  ProgressionState state;CHECK(state.initializeKnightEquipment());
  for(auto id:{201000u,1456000u})CHECK(state.add(inventoryKey(ItemKind::Weapon,id),1));
  for(auto id:{100u,111u,147u})CHECK(state.add(inventoryKey(ItemKind::Accessory,id),1));
  const auto inventory=state.snapshot();
  ds::ui::DualScreenUI ui;CHECK(ui.initialize());ds::ui::UiInputMapper mapper;ds::gameplay::EquipmentInput driver;QueuedButtonTap queue;FixedStep fixed;
  uint32_t pending=0,active=0;unsigned steps=0,transactions=0;
  for(unsigned frame=0;frame<10000&&!driver.complete()&&!driver.failed();++frame){
   float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:frame%3==0?1.f/60:frame%3==1?1.f/30:1.f/20;
   if(schedule>=4&&frame%31==30)dt=schedule==4?.1f:schedule==5?.2f:.8f;
   if(pending&&!active)active=pending;const uint32_t key=active;auto edge=queue.tick(pending!=0,false);pending=0;
   ui.update(mapper.map(edge.down?key:0,edge.held?key:0,key==ds::ui::hid::kTouch?150:-1,key==ds::ui::hid::kTouch?219:-1,dt),dt);
   if(edge.up)active=0;
   for(auto action=ui.consumeAction();action.type!=ds::ui::UIActionType::None;action=ui.consumeAction()){
    using ds::ui::UIActionType;
    CHECK(action.slot<10);
    if(action.type==UIActionType::ActivateHandSlot)CHECK(state.activateHand(action.slot>=2,action.slot%2));
    else if(action.type==UIActionType::EquipItem||action.type==UIActionType::UnequipItem)CHECK(state.equip(EquipmentSlot(action.slot),action.type==UIActionType::UnequipItem?0:action.item.id));
    else CHECK(false);++transactions;
   }
   ds::ui::InventorySnapshot inv;ds::ui::inventoryFromProgression(state,&inv);ui.setInventory(inv);ui.setEquipment(ds::ui::equipmentFromProgression(state));
   const unsigned count=fixed.advance(dt);
   for(unsigned k=0;k<count;++k){auto input=driver.tick(78,FixedStep::kStep,ui.model(),state,true);if(input.key)pending=input.key;++steps;}
  }
  CHECK(driver.complete()&&!driver.failed());CHECK(queue.rejected()==0);CHECK(state.weapon()==201000&&state.shield()==1456000);CHECK(state.equipped(EquipmentSlot::Ring1)==100&&state.equipped(EquipmentSlot::Ring2)==111);
  CHECK(state.quantity(ItemKind::Weapon,201000)==1);CHECK(state.snapshot().goods_count==inventory.goods_count);CHECK(near(equippedWeight(state),37));CHECK(near(equippedMaxLoad(state),75));
  std::printf("equipment UI synthetic owner schedule=%u fixed_steps=%u transactions=%u source_slots=10 complete=%u rejected=%u\n",schedule,steps,transactions,driver.complete(),queue.rejected());ui.shutdown();
 }
}

// A stage-1 class weapon in right hand 2 survives the save codec; snapshot v17, no version bump.
static void saveRoundTripClassWeapon(){
 ProgressionState p;CHECK(p.initializeKnightEquipment());
 CHECK(p.add(inventoryKey(ItemKind::Weapon,100000),1));CHECK(p.equip(EquipmentSlot::RightHand2,100000));CHECK(p.activateHand(false,1));
 CHECK(p.weapon()==100000);const auto snapshot=p.snapshot();CHECK(snapshot.version==ProgressionState::Snapshot().version);
 AsylumSaveData data;data.progression=snapshot;unsigned char bytes[AsylumSaveCodec::kMaxEncodedBytes];uint32_t used=0;
 CHECK((used=AsylumSaveCodec::encode(data,bytes,sizeof bytes)));
 AsylumSaveData loaded;CHECK(AsylumSaveCodec::decode(bytes,used,&loaded));CHECK(loaded.progression.version==ProgressionState::Snapshot().version);
 ProgressionState q;CHECK(q.restore(loaded.progression));
 CHECK(q.equipped(EquipmentSlot::RightHand2)==100000&&q.activeHand(false)==1&&q.weapon()==100000);
 CHECK(q.equipped(EquipmentSlot::RightHand1)==p.equipped(EquipmentSlot::RightHand1)&&q.shield()==p.shield());
 CHECK(near(equippedWeight(q),equippedWeight(p)));
}

// Rings with a rule of the engine instead of numbers: EquipParamAccessory 117, 124, 128, 138.
static void ringsWithRules(){
 ProgressionState p;CHECK(p.initializeKnightEquipment());
 for(auto id:{117u,123u,124u,128u,138u})CHECK(p.add(inventoryKey(ItemKind::Accessory,id),1));
 // 117: throwCondition 5, SpEffect 38 (every attack rate 1.3) while a throw lasts.
 CHECK(equippedCriticalRate(p)==1);CHECK(p.equip(EquipmentSlot::Ring2,117));CHECK(near(equippedCriticalRate(p),1.3f));
 // 124: sightSearchEnemyCut 70; it makes no difference to the ears, nor 123 to the eyes.
 CHECK(equippedSight(p)==1 && equippedNoise(p)==1.5f);
 CHECK(p.equip(EquipmentSlot::Ring1,124));CHECK(near(equippedSight(p),.3f) && equippedNoise(p)==1.5f);
 CHECK(p.equip(EquipmentSlot::Ring1,123));CHECK(equippedSight(p)==1 && equippedNoise(p)<1.5f);
 // 128: stateInfo 115, only below a quarter of the load; the walk's class stays.
 CHECK(p.equip(EquipmentSlot::Ring1,128));CHECK(equippedWeightClass(p)==3 && equippedRollClass(p)==3);
 for(auto slot:{EquipmentSlot::Head,EquipmentSlot::Chest,EquipmentSlot::Hands,EquipmentSlot::Legs})CHECK(p.equip(slot,0));
 CHECK(equippedWeightClass(p)==1 && equippedRollClass(p)==kNimbleRollClass);
 CHECK(p.equip(EquipmentSlot::Ring1,138));CHECK(equippedRollClass(p)==1);
 CHECK(loadout_source::ring(138)->effect==2200 && loadout_source::ring(138)->supported);
 // 142: state 199 (native 0x32D6F0): +30 HP for every death processed while the player lives, with the ring or the drain window.
 {EvilEye eye;DeathWatch w;
  CHECK(loadout_source::ring(142)->effect==2240 && loadout_source::ring(142)->supported && loadout_source::kEvilEyeHeal==30.f);
  CHECK(p.add(inventoryKey(ItemKind::Accessory,142),1));CHECK(p.equip(EquipmentSlot::Ring1,0));CHECK(p.equip(EquipmentSlot::Ring2,0));
  CHECK(!eye.active(p) && eye.deaths(p,3,true)==0);
  CHECK(p.equip(EquipmentSlot::Ring2,142));CHECK(eye.active(p) && eye.deaths(p,1,true)==30.f && eye.deaths(p,3,true)==90.f);
  CHECK(eye.deaths(p,1,false)==0 && eye.deaths(p,0,true)==0);
  // a drain weapon (6720 450000 +7, 6990 703000 +5, 6730 856000 +10; the HP come from ailment_source::kBlows) opens the state and keeps state 199 for 0.5 s without the ring
  CHECK(p.equip(EquipmentSlot::Ring2,0));CHECK(!eye.hit(1100000) && !eye.active(p));
  CHECK(eye.hit(450203) && eye.hit(703000) && eye.hit(856100) && eye.hit(857000));
  for(const auto& d:loadout_source::kEyeDrains){const auto* b=ailment_source::blow(d.weapon);CHECK(b && float(b->own_hp)==d.heal);} // the HP are the ailment table's
  CHECK(eye.active(p) && eye.deaths(p,1,true)==30.f);
  for(unsigned i=0;i<14;++i)eye.update(1.f/30);CHECK(eye.active(p));  // 0.467 s
  eye.update(1.f/30);eye.update(1.f/30);CHECK(!eye.active(p) && eye.deaths(p,1,true)==0);
  // a character counts once, when it goes from alive to dead; one never seen alive (dead from the save) does not
  CHECK(!w.observe(false) && w.observe(true) && !w.observe(true) && !w.observe(true) && !w.observe(false) && w.observe(true));
  DeathWatch loaded;CHECK(!loaded.observe(true) && !loaded.observe(true));}
 // 119: SpEffect 2080 bowDistRate 65 (native 0x402D80 / 0x4296C0): Bullet.dist x (weapon factor + 0.65), added not multiplied.
 CHECK(loadout_source::ring(119)->effect==2080 && loadout_source::ring(119)->supported);
 CHECK(p.add(inventoryKey(ItemKind::Accessory,119),1));CHECK(p.equip(EquipmentSlot::Ring1,0));
 CHECK(equippedBowRange(p,1.f)==1.f && equippedBowRange(p,1.2f)==1.2f);
 CHECK(p.equip(EquipmentSlot::Ring2,119));CHECK(near(equippedBowRange(p,1.f),1.65f) && near(equippedBowRange(p,1.2f),1.85f));
 CHECK(p.equip(EquipmentSlot::Ring2,0));CHECK(p.equip(EquipmentSlot::Ring1,119));CHECK(near(equippedBowRange(p,1.f),1.65f));
}

int main(int argc,char**argv){
 menuSchedules();saveRoundTripClassWeapon();ringsWithRules();
 ProgressionState p;CHECK(p.initializeKnightEquipment());const auto inventory=p.snapshot();
 CHECK(near(equippedWeight(p),31));CHECK(equippedWeightClass(p)==3);
 CHECK(p.equip(EquipmentSlot::Head,0));CHECK(near(equippedWeight(p),26.8));
 CHECK(!p.equip(EquipmentSlot::Head,391000));CHECK(p.equip(EquipmentSlot::Head,390000));
 CHECK(!p.equip(EquipmentSlot::RightHand2,202000));CHECK(p.add(inventoryKey(ItemKind::Weapon,202000),1));
 CHECK(p.equip(EquipmentSlot::RightHand2,202000));CHECK(near(equippedWeight(p),34));
 CHECK(!p.consume(inventoryKey(ItemKind::Weapon,202000),1));
 CHECK(p.equip(EquipmentSlot::RightHand2,0));CHECK(p.consume(inventoryKey(ItemKind::Weapon,202000),1));
 CHECK(!p.equip(EquipmentSlot::LeftHand2,202000));CHECK(!p.equip(EquipmentSlot(99),0));
 CHECK(p.add(inventoryKey(ItemKind::Weapon,201000),1));CHECK(p.equip(EquipmentSlot::RightHand2,201000));
 CHECK(p.activateHand(false,1));CHECK(p.weapon()==201000);CHECK(p.equipped(EquipmentSlot::RightHand1)==202000);
 CHECK(!p.activateHand(false,2));CHECK(p.activateHand(false,0));
 CHECK(p.add(inventoryKey(ItemKind::Accessory,100),1));CHECK(p.add(inventoryKey(ItemKind::Accessory,111),1));CHECK(p.add(inventoryKey(ItemKind::Accessory,147),1));
 CHECK(p.equip(EquipmentSlot::Ring1,100));CHECK(near(equippedMaxLoad(p),p.stats().maxEquipLoad()*1.5));CHECK(equippedWeightClass(p)==2);
 CHECK(!p.equip(EquipmentSlot::Ring2,100));CHECK(p.equip(EquipmentSlot::Ring2,111));CHECK(near(equippedMaxHealth(p),p.stats().maxHealth()*1.05));
 CHECK(p.equip(EquipmentSlot::Ring1,147));CombatSettings a,b;applyKnightArmor(p,&a,1);applyKnightArmor(p,&b,.2f);
 CHECK(near(b.source_defense[0],a.source_defense[0]*1.5));CHECK(near(b.source_defense[4],a.source_defense[4]*1.5));
 applyKnightArmor(p,&b,.20001f);CHECK(near(b.source_defense[0],a.source_defense[0]));
 CHECK(p.equip(EquipmentSlot::Ring1,0));applyKnightArmor(p,&b,.1f);CHECK(near(a.source_defense[0],b.source_defense[0]));
 CHECK(!p.equip(EquipmentSlot::Ring1,126));CHECK(p.equip(EquipmentSlot::Chest,0));applyKnightArmor(p,&b);
 for(unsigned i=0;i<7;++i)CHECK(a.source_defense[i]>0);CHECK(b.source_defense[0]<a.source_defense[0]);CHECK(b.poise_max<a.poise_max);
 CharacterController controller;CHECK(controller.setResourceMaximums(100,95));const float initial=controller.health();
 CHECK(controller.setResourceMaximums(equippedMaxHealth(p),95,true));CHECK(near(controller.health(),initial));
 CHECK(controller.setResourceMaximums(100,95,true));CHECK(near(controller.health(),100));
 // Synthetic attributes exercise native curve branches; not a legal low-STR Knight initial fixture.
 CharacterStats weak;weak.values[unsigned(Attribute::Strength)]=4;weak.values[unsigned(Attribute::Dexterity)]=4;
 auto low=equippedKnightAttack(202000,233000,weak),normal=equippedKnightAttack(202000,233000,p.stats());
 CHECK(low.supported&&normal.supported&&low.source_physical<normal.source_physical);
 const auto two=equippedKnightAttack(202000,234000,p.stats(),true);CHECK(two.supported&&two.source_physical>normal.source_physical);
 for(unsigned i=0;i<4;++i)CHECK(p.equip(EquipmentSlot(i+4),0));CHECK(equippedWeightClass(p)==1);
 auto mask=equipmentDisplayMask(p);const auto human=playerAppearanceMask(mask,true),hollow=playerAppearanceMask(mask,false);
 CHECK((human&player_body_source::kBodyBits)!=(hollow&player_body_source::kBodyBits));
 CHECK(p.equip(EquipmentSlot::Chest,391000));const auto clothed=playerAppearanceMask(equipmentDisplayMask(p),true);
 CHECK(clothed&(1u<<1));CHECK(!(clothed&(1u<<8)));CHECK(!(clothed&(1u<<11))); // the naked torso, and invisibleFlag40
 // Full source inventory, flags, RNG and stable slot identity survive codec roundtrips.
 p.addSouls(1234);p.setFlag(11810000);p.enterMap(1001);CHECK(p.activateHand(false,1));
 AsylumSaveData data;data.progression=p.snapshot();unsigned char bytes[AsylumSaveCodec::kMaxEncodedBytes];uint32_t used=0;
 CHECK((used=AsylumSaveCodec::encode(data,bytes,sizeof bytes)));CHECK(bytes[4]==AsylumSaveCodec::kVersion);
 for(unsigned n=0;n<40;++n){AsylumSaveData loaded;CHECK(AsylumSaveCodec::decode(bytes,used,&loaded));ProgressionState q;CHECK(q.restore(loaded.progression));
  CHECK(q.weapon()==p.weapon()&&q.shield()==p.shield());CHECK(q.equipped(EquipmentSlot::Ring2)==111);CHECK(q.snapshot().loot_rng==p.snapshot().loot_rng);CHECK(q.souls()==1234&&q.flag(11810000));
  CHECK((used=AsylumSaveCodec::encode(loaded,bytes,sizeof bytes)));}
 auto invalid=p.snapshot();invalid.active_right=3;ProgressionState q;CHECK(!q.restore(invalid));invalid=p.snapshot();invalid.rings[0]=invalid.rings[1]=147;CHECK(!q.restore(invalid));
 invalid=p.snapshot();invalid.weapon2=310000;CHECK(!q.restore(invalid));
 if(argc>1){AsylumSaveData legacy;CHECK(AsylumSaveCodec::loadFile(argv[1],&legacy));CHECK(q.restore(legacy.progression));CHECK(q.activeHand(false)==0);CHECK(q.equipped(EquipmentSlot::Ring1)==0);CHECK(q.equipped(EquipmentSlot::Chest)==391000);}
 auto ui=ds::ui::equipmentFromProgression(p);CHECK(ui.slots[1].supported&&ui.slots[9].supported);CHECK(ui.active_right==1);CHECK(ui.details[0][0]);
 ProgressionState preview=p;CHECK(preview.equip(EquipmentSlot::Chest,0));ds::ui::equipmentDetails(&ui,p,&preview);CHECK(std::strstr(ui.details[0],"Load"));
 // Conditional defense uses absolute live HP for each proposed maximum, just
 // like the equipment transaction (Tiny removal must not retain its threshold).
 CHECK(p.equip(EquipmentSlot::Ring1,147));
 preview=p;CHECK(preview.equip(EquipmentSlot::Ring2,0));
 CombatSettings before,after;
 applyKnightArmor(p,&before,20.5f/equippedMaxHealth(p));
 applyKnightArmor(preview,&after,20.5f/equippedMaxHealth(preview));
 char defense[64];std::snprintf(defense,sizeof(defense),"DEF %.0f>%.0f",before.source_defense[0],after.source_defense[0]);
 ds::ui::equipmentDetails(&ui,p,&preview,false,20.5f);CHECK(std::strstr(ui.details[1],defense));CHECK(before.source_defense[0]>after.source_defense[0]);
 preview=p;CHECK(preview.equip(EquipmentSlot::Ring1,0));
 applyKnightArmor(p,&before,.1f);applyKnightArmor(preview,&after,.1f);
 std::snprintf(defense,sizeof(defense),"DEF %.0f>%.0f",before.source_defense[0],after.source_defense[0]);
 ds::ui::equipmentDetails(&ui,p,&preview,false,10.5f);CHECK(std::strstr(ui.details[1],defense));
 ds::ui::DualScreenUI menu;CHECK(menu.initialize());menu.setInventory({});menu.setEquipment(ui);menu.shutdown();
 std::printf("loadout: %u checks, %u failures; envelope13 bytes=%u\n",checks,failures,used);return failures?1:0;
}
