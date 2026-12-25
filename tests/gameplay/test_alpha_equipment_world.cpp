#include "engine/anim/composite_character.h"
#include "gameplay/character/player_items.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/female_merchant.h"
#include "gameplay/progression/solaire_state.h"
#include "gameplay/progression/world_object_action.h"
#include "engine/anim/pose.h"
#include "ui/ui_catalog.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::abort();}}while(0)
struct Floor final:WorldCollision {
 bool valid()const override{return true;}
 bool raycast(const Vec3& p,const Vec3& d,float distance,SurfaceHit* h)const override {
  if(d.y>=0 || p.y<0 || -p.y/d.y>distance)return false;
  h->distance=-p.y/d.y;h->point=p+d*h->distance;h->normal={0,1,0};h->part=0;return true;
 }
 int resolveCapsule(Vec3* p,float,float)const override{if(p->y<0){p->y=0;return 1;}return 0;}
};
static std::vector<uint8_t> encoded(const ProgressionState& p) {
 AsylumSaveData d;d.progression=p.snapshot();std::vector<uint8_t> b(AsylumSaveCodec::kMaxEncodedBytes);
 const auto n=AsylumSaveCodec::encode(d,b.data(),b.size());CHECK(n);b.resize(n);return b;
}
static ProgressionState reload(const ProgressionState& p) {
 auto b=encoded(p);AsylumSaveData d;CHECK(AsylumSaveCodec::decode(b.data(),b.size(),&d));
 ProgressionState q;CHECK(q.restore(d.progression));return q;
}
static void resource(const CharacterData& c) {
 int clip=-1;for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==7501)clip=int(i);CHECK(clip>=0);
 bool event=false;const auto& a=c.anims[clip];for(unsigned i=0;i<a.event_count;++i) {
  const auto& e=characterClipEvents(c,uint32_t(clip))[i];if(e.type==65){CHECK(std::fabs(e.start-player_source::kSoulConsumeTime)<.00001f);event=true;}
 }CHECK(event);
 Floor floor;CharacterController player;player.setStart({},0,&floor);
 ProgressionState p;p.newGame();CHECK(p.initializeKnightEquipment());CHECK(p.add(401,2)&&p.add(400,1));
 SoulItemUse use;CharacterController::ActionClip action;action.clip_id=7501;action.duration=a.duration;
 CHECK(use.configure(action,player_source::kSoulConsumeTime));CHECK(p.selectConsumable(401));
 auto step=[&](unsigned n){for(unsigned i=0;i<n;++i){player.update({},0,1.f/60,&floor);use.updateItem(1.f/60,player,p);}};
 CHECK(use.begin(player,p,401));step(100);CHECK(p.quantity(401)==2&&p.souls()==0);
 CHECK(player.damage(10));step(1);CHECK(!use.active()&&p.quantity(401)==2);step(120);
 CHECK(use.begin(player,p,401));CHECK(p.selectConsumable(400));step(113);CHECK(p.quantity(401)==2);
 step(2);CHECK(p.quantity(401)==1&&p.quantity(400)==1&&p.souls()==400);
 CHECK(player.damage(1000));step(2);CHECK(!use.active()&&p.souls()==400&&p.quantity(401)==1);
 CHECK(p.selectConsumable(401));p=reload(p);CHECK(p.consumable()==401&&p.souls()==400&&p.quantity(401)==1);
 player.setStart({},0,&floor);CHECK(use.begin(player,p,401));step(300);CHECK(p.souls()==800&&!p.quantity(401));
 CHECK(!use.begin(player,p,401));CHECK(p.add(401,1));p.addSouls(ProgressionState::kMaxSouls);
 auto before=encoded(p);CHECK(!use.begin(player,p,401)&&encoded(p)==before);
 puts("Large Soul401: real7501/TAE65, captured item, interruption/once/capacity/save PASS");
}
static void equipment(const CharacterData& c) {
 ProgressionState p;p.newGame();CHECK(p.initializeKnightEquipment());
 for(uint32_t id:{206000u,1472000u,1401000u,200000u,1406000u,1410000u}) {
  const auto* w=supportedEquipment(id);CHECK(w);CHECK(p.add(inventoryKey(ItemKind::Weapon,id),1));
  const auto slot=w->left?EquipmentSlot::LeftHand2:EquipmentSlot::RightHand2;
  const float before=equippedWeight(p);CHECK(p.equip(slot,id));CHECK(std::fabs(equippedWeight(p)-before-w->weight)<.001f);
  CHECK(p.activateHand(w->left,1));CHECK(reload(p).equipped(slot)==id);
  unsigned batches=0;int bone=-1;
  for(unsigned i=0;i<c.bone_count;++i)if(!std::strcmp(c.bones[i].name,w->left?"L_Weapon":"R_Weapon"))bone=int(i);
  CHECK(bone>=0);
  for(unsigned i=0;i<c.batch_count;++i)if(c.materials[c.batches[i].material].reserved==w->display_bit+1) {
   ++batches;CHECK(c.batches[i].index_count&&c.batches[i].palette_count==1&&c.batches[i].palette[0]==bone);
  }CHECK(batches);
  const auto* info=ds::ui::gameItemCatalog().find({ds::ui::ItemSpace::Weapon,id});CHECK(info&&(info->caps&ds::ui::kCapEquip));
  if(w->left) {CombatSettings settings;applyKnightGuard(id,&settings,p.stats());CHECK(settings.source_guard_motion==w->guard_motion&&settings.source_guard_level==w->guard_level);}
  else {
   char name[16];std::snprintf(name,sizeof(name),"WP_A_%04u",w->model);int volume=-1;
   for(unsigned i=0;i<c.hit_volume_count;++i)if(!std::strcmp(c.hit_volumes[i].name,name))volume=int(i);
   CHECK(volume>=0&&c.hit_volumes[volume].bone==bone);
   for(bool two:{false,true}) {
    const auto id_clip=equippedKnightAttackClip(id,false,0,false,two);int clip=-1;
    for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==id_clip)clip=int(i);CHECK(clip>=0);
    CHECK(equippedKnightAttack(id,id_clip,p.stats(),two).supported);
    std::vector<Mat34> a(c.bone_count),b(c.bone_count),skin(c.bone_count);
    evaluatePose(c,clip,0,a.data(),skin.data());evaluatePose(c,clip,.4f,b.data(),skin.data());float delta=0;
    for(unsigned j=0;j<3;++j)for(unsigned k=0;k<4;++k)delta+=std::fabs(a[bone].m[j][k]-b[bone].m[j][k]);CHECK(delta>.001f);
   }
  }
  printf("source item%u bit%u batches%u bone%d own/equip/1H-2H-or-guard/save PASS\n",id,w->display_bit,batches,bone);
  CHECK(p.equip(slot,0));
 }
 for(uint32_t id:{370000u,371000u,372000u,373000u}){CHECK(p.add(inventoryKey(ItemKind::Protector,id),1));CHECK(!p.equip(EquipmentSlot::Head,id));}
}
static void transactions() {
 ProgressionState p;p.newGame();CHECK(p.initializeKnightEquipment());CHECK(p.enterMap(1002));p.addSouls(10000);
 auto before=encoded(p);FemaleMerchant merchant;CHECK(merchant.open(p));merchant.close();CHECK(encoded(p)==before);
 auto poor=p;auto snapshot=poor.snapshot();snapshot.souls=0;CHECK(poor.restore(snapshot));before=encoded(poor);
 CHECK(FemaleMerchant::buy(0,poor)==FemaleMerchant::Purchase::NoSouls&&encoded(poor)==before);
 auto full=p;while(full.add(900000u+full.snapshot().goods_count,1)){}before=encoded(full);
 CHECK(FemaleMerchant::buy(0,full)==FemaleMerchant::Purchase::Capacity&&encoded(full)==before);
 auto flags=p;for(unsigned i=0;i<ProgressionState::kMaxFlags+1;++i)flags.setFlag(900000000u+i);before=encoded(flags);
 CHECK(FemaleMerchant::buy(7,flags)==FemaleMerchant::Purchase::Capacity&&encoded(flags)==before);
 for(unsigned i=0;i<FemaleMerchant::kItems;++i) {
  const auto& row=firelink_encounter::kShop[i];const ds::ui::ItemSpace spaces[]={ds::ui::ItemSpace::Weapon,ds::ui::ItemSpace::Armor,ds::ui::ItemSpace::Ring,ds::ui::ItemSpace::Goods};
  const auto* info=ds::ui::gameItemCatalog().find({spaces[row.category],row.item});CHECK(info&&info->name);
  if(!info->caps)CHECK(ds::ui::alphaItemLimitation(info->item));
 }
 CHECK(FemaleMerchant::buy(0,p)==FemaleMerchant::Purchase::Bought&&p.souls()==9700&&p.quantity(270)==1);
 CHECK(!ds::ui::gameItemCatalog().find(ds::ui::goods(270))->caps);p=reload(p);CHECK(p.quantity(270)==1&&p.souls()==9700);
 ProgressionState dead;dead.newGame();CHECK(dead.enterMap(1001));CHECK(dead.setFlag(1005)&&dead.setFlag(50006000)&&dead.setFlag(50000000));CHECK(dead.add(100,1));
 CHECK(dead.ensureSolaireTreasure());CHECK(dead.enemyLootCount()==4);auto blocked=dead;while(blocked.add(900000u+blocked.snapshot().goods_count,1)){}before=encoded(blocked);
 CHECK(!blocked.collectEnemyLoot(0)&&encoded(blocked)==before);dead=reload(dead);CHECK(dead.collectEnemyLoot(0));
 CHECK(dead.quantity(100)==1&&dead.quantity(500)==2&&dead.quantity(ItemKind::Weapon,206000)==1&&dead.quantity(ItemKind::Weapon,1472000)==1);
 dead=reload(dead);dead.resetEnemyDefeats();CHECK(dead.ensureSolaireTreasure());CHECK(!dead.enemyLootCount()&&dead.quantity(500)==2);
 puts("merchant/catalog and partial source corpse: capacity/cancel/once/save PASS");
}
int main(int argc,char**argv) {
 CHECK(argc==2);const std::string path=std::string(argv[1])+"/maps/m10_01_00_00/chars/c0000/c0000.dsa";
 CharacterData data;CHECK(loadCharacter(path.c_str(),&data)==LoadError::None);
 const std::string pack=std::string(argv[1])+"/maps/m10_01_00_00/chars/c0000/wp_a23.dsa";CharacterData sword;CHECK(loadCharacter(pack.c_str(),&sword)==LoadError::None);
 const CharacterData* parts[]={&sword};CompositeCharacter view;CHECK(view.build(data,parts,1)==LoadError::None);
 resource(view.view());equipment(view.view());transactions();view.reset();freeCharacter(&sword);freeCharacter(&data);
 puts("alpha equipment/world focused PASS");
}
