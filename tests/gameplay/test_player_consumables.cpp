#include "gameplay/character/player_items.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/combat/player_bombs.h"
#include "gameplay/combat/npc_guard.h"
#include "engine/anim/pose.h"
#include "engine/collision/collision_world.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_catalog.h"
#include "ui/ui_system.h"
#include <cstdio>
#include <cmath>
#include <vector>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
struct World {
    std::vector<float> vertices;
    std::vector<dsf::CollTriangle> triangles;
    std::vector<uint32_t> indices;
    uint32_t offsets[2]{};
    dsf::CollisionInfo info{};
    CollisionData data;
    CollisionWorld engine;
    StaticWorldCollision collision;
    CollisionQuery query;
    ~World(){query.shutdown();engine.shutdown();}
    void quad(Vec3 a,Vec3 b,Vec3 c,Vec3 d) {
        const auto n=uint32_t(vertices.size()/3);
        for(Vec3 p:{a,b,c,d}){vertices.push_back(p.x);vertices.push_back(p.y);vertices.push_back(p.z);}
        triangles.push_back({{n,n+1,n+2},0,0,1});triangles.push_back({{n,n+2,n+3},0,0,1});
    }
    explicit World(bool wall=false) {
        quad({-20,0,-20},{-20,0,20},{20,0,20},{20,0,-20});
        if(wall)quad({-20,0,-3},{20,0,-3},{20,5,-3},{-20,5,-3});
        for(uint32_t i=0;i<triangles.size();++i)indices.push_back(i);
        offsets[1]=uint32_t(indices.size());info.grid_origin[0]=info.grid_origin[1]=-25;
        info.grid_cell=50;info.grid_nx=info.grid_nz=1;
        data.info=&info;data.vertices=vertices.data();data.vertex_count=uint32_t(vertices.size()/3);
        data.triangles=triangles.data();data.triangle_count=uint32_t(triangles.size());
        data.grid_indices=indices.data();data.grid_index_count=uint32_t(indices.size());data.grid_offsets=offsets;
        CHECK(engine.init(&data));CHECK(collision.bind(&engine));CHECK(query.init(&engine));
    }
};

