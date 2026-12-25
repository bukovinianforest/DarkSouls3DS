#include "gameplay/progression/burg_alley_event.h"
#include "gameplay/combat/npc_source.h"
#include "gameplay/ai/original_ai_data.h"
#include "engine/scene/door_system.h"
#include <cstdio>
#include <string>
#include <set>
#include <vector>
#include <cstring>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
static void stateMachine() {
 for(float dt:{1.f/60,1.f/30,1.f/20}) {
  ProgressionState p;p.newGame();BurgAlleyEvent e;e.load(p);CHECK(!e.aiEnabled());
  CHECK(e.tick(dt,false,false,true,false,p)==0);CHECK(!p.flag(e.kEvent));
  CHECK(e.tick(dt,true,false,false,false,p)==0);CHECK(!p.flag(e.kEvent));
  CHECK(e.tick(dt,true,false,true,false,p)==e.ActorKick);CHECK(p.flag(e.kEvent));
  CHECK(e.aiEnabled());CHECK(!p.flag(e.kObjectState));
  float time=0;unsigned open=0;for(int i=0;i<60;++i){auto c=e.tick(dt,true,false,true,false,p);if(c&e.ObjectKick){++open;CHECK(time+dt>=.19999f);}time+=dt;}
  CHECK(open==1);CHECK(!p.flag(e.kObjectState)); // timer cannot pretend animation finished
  CHECK(e.tick(dt,true,false,true,true,p)==e.Opened);CHECK(p.flag(e.kObjectState));
  for(int i=0;i<300;++i)e.tick(dt,true,false,true,true,p);
  CHECK(e.phase()==e.Phase::Complete);CHECK(e.tick(9,true,false,true,true,p)==0);
  AsylumSaveData save;save.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
  auto n=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(n);AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,n,&decoded));
  ProgressionState restored;CHECK(restored.restore(decoded.progression));BurgAlleyEvent reload;reload.load(restored);
  CHECK(reload.restoreOpen());CHECK(reload.aiEnabled());CHECK(reload.tick(dt,true,false,true,true,restored)==0);
  restored.resetEnemyDefeats();reload.load(restored);CHECK(reload.restoreOpen());
  CHECK(!restored.enemyDefeated(optional_encounter::kBlackKnight));CHECK(restored.souls()==0);
 }
 ProgressionState p;p.newGame();BurgAlleyEvent e;e.load(p);
 CHECK(e.tick(.1f,true,true,true,false,p)==0);CHECK(p.flag(e.kEvent));CHECK(!p.flag(e.kObjectState));
 // LastResult attacked branch does not force the object open, including reload/rest.
 e.load(p);CHECK(e.aiEnabled());CHECK(!e.restoreOpen());CHECK(e.tick(10,true,false,true,false,p)==0);
 CHECK(e.tick(.1f,false,false,true,true,p)==e.Opened);CHECK(p.flag(e.kObjectState));
 ProgressionState q;q.newGame();e.load(q);CHECK(e.tick(-1,true,false,true,true,q)==0);CHECK(!q.flag(e.kEvent));
 e.fail();CHECK(!e.aiEnabled());CHECK(e.tick(10,true,false,true,true,q)==0);
 CHECK(q.enemySoulReward(1010130)==80);CHECK(q.defeatEnemy(1010130)==80);CHECK(q.defeatEnemy(1010130)==0);q.resetEnemyDefeats();CHECK(!q.enemyDefeated(1010130));
}
static std::set<void*> key_blocks;
static int fail_key=-1;
static void* allocateKeys(size_t bytes,void*) {
 if(fail_key==0)return nullptr;if(fail_key>0)--fail_key;
 void* p=std::malloc(bytes);if(p)key_blocks.insert(p);return p;
}
static void releaseKeys(void* p) {CHECK(key_blocks.erase(p)==1);std::free(p);}
static void customOwner(const CharacterData& source) {
 for(unsigned round=0;round<3;++round) {
  CharacterData copy;CHECK(cloneSegmentedCharacter(source,&copy,allocateKeys,releaseKeys)==LoadError::None);
  CHECK(copy.release_clip_keys==releaseKeys);CHECK(!key_blocks.empty());
  std::vector<Mat34> a(source.bone_count),b(source.bone_count),sa(source.bone_count),sb(source.bone_count);
  for(unsigned i=0;i<source.anim_count;++i) {
   const auto bytes=size_t(source.anims[i].frame_count)*source.info->track_count*sizeof(dsf::AnimKey);
   CHECK(!std::memcmp(characterClipKeys(source,i),characterClipKeys(copy,i),bytes));
   for(float t:{0.f,.17f,.65f,1.83f}) {evaluatePose(source,int(i),t,a.data(),sa.data());evaluatePose(copy,int(i),t,b.data(),sb.data());CHECK(!std::memcmp(a.data(),b.data(),a.size()*sizeof(Mat34)));}
  }
  freeCharacter(&copy);CHECK(key_blocks.empty());freeCharacter(&copy);CHECK(key_blocks.empty());
 }
 size_t blocks=0;{CharacterData copy;CHECK(cloneSegmentedCharacter(source,&copy,allocateKeys,releaseKeys)==LoadError::None);blocks=key_blocks.size();freeCharacter(&copy);}
 std::printf("key blocks=%zu clips=%u\n",blocks,source.anim_count); // clips that repeat an earlier one's rows share its block
 for(unsigned i=0;i<blocks;++i) {
  fail_key=int(i);CharacterData copy;CHECK(cloneSegmentedCharacter(source,&copy,allocateKeys,releaseKeys)==LoadError::OutOfMemory);CHECK(!copy.data && !copy.clip_keys);CHECK(key_blocks.empty());
 }
 fail_key=-1;
 CharacterData copy;CHECK(cloneSegmentedCharacter(source,&copy,nullptr,releaseKeys)==LoadError::BadReference);CHECK(key_blocks.empty());
}
static void realAssets(const std::string& assets) {
 OriginalAiData source;CHECK(source.load((assets+"/ai/original.aip").c_str(),"m10_01_00_00"));
 const auto* binding=source.binding(1010130);CHECK(binding);if(binding)CHECK(binding->npc==255001 && binding->think==255020 && binding->goal==255001 && std::string(binding->part)=="c2550_0010");
 bool inside=false;CHECK(source.contains(1012170,Vec3(-2.521414f,-9.925998f,96.126472f),inside));CHECK(inside);
 CHECK(source.contains(1012170,Vec3(.025058f,-10.020437f,59.302578f),inside));CHECK(!inside);
 Vec3 anchor;CHECK(source.point(1012171,anchor));CHECK(length(anchor-Vec3(-1.52f,-9.99f,95.45f))<.0001f);
 const auto path=assets+"/maps/m10_01_00_00/";
 CharacterData actor,door;CHECK(loadCharacter((path+"chars/c2550/c2550.dsa").c_str(),&actor)==LoadError::None);
 bool ambush=false;for(uint32_t i=0;i<actor.instance_count;++i)ambush|=actor.instances[i].entity_id==1010130 && std::string(actor.instances[i].name)=="c2550_0010";CHECK(ambush); // the file holds the whole roster now
 std::printf("instances=%u first=%s\n",actor.instance_count,actor.instances[0].name);
 bool kick=false;for(uint32_t i=0;i<actor.anim_count;++i)kick|=actor.anims[i].id==7000;CHECK(kick);customOwner(actor);freeCharacter(&actor);
 CHECK(loadCharacter((path+"objs/o1318/o1318.dsa").c_str(),&door)==LoadError::None);CHECK(door.anim_count==3);CHECK(door.obj_action && door.obj_action->player_anim==7110);
 CollisionData collision;CHECK(loadCollision((path+"collision.dsc").c_str(),&collision)==LoadError::None);
 CollisionWorld world;CHECK(world.init(&collision));AnimationSystem anim;CHECK(anim.init());CharacterWorld chars;CHECK(chars.init(&anim,4,1));const int model=chars.addModel(&door,"o1318");CHECK(model>=0);
 CharHandle object;for(uint32_t i=0;i<door.instance_count;++i)if(door.instances[i].entity_id==1011318) {
  CharTransform t;t.position=Vec3(door.instances[i].pos[0],door.instances[i].pos[1],door.instances[i].pos[2]);quatFromYaw(door.instances[i].yaw,t.rotation);object=chars.create(model,t);chars.setName(object,door.instances[i].name);
 }
 CHECK(bool(object));DoorSystem doors;CHECK(doors.init(&chars,&anim,&world,1));CHECK(doors.add(object)==0);int part=doors.collisionPart(0);CHECK(part>=0);CHECK(world.partEnabled(unsigned(part)));
 CHECK(!doors.openSource(0,99999));CHECK(world.partEnabled(unsigned(part)));CHECK(doors.openSource(0,2));CHECK(!doors.openSource(0,2));
 const auto ah=chars.animation(object);CHECK(door.anims[anim.clip(ah)].id==2);
 const float duration=door.anims[anim.clip(ah)].duration;CHECK(duration>0);
 anim.update(duration*.8f);doors.update();CHECK(doors.state(0)==DoorState::Opening);CHECK(world.partEnabled(unsigned(part)));
 anim.update(duration*.3f);doors.update();CHECK(anim.finished(ah));CHECK(doors.state(0)==DoorState::Open);CHECK(!world.partEnabled(unsigned(part)));
 CHECK(doors.close(0));CHECK(world.partEnabled(unsigned(part)));CHECK(doors.openSource(0,2,true));CHECK(!world.partEnabled(unsigned(part)));
 doors.shutdown();chars.shutdown();anim.shutdown();world.shutdown();freeCollision(&collision);freeCharacter(&door);
}
int main(int argc,char** argv){if(argc!=2)return 2;stateMachine();realAssets(argv[1]);printf("Burg alley: %u checks, %u failures\n",checks,failures);return failures?1:0;}
