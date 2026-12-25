#include "engine/anim/animation.h"
#include "engine/anim/character.h"
#include "engine/scene/character_world.h"
#include "engine/combat/boss_actor.h"
#include "engine/collision/collision_world.h"
#include "engine/nav/ladders.h"
#include "gameplay/testing/taurus_input_test.h"
#include "gameplay/combat/player_melee.h"
#include "gameplay/ai/original_boss.h"
#include "gameplay/ai/common_goal_policy.h"
#include "gameplay/boss/taurus_encounter.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/core/fixed_step.h"
#include "runtime/taurus_diagnostics.h"
#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include <cstring>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;fprintf(stderr,"%s:%d %s\n",__FILE__,__LINE__,#x);}}while(0)
static int indexOf(const CharacterData& d,uint32_t id){for(unsigned i=0;i<d.anim_count;++i)if(d.anims[i].id==id)return int(i);return -1;}
struct Flat:WorldCollision {
 bool valid()const override{return true;}
 bool raycast(const Vec3& p,const Vec3& direction,float length,SurfaceHit* h)const override {
  if(direction.y>=0 || p.y<0)return false;const float t=-p.y/direction.y;if(t>length)return false;
  if(h){h->distance=t;h->point=p+direction*t;h->normal={0,1,0};}return true;
 }
 int resolveCapsule(Vec3* p,float,float)const override{if(p->y<0){p->y=0;return 1;}return 0;}
};
static CharacterController::ActionClip action(const CharacterData& d,uint32_t id){
 CharacterController::ActionClip c;const int index=indexOf(d,id);CHECK(index>=0);if(index<0)return c;
 c.clip_id=id;c.duration=d.anims[index].duration;CHECK(sourceActionWindows(d,unsigned(index),&c,equippedActionInputs(203000,1452000),true));return c;
}
static void falling(const CharacterData& player) {
 Flat floor;auto start=action(player,233800),air=action(player,233801),land=action(player,233810);
 const auto attack=equippedKnightAttack(203000,233800);CHECK(attack.supported);
 start.stamina_cost=attack.stamina;start.source_stamina=true;
 land.stamina_cost=equippedKnightAttack(203000,233810).stamina;land.source_stamina=true;
 CHECK(land.stamina_cost==52);
 for(float frame:{1.f/60,1.f/30,1.f/20}) {
  CharacterController p;p.setStart({0,8,0},0,nullptr);const float before=p.stamina();
  CHECK(p.startFallingAction(start,air,land,0));CHECK(p.stamina()==before-attack.stamina);
  CHECK(!p.startFallingAction(start,air,land,0));unsigned landed=0;bool charged=false;FixedStep clock;
  for(int i=0;i<int(5/frame);++i) {
   const int ticks=clock.advance(frame);for(int n=0;n<ticks;++n){
    const bool before_land=p.actionClipId()==233810;const float old_sp=p.stamina();
    p.update({},0,FixedStep::kStep,&floor);
    if(!before_land && p.actionClipId()==233810){CHECK(!charged);CHECK(p.stamina()<=old_sp-51);charged=true;}
   }
   CHECK(p.health()>0 && p.position().y>=0);
   if(p.actionClipId()==233810)++landed;
  }
  CHECK(landed>0 && charged);CHECK(p.grounded());CHECK(!p.fallingAction());
 }
 CharacterController p;p.setStart({0,0,0},0,&floor);CHECK(!p.startFallingAction(start,air,land,0));
 p.setStart({0,8,0},0,nullptr);CHECK(p.startFallingAction(start,air,land,0));HitInfo hit;hit.damage=1000;hit.unblockable=true;p.hit(hit);CHECK(!p.fallingAction() && p.health()==0);
}
static void fallingContact(const CharacterData& target,const CharacterData& data) {
 AnimationSystem anim;AnimSystemConfig config;config.max_models=2;config.max_instances=4;CHECK(anim.init(config));
 CharacterWorld world;CHECK(world.init(&anim,4,2));const int model=world.addModel(&target,"c2250");CombatWorld combat;CHECK(combat.init(4,16));BossActor boss;CHECK(boss.spawn(&world,&anim,&combat,model,{0,0,0},0));CHECK(boss.playClip(0,true,0));anim.update(1.f/60);anim.evaluate();BossMoveInput still;still.root_motion=false;boss.update(nullptr,{},still);
 BodyPart bodies[64];const unsigned count=bodyVolumes(target,PoseSource{&anim,boss.animation(),nullptr},boss.worldMatrix(),bodies,64);CHECK(count>0);Vec3 head;float highest=-1;
 for(unsigned i=0;i<count;++i){const auto center=(bodies[i].a+bodies[i].b)*.5f;if(center.y>highest){highest=center.y;head=center;}}
 CHECK(highest>0);
 const auto* weapon=combat_source::equipment(202000);CHECK(weapon!=nullptr);
 char volume[24];std::snprintf(volume,sizeof(volume),"WP_A_%04u",weapon?weapon->model:0);
 int blade=-1;for(unsigned i=0;i<data.hit_volume_count;++i)if(!std::strcmp(data.hit_volumes[i].name,volume))blade=int(i);CHECK(blade>=0);
 auto start=action(data,233800),air=action(data,233801),land=action(data,233810);land.stamina_cost=equippedKnightAttack(202000,233810).stamina;land.source_stamina=true;
 Flat floor;CharacterController player;player.setStart(head+Vec3(0,8,1),0,nullptr);CHECK(player.startFallingAction(start,air,land,0));
 const int attacker=combat.add({.32f,1.65f,0},player.position());const int swing=combat.beginSwing(attacker);
 std::vector<Mat34> model_scratch(data.bone_count),skin(data.bone_count);PlayerMeleeFrame previous{0,player.position(),0};uint32_t previous_clip=233800;unsigned contacts=0;float applied=0;
 for(unsigned tick=0;tick<240 && player.fallingAction();++tick) {
  player.update({},0,1.f/60,&floor);const uint32_t id=player.actionClipId();const int index=indexOf(data,id);if(index<0)continue;
  if(id!=previous_clip){previous={0,player.position(),0};previous_clip=id;}
  const PlayerMeleeFrame now{player.stateTime(),player.position(),0};
  if(now.time<previous.time)previous={0,previous.feet,0};
  sweepPlayerMeleeFrame(combat,swing,data,index,blade,previous,now,model_scratch.data(),skin.data());previous=now;
  HitEvent hits[16];const unsigned n=combat.takeHits(hits,16);for(unsigned i=0;i<n;++i)if(hits[i].target==boss.combatant()) {
   ++contacts;const auto attack=equippedKnightAttack(202000,id);applied+=sourcePlayerDamage(attack.source_physical,attack.attribute,taurus_source::kEntity,attack.damage);
   printf("Taurus falling source contact clip=%u body=%d y=%.5f source=%.3f\n",id,hits[i].part,hits[i].point.y,attack.source_physical);
  }
 }
 CHECK(contacts==1);CHECK(applied>0 && applied<1215);printf("Taurus falling contact contacts=%u sourceDamage=%.3f highestSourceBody=(%.3f %.3f %.3f)\n",contacts,applied,head.x,head.y,head.z);
 combat.endSwing(swing);boss.release();world.removeModel(model);world.shutdown();anim.shutdown();
}
static void progression() {
 ProgressionState p;p.newGame();CHECK(p.initializeKnightEquipment());CHECK(p.add(201,5));p.setFlag(51010070);p.add(401,1);
 CHECK(finishTaurusEncounter(p,{2,15,114}));CHECK(p.souls()==taurus_source::kSouls);CHECK(p.flag(11010901));
 CHECK(!finishTaurusEncounter(p,{2,15,114}));CHECK(p.souls()==taurus_source::kSouls);
 p.resetEnemyDefeats();CHECK(!finishTaurusEncounter(p,{2,15,114}));CHECK(p.quantity(401)==1 && p.quantity(201)==5);
 uint8_t bytes[16384];AsylumSaveData saved;saved.progression=p.snapshot();const uint32_t size=AsylumSaveCodec::encode(saved,bytes,sizeof(bytes));CHECK(size>0);
 AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));ProgressionState q;CHECK(q.restore(decoded.progression));CHECK(!finishTaurusEncounter(q,{2,15,114}));CHECK(q.souls()==3000);
}
static void attacks(const CharacterData& d,float step) {
 AnimationSystem anim;AnimSystemConfig cfg;cfg.max_models=2;cfg.max_instances=4;CHECK(anim.init(cfg));
 CharacterWorld world;CHECK(world.init(&anim,4,2));const int model=world.addModel(&d,"c2250");CHECK(model>=0);
 CombatWorld cw;CHECK(cw.init(64,256));BossActor boss;CHECK(boss.spawn(&world,&anim,&cw,model,{0,0,0},0));
 for(int x=-6;x<=6;x+=2)for(int z=-6;z<=6;z+=2)cw.add({.65f,3.5f,0},{float(x),0,float(z)});
 for(uint32_t clip=3000;clip<=3009;++clip) {
  const int index=indexOf(d,clip);CHECK(index>=0);const auto& a=d.anims[index];bool mapped=false;
  for(unsigned i=0;i<a.event_count;++i)if(d.events[a.first_event+i].type==1)mapped=true;
  CHECK(boss.playClip(clip,false,0));unsigned hits=0;float prev=0;
  for(float t=0;t<a.duration+step;t+=step) {
   anim.update(step);anim.evaluate();BossMoveInput move;move.root_motion=false;boss.update(nullptr,{},move);
   const float now=boss.clipState().time;HitEvent events[256];const auto n=cw.takeHits(events,256);hits+=n;
   for(unsigned j=0;j<n;++j) {
    const auto* atk=boss.attackOfSwing(events[j].swing);CHECK(atk);if(atk)CHECK(sourceNpcAttack(atk->ref_id));
    bool inside=false;for(unsigned i=0;i<a.event_count;++i){const auto& e=d.events[a.first_event+i];if(e.type==1 && now>=e.start && prev<e.end)inside=true;}
    CHECK(inside);
   }
   prev=now;
  }
  printf("Taurus clip=%u step=%.5f mapped=%u contacts=%u\n",clip,step,unsigned(mapped),hits);
  if(mapped)CHECK(hits>0);
 }
 boss.release();world.removeModel(model);CHECK(anim.memory().instances==0);world.shutdown();anim.shutdown();
}
static std::vector<uint64_t> fixedContacts(const CharacterData& d,unsigned schedule) {
 AnimationSystem anim;AnimSystemConfig cfg;cfg.max_models=2;cfg.max_instances=4;CHECK(anim.init(cfg));
 CharacterWorld world;CHECK(world.init(&anim,4,2));const int model=world.addModel(&d,"c2250");
 CombatWorld cw;CHECK(cw.init(64,256));BossActor boss;CHECK(boss.spawn(&world,&anim,&cw,model,{0,0,0},0));
 for(int x=-6;x<=6;x+=2)for(int z=-6;z<=6;z+=2)cw.add({.65f,3.5f,0},{float(x),0,float(z)});
 std::vector<uint64_t> events;FixedStep clock;unsigned frame=0,tick=0;double dropped=0;uint32_t clip=3000;CHECK(boss.playClip(clip,false,0));
 while(clip<3010 && tick<10000) {
  float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:frame%2?1.f/30:1.f/20;
  if(schedule==4 && frame==25)dt=.3f; // existing bounded catch-up may discard wall time
  const int n=clock.advance(dt);dropped+=clock.droppedSeconds();++frame;
  for(int j=0;j<n && clip<3010;++j) {
   ++tick;anim.update(FixedStep::kStep);anim.evaluate();BossMoveInput move;move.root_motion=false;boss.update(nullptr,{},move);
   HitEvent hits[256];const unsigned count=cw.takeHits(hits,256);
   for(unsigned k=0;k<count;++k)events.push_back((uint64_t(tick)<<32)|(uint64_t(clip)<<16)|uint16_t(hits[k].target));
   if(boss.clipState().finished){++clip;if(clip<3010)CHECK(boss.playClip(clip,false,0));}
  }
 }
 CHECK(clip==3010 && !events.empty());if(schedule==4)CHECK(dropped>0);
 boss.release();world.removeModel(model);world.shutdown();anim.shutdown();return events;
}
static void arena(const char* root,const CharacterData& player) {
 CollisionData data;CHECK(loadCollision((std::string(root)+"/maps/m10_01_00_00/collision.dsc").c_str(),&data)==LoadError::None);
 CollisionWorld world;CHECK(world.init(&data));CollisionQuery q;CHECK(q.init(&world));
 {
  const Vec3 feet(28.9632034f,15.8284473f,120.0662155f),wish(.20f,0,-.023f);
  LargeBodyDesc source;source.radius=taurus_source::kRadius;source.height=taurus_source::kHeight;source.ground_radius=source.radius;
  LargeBodyDiagnostics diagnostic;
  const auto plain=moveLargeBody(q,{},source,feet,wish,nullptr,0,true);
  const auto observed=moveLargeBody(q,{},source,feet,wish,nullptr,0,true,&diagnostic);
  CHECK(length(plain.feet-observed.feet)==0);CHECK(plain.blocked==observed.blocked && plain.iterations==observed.iterations && plain.on_ground==observed.on_ground);
  CHECK(observed.blocked && diagnostic.sweep_count>0 && diagnostic.sweep_count<=3);CHECK(diagnostic.sweeps[0].contact);
  const auto tri=diagnostic.sweeps[0].hit.surface.triangle;CHECK(tri<data.triangle_count);
  if(tri<data.triangle_count)CHECK(!std::strcmp(data.parts[data.triangles[tri].part].name,"h1117B1"));
  CHECK(length(diagnostic.applied-(observed.feet-feet))==0);
  ds::runtime::TaurusMovementTrace ring;
  for(unsigned i=0;i<ring.kCapacity+7;++i){ds::runtime::TaurusMovementSample s;s.frame=i;s.clip=i;s.blocked=true;s.physical=diagnostic;ring.add(s);}
  CHECK(ring.count()==ring.kCapacity && ring.events()==ring.kCapacity+7);CHECK(ring.firstBlock() && ring.firstBlock()->frame==0);
  CHECK(ring.at(0).frame==7 && ring.at(ring.count()-1).frame==ring.kCapacity+6);ring.clear();CHECK(!ring.count() && !ring.events() && !ring.firstBlock());
  printf("Taurus diagnostic identity tri=%u part=h1117B1 trace_bytes=%zu response_unchanged=1\n",tri,sizeof(ring));
 }
 const Vec3 start(13.8657f,15.8416f,117.4947f);LargeBodyDesc d;d.radius=1.5f;d.height=3.5f;
 const auto old=moveLargeBody(q,{},d,start,{.1f,0,.02f},nullptr,0,true);
 auto current=moveLargeBody(q,{},d,start,{0,0,.1f},nullptr,0,true);
 CHECK(old.blocked);CHECK(current.feet.z>start.z+.09f);
 Vec3 p=current.feet;
 for(unsigned i=0;i<20;++i){current=moveLargeBody(q,{},d,p,{0,0,.1f},nullptr,0,true);CHECK(current.feet.z>=p.z);p=current.feet;}
 const Vec3 outside=p;unsigned blocked=0;
 for(unsigned i=0;i<40;++i){current=moveLargeBody(q,{},d,p,{0,0,-.1f},nullptr,0,true);blocked+=current.blocked;p=current.feet;}
 CHECK(blocked>0);CHECK(p.z>start.z);printf("Taurus real h1117B1 separating: originalZ=%.5f old=%.5f outward=%.5f inward-stop=%.5f blocks=%u\n",start.z,old.feet.z,outside.z,p.z,blocked);
 for(const Vec3 p:{Vec3(43.4778f,15.85f,118.1041f),Vec3(45.7163f,15.85f,117.7978f)}) {
  GroundHit g;CHECK(q.groundQuery(p,.55f,1,1.5f,&g));CHECK(g.height<=p.y+.55f && g.height>=p.y-1);
 }
 Vec3 narrow(33.5663f,15.7735f,120.2516f),wide=narrow;
 for(unsigned i=0;i<30;++i){d.ground_radius=.5f;narrow=moveLargeBody(q,{},d,narrow,{.1f,0,-.01f},nullptr,0,true).feet;
  d.ground_radius=d.radius;wide=moveLargeBody(q,{},d,wide,{.1f,0,-.01f},nullptr,0,true).feet;}
 printf("Taurus h1117B1 footprint: legacy=(%.5f %.5f %.5f) sourceRadius=(%.5f %.5f %.5f)\n",narrow.x,narrow.y,narrow.z,wide.x,wide.y,wide.z);
 CHECK(wide.x>narrow.x+.5f);CHECK(wide.y<16.5f);
 EngineWorldCollision col;CHECK(col.bind(&q));CharacterController climber;
 climber.setStart({48.55f,16.0579f,117.20f},-1.353f,nullptr);
 for(unsigned i=0;i<60;++i)climber.update({},0,1.f/60,&col);
 printf("Taurus ladder point support grounded=%u y=%.5f\n",unsigned(climber.grounded()),climber.position().y);
 CHECK(climber.grounded());
 NavMesh nav;CHECK(nav.init(&data));
 Vec3 bridge(33.5663f,15.7735f,120.2516f);NavFilter walking;walking.allow_drop=walking.allow_ladder=walking.allow_unknown=false;
 for(unsigned i=0;i<100;++i){NavPoint support;CHECK(nav.nearestPoly(bridge,2,walking,&support));d.ground_reference_known=true;d.ground_reference_y=support.pos.y;bridge=moveLargeBody(q,{},d,bridge,{.1f,0,-.01f},nullptr,0,true).feet;CHECK(bridge.y<=support.pos.y+d.step_height+.05f);}
 CHECK(bridge.x>40);printf("Taurus NVM-grounded bridge: %.5f %.5f %.5f\n",bridge.x,bridge.y,bridge.z);
 LadderSet ladders;ladders.build(nav);
 bool from_top=false;const Vec3 face(.976281f,0,-.216507f);
 const int ladder=ladders.findStart(climber.position(),face,&from_top);CHECK(ladder>=0 && !from_top);
 CharacterController::LadderClip clips[CharacterController::kLadderMoves];
 const uint32_t ids[]={7010,7011,7012,7013,7014,7020,7021,7022,7023,7024};
 for(unsigned i=0;i<CharacterController::kLadderMoves;++i){auto& l=clips[i];const int ai=indexOf(player,ids[i]);CHECK(ai>=0);l.clip_id=ids[i];l.duration=player.anims[ai].duration;l.count=l.kMaxSamples;
  for(int k=0;k<l.count;++k){Vec3 delta;float yaw;CHECK(rootMotionDelta(player,unsigned(ai),0,l.duration*float(k)/(l.count-1),&delta,&yaw));l.forward[k]=delta.z;l.up[k]=delta.y;l.turn[k]=yaw;}}
 CHECK(climber.setLadderClips(clips));
 if(ladder>=0){const auto& l=ladders.ladder(unsigned(ladder));CHECK(climber.startClimb({l.foot,l.facing,l.top},false,&col));PlayerInput up;up.move_z=1;
  for(unsigned i=0;i<6000 && climber.state()==CharacterState::Climbing;++i)climber.update(up,0,1.f/60,&col);
  printf("Taurus real ladder top: %.5f %.5f %.5f sourceTop=%.5f state=%u\n",climber.position().x,climber.position().y,climber.position().z,l.top,unsigned(climber.state()));CHECK(climber.position().y>24);CHECK(climber.state()!=CharacterState::Climbing);}
 nav.shutdown();
 col.bind(nullptr);
 q.shutdown();world.shutdown();freeCollision(&data);
}
static void ai(const char* root,const CharacterData& model) {
 OriginalAi vm;CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),"m10_01_00_00"));
 bool inside=false;CHECK(vm.data()->contains(1012701,{22.8f,16,120.7f},inside)&&inside);
 CHECK(vm.data()->contains(1012701,{52,16,118},inside)&&!inside);
 AsylumDemonController c;SourceBossProfile p;p.hp=taurus_source::kHp;p.turn_rate=taurus_source::kTurnRate;p.standby=9001;p.entrance=9061;p.source_only=true;
 CHECK(c.configureSource(p));OriginalBoss source;CHECK(source.attachSource(vm,c,"m10_01_00_00",1010700,225000,225000));c.reset();CHECK(c.enterEncounter());CHECK(!c.takeDamage(1));CHECK(c.hp()==1214);CHECK(c.beginEntrance());CHECK(!c.takeDamage(1));CHECK(c.hp()==1213);
 AsylumDemonInput in;in.dt=1.f/30;in.boss_feet={2,15.5f,114};in.player_feet={6,15.5f,115};in.clip_id=9061;in.clip_finished=true;
 auto out=c.update(in);CHECK(out.clip_id==0 && c.state()==AsylumDemonState::Idle);
 in.target_distance_known=true;in.target_distance=2;in.player_in_arena=true;in.source_combo=true;in.run_available=true;in.backstep_available=true;
 unsigned starts=0;
 for(unsigned i=0;i<1200;++i) {
  source.advance(in.dt);out=c.update(in);
  if(out.play_clip){in.clip_id=out.clip_id;in.clip_time=0;in.clip_finished=false;if(out.clip_id>=3000 && out.clip_id<3014)++starts;}
  else {in.clip_time+=in.dt;const int index=indexOf(model,in.clip_id);CHECK(index>=0);in.clip_finished=index>=0 && in.clip_time>=model.anims[index].duration;}
  in.boss_yaw+=out.turn;
  const int active=indexOf(model,in.clip_id);in.source_combo=active>=0 && sourceActionFlag(model,unsigned(active),in.clip_time,23);
 }
 CHECK(source.error()==nullptr);CHECK(source.decisions()>0);CHECK(starts>0);
 CHECK(c.takeDamage(c.hp()));in.clip_id=2200;in.clip_finished=true;out=c.update(in);CHECK(out.victory);CHECK(!c.update(in).victory);
 c.reset();CHECK(c.enterEncounter());CHECK(c.hp()==1215);printf("Taurus original decisions=%u attack starts=%u If=%u error=%s\n",source.decisions(),starts,source.ifCalls(),source.error()?source.error():"none");
}
static void tower(const char* root,const CharacterData& model) {
 OriginalAi vm;CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),"m10_01_00_00"));
 AsylumDemonController c;SourceBossProfile p;p.hp=1215;p.standby=9001;p.entrance=9061;p.source_only=true;CHECK(c.configureSource(p));
 OriginalBoss source;CHECK(source.attachSource(vm,c,"m10_01_00_00",1010700,225000,225000));c.reset();CHECK(c.enterEncounter());CHECK(c.resumeSourceEncounter());
 AsylumDemonInput in;in.dt=1.f/60;in.boss_feet={47.101f,15,119.274f};in.player_feet={58.4f,24.86f,117.5f};in.player_in_arena=true;in.backstep_available=in.run_available=true;
 unsigned jump=0,taunt=0;
 for(unsigned tick=0;tick<10000 && !jump;++tick){
  source.advance(in.dt);auto command=c.update(in);in.boss_yaw+=command.turn;
  if(command.play_clip){in.clip_id=command.clip_id;in.clip_time=0;in.clip_finished=false;if(in.clip_id==3009)++jump;if(in.clip_id>=3010 && in.clip_id<=3012)++taunt;}
  else {in.clip_time+=in.dt;const int index=indexOf(model,in.clip_id);CHECK(index>=0);in.clip_finished=index>=0 && in.clip_time>=model.anims[index].duration;}
 }
 printf("Taurus source tower fixture If=%u taunts=%u jump3009=%u error=%s\n",source.ifCalls(),taunt,jump,source.error()?source.error():"none");
 CHECK(!source.error());CHECK(source.ifCalls()>0);CHECK(taunt>0 && jump>0);
}
static void towerAnchorAdmission(const char* root) {
 // Actual blocked endpoint, source point1012741 and source Act09/If2. A centre
 // distance is 1.2595m, native GetDist subtracts hitRadius1.5m. No movement,
 // collision or flag writes are used to manufacture the GOAL completion.
 for(bool native:{false,true}) {
  OriginalAi vm;CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),"m10_01_00_00"));
  AsylumDemonController c;SourceBossProfile p;p.hp=taurus_source::kHp;p.standby=9001;p.entrance=9061;p.source_only=true;p.point_body_radius=native?taurus_source::kRadius:0;
  CHECK(c.configureSource(p));OriginalBoss source;CHECK(source.attachSource(vm,c,"m10_01_00_00",1010700,225000,225000));c.reset();CHECK(c.enterEncounter());CHECK(c.resumeSourceEncounter());
  AsylumDemonInput in;in.dt=1.f/60;in.boss_feet={47.5195847f,16.0876331f,118.7963257f};in.player_feet={49.9247437f,24.8109665f,116.8930511f};in.player_in_arena=true;in.run_available=true;
  for(unsigned step=0;step<3;++step){source.advance(in.dt);auto command=c.update(in);if(command.play_clip)in.clip_id=command.clip_id;in.boss_yaw+=command.turn;}
  CHECK(!source.error());CHECK(native?source.ifCalls()==1:source.ifCalls()==0);
  printf("Taurus source point admission native=%u If=%u state=%u clip=%u\n",unsigned(native),source.ifCalls(),unsigned(c.state()),in.clip_id);
 }
 AsylumDemonController c;SourceBossProfile invalid;invalid.point_body_radius=-1;CHECK(!c.configureSource(invalid));invalid.point_body_radius=INFINITY;CHECK(!c.configureSource(invalid));invalid.point_body_radius=NAN;CHECK(!c.configureSource(invalid));
}
static void rootTrackFrames(const CharacterData& data) {
 AnimationSystem anim;AnimSystemConfig config;config.max_models=2;config.max_instances=2;CHECK(anim.init(config));
 CharacterWorld world;CHECK(world.init(&anim,2,2));const int model=world.addModel(&data,"c2250");CombatWorld combat;CHECK(combat.init(4,16));BossActor boss;CHECK(boss.spawn(&world,&anim,&combat,model,{0,0,0},.7f));
 for(bool clip_space:{false,true})for(unsigned schedule=0;schedule<4;++schedule)for(unsigned ai=0;ai<data.anim_count;++ai) {
  const auto& clip=data.anims[ai];if(!clip_space && clip.id!=3009)continue;
  Vec3 expected;float root_yaw=0;if(!rootMotionDelta(data,ai,0,clip.duration,&expected,&root_yaw))continue;
  const float cs=std::cos(.7f),sn=std::sin(.7f);expected={cs*expected.x+sn*expected.z,expected.y,-sn*expected.x+cs*expected.z};
  CHECK(boss.setPlacement({0,0,0},.7f));CHECK(boss.playClip(clip.id,false,0));FixedStep clock;unsigned frame=0;
  while(!boss.clipState().finished && frame<10000) {
   double delta=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20:(frame%3==0?1./60:frame%3==1?1./30:1./20);
   if(schedule==3 && frame%41==40)delta=.1;if(schedule==3 && frame%103==102)delta=.2;if(schedule==3 && frame%509==508)delta=.6;
   const int steps=clock.advance(delta);anim.update(float(steps)*FixedStep::kStep);anim.evaluate();BossMoveInput move;move.clip_space_root=clip_space;move.follow_ground=false;boss.setAttacksEnabled(false);boss.update(nullptr,{},move);++frame;
  }
  const float error=length(boss.feet()-expected);
  if(clip_space)CHECK(error<.004f);else CHECK(error>5);
  CHECK(std::fabs(boss.yaw()-(.7f+root_yaw))<.004f);
  if(clip.id==3009)printf("Taurus source root frame native=%u schedule=%u error=%.7f endpoint=(%.5f %.5f %.5f)\n",unsigned(clip_space),schedule,error,boss.feet().x,boss.feet().y,boss.feet().z);
 }
 // Actual source jump interruption/resource ownership. These are component
 // fixtures, not ordinary-input combat or native failure-recovery acceptance.
 CHECK(boss.playClip(3009,false,0));
 for(unsigned tick=0;tick<90;++tick){anim.update(1.f/60);anim.evaluate();BossMoveInput move;move.clip_space_root=true;boss.update(nullptr,{},move);}
 const Vec3 interrupted=boss.feet();CHECK(boss.playClip(0,true,0));anim.update(1.f/60);anim.evaluate();BossMoveInput idle;idle.clip_space_root=true;boss.update(nullptr,{},idle);CHECK(length(interrupted-boss.feet())<.001f);
 boss.release();boss.release();CHECK(!boss.active());anim.update(1.f/60);anim.evaluate();boss.update(nullptr,{},idle);
 int pins[4];for(int& pin:pins){pin=combat.add({.3f,1.7f,0},{0,0,0});CHECK(pin>=0);}
 CHECK(!boss.spawn(&world,&anim,&combat,model,{0,0,0},0));CHECK(!boss.active());
 combat.remove(pins[0]);CHECK(boss.spawn(&world,&anim,&combat,model,{0,0,0},0));CHECK(boss.playClip(3009,false,0));boss.release();
 for(unsigned i=1;i<4;++i)combat.remove(pins[i]);world.shutdown();anim.shutdown();
}
int main(int argc,char** argv){if(argc!=2)return 2;const std::string root=argv[1];
 CHECK(TaurusInputTest::fixtureSaves(20,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/id","sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m72-test"));
 CHECK(!TaurusInputTest::fixtureSaves(0,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/id","sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m72-test"));
 CHECK(!TaurusInputTest::fixtureSaves(25,"sdmc:/production","sdmc:/production"));
 CharacterData boss,player;CHECK(loadCharacter((root+"/maps/m10_01_00_00/chars/c2250/c2250.dsa").c_str(),&boss)==LoadError::None);
 CHECK(loadCharacter((root+"/maps/m10_01_00_00/chars/c0000/c0000.dsa").c_str(),&player)==LoadError::None);
 if(boss.combat){CHECK(boss.combat->hp==1215 && boss.combat->body_radius==1.5f);CHECK(boss.body_volume_count>0);for(float step:{1.f/60,1.f/30,1.f/20})attacks(boss,step);}else CHECK(false);
 auto canonical=fixedContacts(boss,0);for(unsigned schedule=1;schedule<5;++schedule)CHECK(fixedContacts(boss,schedule)==canonical);
 CharacterData pack;CHECK(loadCharacter((root+"/maps/m10_01_00_00/chars/c0000/wp_a23.dsa").c_str(),&pack)==LoadError::None); // the clips of the class are in its pack since the weapon classes
 CharacterData both=pack;both.hit_volumes=player.hit_volumes;both.hit_volume_count=player.hit_volume_count;both.dummies=player.dummies;both.dummy_count=player.dummy_count;CHECK(pack.bone_count==player.bone_count);
 falling(both);fallingContact(boss,both);freeCharacter(&pack);progression();ai(argv[1],boss);tower(argv[1],boss);towerAnchorAdmission(argv[1]);rootTrackFrames(boss);arena(argv[1],player);freeCharacter(&player);freeCharacter(&boss);printf("Taurus: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