static ProgressionState inventory(uint32_t goods,unsigned count) {
 ProgressionState p;p.newGame(0);CHECK(p.initializeKnightEquipment());CHECK(p.add(goods,count));CHECK(p.selectConsumable(goods));return p;
}
static void actionCases(const CharacterController::ActionClip& clip) {
 for(uint32_t goods:{292u,297u})for(float dt:{1.f/60,1.f/30,1.f/20}) {
  World w;CharacterController c;c.setStart({},0,&w.collision);auto inv=inventory(goods,1);BombUse use;
  CHECK(use.configure(clip,bomb_source::kRelease));CHECK(use.begin(c,inv,goods));CHECK(!use.begin(c,inv,goods));
  unsigned releases=0;float time=0;
  for(unsigned i=0;i<240 && (use.active() || i==0);++i) {
   c.update({},0,dt,&w.collision);use.update(dt,c);time+=dt;
   const auto request=use.takeRelease();if(request){++releases;CHECK(time>=bomb_source::kRelease);CHECK(time<bomb_source::kRelease+dt+.001f);CHECK(request==goods);CHECK(inv.consume(request));}
   CHECK(use.takeRelease()==0);
  }
  CHECK(releases==1 && inv.quantity(goods)==0 && !use.active());CHECK(!use.begin(c,inv,goods));
  CHECK(c.state()==CharacterState::Idle && inv.consumable()==goods); // empty selected slot remains visibly empty
  const auto ui=ds::ui::equipmentFromProgression(inv);CHECK(ui.quick[0].id==goods);
  AsylumSaveData d;d.progression=inv.snapshot();std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
  const auto n=AsylumSaveCodec::encode(d,bytes.data(),bytes.size());CHECK(n);AsylumSaveData read;
  CHECK(AsylumSaveCodec::decode(bytes.data(),n,&read));ProgressionState restored;CHECK(restored.restore(read.progression));
  CHECK(restored.quantity(goods)==0 && restored.consumable()==goods && restored.souls()==inv.souls());
  BombUse fresh;CHECK(fresh.configure(clip,bomb_source::kRelease));fresh.update(dt,c);CHECK(fresh.takeRelease()==0);
 }
 for(bool after:{false,true})for(bool lethal:{false,true}) {
  World w;CharacterController c;c.setStart({},0,&w.collision);auto inv=inventory(292,2);BombUse use;
  CHECK(use.configure(clip,bomb_source::kRelease));CHECK(use.begin(c,inv,292));unsigned releases=0;
  const unsigned steps=after?74:30;
  for(unsigned i=0;i<steps;++i){c.update({},0,1.f/60,&w.collision);use.update(1.f/60,c);if(use.takeRelease()){CHECK(inv.consume(292));++releases;}}
  HitInfo h;h.damage=lethal?10000:1;h.poise_damage=10000;h.from={0,0,-1};c.hit(h);
  use.update(1.f/60,c);CHECK(!use.active() && use.takeRelease()==0);CHECK(inv.quantity(292)==(after?1u:2u));CHECK(releases==unsigned(after));
  use.cancel();use.update(10,c);CHECK(use.takeRelease()==0);
 }
 World w;CharacterController c;c.setStart({},0,&w.collision);auto inv=inventory(292,2);BombUse use;
 CHECK(use.configure(clip,bomb_source::kRelease));CHECK(!use.begin(c,inv,330));CHECK(!use.configure(clip,0));
 CHECK(use.configure(clip,bomb_source::kRelease));CHECK(use.begin(c,inv,292));use.cancel();c.cancelAction(7550);CHECK(use.takeRelease()==0 && inv.quantity(292)==2);
 CHECK(use.begin(c,inv,292));CHECK(inv.add(297,1));CHECK(inv.selectConsumable(297));
 for(unsigned i=0;i<75;++i){c.update({},0,1.f/60,&w.collision);use.update(1.f/60,c);const auto goods=use.takeRelease();if(goods){CHECK(goods==292);CHECK(inv.consume(goods));}}
 CHECK(inv.quantity(292)==1 && inv.quantity(297)==1); // immutable selected goods during action
}
// Throwing knives (goods animation type 2): one physical hit on the first body, no blast, straight inside
// Bullet.dist and falling beyond it.
static void knives() {
 for(uint32_t goods:{290u,291u}) {
  const auto* b=bomb_source::item(goods);CHECK(b && b->style==1 && b->physical>0 && !b->child && b->attribute==3);if(!b)continue;
  const auto spec=playerBombSpec(*b);CHECK(!spec.hit_bullet && spec.source_physical==b->physical && spec.gravity==0 && spec.far_gravity>0);
  World w;CombatWorld cw;CHECK(cw.init());const int owner=cw.add({.35f,1.7f,0},{0,0,2});
  const int near=cw.add({.35f,1.7f,1},{0,0,-3}),far=cw.add({.35f,1.7f,1},{0,0,-5});
  ProjectilePool pool;CHECK(pool.spawn(cw,owner,{0,1,0},{0,0,-1},spec));unsigned one=0,two=0;
  for(unsigned i=0;i<90;++i){pool.update(cw,w.query,1.f/30);HitEvent hits[32];const auto count=pool.filterHits(hits,cw.takeHits(hits,32));for(unsigned j=0;j<count;++j){one+=hits[j].target==near;two+=hits[j].target==far;}}
  CHECK(one==1 && two==0 && pool.detonations()==0 && pool.activeCount()==0);
 }
}
static void contacts() {
 for(const auto& b:bomb_source::kItems)if(!(b.lure>0) && !(b.physical>0))for(float dt:{1.f/60,1.f/30,1.f/20}) {
  World w;CombatWorld cw;CHECK(cw.init());const int owner=cw.add({.35f,1.7f,0},{0,0,2});
  const int near=cw.add({.35f,1.7f,1},{0,0,-1}),far=cw.add({.35f,1.7f,1},{.9f,0,-1});
  auto spec=playerBombSpec(b);CHECK(spec.range==0 && spec.minimum_speed==15 && spec.source_physical==0 && spec.source_fire==b.fire);
  ProjectilePool pool;CHECK(pool.spawn(cw,owner,{0,1,0},playerBombAim({0,0,-1},b.pitch),spec));unsigned one=0,two=0;
  for(unsigned i=0;i<180;++i){pool.update(cw,w.query,dt);HitEvent hits[32];const auto count=pool.filterHits(hits,cw.takeHits(hits,32));for(unsigned j=0;j<count;++j){one+=hits[j].target==near;two+=hits[j].target==far;const auto* shot=pool.shotForSwing(hits[j].swing);CHECK(shot && shot->detonated && shot->spec.source_attack==b.attack);}CHECK(pool.filterHits(hits,count)==0);}
  CHECK(one==1 && two==1 && pool.detonations()==1 && pool.activeCount()==0);pool.reset(cw);CHECK(!pool.activeCount());
 }
 const auto* npc=sourceNpcVariant(1810103);CHECK(npc);CHECK(playerBombDamage(180,1810103)==damageAfterDefense(180,npc->defense[5]));CHECK(playerBombDamage(250,1810103)>playerBombDamage(180,1810103));CHECK(playerBombDamage(180,999999)==0);
 NpcGuard guard;guard.reset(npc);guard.update(true,false,1);float hp=100;bool broken=false;CHECK(guard.hit(1,false,1,&hp,&broken,2,80));CHECK(std::fabs(hp-20)<.001f);
}
// Alluring Skull: goods animation type 2 (Throw, clip 7540, dummy1, TAE65 1.033 s). Its carrier
// is unarmed; the static child keeps SpEffect 3130's 5 s where the carrier ended.
static void skull(const CharacterController::ActionClip& lob) {
 const auto* b=bomb_source::item(294);
 CHECK(b && b->style==1 && b->lure==5 && b->attack==0 && b->fire==0 && b->child==121 && b->lifetime==4);if(!b)return;
 const auto& style=bomb_source::kStyles[1];CHECK(style.clip==7540 && style.dummy==1 && std::fabs(style.release-1.0333333f)<1e-5f);
 CharacterController::ActionClip clip;clip.clip_id=7540;clip.duration=2;
 for(float dt:{1.f/60,1.f/30,1.f/20}) {
  World w;CharacterController c;c.setStart({},0,&w.collision);auto inv=inventory(294,4);BombUse use;
  CHECK(use.configure(lob,bomb_source::kRelease,0) && use.ready(0) && !use.ready(1));
  CHECK(!use.begin(c,inv,294)); // the Throw style is not configured
  CHECK(!use.configure(lob,style.release,1) && !use.configure(clip,bomb_source::kRelease,1) && !use.configure(clip,style.release,2));
  CHECK(use.configure(clip,style.release,1) && use.ready(1));CHECK(use.begin(c,inv,294) && use.style()==1);
  unsigned releases=0;float time=0;
  for(unsigned i=0;i<240 && use.active();++i) {
   c.update({},0,dt,&w.collision);use.update(dt,c);time+=dt;
   if(const auto request=use.takeRelease()){++releases;CHECK(request==294 && time>=style.release && time<style.release+dt+.001f);CHECK(inv.consume(request));}
  }
  CHECK(releases==1 && inv.quantity(294)==3 && !use.active() && c.state()==CharacterState::Idle);
 }
 for(float dt:{1.f/60,1.f/30,1.f/20}) {
  World w;CombatWorld cw;CHECK(cw.init());const int owner=cw.add({.35f,1.7f,0},{0,0,2});
  const int near=cw.add({.35f,1.7f,1},{0,0,-1});
  const auto spec=playerBombSpec(*b);CHECK(spec.lure==5 && spec.hit_bullet==121 && spec.source_attack==0);
  ProjectilePool pool;CHECK(pool.spawn(cw,owner,{0,1,0},playerBombAim({0,0,-1},b->pitch),spec));CHECK(!pool.newestLure());
  // The carrier passes the body in front without a contact and lands on the floor.
  unsigned contacts=0;float time=0,landed=-1;Vec3 point{};
  for(unsigned i=0;i<unsigned(12/dt);++i) {
   pool.update(cw,w.query,dt);time+=dt;HitEvent hits[32];contacts+=cw.takeHits(hits,32);
   const auto* lure=pool.newestLure();
   if(lure && landed<0){landed=time;point=lure->position;CHECK(std::fabs(lure->position.y)<.2f && lure->position.z<-1);}
   if(lure)CHECK(length(lure->position-point)<1e-5f);
  }
  CHECK(contacts==0 && pool.bodyHits()==0 && pool.lures()==1 && pool.detonations()==0);
  CHECK(landed>0 && landed<=b->lifetime+dt && pool.activeCount()==0 && !pool.newestLure());
  // A live lure does not occupy the thrower's swing channels.
  CHECK(pool.spawn(cw,owner,{0,1,0},{0,-1,0},spec));for(unsigned i=0;i<6;++i)pool.update(cw,w.query,dt);
  CHECK(pool.newestLure());for(unsigned i=0;i<3;++i)CHECK(pool.spawn(cw,owner,{0,1,0},{0,0,-1},spec));
  pool.reset(cw);CHECK(!pool.newestLure() && !pool.activeCount());(void)near;
  auto bad=spec;bad.source_attack=7;CHECK(!pool.spawn(cw,owner,{0,1,0},{0,0,-1},bad));
  bad=spec;bad.lure=61;CHECK(!pool.spawn(cw,owner,{0,1,0},{0,0,-1},bad));
 }
}
static void quickSelection() {
 using namespace ds::ui;
 ProgressionState p;p.newGame();CHECK(p.add(292,1));CHECK(p.awardLot(1080)==ProgressionState::LotResult::Awarded);CHECK(p.selectConsumable(201));
 const auto e=equipmentFromProgression(p);CHECK(e.quick_capacity==5 && e.quick[0].id==201);
 DualScreenUI ui;CHECK(ui.initialize());InventorySnapshot inv;inv.count=1;inv.entries[0]={{ItemSpace::Goods,292},1};
 ui.setInventory(inv);ui.setEquipment(e);ui.openMenu(UiScreen::Inventory);
 UIInput input;input.pressed=kUiConfirm;ui.update(input,1.f/30);
 CHECK(ui.model().popup_count==2 && ui.model().popup_entries[1].slot==1);
 input.pressed=kUiDown;ui.update(input,1.f/30);input.pressed=kUiConfirm;ui.update(input,1.f/30);
 CHECK(ui.model().popup==PopupKind::QuickAssign);input.pressed=kUiDown;ui.update(input,1.f/30);input.pressed=kUiConfirm;ui.update(input,1.f/30);
 const auto a=ui.consumeAction();CHECK(a.type==UIActionType::AssignQuickSlot && a.slot==1 && a.item.id==292);
 CHECK(p.assignQuickSlot(a.slot,a.item.id) && p.consumable()==201 && p.quantity(292)==1);
 CHECK(p.selectQuickSlot(1) && p.consumable()==292);
 ui.setEquipment(equipmentFromProgression(p));CHECK(ui.model().equipment.quick[1].id==292);
 auto zero=e;zero.quick_capacity=0;ui.setEquipment(zero);CHECK(!ui.model().equipment.quick_supported);
 ui.shutdown();
}
int main(int argc,char** argv) {
 if(argc!=2)return 2;
 CharacterData c;CHECK(loadCharacter(argv[1],&c)==LoadError::None);int index=-1,dummy=-1;
 for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==7550)index=i;
 for(unsigned i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==17)dummy=i;
 CHECK(index>=0 && dummy>=0);if(index<0||dummy<0)return 1;
 CharacterController::ActionClip clip;clip.clip_id=7550;clip.duration=c.anims[index].duration;
 CHECK(sourceActionWindows(c,index,&clip,{},true));
 std::vector<Mat34> model(c.bone_count),skin(c.bone_count);Vec3 before{},release{};const Mat34 identity{{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};
 evaluatePose(c,index,0,model.data(),skin.data());CHECK(dummyWorldPosition(c,dummy,{nullptr,{},model.data()},identity,&before));
 evaluatePose(c,index,bomb_source::kRelease,model.data(),skin.data());CHECK(dummyWorldPosition(c,dummy,{nullptr,{},model.data()},identity,&release));CHECK(length(release-before)>.1f);
 actionCases(clip);contacts();knives();skull(clip);quickSelection();freeCharacter(&c);std::printf("player consumables: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
