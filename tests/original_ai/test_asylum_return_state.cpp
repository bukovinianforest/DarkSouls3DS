#include "gameplay/progression/optional_encounters.h"
#include "gameplay/progression/black_knights.h"
#include "gameplay/progression/npc_loot_source.h"
#include "gameplay/combat/npc_source.h"
#include <cassert>
#include <cstdio>
#include <cmath>
using namespace ds::gameplay;
static void returnState(ProgressionState& p,unsigned seed) {
 p.newGame(seed);assert(p.initializeKnightEquipment());assert(p.enterMap(1801));
 assert(p.setFlag(11810000));assert(p.setFlag(11020001));
}
int main() {
 const auto* burg=sourceNpcVariant(1010350);assert(burg && burg->hp==497 && burg->stamina==160 && burg->defense[0]==128);
 assert(sourceNpcAttack(279000,1010350)->physical==261.25f);
 for(const auto& n:asylum_return_source::kNpcs) {
  assert(sourceNpcVariant(n.key)==&n.profile && sourceEnemyLootMap(n.key)==1801);
  assert(sourceNpcAttack(279000,n.key)->physical==380 && !sourceNpcAttack(250000,n.key));
  assert(optionalAttackMotionBody(n.key).radius==n.radius);
  assert(n.profile.hp==745 && n.profile.stamina==272 && std::fabs(n.profile.defense[0]-314.88f)<.001f);
  ProgressionState first;first.newGame(7);assert(first.initializeKnightEquipment());
  const auto rng=first.snapshot().loot_rng,revision=first.revision();
  assert(first.defeatEnemy(n.key)==0 && first.revision()==revision && first.snapshot().loot_rng==rng);
  assert(first.setFlag(11810000));assert(firstAsylumDeparturePending(first));
  assert(first.defeatEnemy(n.key)==0 && !first.enemyDefeated(n.key));
 }
 unsigned none=0,sword=0,shield=0;
 for(unsigned seed=1;seed<=128;++seed) {
  ProgressionState p;returnState(p,seed*0x9e3779b9u);
  unsigned chunks=0;
  for(const auto& n:asylum_return_source::kNpcs) {
   const auto* unique=black_knights::byKey(n.key);assert(unique);
   assert(p.defeatEnemy(n.key)==1200);assert(p.flag(unique->defeat_flag) && p.enemyDefeated(n.key));
   assert(p.quantity(1060)==++chunks && p.enemyLootCount()==0);
   const auto rng=p.snapshot().loot_rng,rev=p.revision();
   assert(p.defeatEnemy(n.key)==0 && p.snapshot().loot_rng==rng && p.revision()==rev);
   p.resetEnemyDefeats();assert(p.enemyDefeated(n.key));
  }
  assert(p.souls()==2400 && p.quantity(1060)==2);
  const unsigned swords=p.quantity(ItemKind::Weapon,310000),shields=p.quantity(ItemKind::Weapon,1474000);
  sword+=swords;shield+=shields;none+=2-swords-shields;
  AsylumSaveData saved;saved.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
  const auto size=AsylumSaveCodec::encode(saved,bytes,sizeof(bytes));assert(size);
  AsylumSaveData decoded;assert(AsylumSaveCodec::decode(bytes,size,&decoded));ProgressionState restored;assert(restored.restore(decoded.progression));
  assert(restored.enterMap(1001));assert(restored.enterMap(1801));
  for(const auto& n:asylum_return_source::kNpcs)assert(restored.enemyDefeated(n.key) && restored.defeatEnemy(n.key)==0);
  assert(restored.quantity(1060)==2 && restored.souls()==2400 && restored.snapshot().loot_rng==p.snapshot().loot_rng);
 }
 assert(none && sword && shield);
 ProgressionState full;returnState(full,7);
 for(unsigned i=0;full.snapshot().goods_count<ProgressionState::kMaxGoods;++i)assert(full.add(900000+i,1));
 assert(full.defeatEnemy(1810200)==1200);assert(full.enemyLootCount());const auto rng=full.snapshot().loot_rng;
 full.resetEnemyDefeats();AsylumSaveData saved;saved.progression=full.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
 const auto size=AsylumSaveCodec::encode(saved,bytes,sizeof(bytes));assert(size);AsylumSaveData decoded;assert(AsylumSaveCodec::decode(bytes,size,&decoded));
 ProgressionState restored;assert(restored.restore(decoded.progression));assert(restored.enemyLootCount()==full.enemyLootCount());
 assert(restored.consume(900000));assert(restored.consume(900001));
 while(restored.enemyLootCount())assert(restored.collectEnemyLoot(0));
 assert(restored.quantity(1060)==1 && restored.snapshot().loot_rng==rng && restored.defeatEnemy(1810200)==0);
 ProgressionState flags;returnState(flags,7);
 for(unsigned f=1;flags.snapshot().flags_count<ProgressionState::kMaxFlags;++f)assert(flags.setFlag(f));
 const auto before=flags.snapshot();const auto rev=flags.revision();
 assert(flags.defeatEnemy(1810213)==0 && flags.revision()==rev && flags.snapshot().loot_rng==before.loot_rng);
 assert(!flags.enemyDefeated(1810213) && flags.enemyLootCount()==0 && flags.souls()==0);
 ProgressionState cross;returnState(cross,7);assert(cross.enterMap(1001));assert(cross.defeatEnemy(1810200)==0);
 std::printf("PASS return first/pending/completed admission, independent deaths/weighted lots, map/rest/save/Continue, capacity/RNG rollback; outcomes none=%u sword=%u shield=%u\n",none,sword,shield);
}
