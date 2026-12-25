#include "gameplay/ai/original_hollow.h"
#include "gameplay/progression/burg_encounters.h"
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
static void persistence(){
 ProgressionState p;p.newGame(7);CHECK(p.initializeKnightEquipment());p.enterMap(1001);
 std::set<uint32_t> keys;uint32_t total_souls=0;
 for(const auto& n:burg_encounter::kNpcs){
  CHECK(keys.insert(n.key).second);CHECK(n.entity==-1 || n.entity==1010200 || n.entity==1010111 || (n.entity==6010 && !std::strcmp(n.part,"c2550_0016")));CHECK(sourceNpcVariant(n.key)&&sourceNpcVariant(n.key)->npc==n.profile.npc);
  CHECK(burgInstanceMatches(n,n.model,n.entity,n.mask|0x80000000u));CHECK(!burgInstanceMatches(n,n.model,n.entity,n.mask));
  CHECK(!burgInstanceMatches(n,!std::strcmp(n.model,"c2550")?"c2500":"c2550",n.entity,n.mask|0x80000000u));CHECK(!burgInstanceMatches(n,n.model,1010906,n.mask|0x80000000u));
  CHECK(p.defeatEnemy(n.key)==n.souls);CHECK(p.defeatEnemy(n.key)==0);CHECK(p.enemyDefeated(n.key));
  total_souls+=n.souls;
 }
 CHECK(p.souls()==total_souls);CHECK(burg_encounter::byPart("c2540_0000")!=nullptr);CHECK(burg_encounter::byKey(1010906)==nullptr);
 for(unsigned i=0;i<3;++i){const auto& t=burg_encounter::kTreasures[i];const auto before=p.quantity(ItemKind(t.category),t.item);
  CHECK(collectBurgTreasure(i,p)==ProgressionState::LotResult::Awarded);CHECK(p.quantity(ItemKind(t.category),t.item)==before+t.count);
  CHECK(collectBurgTreasure(i,p)==ProgressionState::LotResult::AlreadyAwarded);CHECK(p.flag(t.flag));}
 const auto equipment=p.weapon();CHECK(p.loseSouls({-15,-13,64}));CHECK(p.recoveryOnCurrentMap());p.enterMap(1002);CHECK(p.recoverSouls()==0);
 p.enterMap(1001);CHECK(p.recoverSouls()==total_souls);CHECK(p.recoverSouls()==0);
 BonfireController fire;CHECK(fire.interact(1011962,p)==BonfireController::Result::Rested);
 // The runtime rest transaction owns the combat reset, separate from BonfireController rewards.
 p.resetEnemyDefeats();for(const auto& n:burg_encounter::kNpcs)CHECK(p.enemyDefeated(n.key)==(n.entity==6010));
 for(unsigned i=0;i<3;++i)CHECK(collectBurgTreasure(i,p)==ProgressionState::LotResult::AlreadyAwarded);
 AsylumSaveData s;s.progression=p.snapshot();s.checkpoint_valid=true;s.checkpoint_entity=1012962;s.checkpoint_position={.025058f,-10.02f,59.302578f};
 uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];const auto size=AsylumSaveCodec::encode(s,bytes,sizeof(bytes));CHECK(size>0);AsylumSaveData restored;CHECK(AsylumSaveCodec::decode(bytes,size,&restored));
 ProgressionState next;CHECK(next.restore(restored.progression));CHECK(next.souls()==total_souls&&next.weapon()==equipment);
 for(unsigned i=0;i<3;++i)CHECK(collectBurgTreasure(i,next)==ProgressionState::LotResult::AlreadyAwarded);
 next.enterMap(1002);CHECK(collectBurgTreasure(0,next)==ProgressionState::LotResult::UnknownLot);
}
static void guardAndGroup() {
 for(const auto& n:burg_encounter::kNpcs)if(n.profile.guard>0) {
  NpcGuard guard;guard.reset(&n.profile,n.guard_start,n.guard_end);
  guard.update(true,false,n.guard_start-.001f);CHECK(!guard.active());guard.update(true,false,.001f);CHECK(guard.active());
  float damage=40;bool broken=false;CHECK(!guard.hit(-1,false,20,&damage,&broken));CHECK(damage==40);
  CHECK(guard.hit(1,false,20,&damage,&broken));CHECK(!broken&&std::fabs(damage-40*(1-n.profile.guard/100))<.001f);
  CHECK(std::fabs(guard.stamina()-(n.profile.stamina-20*(1-n.profile.guard_stability/100)))<.001f);
  damage=40;CHECK(guard.hit(1,false,1000,&damage,&broken));CHECK(broken&&damage==0&&!guard.active());
  guard.update(false,false,1);CHECK(guard.stamina()==std::fmin(n.profile.stamina,n.profile.stamina_regen));
  guard.reset(&n.profile,n.guard_start,n.guard_end);CHECK(guard.stamina()==n.profile.stamina);
 }
 NpcAttackSettings cfg;cfg.attack_count=1;cfg.attack_seconds[0]=.5f;NpcAttackGroup group;CHECK(group.init(8,cfg));NpcState state[8];NpcCommand out[8];unsigned admitted[8]{};
 for(unsigned i=0;i<8;++i){const float theta=float(i)*6.2831853f/8;state[i].feet={std::sin(theta),0,std::cos(theta)};state[i].yaw=theta+3.14159265f;}
 for(unsigned tick=0;tick<1800;++tick){group.update(state,{},true,1.f/60,out);CHECK(group.attackers()<=3);for(unsigned i=0;i<8;++i)if(out[i].start>=0)++admitted[i];}
 for(unsigned i=0;i<8;++i){CHECK(admitted[i]>0);state[i].alive=false;group.interrupt(int(i));}
 group.update(state,{},true,1.f/60,out);CHECK(group.attackers()==0);for(const auto& command:out)CHECK(command.start<0);
}
// The hand-written maps hold bare NpcParam numbers; the area's strength raises them once, and never a row its converter raised.
static void strength(){
 namespace A=area_strength;
 for(const auto& n:burg_encounter::kNpcs){
  const auto* r=A::byNpc(n.profile.npc);const auto* v=sourceNpcVariant(n.key);CHECK(r&&v&&areaStrength(n.key)==r);
  CHECK(v->hp==float(int(n.profile.hp*r->health))&&v->stamina==float(int(n.profile.stamina*r->stamina)));
  for(unsigned i=0;i<7;++i)CHECK(v->defense[i]==n.profile.defense[i]*r->defense[i<4?0:i-3]);
  CHECK(v->guard==n.profile.guard&&v->poise==n.profile.poise&&v->npc==n.profile.npc&&v->think==n.profile.think&&v->goal==n.profile.goal&&bulletOwner(n.key)==n.key);
 }
 for(const auto& n:parish_special::kNpcs)CHECK(!areaStrength(n.key)&&sourceNpcVariant(n.key)==&n.profile);
 CHECK(!areaStrength(hellkite_source::kEntity)&&!areaStrength(0)&&bulletOwner(0)==0);
 const auto* taurus=areaStrength(taurus_source::kEntity);const auto* first=areaStrength(bell_gargoyle_source::kFirst);
 CHECK(taurus&&first&&areaStrength(bell_gargoyle_source::kSecond)==A::byNpc(535001));
 CHECK(sourceNpcVariant(taurus_source::kEntity)->hp==taurus_source::kHp&&sourceNpcVariant(bell_gargoyle_source::kFirst)->hp==999);
 // The blow of a shared row is as strong as its owner's area makes it.
 for(const auto& a:taurus_source::kAttacks){
  const auto bare=sourceNpcHit(a.id,{}),owned=sourceNpcHit(a.id,{},kNpcPhysicalScale,nullptr,taurus_source::kEntity);
  CHECK(std::fabs(owned.damage-bare.damage*taurus->attack[0])<=.001f*bare.damage&&std::fabs(owned.stamina_damage-bare.stamina_damage*taurus->attack_stamina)<.01f);
  CHECK(owned.poise_damage==bare.poise_damage);
 }
}
#include "source_encounter_fixture.inc"
int main(int argc,char**argv){if(argc!=2)return 2;persistence();guardAndGroup();strength();for(const auto& n:burg_encounter::kNpcs)sourceActor(argv[1],n);std::printf("Burg combat: %u checks, %u failures\n",checks,failures);return failures?1:0;}
