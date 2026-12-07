// Actual map/lifecycle/Lua/animation/contact. HOST placements and defeat-state
// setup are explicit; these tests are not an ordinary native route or victory.
#include "runtime/game_runtime.h"
#include "gameplay/progression/character_creation.h"
#include "gameplay/progression/optional_encounters.h"
#include <cassert>
#include <cstdio>
#include <memory>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
 static int find(const Actors& a,uint32_t key) {
  for(int i=0;i<a.actor_count;++i)if(a.actors[i].progression_key==key)return i;
  return -1;
 }
public:
 static int run(const char* assets,const char* scenario) {
  ds::app::GameApp app;PersistentSession persistent;auto owner=std::make_unique<GameRuntime>(app,persistent);
  auto& r=*owner;auto& m=r.map_;auto& cfg=app.config();auto& p=persistent.progression;
  const bool first=!std::strcmp(scenario,"first"),pending=!std::strcmp(scenario,"pending");
  const bool missing=!std::strcmp(scenario,"missing"),both_dead=!std::strcmp(scenario,"dead"),one_dead=!std::strcmp(scenario,"one-dead");
  const bool warrior=!std::strcmp(scenario,"warrior");
  assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m18_01_00_00");
  cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;cfg.enemy_ai_all=12;
  CharacterDraft draft;draft.source_class=warrior?3000:3001;draft.hair=warrior?1:0;
  assert(buildCreatedCharacter(draft,7,&p));assert(p.enterMap(1801));assert(p.setFlag(11810002));
  if(!first)for(uint32_t flag:{16u,1073u,11810000u})assert(p.setFlag(flag));
  if(!first && !pending)assert(p.setFlag(11020001));
  if(one_dead || both_dead)assert(p.setFlag(11810850));
  if(both_dead)assert(p.setFlag(11810851));
  m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);assert(r.loadScene());r.initializeActors();
  const bool placed=r.initializePlayer();
  if(missing) {
   assert(!placed && !m.actors.asylum_return_bindings_ready);r.shutdown();
   std::puts("PASS missing required return model rejected before player placement");return 0;
  }
  assert(placed && m.actors.asylum_return_bindings_ready);
  auto& a=m.actors;const int left=find(a,1810200),right=find(a,1810213);
  std::printf("RETURN_CAPACITY scenario=%s models=%d/%d actors=%d/%d world=%u AI=%d/%d Lua=%zu fixedLua=%zu animation=%u\n",
   scenario,a.model_count,kMaxModels,a.actor_count,kMaxActors,a.world.count(),a.enemy_ai_count,kMaxEnemyAi,
   a.original_ai.memoryBytes(),a.original_ai.actorStorageBytes(),a.anim.memory().total());
  if(first || pending || both_dead) {
   assert(left<0 && right<0);for(int i=0;i<a.model_count;++i)assert(std::strcmp(a.models[i].name,"c2792"));
   if(first || pending)assert(!firstAsylumJourneyCompleted(p) && !p.flag(1061));
   r.shutdown();std::printf("PASS %s: no return BK actor/model, existing visit/Oscar policy preserved\n",scenario);return 0;
  }
  assert(a.enemy_ai_count==15-int(one_dead));
  assert((one_dead?left<0:left>=0) && right>=0);
  if(!one_dead)assert(a.actors[left].model==a.actors[right].model);
  for(const auto& n:asylum_return_source::kNpcs) {
   const int index=find(a,n.key);if(one_dead && n.key==1810200)continue;
   assert(index>=0);const auto& npc=a.actors[index];const int ai=enemyAiForActor(&a,index);
   assert(ai>=0 && npc.visit_enabled && npc.health==745 && npc.can_attack && npc.attack_count==8);
   assert(a.enemy_ai[ai].guard_skin && a.enemy_ai[ai].guard_mask && a.enemy_ai[ai].guard.stamina()==272);
   HollowAiSettings settings;a.enemy_ai[ai].source_ai.configure(settings);
   assert(settings.retained_target_range==6 && settings.retained_home_range==75);
   assert(settings.source_body_radius==n.radius);
  }
  if(one_dead) {
   respawnActors(&a,&p);assert(find(a,1810200)<0 && !a.actors[right].dead);r.shutdown();
   std::puts("PASS one saved permanent death leaves only the other source placement active");return 0;
  }
  const uint32_t key=!std::strcmp(scenario,"return1")?1810200u:1810213u;
  const int target=find(a,key);auto& npc=a.actors[target];const int ai_index=enemyAiForActor(&a,target);auto& ai=a.enemy_ai[ai_index];
  CharTransform t;assert(a.world.getTransform(npc.ch,&t));const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);
  SurfaceHit floor;const auto desired=t.position+Vec3(std::sin(yaw),0,std::cos(yaw))*1.65f;
  assert(r.gameplayCollision().ground(desired+Vec3(0,1,0),3,&floor));assert(floor.normal.y>=.65f);
  r.player.setStart(floor.point,yaw+3.14159265359f,&r.gameplayCollision());
  for(unsigned i=0;i<30;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
  assert(r.player.grounded());
  r.follow.reset(r.player.position(),yaw+3.14159265359f,&r.cameraCollision());
  std::printf("HOST_RETURN_FRONT entity=%u player=%.7f,%.7f,%.7f floor=%s; offline grounded placement\n",key,r.player.position().x,r.player.position().y,r.player.position().z,m.coll.parts[floor.part].name);
  struct Contact {int attacker,target;unsigned count=0;} contact{npc.combat,a.player_combat};
  a.combat.setContactObserver([](const SweepContactWitness& hit,void* user){auto& c=*static_cast<Contact*>(user);if(hit.attacker==c.attacker && hit.target==c.target)++c.count;},&contact);
  const float hp=r.player.health();bool attack=false;
  for(unsigned tick=0;tick<1800 && !contact.count && r.player.health()>0;++tick) {
   RuntimeFrame f{};f.dt=1.f/60;f.simulation_steps=1;r.frame=tick;r.prepareView(f);r.updateCombat(f);
   const int index=a.anim.clip(a.world.animation(npc.ch));
   if(index>=0){const uint32_t clip=a.models[npc.model].data.anims[index].id;attack|=clip>=3000 && clip<=3007;}
   if(ai.source_ai.error())std::fprintf(stderr,"source entity=%u error=%s\n",key,ai.source_ai.error());
   assert(!ai.source_ai.error());
  }
  assert(attack && contact.count && r.player.health()<hp);
  std::printf("PASS source return entity=%u Lua=%u attack/contact=%u HP=%.6f->%.6f\n",key,ai.source_ai.decisions(),contact.count,hp,r.player.health());
  a.combat.setContactObserver(nullptr);respawnActors(&a,&p);assert(!npc.dead && npc.health==745 && ai.guard.stamina()==272);
  // Separate state-path setup, not a combat victory. The same progression owner
  // persists the once-only reward and suppresses this actor at rest/Continue.
  assert(p.defeatEnemy(key,&floor.point)==1200);assert(p.quantity(1060)==1);const auto rng=p.snapshot().loot_rng;
  p.resetEnemyDefeats();respawnActors(&a,&p);assert(npc.dead && npc.health==0);
  const int other=target==left?right:left;assert(!a.actors[other].dead && a.actors[other].health==745);
  assert(p.defeatEnemy(key,&floor.point)==0 && p.snapshot().loot_rng==rng);
  AsylumSaveData save;save.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
  const auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));assert(size);AsylumSaveData decoded;
  assert(AsylumSaveCodec::decode(bytes,size,&decoded));ProgressionState loaded;assert(loaded.restore(decoded.progression));
  assert(loaded.enemyDefeated(key) && loaded.quantity(1060)==1 && loaded.souls()==1200);
  r.shutdown();assert(!m.coll.data && !a.original_ai.memoryBytes());
  std::puts("PASS return guard/rest, independent permanent death, once reward/save and teardown");return 0;
 }
};
}
int main(int argc,char**argv){assert(argc==3);setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1],argv[2]);}
