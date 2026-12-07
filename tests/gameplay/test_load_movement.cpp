#include "gameplay/combat/equipment_combat.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/character/animation_state.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"
#include "ui/ui_input.h"
#include "ui/ui_skin.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
static bool near(float a,float b,float e=.002f){return std::fabs(a-b)<e;}
// Unit collision double only. Production geometry and all native fixtures remain source-backed.
struct Flat final:WorldCollision {
 bool valid()const override{return true;}
 bool raycast(const Vec3&o,const Vec3&d,float distance,SurfaceHit*h)const override {
  if(d.y>=0||o.y<0)return false;
  const float t=-o.y/d.y;if(t>distance)return false;
  if(h){h->point=o+d*t;h->normal={0,1,0};h->distance=t;}return true;
 }
 int resolveCapsule(Vec3*p,float,float)const override{if(p->y<0)p->y=0;return 0;}
};
static ProgressionState knight(){ProgressionState p;CHECK(p.initializeKnightEquipment());return p;}
static CharacterController controller(const ProgressionState&p,Flat&w) {
 CharacterController c;CombatSettings s;applyKnightResources(p,&s);c.setCombatSettings(s);
 c.setResourceMaximums(equippedMaxHealth(p),equippedMaxStamina(p));c.setStart({0,0,0},0,&w);return c;
}
static void loadout(const char* path) {
 auto p=knight();const float base=equippedWeight(p),maximum=equippedMaxLoad(p);
 CHECK(near(base,31.f)&&near(maximum,50.f));CHECK(equippedWeightClass(p)==3);
 CHECK(p.add(inventoryKey(ItemKind::Weapon,201000),1));CHECK(near(equippedWeight(p),base));
 CHECK(p.equip(EquipmentSlot::RightHand2,201000));CHECK(near(equippedWeight(p),base+3));
 CHECK(p.activateHand(false,1));CHECK(near(equippedWeight(p),base+3));
 CHECK(p.equip(EquipmentSlot::RightHand2,0));CHECK(near(equippedWeight(p),base));
 for(float r:{.25f,.5f,1.f}) {
  CHECK(equipmentWeightClass(std::nextafter(50*r,0.f),50)==(r==.25f?1u:r==.5f?2u:3u));
  CHECK(equipmentWeightClass(50*r,50)==(r==.25f?1u:r==.5f?2u:3u));
  CHECK(equipmentWeightClass(std::nextafter(50*r,100.f),50)==(r==.25f?2u:r==.5f?3u:4u));
 }
 // Legacy ring inventory is legal for HOST effect isolation, not a native acquisition fixture.
 CHECK(p.add(inventoryKey(ItemKind::Accessory,100),1));
 for(unsigned i=0;i<3;++i){CHECK(p.equip(EquipmentSlot::Ring1,100));CHECK(near(equippedMaxLoad(p),75.f));CHECK(p.equip(EquipmentSlot::Ring1,0));CHECK(near(equippedMaxLoad(p),50.f));}
 auto snap=p.snapshot();++snap.stats.values[2];++snap.stats.level;CHECK(p.restore(snap));CHECK(near(equippedMaxLoad(p),51));
 CHECK(p.equip(EquipmentSlot::Chest,0));CHECK(equippedWeightClass(p)==2);
 auto e=ds::ui::equipmentFromProgression(p);CHECK(std::strstr(e.load_summary,"Medium"));CHECK(std::strstr(e.load_summary,"51.0"));
 AsylumSaveData save;save.progression=p.snapshot();CHECK(AsylumSaveCodec::saveFile(path,save));
 AsylumSaveData read;CHECK(AsylumSaveCodec::loadFile(path,&read));ProgressionState restored;CHECK(restored.restore(read.progression));
 CHECK(near(equippedWeight(restored),equippedWeight(p)));CHECK(near(equippedMaxLoad(restored),equippedMaxLoad(p)));CHECK(equippedWeightClass(restored)==2);
 auto re=ds::ui::equipmentFromProgression(restored);CHECK(!std::strcmp(re.load_summary,e.load_summary));
}
static void sprint() {
 Flat w;auto p=knight();PlayerInput run;run.move_z=1;run.run=true;
 float results[3]{};
 for(unsigned j=0;j<3;++j){const unsigned hz=60u<<j;auto c=controller(p,w);auto s=c.combatSettings();s.native_regen=0;c.setCombatSettings(s);const float before=c.stamina();
  for(unsigned i=0;i<2*hz;++i)c.update(run,0,1.f/hz,&w);
  results[j]=before-c.stamina();CHECK(std::fabs(results[j]-40.f)<=1.f);CHECK(c.running());
 }
 CHECK(std::fabs(results[0]-results[2])<=1.f);
 auto c=controller(p,w);auto s=c.combatSettings();s.native_regen=0;c.setCombatSettings(s);const float before=c.stamina();
 for(unsigned i=0;i<240;++i){auto in=run;in.run=i%2==0;c.update(in,0,1.f/120,&w);}
 CHECK(std::fabs((before-c.stamina())-20.f)<=1.f); // carry survives every button edge
 s.native_regen=45;c.setCombatSettings(s);CHECK(c.setResourceMaximums(100,1));c.setStart({0,0,0},0,&w);
 unsigned n=0;while(c.stamina()>0&&n++<20)c.update(run,0,1.f/60,&w);
 CHECK(c.stamina()==0);CHECK(!c.running());
 c.update({},0,1.f/60,&w); // release must not clear source exhaustion
 CHECK(c.shortMove({0,0,1},0,&w)); // resource-preserving EMEVD reposition must retain it
 for(unsigned i=0;i<150;++i){c.update(run,0,1.f/60,&w);CHECK(c.stamina()>=0);CHECK(!c.running());}
 // Raise only the HOST test capacity; does not alter cooldown or production rules.
 CHECK(c.setResourceMaximums(100,93));
 for(unsigned i=0;i<40;++i)c.update({},0,1.f/60,&w);
 c.update(run,0,1.f/60,&w);CHECK(c.running());
 s=c.combatSettings();s.source_movement_class=4;c.setCombatSettings(s);
 auto jump=run;jump.jump=true;c.update(jump,0,1.f/60,&w);
 CHECK(!c.running()&&c.state()!=CharacterState::Jumping&&c.grounded());
 const float sp=c.stamina();for(unsigned i=0;i<60;++i)c.update(run,0,1.f/60,&w);CHECK(c.stamina()>=sp);
}
static int index(const CharacterData&d,unsigned id){for(unsigned i=0;i<d.anim_count;++i)if(d.anims[i].id==id)return int(i);return -1;}
static void rolls(const std::string&root) {
 CharacterData d;CHECK(loadCharacter((root+"/maps/m10_01_00_00/chars/c0000/c0000.dsa").c_str(),&d)==LoadError::None);if(!d.anims)return;
 Flat w;auto p=knight();float duration[4]{};
 for(unsigned k=0;k<4;++k){const auto&r=combat_source::kRollClasses[k];for(unsigned id:r.clips)CHECK(index(d,id)>=0);
  const int ai=index(d,r.clips[0]);if(ai<0)continue;CharacterController::EvadeClip e;e.clip_id=r.clips[0];e.duration=d.anims[ai].duration;e.source_stamina=true;e.stamina_cost=30;e.minimum_stamina=10;
  CharacterController::ActionClip a;a.duration=e.duration;CHECK(sourceActionWindows(d,ai,&a,equippedActionInputs(p)));
  e.source_windows=true;e.window_count=a.window_count;e.stamina=a.stamina;for(unsigned i=0;i<a.window_count;++i)e.windows[i]=a.windows[i];
  e.count=e.kMaxSamples;Vec3 total;CHECK(rootMotionDelta(d,ai,0,e.duration,&total));
  for(int i=0;i<e.count;++i){Vec3 v;CHECK(rootMotionDelta(d,ai,0,e.duration*i/(e.count-1),&v));e.distance[i]=v.z;}
  auto c=controller(p,w);auto s=c.combatSettings();s.source_movement_class=uint8_t(k+1);c.setCombatSettings(s);CHECK(c.setEvadeClips(&e,1)==1);
  PlayerInput in;in.move_z=1;in.roll=true;c.update(in,0,1.f/60,&w);CHECK(c.state()==CharacterState::Rolling);CHECK(c.evadeClipId()==r.clips[0]);CHECK(near(c.stamina(),p.stats().maxStamina()-30));
  bool iframe=false;for(unsigned i=0;i<15;++i){c.update({},0,1.f/60,&w);iframe|=c.invulnerable();}
  CHECK(iframe==(k!=3));duration[k]=e.duration;
  const float clock=c.stateTime(),sp=c.stamina();const Vec3 pos=c.position();c.setCombatSettings(s);
  CHECK(c.stateTime()==clock&&c.stamina()==sp&&c.position().z==pos.z);CHECK(c.evadeClipId()==r.clips[0]);
  for(unsigned i=0;i<240&&c.state()==CharacterState::Rolling;++i)c.update({},0,1.f/60,&w);
  CHECK(c.state()==CharacterState::Idle);CHECK(std::fabs(c.position().z+total.z)<.04f);
  if(k==0){c.setStart({0,0,0},0,&w);// Signed roll admission checked through the existing action payment.
   CharacterController::ActionClip pay;pay.clip_id=233000;pay.duration=.01f;pay.stamina_cost=float(p.stats().maxStamina()-11);pay.source_stamina=true;
   CHECK(c.startAction(pay,c.position(),0));for(unsigned t=0;t<4;++t)c.update({},0,1.f/60,&w);c.update(in,0,1.f/60,&w);CHECK(c.state()==CharacterState::Rolling);CHECK(c.stamina()<0&&c.stamina()>=-50);}
 }
 CHECK(duration[0]<duration[1]&&duration[1]<duration[2]);freeCharacter(&d);
}
static void uiBinding(const std::string&root) {
 ds::ui::UiSkin skin;CHECK(skin.loadFile((root+"/ui/ui_original.dsu").c_str())==ds::ui::SkinError::None);
 auto p=knight();ds::ui::DualScreenUI ui;ds::ui::UiConfig config;config.skin=&skin;config.hud_layout=ds::ui::HudLayout::Adapted;CHECK(ui.initialize(config));
 ui.setEquipment(ds::ui::equipmentFromProgression(p));ds::ui::InventorySnapshot inventory;ds::ui::inventoryFromProgression(p,&inventory);ui.setInventory(inventory);
 const auto* hit=ui.lowerScreen().hitTest(150,219);CHECK(hit&&hit->kind==ds::ui::HitKind::OpenMenu&&hit->index==1);
 ds::ui::UiInputMapper mapper;CHECK(mapper.bindings().menu==0);ui.update(mapper.map(ds::ui::hid::kTouch,ds::ui::hid::kTouch,150,219,1.f/30),1.f/30);CHECK(ui.model().screen==ds::ui::UiScreen::Equipment);
 CHECK(!ui.lowerScreen().overflowed());ui.shutdown();skin.reset();
}
int main(int argc,char**argv){if(argc!=3)return 2;loadout(argv[2]);sprint();rolls(argv[1]);uiBinding(argv[1]);printf("load movement: %u checks, %u failures\n",checks,failures);return failures?1:0;}
