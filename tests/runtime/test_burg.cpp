// Real converted Burg, ordinary movement input; no renderer or direct route repositioning.
#include "gameplay/testing/burg_input_test.h"
#include "gameplay/testing/burg_combat_test.h"
#include "gameplay/ai/hollow_ai_navigation.h"
#include "gameplay/ai/hollow_ai.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/character/player_items.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/camera/third_person_camera.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/burg_source_tables.h"
#include "engine/collision/collision_query.h"
#include "engine/nav/nav_query.h"
#include "engine/nav/agent_motion.h"
#include "engine/anim/character.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "engine/nav/navmesh.h"
#include "runtime/burg_transition.h"
#include "gameplay/progression/firelink_lift_source.h"
#include "runtime/map_paths.h"
#include "runtime/player_session.h"
#include <cstring>
#include <cstdio>
#include <cmath>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);}}while(0)
int main(int argc,char**argv){
 if(argc!=2)return 2;
 const Vec3 mid=(vec3(burg_source::kSeamA)+vec3(burg_source::kSeamB))*.5f,normal=vec3(burg_source::kIntoBurg);
 CHECK(runtime::crossesBurgSeam(1002,mid-normal*.1f,mid+normal*.1f));
 // The receiving Firelink HKX edge differs from the receiving Burg edge.
 // Test the source edge for this direction instead of the opposite aperture.
 const Vec3 firelink_mid=(vec3(burg_source::kFirelinkSeamA)+vec3(burg_source::kFirelinkSeamB))*.5f;
 CHECK(runtime::crossesBurgSeam(1001,firelink_mid+normal*.1f,firelink_mid-normal*.1f));
 CHECK(!runtime::crossesBurgSeam(1002,mid+normal*.1f,mid-normal*.1f));
 CHECK(!runtime::crossesBurgSeam(1002,mid-normal*.1f+Vec3(0,2,0),mid+normal*.1f+Vec3(0,2,0)));
 CHECK(!runtime::crossesBurgSeam(1002,mid-normal*2,mid+normal*2));
 {using namespace gameplay::firelink_lift_source;
  const float zm=(kSeamZ[0]+kSeamZ[1])*.5f;
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-3.22f,kSeamY,zm})==world_maps::Burg);
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-3.24f,kSeamY,zm})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-7.22f,kSeamY,zm})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Burg,{-3.34f,kSeamY,zm})==world_maps::Firelink);
  CHECK(runtime::liftSeamTarget(world_maps::Burg,{-3.30f,kSeamY,zm})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Burg,{-3.22f,kSeamY,zm})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-3.22f,kSeamY,kSeamZ[0]-.1f})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-3.22f,kSeamY,kSeamZ[1]+.1f})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Burg,{-3.34f,kSeamY,kSeamZ[0]-.1f})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-3.22f,30.f,zm})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Burg,{-3.34f,30.f,zm})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-3.22f,kSeamY-kSeamYBand-.1f,zm})==0);
  CHECK(runtime::liftSeamTarget(world_maps::Asylum,{-3.22f,kSeamY,zm})==0);
  // Vertical motion alone (lift platforms ride at x -7.22) never selects a target.
  for(float y=-45;y<35;y+=.25f){CHECK(runtime::liftSeamTarget(world_maps::Firelink,{-7.22f,y,-106.8f})==0);}
  CHECK(runtime::liftSeamTarget(world_maps::Firelink,{std::nanf(""),kSeamY,zm})==0);
  // The doorway hop is gated on ground under the feet (same query as the arrival check).
  struct SlabFloor:WorldCollision {
    float y=0,ny=1;bool present=true;bool valid()const override{return true;}
    bool raycast(const Vec3& o,const Vec3& d,float max,SurfaceHit* h)const override {
      if(!present||d.y>=0||o.y<y||o.y-y>max)return false;
      if(h){h->point={o.x,y,o.z};h->normal={0,ny,0};h->distance=o.y-y;}return true;
    }
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
  } slab;
  slab.y=kSeamY;
  CHECK(runtime::liftSeamGrounded(slab,{-3.22f,kSeamY,zm}));
  CHECK(runtime::liftSeamGrounded(slab,{-3.22f,kSeamY+.3f,zm}));
  CHECK(!runtime::liftSeamGrounded(slab,{-3.22f,kSeamY+.5f,zm}));   // hop: feet > 0.4 m above the floor
  CHECK(!runtime::liftSeamGrounded(slab,{-3.22f,kSeamY+1.5f,zm}));
  slab.ny=.5f;CHECK(!runtime::liftSeamGrounded(slab,{-3.22f,kSeamY,zm})); // too steep
  slab.ny=1;slab.present=false;CHECK(!runtime::liftSeamGrounded(slab,{-3.22f,kSeamY,zm}));
 }
 ProgressionState p;p.newGame(7);CHECK(p.initializeKnightEquipment());CHECK(p.addSouls(1234)==1234);
 CHECK(p.setFlag(11810000));CHECK(p.setFlag(71100026));CHECK(p.enterMap(1002));
 CHECK(p.awardLot(1082)==ProgressionState::LotResult::Awarded);
 BonfireController bonfire;CHECK(bonfire.interact(1021960,p)==BonfireController::Result::Rested);
 CHECK(p.enterMap(1001));CHECK(!p.flag(burg_source::kBonfireFlag));CHECK(p.loseSouls({-47,-21,35}));
 CHECK(p.enterMap(1002));CHECK(p.recoverSouls()==0);CHECK(p.enterMap(1001));CHECK(p.recoverSouls()==1234);
 AsylumSaveData saved;saved.checkpoint_valid=true;saved.checkpoint_entity=1022960;saved.checkpoint_position={-51,-60,-55};saved.progression=p.snapshot();
 uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];size_t size=AsylumSaveCodec::encode(saved,bytes,sizeof(bytes));CHECK(size>0);
 AsylumSaveData restored;CHECK(AsylumSaveCodec::decode(bytes,size,&restored));CHECK(restored.checkpoint_entity==1022960);
 CHECK(bonfire.interact(burg_source::kBonfire,p)==BonfireController::Result::Rested);
 CHECK(p.flag(burg_source::kBonfireFlag));CHECK(p.estusCapacity()==5 && p.quantity(201)==10);
 // Existing source policy retains excess charges from a higher-kindled bonfire.
 CHECK(p.consume(201,8));CHECK(bonfire.interact(burg_source::kBonfire,p)==BonfireController::Result::AlreadyRested);
 CHECK(p.quantity(201)==5);
 CHECK(!p.human());
 CHECK(bonfire.checkAction(burg_source::kBonfire,BonfireController::Action::Kindle,p)==BonfireController::ActionResult::Hollow);
 saved.progression=p.snapshot();saved.checkpoint_entity=burg_source::kCheckpoint;saved.checkpoint_position={.025058f,-10.02f,59.302578f};
 size=AsylumSaveCodec::encode(saved,bytes,sizeof(bytes));CHECK(size>0);CHECK(AsylumSaveCodec::decode(bytes,size,&restored));
 ProgressionState reloaded;CHECK(reloaded.restore(restored.progression));CHECK(reloaded.currentMap()==1001);
 CHECK(reloaded.souls()==1234 && reloaded.flag(71100026) && reloaded.flag(11810000));
 CHECK(reloaded.weapon()==p.weapon() && reloaded.shield()==p.shield());
 CHECK(reloaded.stats().maxStamina()==p.stats().maxStamina());
 char path[1024];std::snprintf(path,sizeof(path),"%s/scene.dsm",argv[1]);SceneData scene;CHECK(loadScene(path,&scene)==LoadError::None);
 Vec3 entry;float yaw=0;CHECK(runtime::findMapSpawn(scene,burg_source::kEntrySpawn,&entry,&yaw));CHECK(length(entry-Vec3(-47.77f,-21.79f,35.62f))<.001f);
 CHECK(runtime::findMapSpawn(scene,burg_source::kCheckpoint,&entry,&yaw));freeScene(&scene);
 for(unsigned repeat=0;repeat<3;++repeat){
 std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);CollisionData data;CHECK(loadCollision(path,&data)==LoadError::None);if(!data.data)return 1;
 CollisionWorld world;CHECK(world.init(&data));
 // The walls of light stand until the player walks through them (EMEVD 11010090); this route begins behind that.
 for(uint32_t p=0;p<data.part_count;++p)for(const char* wall:{"o1416_0000","o1419_0000"})if(!std::strcmp(data.parts[p].name,wall))world.setPartEnabled(p,false);
 CollisionQuery q;CHECK(q.init(&world));EngineWorldCollision adapter;CHECK(adapter.bind(&q));MapFallTriggers falls;CHECK(falls.bind(world,burg_source::kFallParts));
 if(repeat==0) {
   char prior[1024];std::snprintf(prior,sizeof(prior),"%s/../m10_02_00_00/collision.dsc",argv[1]);
   CollisionData old;CHECK(loadCollision(prior,&old)==LoadError::None);
   CollisionWorld oldworld;CHECK(oldworld.init(&old));CollisionQuery oldquery;CHECK(oldquery.init(&oldworld));
   EngineWorldCollision oldadapter;CHECK(oldadapter.bind(&oldquery));
   CharacterController traveller;traveller.setStart({-45,-33.67f,8.2f},-1,&oldadapter);
   bool crossed=false;
   for(unsigned frame=0;frame<600;++frame) {
     const Vec3 from=traveller.position();Vec3 direction=Vec3(-48.3f,-33.6f,10.9f)-from;direction.y=0;
     direction=normalize(direction);PlayerInput in;in.move_x=direction.x;in.move_z=-direction.z;
     traveller.update(in,0,1.f/60,&oldadapter);
     if(runtime::crossesBurgSeam(1002,from,traveller.position())) {
       const Vec3 anchor=traveller.position();const float hp=traveller.health();
       CHECK(traveller.shortMove(anchor,traveller.yaw(),&adapter));
       CHECK(length(traveller.position()-anchor)<.2f);CHECK(traveller.grounded());CHECK(traveller.health()==hp);
       crossed=true;break;
     }
   }
   CHECK(crossed);
   // Real collision on both maps; no stale collision/resource pointer may survive death.
   char firelink_scene[1024];std::snprintf(firelink_scene,sizeof(firelink_scene),"%s/../m10_02_00_00/scene.dsm",argv[1]);
   SceneData home_scene;CHECK(loadScene(firelink_scene,&home_scene)==LoadError::None);Vec3 checkpoint;float checkpoint_yaw=0;
   CHECK(runtime::findMapSpawn(home_scene,1022960,&checkpoint,&checkpoint_yaw));freeScene(&home_scene);
   runtime::PlayerSession life;CHECK(life.place({-16.9f,-13.3673f,64.04f},0,adapter));
   ProgressionState death_state;death_state.newGame(7);CHECK(death_state.initializeKnightEquipment());death_state.setFlag(11810000);death_state.setFlag(71100026);
   death_state.enterMap(1002);BonfireController().interact(1021960,death_state);death_state.enterMap(1001);death_state.addSouls(321);
   life.controller().damage(1000);CHECK(life.controller().health()==0);CHECK(death_state.loseSouls(life.controller().position()));
   const Vec3 bloodstain=death_state.recovery().position;CHECK(death_state.snapshot().recovery_map==1001);
   life.requestRespawn();CHECK(life.place(checkpoint,checkpoint_yaw,oldadapter));CHECK(life.controller().grounded());
   const Vec3 resolved=life.controller().position();
   std::printf("Cross-map native Firelink checkpoint requested=(%.5f %.5f %.5f) resolved=(%.5f %.5f %.5f) offset=%.5f\n",checkpoint.x,checkpoint.y,checkpoint.z,resolved.x,resolved.y,resolved.z,length(resolved-checkpoint));
   CHECK(life.controller().health()==life.controller().maxHealth());death_state.enterMap(1002);
   CHECK(!death_state.recoveryOnCurrentMap());CHECK(death_state.recoverSouls()==0);
   CHECK(death_state.recovery().souls==321&&length(death_state.recovery().position-bloodstain)<.001f);
   CHECK(death_state.flag(11810000)&&death_state.flag(71100026)&&!death_state.flag(11010976));
   AsylumSaveData cross_saved;cross_saved.progression=death_state.snapshot();cross_saved.checkpoint_valid=true;
   cross_saved.checkpoint_entity=1022960;cross_saved.checkpoint_position=checkpoint;cross_saved.checkpoint_yaw=checkpoint_yaw;
   const auto cross_bytes=AsylumSaveCodec::encode(cross_saved,bytes,sizeof(bytes));CHECK(cross_bytes>0);
   AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,cross_bytes,&decoded));ProgressionState continued;CHECK(continued.restore(decoded.progression));
   CHECK(continued.currentMap()==1002&&continued.snapshot().recovery_map==1001&&continued.recovery().souls==321);
   CHECK(decoded.checkpoint_entity==1022960&&continued.weapon()==death_state.weapon());
   oldquery.shutdown();oldworld.shutdown();freeCollision(&old);
 }
 NavMesh nav;CHECK(nav.init(&data));NavQuery query;CHECK(query.init(&nav,4096));NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
 NavPoint start,end;CHECK(nav.projectPoint({-49.2f,-33.2f,11.35f},1,2,filter,&start));CHECK(nav.projectPoint({1,-10.02f,59.5f},1,2,filter,&end));NavPath navpath;CHECK(query.findPath(start,end,filter,&navpath,4096)==NavStatus::Success);CHECK(query.pathValid(navpath,filter));

 if(repeat==0) {
   // Exact failed source Approach request from the integrated group run.
   NavLocateResult invalid;CHECK(!locateHollowGoal(nav,{-14.66f,-13.44f,65.50f},filter,&invalid));
   HollowAiOutput output;output.state=HollowAiState::Tactic;output.move=true;output.source_approach=true;output.target_visible=false;
   Vec3 anchor;CHECK(useHollowApproachGoal(output,false,{-16.94f,-13.23f,61.98f},{900,800,700},&anchor));
   CHECK(anchor.x==-16.94f && anchor.z==61.98f);
   NavPoint goal;uint8_t slot;CHECK(findHollowApproachGoal(nav,anchor,3.7f,2,0,0,nullptr,0,&goal,&slot));
   NavLocateResult validated;CHECK(locateHollowGoal(nav,goal.pos,filter,&validated));
 }
 if(repeat==0) {
   CharacterController picker;picker.setStart({-47.77f,-21.79f,35.62f},0,&adapter);
   BurgCombatTest input;ProgressionState state;state.newGame(7);state.initializeKnightEquipment();state.enterMap(1001);
   bool finished=false;unsigned grants=0;float elapsed=0;
   for(unsigned frame=0;frame<12000;++frame) {
     BurgCombatTest::View view;view.feet=picker.position();view.hp=picker.health();view.alive=picker.health()>0;
     view.grounded=picker.grounded();view.map=1001;view.treasure=state.flag(51010440);
     const auto command=input.tick(1.f/60,view,6);elapsed+=1.f/60;
     const auto& treasure=burg_encounter::kTreasures[0];const Vec3 target(treasure.x,treasure.y,treasure.z);
     if(command.a && canInteractAt(picker,adapter,target)) {
       if(collectBurgTreasure(0,state)==ProgressionState::LotResult::Awarded)++grants;
     }
     if(state.flag(51010440)) {finished=true;break;}
     PlayerInput control;control.move_x=command.direction.x;control.move_z=-command.direction.z;picker.update(control,0,1.f/60,&adapter);
     if(command.exit)break;
   }
   std::printf("Burg treasure ordinary input elapsed=%.3f feet=(%.3f %.3f %.3f) grants=%u flag=%u\n",elapsed,picker.position().x,picker.position().y,picker.position().z,grants,unsigned(state.flag(51010440)));
   CHECK(finished&&grants==1);CHECK(state.quantity(400)==1);
 }
 if(repeat==0) {
   CharacterController walker;walker.setStart({.025058f,-10.02f,59.302578f},0,&adapter);
   BurgCombatTest input;bool reached=false;float elapsed=0;
   for(unsigned frame=0;frame<3600;++frame) {
     BurgCombatTest::View view;view.feet=walker.position();view.hp=walker.health();view.alive=true;
     view.grounded=walker.grounded();view.map=1001;view.souls=321;
     const auto command=input.tick(1.f/60,view,7);elapsed+=1.f/60;
     if(input.phase()==BurgCombatTest::Phase::AwaitDeath){reached=true;break;}
     PlayerInput control;control.move_x=command.direction.x;control.move_z=-command.direction.z;
     walker.update(control,0,1.f/60,&adapter);CHECK(walker.position().y>-16);
   }
   CHECK(reached);CHECK(length(walker.position()-Vec3(-17,-13.36f,64))<.4f);
   const Vec3 npc(-10.055f,-11.5f,68.093f);const float yaw=-1.60806f;
   auto in_fov=[&](Vec3 pos){return std::fabs(std::remainder(std::atan2(pos.x-npc.x,pos.z-npc.z)-yaw,6.2831853f))<=1.047198f;};
   CHECK(!in_fov({-5,-10,70}));CHECK(in_fov(walker.position()));
   std::printf("Burg death input stairs elapsed=%.3f reached=%u feet=(%.3f %.3f %.3f) source_fov=%u\n",elapsed,unsigned(reached),walker.position().x,walker.position().y,walker.position().z,unsigned(in_fov(walker.position())));
   const Vec3 stain=walker.position();walker.setStart({.025058f,-10.02f,59.302578f},0,&adapter);
   BurgCombatTest recovery;bool picked=false;
   for(unsigned frame=0;frame<3600;++frame) {
     BurgCombatTest::View view;view.feet=walker.position();view.hp=walker.health();view.alive=true;
     view.grounded=walker.grounded();view.map=1001;view.recovery_map=1001;view.recovery_souls=321;view.recovery=stain;
     const auto command=recovery.tick(1.f/60,view,7);
     if(command.a&&canInteractAt(walker,adapter,stain)){picked=true;break;}
     PlayerInput control;control.move_x=command.direction.x;control.move_z=-command.direction.z;
     walker.update(control,0,1.f/60,&adapter);CHECK(walker.position().y>-16);
   }
   CHECK(picked);CHECK(length(walker.position()-stain)<1.25f);
 }
 if(repeat==0)for(const auto& npc:burg_encounter::kNpcs) {
   std::snprintf(path,sizeof(path),"%s/chars/%s/%s.dsa",argv[1],npc.model,npc.model);CharacterData character;
   CHECK(loadCharacter(path,&character)==LoadError::None);bool found=false;
   for(unsigned i=0;i<character.instance_count;++i)if(!std::strcmp(character.instances[i].name,npc.part)) {
     found=true;Vec3 feet=vec3(character.instances[i].pos);SurfaceHit support;
     const bool supported=adapter.ground(feet+Vec3(0,.5f,0),1.5f,&support);CHECK(supported);
     if(supported)feet.y=support.point.y;
     // c2540_0025 and c2550_0009 stand 0.8-1.1 m off the mesh, with a free floor in between.
     NavLocateResult located;CHECK(locateHollowStart(nav,adapter,feet,filter,&located));
     CHECK(located.distance<=1.1f);CHECK(std::fabs(located.point.pos.y-feet.y)<=.65f);
     // Source street NPC 0010 must descend to the combat street without crossing a wall/drop.
     if(!std::strcmp(npc.part,"c2540_0010")) {
       NavLocateResult target;CHECK(locateOnNavmesh(nav,{-16.94f,-13.23f,61.98f},2,4,.75f,filter,&target)!=NavLocate::None);
       NavPath route;CHECK(query.findPath(located.point,target.point,filter,&route,4096)==NavStatus::Success);
       uint32_t waypoint=1;unsigned frames=0,blocked=0;NavAgentSettings settings;
       for(;frames<1800;++frames) {NavMoveOutput move;CHECK(stepAlongPath(nav,q,route,waypoint,feet,3,1.f/60,filter,nullptr,0,settings,&move));
         CHECK(move.result!=NavMoveResult::OffMesh && move.result!=NavMoveResult::Invalid);
         if(move.result==NavMoveResult::Blocked){++blocked;CHECK(length(move.feet-feet)<.0001f);}
         feet=move.feet;waypoint=move.waypoint;if(move.result==NavMoveResult::Reached)break;
       }
       std::printf("Burg NPC street path part=%s frames=%u blocked=%u endpoint=(%.3f %.3f %.3f)\n",npc.part,frames,blocked,feet.x,feet.y,feet.z);
       CHECK(frames<1800);CHECK(length(feet-Vec3(-16.94f,-13.23f,61.98f))<1);
     }
     std::printf("Burg support part=%s feet=(%.4f %.4f %.4f) polygon=%d nav_distance=%.4f\n",npc.part,feet.x,feet.y,feet.z,int(located.point.poly),located.distance);
   }
   CHECK(found);freeCharacter(&character);
 }
 const float dt=repeat==0?1.f/60:repeat==1?1.f/30:1.f/20;
 for(unsigned mode:{1u,2u}){
 CharacterController player;player.setStart(mode==1?Vec3(-47.77,-21.79,35.62):Vec3(-49.2,-33.19,11.35),0,&adapter);
 BurgInputTest driver;BurgInputTest::View v;v.map=1001;FixedStep clock;ThirdPersonCamera camera;camera.reset(player.position(),0,&adapter);bool finished=false;
 unsigned occluded=0,samples=0;float closest=100;
 for(unsigned frame=0;frame<unsigned(185/dt);++frame){
 v.feet=player.position();v.alive=player.health()>0;v.grounded=player.grounded();const auto input=driver.tick(dt,v,mode);
 // Explicit host UI acknowledgement. Real menu/bonfire/save processing is verified separately in Azahar.
 if(input.a && length(vec3(burg_source::kBonfirePosition)-player.position())<1.5f){v.menu=true;v.checkpoint=burg_source::kCheckpoint;}if(input.b)v.menu=false;
 if(input.exit){CHECK(driver.phase()==BurgInputTest::Phase::Done);finished=true;break;}
 PlayerInput in;in.move_x=input.direction.x;in.move_z=-input.direction.z;
 for(int step_index=0,steps=clock.advance(dt);step_index<steps;++step_index){const float step=FixedStep::kStep;auto from=player.position();player.update(in,0,step,&adapter);CHECK(player.position().y>-40);CHECK(falls.crossing(from,player.position()).part<0);}
 CameraSubject subject;subject.feet=player.position();subject.yaw=player.yaw();camera.update(subject,{},dt,&adapter);
 CHECK(camera.raysLastUpdate()<=6);CHECK(std::isfinite(camera.position().x));closest=std::fmin(closest,camera.collisionDistance());
 const Vec3 d=camera.position()-camera.focus();SurfaceHit hit;const float distance=length(d);++samples;if(distance>.001f&&adapter.raycast(camera.focus(),d*(1/distance),distance,&hit)&&hit.distance<distance-.03f)++occluded;
 }
 CHECK(finished);CHECK(length(player.position()-Vec3(2.6f,-10.02f,60.8f))<.3f);
 std::printf("Burg walk mode=%u dt=%.6f elapsed=%.2f camera_min=%.3f obstructed=%u/%u\n",mode,dt,driver.elapsed(),closest,occluded,samples);
 CHECK(occluded==0);
 }
 query.shutdown();nav.shutdown();q.shutdown();world.shutdown();freeCollision(&data);
 }
 std::printf("Burg: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
