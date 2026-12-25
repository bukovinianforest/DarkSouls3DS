#include "gameplay/character/source_locomotion.h"
#include "gameplay/character/animation_state.h"
#include "engine/anim/pose.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0,allocations=0,releases=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
static bool near(float a,float b,float e=.003f){return std::fabs(a-b)<e;}
struct Flat final:WorldCollision {
 bool wall=false;bool valid()const override{return true;}
 bool raycast(const Vec3&o,const Vec3&d,float distance,SurfaceHit*h)const override{
  if(d.y>=0||o.y<0)return false;
  float t=-o.y/d.y;if(t>distance)return false;
  if(h){h->point=o+d*t;h->normal={0,1,0};h->distance=t;}return true;
 }
 int resolveCapsule(Vec3*p,float,float)const override{if(p->y<0)p->y=0;if(wall)p->x=p->z=0;return 0;}
};
static CharacterController player(const CharacterData&d,Flat&w,unsigned weight=3,bool two=false){
 CharacterController p;CombatSettings s;s.native_stamina=true;s.native_regen=45;s.stamina_floor=-50;s.source_movement_class=weight%locomotion_source::kDeepWater;s.sprint_exhaustion_seconds=3;
 p.setCombatSettings(s);p.setResourceMaximums(100,93);p.setStart({},0,&w);CHECK(bindSourceLocomotion(d,p,weight,two));return p;
}
static int find(const CharacterData&d,uint32_t id){for(unsigned i=0;i<d.anim_count;++i)if(d.anims[i].id==id)return int(i);return -1;}
static void tick(CharacterController&p,Flat&w,PlayerInput input,unsigned n,float dt=1.f/60){for(unsigned i=0;i<n;++i)p.update(input,0,dt,&w);}
static void bindings(const CharacterData&d){
 Flat w;PlayerInput input;input.move_z=.5f;
 for(unsigned weight=1;weight<=4;++weight)for(bool two:{false,true}){
  auto p=player(d,w,weight,two);const auto&f=locomotion_source::kFamilies[weight-1];const unsigned prefix=two?100000:0;
  tick(p,w,input,1);CHECK(p.locomotionClipId()==prefix+unsigned(f.walk[0]));CHECK(!p.invulnerable());
  AnimationState animation;animation.update(p,1.f/60);CHECK(animation.request().id==p.locomotionClipId());CHECK(near(animation.request().time,p.locomotionTime()));
  auto full=input;full.move_z=1;tick(p,w,full,1);CHECK(p.locomotionClipId()==prefix+unsigned(weight==4?f.walk[0]:f.dash[0]));
  full.move_z=.97f;tick(p,w,full,1);CHECK(p.locomotionKind()==(weight==4?1u:2u));full.move_z=.95f;tick(p,w,full,1);CHECK(p.locomotionKind()==1);
  full.move_z=.97f;tick(p,w,full,1);CHECK(p.locomotionKind()==1);
  for(unsigned direction=0;direction<4;++direction){
   p=player(d,w,weight,two);auto in=input;in.lock_on=true;in.lock_target={0,0,-100};
   in.move_x=direction==2?-.5f:direction==3?.5f:0;in.move_z=direction==0?.5f:direction==1?-.5f:0;
   tick(p,w,in,2);CHECK(p.locomotionClipId()==prefix+unsigned(f.walk[direction]));CHECK(p.grounded());CHECK(!p.invulnerable());
  }
  p=player(d,w,weight,two);auto run=input;run.move_z=1;run.run=true;tick(p,w,run,120);CHECK(p.locomotionKind()==(weight==4?1u:3u));CHECK(weight==4?p.stamina()==93:near(p.stamina(),73));
 }
}
// MoveParam rows 40 to 55, the floors that wade: a walk alone, and a sprint of their own.
static void wading(const CharacterData&d){
 Flat w;PlayerInput input;input.move_z=.5f;unsigned water=0;
 for(const auto&f:locomotion_source::kFamilies){
  if(f.weight<=locomotion_source::kDeepWater || f.weight>locomotion_source::kWalkOnly)continue;
  ++water;const unsigned dry_weight=f.weight-locomotion_source::kDeepWater;
  for(bool two:{false,true}){
   auto p=player(d,w,f.weight,two);const unsigned prefix=two?100000:0;
   tick(p,w,input,1);CHECK(p.locomotionClipId()==prefix+unsigned(f.walk[0]));
   auto full=input;full.move_z=1;tick(p,w,full,3);CHECK(p.locomotionKind()==1);CHECK(p.locomotionClipId()==prefix+unsigned(f.walk[0]));
   auto run=full;run.run=true;tick(p,w,run,120);
   CHECK(p.locomotionKind()==(f.sprint<0?1u:3u));if(f.sprint>=0)CHECK(p.locomotionClipId()==prefix+unsigned(f.sprint));
   // As far in two seconds as the same load on land goes: never farther.
   auto land=player(d,w,dry_weight,two);p=player(d,w,f.weight,two);tick(p,w,full,120);tick(land,w,full,120);
   CHECK(length(p.position())>.2f);CHECK(dry_weight==4 || length(p.position())<length(land.position())*.8f);
   // Off the shore at a run: the water has none, so the walk goes on.
   p=player(d,w,dry_weight,two);tick(p,w,full,20);CHECK(bindSourceLocomotion(d,p,f.weight,two));
   const Vec3 shore=p.position();tick(p,w,full,30);
   CHECK(ds::isFinite(p.position()) && p.locomotionKind()==1 && length(p.position()-shore)>.2f);
  }
 }
 CHECK(water==4);
}
// MoveParam rows 20 to 35, a disguise: nothing but the walk of the load, whatever the player asks for.
static void disguised(const CharacterData&d){
 Flat w;unsigned rows=0;
 for(const auto&f:locomotion_source::kFamilies){
  if(f.weight<=locomotion_source::kWalkOnly)continue;
  ++rows;PlayerInput run;run.move_z=1;run.run=true;
  for(bool two:{false,true}){
   auto p=player(d,w,f.weight,two);tick(p,w,run,60);
   CHECK(p.locomotionKind()==1);CHECK(p.locomotionClipId()==(two?100000u:0u)+unsigned(f.walk[0]));CHECK(length(p.position())>.2f);
  }
 }
 CHECK(rows==4);
}
static void displacement(const CharacterData&d){
 Flat w;PlayerInput in;in.move_z=.5f;
 auto p=player(d,w,2);int index=find(d,300);CHECK(index>=0);float duration=d.anims[index].duration;Vec3 root;CHECK(rootMotionDelta(d,index,0,duration,&root));
 const unsigned ticks=unsigned(std::round(duration*2*60));tick(p,w,in,ticks);CHECK(std::fabs(p.position().z+root.z)<.004f);CHECK(p.grounded());
 float clock=p.locomotionTime(),sp=p.stamina();Vec3 pos=p.position();CHECK(bindSourceLocomotion(d,p,2,true));CHECK(near(p.locomotionTime(),clock));CHECK(near(p.stamina(),sp));CHECK(near(p.position().z,pos.z));
 // A single action retains its own cost/clock and uses no gait displacement.
 CharacterController::ActionClip action;action.clip_id=233000;action.duration=.2f;action.source_stamina=true;action.stamina_cost=20;
 CHECK(p.startAction(action,pos,p.yaw()));CHECK(near(p.stamina(),sp-20));tick(p,w,{},4);CHECK(near(p.position().z,pos.z));CHECK(p.locomotionClipId()==0);
 tick(p,w,{},16);tick(p,w,in,1);CHECK(p.locomotionClipId()==100300);
 // Collision resolves the same sampled displacement; a blocked source loop
 // remains active (including its stamina predicate), with stable support.
 w.wall=true;p=player(d,w);in.move_z=1;in.run=true;tick(p,w,in,60);CHECK(near(p.position().z,0));CHECK(p.grounded());CHECK(p.locomotionKind()==3);CHECK(near(p.stamina(),83));
}
static void stamina(const CharacterData&d){
 Flat w;w.wall=true;PlayerInput run;run.move_z=1;run.run=true;float result[3]{};
 for(unsigned k=0;k<3;++k){auto p=player(d,w);const unsigned hz=60u<<k;tick(p,w,run,2*hz,1.f/hz);result[k]=93-p.stamina();CHECK(std::fabs(result[k]-20)<=1);}
 CHECK(std::fabs(result[0]-result[2])<=1);
 auto p=player(d,w);auto settings=p.combatSettings();settings.native_regen=0;p.setCombatSettings(settings);
 tick(p,w,run,3);tick(p,w,{},30);CHECK(p.stamina()==93);tick(p,w,run,3);CHECK(p.stamina()==92); // retained half-interval
 settings.native_regen=45;p.setCombatSettings(settings);tick(p,w,run,552);CHECK(p.stamina()==0);CHECK(p.locomotionKind()==3);
 tick(p,w,{},1);CHECK(p.shortMove({},0,&w));CHECK(bindSourceLocomotion(d,p,2,true));tick(p,w,run,150);CHECK(p.locomotionKind()!=3);CHECK(p.stamina()>0);
 tick(p,w,{},40);tick(p,w,run,1);CHECK(p.locomotionKind()==3);CHECK(p.grounded());CHECK(!p.invulnerable());
 // Signed debt from a separate supported action remains signed.
 auto debt=player(d,w);CharacterController::ActionClip a;a.clip_id=233000;a.duration=.1f;a.source_stamina=true;a.stamina_cost=110;
 CHECK(debt.startAction(a,{},0));CHECK(debt.stamina()==-17);
}
static void ownership(const CharacterData&d){
 auto alloc=[](size_t size,void*)->void*{++allocations;return std::malloc(size);};auto release=[](void*p){++releases;std::free(p);};
 CharacterData c;uint32_t saved=0;CHECK(cloneSegmentedCharacter(d,&c,alloc,release,nullptr,nullptr,nullptr,true,&saved)==LoadError::None);CHECK(saved>0);
 std::vector<Mat34> a(d.bone_count),b(d.bone_count),skin(d.bone_count);
 for(auto id:locomotion_source::kRequiredClips){int i=find(c,id);CHECK(i>=0);CHECK(compactClipKeyBytes(d,unsigned(i))>0);float duration=c.anims[i].duration;
  evaluatePose(c,i,0,a.data(),skin.data());evaluatePose(c,i,duration*.25f,b.data(),skin.data());float motion=0;for(unsigned k=0;k<c.bone_count;++k)for(unsigned r=0;r<3;++r)for(unsigned q=0;q<4;++q)motion+=std::fabs(a[k].m[r][q]-b[k].m[r][q]);CHECK(motion>.01f);
 }
 freeCharacter(&c);CHECK(allocations==releases);CHECK(!c.data);
}
int main(int argc,char**argv){if(argc!=2)return 2;CharacterData d;CHECK(loadCharacter(argv[1],&d)==LoadError::None);if(!d.data)return 3;
 bindings(d);wading(d);disguised(d);displacement(d);stamina(d);ownership(d);freeCharacter(&d);std::printf("source locomotion: %u checks, %u failures; key blocks %u/%u\n",checks,failures,releases,allocations);return failures?1:0;}
