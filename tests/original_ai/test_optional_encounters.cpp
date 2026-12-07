#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/common_goal_policy.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/progression/optional_encounters.h"
#include "gameplay/testing/burg_combat_test.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/npc_guard.h"
#include "gameplay/combat/npc_attack.h"
#include "gameplay/combat/npc_projectiles.h"
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_geometry.h"
#include "engine/combat/character_volumes.h"
#include "engine/anim/character.h"
#include "engine/anim/pose.h"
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
static void persistence() {
 const auto& n=optional_encounter::kNpcs[0];CHECK(n.entity==1010350&&n.profile.npc==279000&&n.profile.goal==279000);
 CHECK(n.profile.hp==497&&n.souls==800&&n.profile.no_respawn&&n.profile.poise==80);
 CHECK(n.count==8);CHECK(burgInstanceMatches(n,"c2792",1010350,0x80000001u));
 const auto root_body=optionalAttackMotionBody(n.key);CHECK(root_body.radius==n.radius && root_body.height==n.height);
 CHECK(root_body.radius==.4f);const auto existing_body=optionalAttackMotionBody(1010100);
 CHECK(existing_body.radius==.35f && existing_body.height==1.7f && existing_body.step_height==.4f);
 CHECK(!burgInstanceMatches(n,"c2793",1010350,0x80000001u));CHECK(!burgInstanceMatches(n,"c2792",1810200,0x80000001u));
 // Exercise every source outcome with the saved, existing RNG. No guaranteed rare drops.
 unsigned none=0,sword=0,shield=0;
 for(unsigned seed=1;seed<=128;++seed) {
  ProgressionState p;p.newGame(seed*0x9e3779b9u);CHECK(p.initializeKnightEquipment());CHECK(p.enterMap(1001));const Vec3 ground(7.7f,-15.733f,100);
  CHECK(p.defeatEnemy(n.key,&ground)==800);const auto rng=p.snapshot().loot_rng;const auto drops=p.enemyLootCount();
  CHECK(p.flag(optional_encounter::kBlackKnightDefeated));CHECK(p.enemyDefeated(n.key));CHECK(p.defeatEnemy(n.key,&ground)==0);
  const unsigned chunks=p.quantity(1030);
  const unsigned swords=p.quantity(ItemKind::Weapon,310000),shields=p.quantity(ItemKind::Weapon,1474000);
  const unsigned weapons=swords+shields;sword+=swords;shield+=shields;
  CHECK(chunks==1&&weapons<=1&&drops==0);none+=weapons==0;
  p.resetEnemyDefeats();CHECK(p.enemyDefeated(n.key));CHECK(p.enemyLootCount()==drops);CHECK(p.snapshot().loot_rng==rng);
  AsylumSaveData s;s.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];auto size=AsylumSaveCodec::encode(s,bytes,sizeof(bytes));CHECK(size>0);
  AsylumSaveData d;CHECK(AsylumSaveCodec::decode(bytes,size,&d));ProgressionState loaded;CHECK(loaded.restore(d.progression));CHECK(loaded.enemyDefeated(n.key));
  CHECK(loaded.enterMap(1002));CHECK(loaded.enterMap(1001));CHECK(loaded.defeatEnemy(n.key,&ground)==0);CHECK(loaded.snapshot().loot_rng==rng);
  while(loaded.enemyLootCount())CHECK(loaded.collectEnemyLoot(0));CHECK(loaded.quantity(1030)==1);CHECK(!loaded.collectEnemyLoot(0));
  // The corpse treasure is independent of the NPC reward/death transaction.
  CHECK(loaded.quantity(ItemKind::Accessory,147)==0);CHECK(collectBurgTreasure(3,loaded)==ProgressionState::LotResult::Awarded);
  CHECK(loaded.quantity(ItemKind::Accessory,147)==1&&loaded.flag(51010160));loaded.resetEnemyDefeats();
  CHECK(collectBurgTreasure(3,loaded)==ProgressionState::LotResult::AlreadyAwarded);
 }
 CHECK(none>0&&sword>0&&shield>0);
 ProgressionState bypass;bypass.newGame();bypass.enterMap(1001);CHECK(collectBurgTreasure(3,bypass)==ProgressionState::LotResult::Awarded);
 CHECK(!bypass.enemyDefeated(n.key));CHECK(!bypass.flag(11010901));CHECK(bypass.souls()==0);
 // Bounded inventory backpressure keeps the source reward durable instead of
 // losing an item or trying a new rare roll after the next load.
 ProgressionState full;full.newGame(7);CHECK(full.initializeKnightEquipment());CHECK(full.enterMap(1001));
 for(unsigned i=0;full.snapshot().goods_count<ProgressionState::kMaxGoods;++i)CHECK(full.add(900000+i,1));
 CHECK(full.defeatEnemy(n.key)==800);CHECK(full.enemyLootCount()>0);const auto pending=full.enemyLootCount();
 full.resetEnemyDefeats();AsylumSaveData saved;saved.progression=full.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
 const auto size=AsylumSaveCodec::encode(saved,bytes,sizeof(bytes));CHECK(size>0);AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));
 ProgressionState restored;CHECK(restored.restore(decoded.progression));CHECK(restored.enemyLootCount()==pending);CHECK(restored.enemyDefeated(n.key));
 CHECK(restored.consume(900000));while(restored.enemyLootCount())CHECK(restored.collectEnemyLoot(0));CHECK(restored.quantity(1030)==1);
 ProgressionState flags;flags.newGame(7);CHECK(flags.initializeKnightEquipment());CHECK(flags.enterMap(1001));
 for(unsigned i=1;i<=ProgressionState::kMaxFlags;++i)CHECK(flags.setFlag(i));const auto before=flags.snapshot();const auto revision=flags.revision();
 CHECK(flags.defeatEnemy(n.key)==0);CHECK(flags.revision()==revision);CHECK(flags.snapshot().loot_rng==before.loot_rng);
 CHECK(!flags.enemyDefeated(n.key)&&flags.enemyLootCount()==0&&flags.souls()==0);
 PoiseState poise;poise.reset(n.profile.poise);CHECK(!poise.hit(20,80,combat_source::kPoiseRecoverySeconds));
 CHECK(!poise.hit(20,80,combat_source::kPoiseRecoverySeconds));CHECK(!poise.hit(20,80,combat_source::kPoiseRecoverySeconds));CHECK(poise.hit(20,80,combat_source::kPoiseRecoverySeconds));
}
static void oscarStates() {
 ProgressionState p;p.newGame();CHECK(p.initializeKnightEquipment());
 CHECK(!firstAsylumDeparturePending(p));
 CHECK(oscarVisitState(p)==OscarVisitState::FirstVisit);CHECK(restoreOscarReturnState(p));CHECK(!p.flag(1061));
 CHECK(oscarActorEnabled(p,6023) && !oscarActorEnabled(p,6024));
 CHECK(p.setFlag(11810590));CHECK(p.setFlag(11810591));CHECK(restoreOscarReturnState(p));CHECK(!p.flag(1061));
 CHECK(p.setFlag(1073));CHECK(oscarVisitState(p)==OscarVisitState::FirstVisitDead);CHECK(restoreOscarReturnState(p));CHECK(!p.flag(1061));
 CHECK(oscarActorEnabled(p,6023) && !oscarActorEnabled(p,6024)); // original corpse remains lootable before departure
 CHECK(p.setFlag(kAsylumCompletionFlag));CHECK(firstAsylumDeparturePending(p));
 // Save/resume after crow activation but before first Firelink activation is
 // still the initial visit. Merely11810000+1073 must not consume Oscar's quest state.
 const auto pending_revision=p.revision();
 CHECK(oscarVisitState(p)==OscarVisitState::FirstVisitDead);
 CHECK(restoreOscarReturnState(p));CHECK(!p.flag(1061) && p.flag(1073));CHECK(p.revision()==pending_revision);
 AsylumSaveData pending_save;pending_save.progression=p.snapshot();
 uint8_t pending_bytes[AsylumSaveCodec::kMaxEncodedBytes];
 const auto pending_size=AsylumSaveCodec::encode(pending_save,pending_bytes,sizeof(pending_bytes));CHECK(pending_size>0);
 AsylumSaveData pending_decoded;CHECK(AsylumSaveCodec::decode(pending_bytes,pending_size,&pending_decoded));
 ProgressionState resumed;CHECK(resumed.restore(pending_decoded.progression));CHECK(firstAsylumDeparturePending(resumed));
 CHECK(oscarVisitState(resumed)==OscarVisitState::FirstVisitDead);CHECK(restoreOscarReturnState(resumed));
 CHECK(!resumed.flag(1061) && resumed.flag(1073) && resumed.flag(11810590) && resumed.flag(11810591));
 CHECK(p.enterMap(1002));CHECK(!firstAsylumDeparturePending(p));CHECK(p.setFlag(11020001));CHECK(restoreOscarReturnState(p));CHECK(!p.flag(1061));
 CHECK(p.enterMap(1801));CHECK(restoreOscarReturnState(p));CHECK(oscarVisitState(p)==OscarVisitState::Hollow);
 CHECK(!oscarActorEnabled(p,6023) && oscarActorEnabled(p,6024));
 CHECK(!firstAsylumDeparturePending(p));
 CHECK(p.flag(1061)&&p.flag(11810531)&&!p.flag(1073));const auto revision=p.revision();CHECK(restoreOscarReturnState(p));CHECK(p.revision()==revision);
 const Vec3 ground(-3.64f,201.41f,-19.6f);CHECK(p.defeatEnemy(6024,&ground)==1000);CHECK(p.flag(1062)&&p.flag(11810532)&&!p.flag(1061));
 CHECK(p.enemyLootCount()==1);CHECK(p.enemyLoot(0)->key==inventoryKey(ItemKind::Weapon,1456000));CHECK(p.enemyLoot(0)->lot==7020);
 p.resetEnemyDefeats();CHECK(p.enemyDefeated(6024)&&p.enemyLootCount()==1);CHECK(restoreOscarReturnState(p));CHECK(oscarVisitState(p)==OscarVisitState::Defeated);
 CHECK(!oscarActorEnabled(p,6023) && !oscarActorEnabled(p,6024));
 AsylumSaveData save;save.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(size>0);
 AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));ProgressionState next;CHECK(next.restore(decoded.progression));CHECK(next.enemyDefeated(6024));
 CHECK(next.collectEnemyLoot(0));CHECK(next.quantity(ItemKind::Weapon,1456000)==1&&next.flag(50007020));CHECK(!next.collectEnemyLoot(0));
 CHECK(next.equipHand(true,1456000));CHECK(next.shield()==1456000);
 CombatSettings guard;applyKnightGuard(next.shield(),&guard,next.stats());
 CHECK(guard.source_guard_requirements_met && guard.source_guard_level==4 && guard.source_guard_motion==0);
 CHECK(guard.source_guard[0]==1 && guard.source_guard[1]==.8f && guard.source_guard[2]==.55f && guard.source_guard[3]==.45f);
 CHECK(std::fabs(guard.block_stamina_per_damage-.45f)<1e-6f);
 const auto* crest=supportedEquipment(1456000);CHECK(crest && crest->model==1535 && crest->left && crest->motion==48);
 const uint32_t mask=equipmentDisplayMask(next.weapon(),next.shield());
 CHECK(crest && (mask&(1u<<crest->display_bit)) && !(mask&(1u<<25)) && !(mask&(1u<<28)));
 CHECK((knightNpcDisplayMask(0)&equipmentAttachmentBits())==((1u<<24)|(1u<<25)));
 CHECK((knightNpcDisplayMask(1u<<5)&15u)==15u && !(knightNpcDisplayMask(1u<<5)&(1u<<5)) && !(knightNpcDisplayMask(0)&(1u<<crest->display_bit)));
 save.progression=next.snapshot();size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(size>0);
 CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));ProgressionState equipped;CHECK(equipped.restore(decoded.progression));
 CHECK(equipped.shield()==1456000 && equipped.quantity(ItemKind::Weapon,1456000)==1);
 CHECK(next.defeatEnemy(6024,&ground)==0);CHECK(next.souls()==1000);CHECK(next.enterMap(1002));CHECK(next.enterMap(1801));CHECK(restoreOscarReturnState(next));CHECK(oscarVisitState(next)==OscarVisitState::Defeated);
 // Native spawn event requires1073, not an assumption that the original Oscar remains alive.
 ProgressionState alternate;alternate.newGame();alternate.initializeKnightEquipment();alternate.setFlag(11810000);alternate.setFlag(1060);
 CHECK(restoreOscarReturnState(alternate));CHECK(!alternate.flag(1061));CHECK(alternate.defeatEnemy(6024,&ground)==0);
 // Refusal/early-kill and normal dialogue both use the same source death prerequisite.
 for(unsigned branch:{11810590u,11810592u}) {
  ProgressionState q;q.newGame();q.setFlag(branch);q.setFlag(1073);q.setFlag(11810000);
  CHECK(restoreOscarReturnState(q));CHECK(!q.flag(1061) && q.flag(1073));
  q.setFlag(11020001);CHECK(firstAsylumJourneyCompleted(q));
  CHECK(restoreOscarReturnState(q));CHECK(q.flag(1061));
 }
}
static void failedSourceDoesNotAttack() {
 HollowAiSettings s;s.reaction_delay=0;s.require_source_plan=true;
 s.source_plan=[](void*,const HollowAiInput&,HollowMeleePlan&){return false;};
 HollowAiController ai;CHECK(ai.init(s));HollowAiInput in;in.feet=in.home={0,0,-1};in.player={};in.player_alive=true;in.line_of_sight=true;in.dt=1.f/60;
 for(unsigned i=0;i<1800;++i) {const auto out=ai.update(in);CHECK(!out.may_attack);}
}
static void lifecycleInputs() {
 BurgCombatTest driver;BurgCombatTest::View v;v.map=1801;v.alive=true;
 for(unsigned i=0;i<120;++i) {
  const auto input=driver.tick(1.f/60,v,19);
  CHECK(!input.exit&&!input.a&&!input.attack&&!input.guard&&!input.roll&&length(input.direction)==0);
 }
 v.map=1002;v.recovery_map=1001;v.recovery_souls=321;
 const auto input=driver.tick(1.f/60,v,19);CHECK(!input.exit&&length(input.direction)>0);
 BurgCombatTest timeout;v.map=1801;
 CHECK(timeout.tick(16,v,19).exit);v.alive=false;
 BurgCombatTest dead;CHECK(dead.tick(.1f,v,19).exit);
 BurgCombatTest guard;v={};v.map=1001;v.alive=true;v.stamina=91;v.hp=v.max_hp=100;
 v.count=1;v.enemies[0]={optional_encounter::kBlackKnight,{0,0,1},497,true,true};
 auto defending=guard.tick(1.f/60,v,16);CHECK(defending.guard && !defending.attack && !defending.item);
 v.locked=true;auto evade=guard.tick(12,v,16);CHECK(evade.roll && length(evade.direction)>.9f);
 const auto release=guard.tick(.05f,v,16);CHECK(!release.roll && length(release.direction-evade.direction)<.00001f);
 CHECK(length(guard.tick(.3f,v,16).direction)==0);
 BurgCombatTest fight;auto waiting=fight.tick(1.f/60,v,18);CHECK(waiting.guard && !waiting.attack && !waiting.item);
 v.locked=true;v.enemies[0].attacking=false;
 auto punish=fight.tick(1,v,18);CHECK(punish.attack && !punish.item);
 // C1 driver observes the same source windows; it cannot mutate combat state.
 BurgCombatTest c1;v={};v.map=1001;v.alive=v.grounded=v.locked=true;v.hp=v.max_hp=100;v.stamina=91;
 v.count=1;v.enemies[0]={optional_encounter::kBlackKnight,{0,0,2.2f},497,true,true,.7f,.633333f,.8f};
 for(unsigned i=0;i<121;++i)c1.tick(1.f/60,v,35);
 auto c1block=c1.tick(1.f/60,v,35);CHECK(c1block.guard && !c1block.attack);
 v.enemies[0].attack_time=1.f;auto c1close=c1.tick(1.f/60,v,35);CHECK(!c1close.guard && length(c1close.direction)>.9f && !c1close.attack);
 v.enemies[0].feet={0,0,1.1f};auto c1punish=c1.tick(1.f/60,v,35);CHECK(c1punish.attack && !c1punish.guard);
 v.alive=false;CHECK(c1.tick(1.f/60,v,35).exit);
 BurgCombatTest c1rest;v={};v.map=1001;v.alive=v.grounded=true;v.feet={.025f,-10.02f,59.3f};
 for(unsigned i=0;i<121;++i)c1rest.tick(1.f/60,v,37);
 auto tofire=c1rest.tick(1.f/60,v,37);CHECK(length(tofire.direction)>.9f && !tofire.a);
 v.feet=BurgInputTest::kRoute[18];CHECK(c1rest.tick(1.f/60,v,37).a);
 v.menu=true;c1rest.tick(1.f/60,v,37);CHECK(c1rest.tick(4,v,37).b);
 v.menu=false;CHECK(c1rest.tick(3,v,37).exit);
 BurgCombatTest c1done;v={};v.map=1001;v.alive=v.grounded=v.black_defeated=true;
 CHECK(!c1done.tick(.1f,v,35).exit);CHECK(c1done.tick(9,v,35).exit);
 BurgCombatTest ring;v={};v.map=1001;v.alive=v.grounded=v.blue_ring=true;
 const auto& treasure=optional_encounter::kTreasures[0];v.feet={treasure.x,treasure.y,treasure.z};
 unsigned taps=0;bool exited=false;
 for(unsigned i=0;i<600 && !exited;++i){auto next=ring.tick(1.f/60,v,17);taps+=next.a;exited=next.exit;CHECK(!next.attack && !next.item);}
 CHECK(taps==3 && exited); // even a reload must attempt ordinary A, rather than merely observe a flag
 // A confirmed Oscar reward must keep Done stable. Re-entering Recover before
 // Done on every frame used to reset its exit timer and spam transition logs.
 BurgCombatTest oscar;v={};v.map=1801;v.alive=true;v.oscar_defeated=true;v.crest_count=1;
 unsigned transitions=0;bool finished=false;
 for(unsigned i=0;i<600 && !finished;++i) {
  const auto before=oscar.phase();const auto next=oscar.tick(1.f/60,v,28);
  transitions+=before!=oscar.phase();finished=next.exit;
  CHECK(!next.attack && !next.heavy && !next.guard && !next.item && !next.a && length(next.direction)==0);
 }
 CHECK(finished && transitions==1 && oscar.phase()==BurgCombatTest::Phase::Done);
}
static void playerShieldAssets(const char* previous,const char* current) {
 CharacterData a,b;CHECK(loadCharacter(previous,&a)==LoadError::None);CHECK(loadCharacter(current,&b)==LoadError::None);
 if(!a.data||!b.data){freeCharacter(&a);freeCharacter(&b);return;}
 CHECK(a.bone_count==b.bone_count && a.anim_count==b.anim_count && a.info->track_count==b.info->track_count);
 CHECK(!std::memcmp(a.bones,b.bones,a.bone_count*sizeof(*a.bones)));
 std::vector<Mat34> x(a.bone_count),y(b.bone_count),sx(a.bone_count),sy(b.bone_count);
 for(unsigned i=0;i<a.anim_count;++i) {
  const int j=clipIndex(b,a.anims[i].id);CHECK(j>=0);if(j<0)continue;
  const auto& old=a.anims[i];const auto& now=b.anims[j];
  CHECK(old.frame_count==now.frame_count && old.fps==now.fps && old.duration==now.duration && old.flags==now.flags && old.trans_scale==now.trans_scale);
  CHECK(old.event_count==now.event_count);
  CHECK(!std::memcmp(a.events+old.first_event,b.events+now.first_event,old.event_count*sizeof(*a.events)));
  const auto bytes=old.frame_count*a.info->track_count*sizeof(dsf::AnimKey);
  CHECK(!std::memcmp(characterClipKeys(a,i),characterClipKeys(b,j),bytes));
  for(unsigned frame=0;frame<old.frame_count;++frame) {
   const float t=(float(frame)+.375f)/old.fps;
   evaluatePose(a,int(i),t,x.data(),sx.data());evaluatePose(b,j,t,y.data(),sy.data());
   CHECK(!std::memcmp(x.data(),y.data(),x.size()*sizeof(Mat34)));
   CHECK(!std::memcmp(sx.data(),sy.data(),sx.size()*sizeof(Mat34)));
   Vec3 p,q;float py=0,qy=0;const bool pa=rootMotionDelta(a,i,0,t,&p,&py),pb=rootMotionDelta(b,j,0,t,&q,&qy);
   CHECK(pa==pb);if(pa)CHECK(!std::memcmp(&p,&q,sizeof(p))&&py==qy);
  }
 }
 const auto* shield=supportedEquipment(1456000);CHECK(shield);unsigned shield_batches=0,shield_vertices=0;
 if(shield)for(unsigned i=0;i<b.batch_count;++i)if(b.materials[b.batches[i].material].reserved==shield->display_bit+1) {
  ++shield_batches;shield_vertices+=b.batches[i].vertex_count;CHECK(b.batches[i].index_count>0);
 }
 CHECK(shield_batches>0 && shield_vertices>0);
 std::printf("Crest Shield assets: old=%u new=%u payload_delta=%d GPU_delta=%d batches=%u vertices=%u; original animations unchanged\n",a.size,b.size,int(b.size)-int(a.size),int(b.vdat_size)-int(a.vdat_size),shield_batches,shield_vertices);
 freeCharacter(&a);freeCharacter(&b);
}
static void optionalRootMotionWall() {
 float vertices[]={-10,0,-10,-10,0,10,10,0,10,10,0,-10, -10,0,1,10,0,1,10,3,1,-10,3,1};
 dsf::CollTriangle triangles[]={{{0,1,2},0,0,1},{{0,2,3},0,0,1},{{4,6,5},0,0,0},{{4,7,6},0,0,0}};
 uint32_t indices[]={0,1,2,3},offsets[]={0,4};dsf::CollisionInfo info{};
 info.grid_origin[0]=info.grid_origin[1]=-20;info.grid_cell=40;info.grid_nx=info.grid_nz=1;
 info.bounds_min[0]=info.bounds_min[2]=-10;info.bounds_max[0]=info.bounds_max[2]=10;info.bounds_max[1]=3;
 CollisionData data;data.info=&info;data.vertices=vertices;data.vertex_count=8;data.triangles=triangles;data.triangle_count=4;
 data.grid_indices=indices;data.grid_index_count=4;data.grid_offsets=offsets;
 CollisionWorld world;CollisionQuery query;CHECK(world.init(&data));CHECK(query.init(&world));
 const auto body=optionalAttackMotionBody(optional_encounter::kBlackKnight);
 const auto moved=moveLargeBody(query,CollisionFilter(),body,{0,0,0},{0,0,2},nullptr,0,true);
 CHECK(moved.blocked && moved.on_ground);
 CHECK(moved.feet.z+optional_encounter::kNpcs[0].radius<=1.0001f);
 const auto tangent=moveLargeBody(query,CollisionFilter(),body,moved.feet,{.1f,0,0},nullptr,0,true);
 CHECK(tangent.on_ground && std::fabs(tangent.feet.x-.1f)<.0001f && std::fabs(tangent.feet.z-moved.feet.z)<.0001f);
 const auto outside=moveLargeBody(query,CollisionFilter(),body,{10.5f,0,0},{0,0,2},nullptr,0,false);
 CHECK(!outside.blocked && outside.feet.z==2); // a finite wall, not an infinite contact plane
 // Subsequent root-motion frames cannot accumulate penetration into the wall.
 Vec3 feet=moved.feet;bool diagnosed=false;
 for(unsigned frame=0;frame<120;++frame) {
  const Vec3 previous=feet;
  const auto step=moveLargeBody(query,CollisionFilter(),body,feet,{.001f,0,.02f},nullptr,0,true);
  feet=step.feet;
  const bool valid=feet.z+body.radius<=1.0001f && step.on_ground && std::fabs(feet.y)<.0001f;
  if(!valid && !diagnosed){
   const float t=(1-previous.z-body.radius)/.02f;const Vec3 point(previous.x+.001f*t,body.step_height+body.radius,1);
   const Vec3 closest=geom::closestPointOnTriangle(point,{-10,0,1},{10,3,1},{10,0,1});
   const Vec3 error=point-closest;
   std::fprintf(stderr,"Root wall frame=%u feet=(%.6f %.6f %.6f) ground=%u ground_height=%.6f radius=%.3f probe=%.3f face_closest_error_sq=%.12g\n",frame,feet.x,feet.y,feet.z,unsigned(step.on_ground),step.ground_height,body.radius,body.ground_radius,dot(error,error));diagnosed=true;
  }
  CHECK(valid);
 }
 query.shutdown();world.shutdown();
}
static void longSourcePressure(const char* root) {
 const std::string base=root;OriginalAi vm;
 // This test admits the complete source roster below; the legacy overload
 // reserves 24 actors. Use the existing explicit roster-capacity API.
 constexpr uint32_t capacity=uint32_t(sizeof(burg_encounter::kNpcs)/sizeof(burg_encounter::kNpcs[0]))+1;
 CHECK(vm.load((base+"/ai/original.dai").c_str(),capacity));
 CHECK(vm.loadData((base+"/ai/original.aip").c_str(),"m10_01_00_00"));
 for(const auto& n:burg_encounter::kNpcs) {
  CHECK(vm.attach("m10_01_00_00",uint32_t(n.entity),n.profile.goal,n.profile.think,n.part)>=0);
 }
 const auto& knight=optional_encounter::kNpcs[0];
 const int actor=vm.attach("m10_01_00_00",uint32_t(knight.entity),knight.profile.goal,knight.profile.think,knight.part);
 CHECK(actor>=0);if(actor<0)return;
 const size_t initial=vm.memoryBytes();size_t peak=initial;unsigned completed=0;
 for(unsigned i=0;i<1000;++i) {
  OriginalAiInput in;in.distance=.8f+float(i%9);in.distance_xz=in.distance;in.distance_xz_known=true;
  in.seconds=float(i);in.target_guarding=i%3==0;in.equipment_valid=true;
  in.nav_valid[0]=in.nav_valid[1]=true;in.nav_flags[0]=in.nav_flags[1]=0;
  OriginalGoalPlan plan;
  if(!vm.decide(actor,in,plan)) {CHECK(false);std::fprintf(stderr,"Long source pressure decision=%u bytes=%zu error=%s\n",i,vm.memoryBytes(),vm.error());break;}
  ++completed;peak=std::max(peak,vm.memoryBytes());
  for(uint32_t event:{uint32_t(HollowDamaged),uint32_t(HollowSuccessGuard),uint32_t(1u<<1)}) {
   in.interrupts=event;
   if(!vm.decide(actor,in,plan,true)){CHECK(false);std::fprintf(stderr,"Long source interrupt decision=%u bytes=%zu error=%s\n",i,vm.memoryBytes(),vm.error());return;}
   peak=std::max(peak,vm.memoryBytes());
  }
 }
 CHECK(completed==1000);
 std::printf("Optional long source pressure: actors=10 decisions=%u initial=%zu sampled_peak=%zu final=%zu\n",completed,initial,peak,vm.memoryBytes());
}
static void sourceGuardBreak(const char* root) {
 const float pi=std::acos(-1.f);
 OriginalAi vm;const std::string base=root;const auto& knight=optional_encounter::kNpcs[0];
 CHECK(vm.load((base+"/ai/original.dai").c_str()));
 CHECK(vm.loadData((base+"/ai/original.aip").c_str(),"m10_01_00_00"));
 OriginalHollow source;HollowAiSettings settings;settings.require_source_plan=true;
 CHECK(source.attach(vm,knight.key,knight.profile.goal,knight.profile.think,2,false,"m10_01_00_00",knight.part));source.configure(settings);
 HollowAiInput in;in.dt=1.f/30;in.home=in.feet={7.7f,-15.733f,100};in.player={5.7f,-15.725496f,99.5f};
 in.yaw=-1.0472f;in.player_guarding=true;in.player_radius=.32f;in.nav_valid[0]=in.nav_valid[1]=true;
 HollowMeleePlan plan;CHECK(settings.source_plan(settings.source_context,in,plan));CHECK(plan.source_goal==2015);
 CHECK(settings.source_plan(settings.source_context,in,plan));
 CHECK(plan.source_goal==2254 && plan.count==2 && plan.clips[0]==3006 && plan.clips[1]==3002);
 CHECK(plan.source_attack && plan.source_timed_attacks && source.unsupported()==0);
 CHECK(sourceComboAttack(2254));CHECK(std::fabs(sourceAttackSuccessAngle(2254)-pi*.5f)<.00001f);
 CHECK(std::fabs(plan.attack_turn_seconds[0]-1.5f)<.00001f);
 CHECK(std::fabs(plan.attack_turn_radians[0]-25*pi/180)<.00001f);
 CHECK(source.error()==nullptr);
}
int main(int argc,char** argv) {
 if(argc==4 && !std::strcmp(argv[1],"--player-shield")) {
  playerShieldAssets(argv[2],argv[3]);std::printf("Player shield assets: %u checks, %u failures\n",checks,failures);return failures?1:0;
 }
 if(argc==4 && !std::strcmp(argv[1],"--fixture")) {
  ProgressionState p;p.newGame(0x74);p.initializeKnightEquipment();
  if(!std::strcmp(argv[2],"oscar-first")) {
   AsylumSaveData first;first.progression=p.snapshot();first.checkpoint_valid=true;first.checkpoint_entity=1812960;
   first.checkpoint_position={-28.65f,193.65f,-19.2f};
   return AsylumSaveCodec::saveFile(argv[3],first)?0:3;
  }
  p.awardLot(1082);p.awardLot(1080);
  p.setFlag(16);p.setFlag(11810000);p.setFlag(1073);p.setFlag(11810520);
  const bool chain=!std::strcmp(argv[2],"chain");
  if(!std::strcmp(argv[2],"oscar"))p.setFlag(11020001);
  if(!std::strcmp(argv[2],"crest")){p.add(inventoryKey(ItemKind::Weapon,1456000),1);p.equipHand(true,1456000);}
  if(chain){p.enterMap(1001);p.addSouls(321);p.loseSouls({-16.9745731f,-13.3672333f,63.9349213f});p.setFlag(11810002);}
  p.enterMap(chain||!std::strcmp(argv[2],"oscar")?1801:1001);
  AsylumSaveData save;save.progression=p.snapshot();save.checkpoint_valid=true;save.checkpoint_entity=p.currentMap()==1001?1012962:1812960;
  save.checkpoint_position=p.currentMap()==1001?Vec3(.025058f,-10.02f,59.302578f):Vec3(-28.65f,193.65f,-19.2f);
  if(chain){save.checkpoint_entity=1022960;save.checkpoint_position={-49.35f,-59.83f,-56.76f};}
  return AsylumSaveCodec::saveFile(argv[3],save)?0:3;
 }
 if(argc!=2)return 2;persistence();oscarStates();failedSourceDoesNotAttack();lifecycleInputs();optionalRootMotionWall();sourceActor(argv[1],optional_encounter::kNpcs[0]);longSourcePressure(argv[1]);sourceGuardBreak(argv[1]);
 std::printf("Optional encounters: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
