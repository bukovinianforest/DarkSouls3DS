#include "gameplay/ai/original_hollow.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/progression/female_merchant.h"
#include "app/app_config.h"
#include "gameplay/testing/female_merchant_input_test.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/npc_guard.h"
#include "gameplay/combat/npc_attack.h"
#include "gameplay/combat/npc_projectiles.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/character_volumes.h"
#include "engine/anim/character.h"
#include "runtime/player_session.h"
#include <cstdio>
#include <string>
#include <set>
#include <cmath>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
static int clipIndex(const CharacterData& c,uint32_t id){for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==id)return int(i);return -1;}
#include "source_encounter_fixture.inc"
static void progression() {
 ProgressionState p;p.newGame(7);CHECK(p.initializeKnightEquipment());CHECK(p.enterMap(1002));
 unsigned reward=0;std::set<uint32_t> keys;
 for(const auto& n:firelink_encounter::kNpcs) {
  CHECK(keys.insert(n.key).second);CHECK(sourceNpcVariant(n.key)&&sourceNpcVariant(n.key)->npc==n.profile.npc);
  CHECK(p.defeatEnemy(n.key)==n.souls);CHECK(p.defeatEnemy(n.key)==0);reward+=n.souls;
 }
 CHECK(p.souls()==reward);const auto before=p.souls();CHECK(p.loseSouls({-35,-33,0}));
 CHECK(p.recoverSouls()==before);CHECK(p.recoverSouls()==0);
 p.resetEnemyDefeats();for(const auto& n:firelink_encounter::kNpcs)CHECK(!p.enemyDefeated(n.key));
 FemaleMerchant merchant;CHECK(merchant.open(p));CHECK(merchant.state()==27);
 CHECK(!merchant.advance(p,0));CHECK(!p.flag(71000030));
 CHECK(merchant.advance(p,1));CHECK(p.flag(71000030)&&p.flag(11026103));
 CHECK(merchant.choose(0));CHECK(merchant.stage()==FemaleMerchant::Stage::Shop);
 merchant.page(-1);CHECK(merchant.page()==6);merchant.page(1);CHECK(merchant.page()==0);
 CHECK(merchant.choose(0));CHECK(merchant.stage()==FemaleMerchant::Stage::Confirm);merchant.back();merchant.back();
 merchant.close();CHECK(merchant.open(p));CHECK(merchant.state()==14);merchant.close();
 ProgressionState poor;poor.newGame();CHECK(poor.enterMap(1002));
 const auto snapshot=poor.snapshot();CHECK(FemaleMerchant::buy(0,poor)==FemaleMerchant::Purchase::NoSouls);
 CHECK(poor.souls()==snapshot.souls && poor.quantity(270)==0);
 p.addSouls(100000);const auto souls=p.souls(),quantity=p.quantity(270);
 CHECK(FemaleMerchant::buy(0,p)==FemaleMerchant::Purchase::Bought);CHECK(p.souls()==souls-300);CHECK(p.quantity(270)==quantity+1);
 for(unsigned i=0;i<4;++i){CHECK(FemaleMerchant::remaining(7,p)==4-i);CHECK(FemaleMerchant::buy(7,p)==FemaleMerchant::Purchase::Bought);}
 CHECK(!FemaleMerchant::remaining(7,p));CHECK(p.flag(11017190));
 const auto after=p.souls();CHECK(FemaleMerchant::buy(7,p)==FemaleMerchant::Purchase::SoldOut);CHECK(p.souls()==after);
 CHECK(FemaleMerchant::buy(11,p)==FemaleMerchant::Purchase::Bought);CHECK(!FemaleMerchant::remaining(11,p));CHECK(p.flag(11027020));
 AsylumSaveData save{};save.progression=p.snapshot();unsigned char bytes[AsylumSaveCodec::kMaxEncodedBytes];
 auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(size>0);AsylumSaveData loaded{};
 CHECK(AsylumSaveCodec::decode(bytes,size,&loaded));ProgressionState restored;CHECK(restored.restore(loaded.progression));
 CHECK(restored.souls()==p.souls());CHECK(restored.quantity(312)==4);CHECK(FemaleMerchant::remaining(7,restored)==0);
 CHECK(FemaleMerchant::remaining(11,restored)==0);CHECK(FemaleMerchant::remaining(0,restored)==UINT32_MAX);
 CHECK(restored.enterMap(1001));CHECK(FemaleMerchant::buy(0,restored)==FemaleMerchant::Purchase::Invalid);
 auto full=p.snapshot();while(full.goods_count<ProgressionState::kMaxGoods){unsigned i=full.goods_count++;full.goods[i]=800000+i;full.quantities[i]=1;}
 CHECK(p.restore(full));const auto full_souls=p.souls();CHECK(FemaleMerchant::buy(1,p)==FemaleMerchant::Purchase::Capacity);CHECK(p.souls()==full_souls);
 ds::app::Config config;CHECK(!ds::app::allowFreeCameraToggle(config));config.dev_free_camera=true;CHECK(ds::app::allowFreeCameraToggle(config));config.game=false;CHECK(!ds::app::allowFreeCameraToggle(config));
}
int main(int argc,char**argv) {
 if(argc==4 && !std::strcmp(argv[1],"--fixture")) {
  AsylumSaveData save{};if(!AsylumSaveCodec::loadPrimaryFile(argv[2],&save))return 3;
  ProgressionState state;if(!state.restore(save.progression) || !state.enterMap(1002))return 4;
  // Explicit isolated initial currency; the runtime must still buy via A and
  // deduct all 300 souls. Never write this fixture back to the source save.
  if(state.souls()<300)state.addSouls(300-state.souls());
  save.progression=state.snapshot();save.checkpoint_valid=true;save.checkpoint_entity=1022960;
  const auto& source=firelink_source::kCheckpoint;save.checkpoint_position={source.x,source.y,source.z};save.checkpoint_yaw=source.yaw;
  return AsylumSaveCodec::saveFile(argv[3],save)?0:5;
 }
 if(argc!=2)return 2;progression();
 for(const auto& npc:firelink_encounter::kNpcs)sourceActor(argv[1],npc,"m10_02_00_00");
 std::printf("Firelink encounter/merchant: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
