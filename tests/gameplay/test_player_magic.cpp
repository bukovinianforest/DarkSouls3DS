// Player spells: magic_source data, catalyst power, spell projectile specs, attunement/uses/save, cast timeline.
#include "gameplay/character/player_magic.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/projectiles.h"
#include "gameplay/combat/weapon_coating.h"
#include "gameplay/character/soul_mass.h"
#include "gameplay/ai/hollow_ai.h"
#include "gameplay/ai/hearing.h"
#include "gameplay/character/player_items.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/progression/character_creation.h"
#include "gameplay/character/player_appearance.h"
#include "engine/collision/collision_world.h"
#include "gameplay/progression/bonfire_menu.h"
#include "gameplay/progression/enemy_ailments.h"
#include "ui/ui_gameplay_adapter.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
static bool near(float a,float b,float e=1e-3f){return std::fabs(a-b)<=e;}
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


// A Knight (3001) raised to the given Attunement/Intelligence/Faith, level kept consistent.
static ProgressionState caster(uint8_t attunement,uint8_t intelligence,uint8_t faith) {
 ProgressionState p;p.newGame(0);auto s=p.snapshot();
 const int gain=(attunement-s.stats.values[1])+(intelligence-s.stats.values[6])+(faith-s.stats.values[7]);
 s.stats.values[1]=attunement;s.stats.values[6]=intelligence;s.stats.values[7]=faith;s.stats.level=uint16_t(s.stats.level+gain);
 CHECK(p.restore(s));return p;
}
static void data() {
 using namespace magic_source;
 const auto* arrow=spell(3000);const auto* heal=spell(5000);const auto* fireball=spell(4000);
 CHECK(arrow && arrow->uses==30 && arrow->intelligence==10 && arrow->school==kSorcery && arrow->attack==10000 && arrow->magic==110);
 CHECK(heal && heal->uses==5 && heal->faith==12 && heal->kind==kSelf && effect_source::effect(5000)->hp==300 && heal->school==kMiracle);
 CHECK(fireball && fireball->child==6010 && fireball->fire==200 && fireball->school==kPyromancy);
 CHECK(castClip(0,0)->clip==6400 && castClip(0,1)->clip==6500 && near(castClip(0,0)->cue,.4f));
 CHECK(catalystCasts(1300000,kSorcery) && !catalystCasts(1300000,kMiracle) && catalystCasts(1361000,kMiracle) &&
       catalystCasts(1330000,kPyromancy) && !catalystCasts(1330000,kSorcery) && !catalystCasts(100000,kSorcery));
 const auto* g=graph(14);CHECK(g && near(correctGraph(*g,1),0) && near(correctGraph(*g,15),10) && near(correctGraph(*g,30),70) &&
       near(correctGraph(*g,99),100) && near(correctGraph(*g,22.5f),40));
 CharacterStats s;s.values[6]=30;s.values[7]=14;
 CHECK(near(catalystAdjust(1300000,s),100+140*.7f));                 // Sorcerer's Catalyst, INT 30
 CHECK(near(catalystAdjust(1330000,s),100));                          // Pyromancy Flame +0: stats do not matter
 CHECK(catalystAdjust(100000,s)==0);
 const auto spec=playerSpellSpec(*arrow,200);
 CHECK(near(spec.element[0],220) && spec.element[1]==0 && spec.source_physical==0 && spec.source_fire==0 && near(spec.speed,4) && near(spec.max_speed,30) &&
       near(spec.accel_delay,.32f) && spec.source_attack==10000 && !spec.hit_bullet);
 const auto fire=playerSpellSpec(*fireball,100);
 CHECK(near(fire.element[1],200) && fire.element[0]==0 && fire.source_fire==0 && fire.hit_bullet==6010 && fire.blast_max_radius>=fire.blast_radius && fire.blast_lifetime>0);
 CHECK(playerSpellSpec(*heal,100).speed==0);
}
// Every spell of the table has a kind, a row for it and a clip for both hands; every shot and burst is a
// projectile the pool accepts, also at the power of a strong catalyst.
static void every_spell() {
 using namespace magic_source;
 unsigned kinds[7]={};
 for(const auto& s:kSpells) {
  CHECK(s.kind<7 && s.uses>0 && s.slots>0);++kinds[s.kind];
  for(uint8_t hand=0;hand<2;++hand){const auto* c=castClip(s.motion,hand);CHECK(c && c->pack>=200 && c->wind && (c->release || (c->cue>0 && c->cue<c->length)));}
  CHECK((s.kind==kSelf)==(effect_source::effect(s.id)!=nullptr));
  CHECK((s.kind==kWeaponBuff)==(coating_source::item(s.id)!=nullptr) && !coating_source::resin(s.id));
  CHECK((s.kind==kOrbs)==(orbs(s.id)!=nullptr));
  CHECK((s.kind==kFlow)==(flow(s.id)!=nullptr));
  if(s.kind!=kShot && s.kind!=kBurst && s.kind!=kOrbs && s.kind!=kFlow){CHECK(!s.bullet);continue;}
  CombatWorld cw;CHECK(cw.init());const int owner=cw.add({.35f,1.7f,0},{0,0,2});ProjectilePool pool;
  CHECK(pool.spawn(cw,owner,{0,1,0},{0,0,-1},playerSpellSpec(s,300)));
 }
 CHECK(kinds[kShot]>=10 && kinds[kBurst]>=2 && kinds[kSelf]>=11 && kinds[kWeaponBuff]==6 && kinds[kOrbs]==3 && kinds[kFlow]==15 && kinds[kReturn]==1);
}
struct Range { // an owner at z=0 with the world floor, bodies added by the test
 World w;CombatWorld cw;ProjectilePool pool;int owner=-1;unsigned hits[8]={};float time=0;
 Range(){CHECK(cw.init());owner=cw.add({.35f,1.7f,0},{0,0,0});}
 void step(){const float dt=1.f/30;pool.update(cw,w.query,dt);time+=dt;HitEvent h[32];
  const auto n=pool.filterHits(h,cw.takeHits(h,32));for(unsigned i=0;i<n;++i)if(h[i].target<8)++hits[h[i].target];}
 void run(float seconds){for(float t=0;t<seconds;t+=1.f/30)step();}
};
// Oolacile sorceries: Dark Bead (Bullet 14100: 7 pellets 6 degrees apart, gravity 1.5 until 15 m then 9.8), Dark Fog (a thrown
// cloud whose touch is SpEffect 1230) and Pursuers (5 soul masses whose body is Bullet 14310).
static void oolacile_sorceries() {
 using namespace magic_source;
 const auto* bead=spell(3720);CHECK(bead && bead->kind==kShot && bead->pellets==7 && bead->fan==6.f && bead->far_gravity==9.8f && bead->gravity==1.5f && bead->range==15.f);
 CHECK(bead->bullet==14100 && bead->attack==26000 && bead->magic==110.f && bead->uses==6 && bead->intelligence==16);
 for(const auto& sp:kSpells)if(sp.id!=3720)CHECK(sp.pellets==1 && sp.fan==0.f && sp.far_gravity<0);   // the older rows are untouched
 const auto spec=playerSpellSpec(*bead,100);CHECK(spec.gravity==1.5f && spec.far_gravity==9.8f);
 CHECK(playerSpellSpec(*spell(3710),100).far_gravity==playerSpellSpec(*spell(3710),100).gravity);
 // the fan is centred on the aim and symmetric: -18, -12, -6, 0, 6, 12, 18 degrees
 const Vec3 aim(0,0,1);float sum=0;Vec3 ways[7];
 for(unsigned i=0;i<7;++i){ways[i]=pelletWay(aim,i,7,6.f);sum+=ways[i].x;CHECK(near(length(ways[i]),1.f,1e-4f));}
 CHECK(near(sum,0,1e-4f) && near(ways[3].x,0,1e-5f) && near(ways[3].z,1,1e-5f));
 CHECK(near(std::fabs(ways[0].x),std::sin(18.f*float(M_PI)/180),1e-4f) && ways[0].x*ways[6].x<0 && near(ways[1].x,-ways[5].x,1e-4f));
 const Vec3 one=pelletWay(Vec3(.3f,0,.9f),0,1,6.f);CHECK(one.x==.3f && one.z==.9f);
 {CombatWorld cw;CHECK(cw.init());const int owner=cw.add({.35f,1.7f,0},{0,0,2});ProjectilePool pool;
  for(unsigned i=0;i<bead->pellets;++i)CHECK(pool.spawn(cw,owner,{0,1,0},pelletWay(Vec3(0,0,-1),i,bead->pellets,bead->fan),spec));
  CHECK(pool.activeCount()==7);}
 // each pellet of a fan strikes the body on its own line; the ones to the sides miss a body on the centre line
 {Range r;const int c=r.cw.add({.35f,1.7f,1},{0,0,-5});
  for(unsigned i=0;i<7;++i)CHECK(r.pool.spawn(r.cw,r.owner,{0,1,-.6f},pelletWay(Vec3(0,0,-1),i,7,6.f),spec));
  r.run(2);CHECK(r.hits[c]>=1 && r.hits[c]<7);}
 const auto* fog=spell(3730);const auto* f=flow(3730);
 CHECK(fog && fog->kind==kFlow && fog->motion==22 && fog->bullet==14200 && fog->child==14210 && f && f->effect==1230 && ailment_source::effect(1230));
 const auto* pursuers=spell(3740);const auto* o=orbs(3740);
 CHECK(pursuers && pursuers->kind==kOrbs && o && o->count==5 && o->life==120.f && pursuers->bullet==14310 && pursuers->attack==27000 && pursuers->homing==240.f);
 CHECK(pursuers->intelligence==32 && pursuers->slots==2 && pursuers->uses==3);
}
// Bullet.isPenetrate: a lightning spear hits every body on its line once; an arrow of the pool stops.
static void piercing() {
 const magic_source::Spell* pierce=nullptr;
 for(const auto& s:magic_source::kSpells)if(s.kind==magic_source::kShot && s.pierce && !s.child)pierce=&s;
 CHECK(pierce);if(!pierce)return;
 for(bool through:{true,false}) {
  Range r;const int a=r.cw.add({.35f,1.7f,1},{0,0,-3}),b=r.cw.add({.35f,1.7f,1},{0,0,-6});
  auto spec=playerSpellSpec(*pierce,100);spec.penetrate=through;
  CHECK(r.pool.spawn(r.cw,r.owner,{0,1,-.6f},{0,0,-1},spec));r.run(3);
  CHECK(r.hits[a]==1 && r.hits[b]==(through?1u:0u) && r.pool.activeCount()==0);
 }
}
// Bullet.homingAngle: the shot turns toward its target, not past it; without the point it flies straight.
static void homing() {
 const auto* arrow=magic_source::spell(3000);auto spec=playerSpellSpec(*arrow,100);
 CHECK(spec.homing>0);
 for(bool target:{true,false}) {
  Range r;const Vec3 feet(2.2f,0,-9);const int body=r.cw.add({.35f,1.7f,1},feet);spec.home=5;
  CHECK(r.pool.spawn(r.cw,r.owner,{0,1,-.6f},{0,0,-1},spec));
  CHECK(r.pool.homingTarget(0)==5 && r.pool.homingTarget(1)==-1);
  const Vec3 point=feet+Vec3(0,.9f,0);
  for(unsigned i=0;i<120 && r.pool.activeCount();++i){r.pool.homingPoint(0,target?&point:nullptr);r.step();}
  CHECK(r.hits[body]==(target?1u:0u));
  if(!target)CHECK(r.pool.homingTarget(0)==-1);
 }
}
// A burst opens around the caster at once and never hurts it; a shot with expiry opens where it ends.
static void bursts() {
 const magic_source::Spell* burst=nullptr;
 for(const auto& s:magic_source::kSpells)if(s.kind==magic_source::kBurst && s.blast_max>0 && (!burst || s.physical+s.magic+s.fire+s.lightning>0))burst=&s;
 CHECK(burst);if(!burst)return;
 {Range r;const float reach=burst->blast_max;CHECK(reach>0);
  const int front=r.cw.add({.35f,1.7f,1},{0,0,-reach*.6f}),behind=r.cw.add({.35f,1.7f,1},{0,0,reach*.6f}),far=r.cw.add({.35f,1.7f,1},{0,0,-reach-2});
  CHECK(r.pool.spawn(r.cw,r.owner,{0,1.1f,0},{0,0,-1},playerSpellSpec(*burst,100)));r.run(3);
  CHECK(r.hits[front]==1 && r.hits[behind]==1 && !r.hits[far] && !r.hits[r.owner] && r.pool.detonations()==1 && !r.pool.activeCount());}
 for(bool expiry:{true,false}) {
  Range r;auto spec=playerSpellSpec(*magic_source::spell(4000),100);spec.blast_on_expiry=expiry;spec.lifetime=.2f;spec.gravity=spec.far_gravity=0;
  CHECK(r.pool.spawn(r.cw,r.owner,{0,3,0},{0,0,-1},spec));r.run(4);
  CHECK(r.pool.detonations()==(expiry?1u:0u) && !r.pool.activeCount());
 }
}
// effect_source on PlayerEffects: one timed effect at a time, its ticks, its end; cures and instant heals.
static void self_effects() {
 const float dt=1.f/60;
 World w;CharacterController c;c.setStart({},0,&w.collision);PlayerEffects e;CHECK(e.setResistance(ds::gameplay::ailment_source::kPoison,50));
 CHECK(e.apply(4400) && e.buff().source==4400 && e.activeEffect() && near(e.activeEffect()->attack,1.4f));
 CHECK(!e.canApply(4400) && !e.apply(4310) && e.canApply(5000) && !e.canApply(1)); // useLimitCategory 2
 const auto serial=e.buffSerial();unsigned ticks=0,ended=0;float time=0;
 while(!ended && time<200){const auto s=e.advance(dt);ticks+=s.hp_rate!=0;if(s.hp_rate!=0)CHECK(near(s.hp_rate,-1));ended+=s.buff_expired;time+=dt;}
 CHECK(ended==1 && time>100 && time<100.2f && ticks>=95 && ticks<=101 && !e.buff().source && e.buffSerial()==serial+1);
 // Its settings: attack on the owner, cuts and recovery on the combat settings, all gone afterwards.
 CombatSettings s;s.native_regen=45;applyPlayerBuff(effect_source::effect(4310),&s);
 CHECK(near(s.channel_taken[2],.55f) && s.channel_taken[0]==1 && s.native_regen==45);
 applyPlayerBuff(effect_source::effect(260),&s);CHECK(s.channel_taken[2]==1 && near(s.native_regen,85));
 CHECK(e.contact(ds::gameplay::ailment_source::ofAttack(120100),true,1,0)==PlayerEffects::Contact::Accumulated && e.contact(ds::gameplay::ailment_source::ofAttack(120100),true,1,0)==PlayerEffects::Contact::Activated);
 CHECK(e.apply(272) && !e.active(ds::gameplay::ailment_source::kPoison));
 c.drainHealth(90);const float low=c.health();
 const float healed=applySelfEffect(*effect_source::effect(5000),1,c,e);
 CHECK(near(healed,300*kNpcPhysicalScale) && near(c.health(),low+healed));
 c.drainHealth(healed);CHECK(near(applySelfEffect(*effect_source::effect(5000),1.2f,c,e),360*kNpcPhysicalScale));
 // A good: used up with its effect, kept when the effect is refused.
 ProgressionState p;p.newGame(0);CHECK(p.add(240,2) && p.add(260,2));
 CHECK(consumeEffectGoods(p,e,c,240) && near(c.health(),c.maxHealth()) && p.quantity(240)==1);
 CHECK(consumeEffectGoods(p,e,c,260) && !consumeEffectGoods(p,e,c,260) && p.quantity(260)==1 && !consumeEffectGoods(p,e,c,310));
 CHECK(p.assignQuickSlot(0,240) && p.assignQuickSlot(1,260));
 e.reset();CHECK(!e.buff().source);
}
// A weapon buff is a coating of the catalyst's power, on every weapon with isEnhance.
static void weapon_buffs() {
 PlayerEffects e;const auto* item=coating_source::item(3100);CHECK(item && item->magic>0 && item->fire==0);
 CHECK(e.canCoat(3100,201000,0) && e.coat(3100,201000,0,1.5f) && near(e.coating().power,1.5f) && !e.canCoat(310,201000,0));
 const float none[3]={0,0,0};const uint32_t entity=1810103;const auto* npc=sourceNpcVariant(entity);CHECK(npc);
 const auto hit=sourceElementalDamage(none,item,entity,1.5f);
 CHECK(near(hit.channel[0],damageAfterDefense(item->magic*1.5f,npc->defense[4])) && hit.channel[1]==0 && hit.channel[2]==0);
 CHECK(!e.coat(3100,201000,0,0) && !PlayerEffects().canCoat(3100,1300000,0));
}
// Rotten Pine Resin (goods 313, SpEffect 3190): no damage of its own; every coated blow carries SpEffect 3191, poison 30.
static void rotten_pine_resin() {
 const auto* item=coating_source::item(313);CHECK(item && coating_source::resin(313) && item->poison==3191 && item->state==152 && item->duration==60.f);
 CHECK(item->magic==0 && item->fire==0 && item->lightning==0 && !item->spell && !item->hidden);
 for(const auto& x:coating_source::kItems)if(x.goods!=313)CHECK(x.poison==0);                 // the other rows are untouched
 CHECK(ProgressionState::quickItemSupported(313));
 PlayerEffects e;CHECK(e.canCoat(313,201000,0) && e.coat(313,201000,0,1.f) && e.coating().goods==313 && !e.canCoat(310,201000,0));
 const auto* row=ailment_source::effect(item->poison);
 CHECK(row && row->kind==ailment_source::kPoison && row->power==30 && row->hp==3 && row->duration==180.f && near(row->interval,1.02f));
 const float none[3]={0,0,0};const auto hit=sourceElementalDamage(none,item,1810103,1.f);CHECK(hit.total()==0);   // no added damage
 const ailment_source::Target* target=nullptr;
 for(const auto& t:ailment_source::kTargets)if(t.resist[0]>=90 && t.resist[0]<=400){target=&t;break;}
 CHECK(target);if(!target)return;
 EnemyAilments poisoned;const unsigned capacity=target->resist[0];unsigned hits=0;
 while(hits<40 && !poisoned.ailment(ailment_source::kPoison).effect){CHECK(poisoned.contact(target->id,row,0)!=PlayerEffects::Contact::Rejected);++hits;}
 CHECK(hits==(capacity+29)/30 && poisoned.ailment(ailment_source::kPoison).effect==row->id);       // 30 per blow until the tolerance breaks
 CHECK(poisoned.ailment(ailment_source::kToxic).effect==0);
}
// The sorceries of Oolacile, with their SpEffectParam rows.
static void hidden_body() {                                 // Magic 3410 -> 530: 30 s, sight cut 90
 const float dt=1.f/60;PlayerEffects e;
 CHECK(e.canApply(3410) && e.apply(3410) && e.running(530) && !e.disguised() && !e.canApply(4310));
 CombatSettings s;applyPlayerBuff(e.activeEffect(),&s);
 CHECK(near(s.sight,.1f) && s.noise==1);
 // The Ring of Fog beside it: the greater cut counts, not both.
 CombatSettings worn;worn.sight=.3f;applyPlayerBuff(e.activeEffect(),&worn);CHECK(near(worn.sight,.1f));
 float time=0;while(e.buff().source && time<40){e.advance(dt);time+=dt;}
 CHECK(time>=30 && time<30.2f);
 // What an enemy with 25 m of sight makes of it; its nose still finds whoever stands beside it.
 CHECK(sightRange(25,0,1,.7f)==25 && near(sightRange(25,0,.1f,.7f),3.2f) && near(sightRange(25,3,.1f,.7f),3.7f) && sightRange(5,30,.1f,.7f)==5);
 HollowAiController near_ai,far_ai;HollowAiSettings eyes;eyes.detection_range=25;eyes.field_of_view_degrees=180;
 CHECK(near_ai.init(eyes) && far_ai.init(eyes));near_ai.reset({});far_ai.reset({});
 HollowAiInput in;in.dt=dt;in.line_of_sight=true;in.sight_range=sightRange(25,0,.1f,.7f);
 for(unsigned i=0;i<10;++i){in.player={0,0,3};near_ai.update(in);in.player={0,0,8};far_ai.update(in);}
 CHECK(near_ai.state()!=HollowAiState::Idle && far_ai.state()==HollowAiState::Idle);
 in.sight_range=0;far_ai.update(in);CHECK(far_ai.state()!=HollowAiState::Idle);   // the same place without the spell
 // Behind its back and behind a wall: a hollow finds nobody, one with a nose does (native 0x615D80).
 HollowAiController back;CHECK(back.init(eyes));back.reset({});
 HollowAiInput b;b.dt=dt;b.player={0,0,-4};b.line_of_sight=false;
 for(unsigned i=0;i<10;++i)back.update(b);
 CHECK(back.state()==HollowAiState::Idle && noseReach(250000)==0 && noseReach(230003)==20);
 b.smelled=true;back.update(b);CHECK(back.state()!=HollowAiState::Idle);
}
static void chameleon() {                                   // Magic 3550 -> Bullet 2700 -> 1500 and 1510
 const float dt=1.f/60;PlayerEffects e;
 CHECK(e.apply(3550) && e.disguised() && e.running(1500) && e.movement()==PlayerEffects::Movement::Walk && !e.canApply(3410));
 for(float t=0;t<400;t+=dt)CHECK(!e.advance(dt).buff_expired);
 CHECK(e.disguised());                                      // no end of its own
 CombatSettings s;applyPlayerBuff(e.activeEffect(),&s);CHECK(s.sight==0 && s.noise==0);
 e.stand(ailment_source::floor(21));CHECK(e.wading() && e.movement()==PlayerEffects::Movement::Walk);
 CHECK(e.endDisguise() && !e.disguised() && !e.endDisguise() && e.movement()==PlayerEffects::Movement::DeepWater);
 CHECK(e.apply(3410) && !e.endDisguise() && e.buff().source==3410);   // of the disguise only
}
static void cast_light() {                                  // Magic 3500 -> 620: 300 s, category 20, beside every other effect
 const float dt=1.f/60;PlayerEffects e;
 CHECK(e.apply(4310) && e.canApply(3500) && e.apply(3500) && e.lit() && e.buff().source==4310 && e.running(620));
 for(float t=0;t<200;t+=dt)e.advance(dt);
 CHECK(e.canApply(3500) && e.apply(3500));                  // the time starts anew
 float time=0;unsigned ended=0;while(e.lit() && time<400){ended+=e.advance(dt).light_expired;time+=dt;}
 CHECK(ended==1 && time>=300 && time<300.2f);
 CHECK(e.apply(3500));e.reset();CHECK(!e.lit());
}
static void hidden_weapon() {                               // Magic 3400 -> 1060: 60 s, state 184, no attack of its own
 const float dt=1.f/60;PlayerEffects e;const auto* item=coating_source::item(3400);
 CHECK(item && item->hidden && item->state==184 && item->magic==0 && item->fire==0 && item->lightning==0 && !coating_source::item(3100)->hidden);
 CHECK(e.canCoat(3400,201000,0) && e.coat(3400,201000,0,1.5f) && e.running(1060) && !e.canCoat(3100,201000,0));
 const float none[3]={0,0,0};const auto hit=sourceElementalDamage(none,item,1810103,1.5f);
 CHECK(hit.channel[0]==0 && hit.channel[1]==0 && hit.channel[2]==0);
 float time=0;while(e.coating().goods && time<80){e.advance(dt);time+=dt;}
 CHECK(time>=60 && time<60.2f);
}
// Homing Soulmass: Magic 3040 -> Bullet 3040 (waits) -> 3050 (flies).
static void soul_masses() {
 const auto* o=magic_source::orbs(3040);CHECK(o && o->count==5 && o->life==120);if(!o)return;
 const struct{int mind;unsigned count;} minds[]={{10,1},{14,1},{15,2},{18,2},{19,3},{24,3},{25,4},{30,4},{31,5},{99,5}};
 for(const auto& m:minds)CHECK(SoulMasses::playerCount(*o,m.mind)==m.count);
 SoulMasses masses;const float dt=1.f/30;
 CHECK(!masses.cast(4096,3000,1,5,{},0) && masses.cast(4096,3040,1.2f,5,{},0));
 auto& g=masses.groups()[0];
 // An arch over the caster: the middle one highest, the outer ones level with each other on both sides.
 CHECK(near(g.at[2].x,0) && near(g.at[2].y,1.875f) && near(g.at[0].x,-g.at[4].x) && near(g.at[0].y,g.at[4].y) && std::fabs(g.at[0].x)>.7f && g.at[0].y<g.at[1].y);
 // They trail behind and catch up; they do not look around for the first two seconds.
 const Vec3 away(3,0,0);CHECK(SoulMasses::follow(g,away,0,dt) && g.at[2].x>.5f && g.at[2].x<.65f && !SoulMasses::looking(g));
 for(unsigned i=0;i<60;++i)CHECK(SoulMasses::follow(g,away,0,dt));
 CHECK(near(g.at[2].x,3,.01f) && SoulMasses::looking(g));
 // The eyes of NpcThinkParam 10000: 10 m, 50 degrees wide, 60 high, along the caster's front (0,0,1).
 const Vec3 eye(0,1.125f,0);
 CHECK(SoulMasses::sees(g,{},0,eye+Vec3(0,0,9.9f)) && !SoulMasses::sees(g,{},0,eye+Vec3(0,0,10.1f)) && !SoulMasses::sees(g,{},0,eye+Vec3(0,0,-3)));
 CHECK(SoulMasses::sees(g,{},0,eye+Vec3(2,0,5)) && !SoulMasses::sees(g,{},0,eye+Vec3(3,0,5)) && SoulMasses::sees(g,{},0,eye+Vec3(0,2.5f,5)) && !SoulMasses::sees(g,{},0,eye+Vec3(0,3,5)));
 CHECK(SoulMasses::sees(g,{},float(M_PI)/2,eye+Vec3(5,0,0)));
 // Another cast takes the place of the first, another caster has his own.
 CHECK(masses.cast(4096,3040,1,2,{},0) && g.count==2 && g.waiting==3 && g.age==0 && masses.cast(7,3040,1,5,{},0) && masses.groups()[1].owner==7);
 g.waiting=0;CHECK(!SoulMasses::follow(g,{},0,dt) && g.owner==-1);            // all of them have started
 float time=0;auto& other=masses.groups()[1];while(SoulMasses::follow(other,{},0,dt))time+=dt;
 CHECK(time>119.9f && time<120.1f && other.owner==-1);
 // One of them in flight: it turns to its target and strikes once.
 const auto spec=playerSpellSpec(*magic_source::spell(3040),100);
 CHECK(spec.source_attack==10050 && near(spec.element[0],95) && spec.homing==20);
}
// Boss and Fire Keeper souls: the second clip, its own cue, the reward.
static void soul_items() {
 for(uint32_t goods:{401u,700u,390u}) {
  const auto* item=player_source::resourceItem(goods);CHECK(item);if(!item)continue;
  World w;CharacterController c;c.setStart({},0,&w.collision);ProgressionState p;p.newGame(0);CHECK(p.add(goods,1));SoulItemUse use;
  CharacterController::ActionClip clip;clip.clip_id=player_source::kSoulClip;clip.duration=4;
  CHECK(use.configure(clip,player_source::kSoulConsumeTime));
  const bool keeper=item->clip==player_source::kKeeperSoulClip;CHECK(keeper==(goods==390));
  if(keeper){CHECK(!use.begin(c,p,goods));clip.clip_id=player_source::kKeeperSoulClip;clip.duration=3.4f;CHECK(use.configure(clip,player_source::kKeeperSoulConsumeTime));}
  CHECK(use.begin(c,p,goods) && c.actionClipId()==item->clip);float time=0,at=-1;
  for(unsigned i=0;i<300 && use.active();++i){c.update({},0,1.f/60,&w.collision);time+=1.f/60;if(use.updateItem(1.f/60,c,p).consumed)at=time;}
  const float cue=keeper?player_source::kKeeperSoulConsumeTime:player_source::kSoulConsumeTime;
  CHECK(at>=cue-1e-3f && at<cue+.02f && !p.has(goods) && p.souls()==item->souls && p.humanity()==item->humanity);
 }
}
static void attunement() {
 auto knight=caster(10,9,11);CHECK(knight.add(3000,1));
 const uint32_t arrow=3000;
 CHECK(!knight.attuneSpells(&arrow,1));                   // INT 9 < 10
 auto p=caster(12,15,11);                                 // 2 slots
 CHECK(!p.attuneSpells(&arrow,1));                        // not known yet
 CHECK(p.add(3000,1) && p.attuneSpells(&arrow,1) && p.spellCount()==1 && p.selectedSpell()==3000 && p.selectedSpellUses()==30);
 const uint32_t twice[]={3000,3000};CHECK(!p.attuneSpells(twice,2));
 for(unsigned i=0;i<30;++i)CHECK(p.consumeSpellUse());
 CHECK(!p.consumeSpellUse() && p.selectedSpellUses()==0);
 p.refillSpells();CHECK(p.selectedSpellUses()==30);
 CHECK(p.add(4000,1));p.refillSpells();CHECK(p.spellCount()==1); // rest does not attune: the bonfire's list does
 using Result=ProgressionState::AttuneResult;
 CHECK(p.toggleSpell(4000)==Result::Attuned);
 CHECK(p.spellCount()==2 && p.spell(1)==4000 && p.usedSpellSlots()==2 && p.spellUses(1)==8);
 CHECK(p.cycleSpell() && p.selectedSpell()==4000 && p.cycleSpell() && p.selectedSpell()==3000);
 CHECK(p.toggleSpell(5000)==Result::Unknown && p.add(5000,1) && p.toggleSpell(5000)==Result::Stats && p.spellCount()==2); // FTH 11 < 12
 CHECK(!p.selectSpell(2) && p.selectSpell(1) && p.consumeSpellUse() && p.spellUses(1)==7);
 // Save round trip (envelope 17 / snapshot 18) keeps spells, uses and the selection.
 AsylumSaveData save;save.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
 const auto used=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(used>0);
 AsylumSaveData loaded;CHECK(AsylumSaveCodec::decode(bytes,used,&loaded));
 ProgressionState q;CHECK(q.restore(loaded.progression));
 CHECK(q.spellCount()==2 && q.selectedSpell()==4000 && q.spellUses(1)==7 && q.spellUses(0)==30);
 auto bad=p.snapshot();bad.spell_uses[0]=31;CHECK(!q.restore(bad));
 bad=p.snapshot();bad.active_spell=2;CHECK(!q.restore(bad));
 bad=p.snapshot();bad.spells[1]=3000;CHECK(!q.restore(bad));
 bad=p.snapshot();bad.version=17;CHECK(q.restore(bad) && q.spellCount()==0); // pre-magic snapshots carry none
}
// The ring of many casts (Accessory 116) and the crystal catalyst count uses in thirds: 0x2D94A0.
static void cast_costs() {
 auto p=caster(12,15,11);CHECK(p.initializeKnightEquipment());const uint32_t spells[]={3000,4000};CHECK(p.add(3000,1) && p.add(4000,1) && p.attuneSpells(spells,2));
 CHECK(p.castCost()==3 && p.spellMaximum(3000)==30 && p.spellMaximum(4000)==8);
 CHECK(p.add(inventoryKey(ItemKind::Accessory,116),1) && p.equip(EquipmentSlot::Ring1,116));
 CHECK(p.castCost()==2 && p.spellMaximum(3000)==45 && p.spellMaximum(4000)==12 && p.spellUses(0)==45 && near(equippedMaxHealth(p)/100.f,.5f));
 CHECK(p.consumeSpellUse() && p.spellUses(0)==44 && p.snapshot().spell_uses[0]==29 && p.snapshot().spell_units[0]==1);
 // The rest of a use survives the save and the ring's taking off.
 AsylumSaveData save;save.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
 const auto used=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(used>0);
 AsylumSaveData loaded;CHECK(AsylumSaveCodec::decode(bytes,used,&loaded));ProgressionState q;CHECK(q.restore(loaded.progression));
 CHECK(q.spellUses(0)==44 && q.snapshot().spell_units[0]==1 && q.equip(EquipmentSlot::Ring1,0) && q.spellUses(0)==29);
 auto bad=p.snapshot();bad.spell_units[0]=3;CHECK(!q.restore(bad));
 bad=p.snapshot();bad.spell_uses[0]=30;CHECK(!q.restore(bad));                // 30 and a third is more than a rest gives
 unsigned casts=1;while(p.consumeSpellUse())++casts;CHECK(casts==45 && p.selectedSpellUses()==0);
 p.refillSpells();CHECK(p.selectedSpellUses()==45 && !p.snapshot().spell_units[0]);
 // Crystal catalyst: half the casts; with the ring on as well the plain number.
 CHECK(p.equip(EquipmentSlot::Ring1,0) && p.add(inventoryKey(ItemKind::Weapon,1306000),1) && p.equip(EquipmentSlot(1),1306000));
 CHECK(p.activateHand(false,1) && p.weapon()==1306000 && p.castCost()==6 && p.spellMaximum(3000)==15);
 CHECK(p.equip(EquipmentSlot::Ring1,116) && p.castCost()==3);
}
static void bonfireAttunement() {
 using Entry=BonfireMenu::Entry;using Stage=BonfireMenu::Stage;using Result=ProgressionState::AttuneResult;
 auto p=caster(12,15,14);                                 // 2 slots, every requirement met
 BonfireMenu menu;const uint32_t bonfire=1811960;
 CHECK(p.setFlag(bonfire_source::kMenuGate) && p.setFlag(BonfireController::flagFor(bonfire)));
 if(!menu.open(bonfire,p)){CHECK(!"bonfire menu opens");return;}
 Entry rows[BonfireMenu::kMaxEntries];
 CHECK(BonfireMenu::entries(p,rows)==4 && rows[0]==Entry::LevelUp && rows[3]==Entry::Leave); // no spells: no attunement
 for(uint32_t id:{3000u,4000u,5000u})CHECK(p.add(id,1));
 CHECK(BonfireMenu::entries(p,rows)==5 && rows[1]==Entry::AttuneMagic);
 menu.move(-1,p);CHECK(menu.cursor()==4);menu.move(1,p);CHECK(menu.cursor()==0);menu.move(1,p);
 menu.pick(p);CHECK(menu.stage()==Stage::Attuning && menu.cursor()==0);
 auto page=ds::ui::bonfireService(menu,p);
 CHECK(page.active && page.total==3 && page.rows==3 && !page.row[0].marked && !page.row[0].dim);
 CHECK(!ds::ui::bonfireDialogue(menu,p).active);
 menu.pick(p);CHECK(menu.attuneResult()==Result::Attuned && p.spellCount()==1);
 menu.move(1,p);menu.pick(p);CHECK(p.spellCount()==2 && p.selectedSpell()==p.spell(0));
 menu.move(1,p);menu.pick(p);CHECK(menu.attuneResult()==Result::Slots && p.spellCount()==2);
 page=ds::ui::bonfireService(menu,p);CHECK(page.row[0].marked && page.row[1].marked && page.row[2].dim && page.cursor==2);
 CHECK(p.selectSpell(1));const uint32_t kept=p.selectedSpell();
 menu.move(1,p);CHECK(menu.cursor()==0);menu.pick(p);     // put the first one away: the selected spell stays selected
 CHECK(menu.attuneResult()==Result::Removed && p.spellCount()==1 && p.selectedSpell()==kept);
 menu.back();CHECK(menu.stage()==Stage::Actions && menu.cursor()==1);
 menu.setCursor(4);menu.pick(p);CHECK(!menu.active());   // Leave
 // Every service a carried box adds opens its list from the row itself, and comes back to that row.
 for(uint32_t box:{BonfireMenu::kWeaponSmithbox,BonfireMenu::kArmorSmithbox,BonfireMenu::kRepairbox})CHECK(p.add(box,1));
 CHECK(menu.open(bonfire,p));
 for(Entry service:{Entry::ReinforceWeapon,Entry::ReinforceArmor,Entry::Repair}) {
  const unsigned n=BonfireMenu::entries(p,rows),row=unsigned(std::find(rows,rows+n,service)-rows);
  CHECK(row<n);menu.setCursor(row);menu.pick(p);CHECK(menu.stage()==Stage::Improving && ds::ui::bonfireService(menu,p).active);
  menu.back();CHECK(menu.stage()==Stage::Actions && menu.cursor()==row);
 }
}
static void bonfireWarp() {
 using Entry=BonfireMenu::Entry;using Stage=BonfireMenu::Stage;
 auto p=caster(12,15,14);World w;CharacterController c;c.setStart({},0,&w.collision);
 BonfireMenu menu;const uint32_t here=1021960,parish=1011964,depths=1001960;
 CHECK(p.setFlag(bonfire_source::kMenuGate) && p.setFlag(BonfireController::flagFor(here)));
 Entry rows[BonfireMenu::kMaxEntries];const warp_source::Place* list[warp_source::kPlaceCount];
 const auto offered=[&]{const unsigned n=BonfireMenu::entries(p,rows);return std::count(rows,rows+n,Entry::Warp);};
 CHECK(!offered() && p.add(warp_source::kLordvessel,1) && offered()==1);
 CHECK(p.setFlag(214) && p.setFlag(215) && p.setFlag(200));
 const auto clip=[](uint32_t id,float length){CharacterController::ActionClip a;a.clip_id=id;a.duration=length;return a;};
 CHECK(menu.configure(clip(bonfire_source::kReverseClip,30),clip(bonfire_source::kSeatedClip,2),
                      clip(bonfire_source::kKindleClip,20),clip(bonfire_source::kLeaveClip,1)) && menu.configureEnter(clip(7700,1)));
 constexpr float dt=1.f/60;
 const auto step=[&]{c.update({},0,dt,&w.collision);return menu.update(dt,c,p);};
 const auto settle=[&]{for(int i=0;i<30;++i)c.update({},0,dt,&w.collision);};
 settle();p.setFlag(200,false);
 CHECK(menu.open(here,p,c));for(int i=0;i<200 && menu.stage()==Stage::Entering;++i)step();
 CHECK(menu.stage()==Stage::Actions && p.flag(200));      // the list of talk opens: this bonfire can be warped to
 const auto toPlaces=[&]{const unsigned n=BonfireMenu::entries(p,rows);menu.setCursor(unsigned(std::find(rows,rows+n,Entry::Warp)-rows));menu.pick(p,&c);};
 toPlaces();CHECK(menu.stage()==Stage::Places && menu.wantsWarpClip());
 CHECK(menu.places(p,list)==2 && list[0]->bonfire==depths && list[1]->bonfire==parish); // not the one he sits at
 menu.setAbsentMaps(world_maps::bit(1000));CHECK(menu.places(p,list)==1 && list[0]->bonfire==parish); // the data has no Depths
 menu.setAbsentMaps(0);
 auto page=ds::ui::bonfireService(menu,p);CHECK(page.active && page.total==2 && !std::strcmp(page.row[1].text,"Undead Parish"));
 menu.move(1,p);menu.pick(p,&c);CHECK(menu.stage()==Stage::PlaceConfirm && menu.target()==parish);
 CHECK(ds::ui::bonfireDialogue(menu,p).choice_count==2);
 CHECK(menu.choose(0,p,&c)==BonfireMenu::Result::Locked && menu.stage()==Stage::PlaceConfirm); // its clip is not there yet
 CHECK(menu.choose(1,p,&c)==BonfireMenu::Result::Ready && menu.stage()==Stage::Places);
 menu.setCursor(1);menu.pick(p,&c);menu.configureWarp(clip(warp_source::kClip,6.33f));
 CHECK(menu.choose(0,p,&c)==BonfireMenu::Result::Ready && menu.stage()==Stage::Warping && c.actionClipId()==warp_source::kClip);
 float at=-1;unsigned taken=0;
 for(int i=1;i<330;++i){step();if(const uint32_t to=menu.takeWarp()){CHECK(to==parish);at=i*dt;++taken;}}
 CHECK(taken==1 && std::fabs(at-warp_source::kLeave)<.02f && menu.stage()==Stage::Warping);
 menu.interrupt(c);CHECK(!menu.active() && c.actionClipId()!=warp_source::kClip);
 // Not from the Painted World, nor from the Archives while they hold the player.
 CHECK(menu.open(here,p) && p.setFlag(warp_source::kNoWayFlag));
 toPlaces();CHECK(menu.cutOff() && menu.stage()==Stage::Notice);
}
// The clips of one motion for both hands, with the wind-up `wind` seconds long.
static void configureCast(SpellUse& use,uint8_t motion,float wind) {
 const auto take=[&](uint32_t id,float length){if(!id || use.holds(id))return;CharacterController::ActionClip clip;clip.clip_id=id;clip.duration=length;CHECK(use.configure(clip));};
 for(unsigned h=0;h<2;++h)take(magic_source::kFailedClips[h],magic_source::kFailedLength[h]);
 for(const auto& c:magic_source::kCastClips)if(c.motion==motion){take(c.wind,wind);take(c.clip,c.release?1.f/3:c.length);take(c.release,.5f);}
}
static void cast() {
 constexpr float dt=1.f/60; // the runtime FixedStep; CharacterController clamps larger steps
 // The wind-up ends with its clip or, for a deft caster, as early as its window lets it; then the cast and its cue.
 const unsigned dexterity=unsigned(Attribute::Dexterity);
 for(int v:{8,20,32,45,60}){CharacterStats x;x.values[dexterity]=uint8_t(v);CHECK(near(castSkill(x),std::clamp((float(v)-20)/25,0.f,1.f)));}
 const auto& arrow=*magic_source::castClip(magic_source::spell(3000)->motion,1);
 CHECK(arrow.wind==6300 && near(arrow.soonest,.333333f) && near(arrow.latest,1.9f));
 for(const float wind:{.5f,3.f})for(const float skill:{0.f,.5f,1.f}) {
  World w;CharacterController c;c.setStart({},0,&w.collision);SpellUse use;configureCast(use,arrow.motion,wind);
  CHECK(use.ready(3000,0) && use.ready(3000,1) && !use.ready(1,0) && !use.ready(4050,1));
  CHECK(use.begin(c,3000,1,false,skill) && use.active() && use.winding() && use.dummy()==1 && c.actionClipId()==arrow.wind);
  const float expected=std::min(wind,arrow.latest+(arrow.soonest-arrow.latest)*skill)+arrow.cue;
  unsigned releases=0;float at=-1,time=0;
  for(unsigned i=0;i<unsigned(5/dt);++i) {
   c.update({},0,dt,&w.collision);use.update(dt,c);time+=dt;
   if(use.active())CHECK(c.actionClipId()==(use.winding()?arrow.wind:arrow.clip));
   if(const auto id=use.takeRelease()){CHECK(id==3000 && !use.streaming());++releases;at=time;}
  }
  CHECK(releases==1 && at>=expected-dt && at<expected+3*dt && !use.active());
  CHECK(use.begin(c,3000,0,true) && use.failed() && !use.winding());
  for(unsigned i=0;i<unsigned(5/dt);++i){c.update({},0,dt,&w.collision);use.update(dt,c);CHECK(use.takeRelease()==0);}
  CHECK(!use.active());
  CHECK(use.begin(c,3000,0,false));use.cancel();CHECK(!use.active() && use.takeRelease()==0);
 }
 // A stream flows from the cue to the end of the event; each volley after the first is one more use.
 {
  const auto& storm=*magic_source::castClip(magic_source::spell(4030)->motion,1);CHECK(storm.until>storm.cue && !storm.release);
  World w;CharacterController c;c.setStart({},0,&w.collision);SpellUse use;configureCast(use,storm.motion,1);
  CHECK(use.begin(c,4030,1,false,0));
  float flowing=0;unsigned released=0;
  for(unsigned i=0;i<unsigned(8/dt);++i){c.update({},0,dt,&w.collision);use.update(dt,c);released+=use.takeRelease()!=0;flowing+=use.streaming()==4030?dt:0;}
  CHECK(released==1 && !use.active() && near(flowing,storm.until-storm.cue,3*dt));
  CHECK(use.begin(c,4030,1,false,0));
  while(!use.takeRelease()){c.update({},0,dt,&w.collision);use.update(dt,c);if(!use.active()){CHECK(false);break;}}
  CHECK(use.owed(0)==0 && use.owed(1)==0 && use.owed(1)==1 && use.owed(2)==2);
  CHECK(use.streaming());use.runDry();CHECK(!use.streaming() && use.active());
 }
 // Fire Surge goes on for as long as the button is held, then its last clip ends it.
 for(const float held:{0.f,2.f}) {
  const auto& surge=*magic_source::castClip(magic_source::spell(4050)->motion,1);CHECK(surge.release);
  World w;CharacterController c;c.setStart({},0,&w.collision);SpellUse use;configureCast(use,surge.motion,.6667f);
  CHECK(use.begin(c,4050,1,false,1));
  float time=0,flowing=0;unsigned released=0;bool last=false;
  for(unsigned i=0;i<unsigned(6/dt);++i) {
   c.update({},0,dt,&w.collision);use.update(dt,c,time<held);time+=dt;released+=use.takeRelease()!=0;flowing+=use.streaming()?dt:0;
   last|=use.active() && c.actionClipId()==surge.release;
  }
  CHECK(released==1 && last && !use.active() && c.state()==CharacterState::Idle);
  CHECK(held>0?flowing>1 && flowing<held:flowing<.1f);
 }
 // A blow ends the cast at any stage.
 {
  World w;CharacterController c;c.setStart({},0,&w.collision);SpellUse use;configureCast(use,arrow.motion,.5f);
  CHECK(use.begin(c,3000,1,false));c.cancelAction(arrow.wind);
  CHECK(c.state()==CharacterState::Idle);use.update(dt,c);CHECK(!use.active() && !use.takeRelease());
 }
}
// The volleys and clouds of the flowing spells: where they rise, how often and with what they strike.
static void flows() {
 using namespace magic_source;
 // Fire Tempest: pillars out of the ground around the caster, three at a time. The rays to 15 m aside and 3 m below the
 // feet start at the chest, so that on a flat floor they end within 5 m.
 {
  Range r;const auto& s=*spell(4040);const auto spec=playerSpellSpec(s,100);const auto& f=*flow(4040);
  CHECK(f.placed && f.count==3 && spec.placed && spec.interval>0 && spec.blast_at_origin);
  CHECK(r.pool.spawn(r.cw,r.owner,{0,0,0},{0,0,-1},spec));
  float widest=0;unsigned volleys=0,most=0;
  for(int i=0;i<60;++i) {
   unsigned n=0;r.pool.feed(r.owner,s.bullet,{0,0,0},{0,0,-1},&n);volleys+=n;r.step();most=std::max(most,r.pool.activeCount());
   for(unsigned k=0;k<ProjectilePool::kCapacity;++k)if(const auto& shot=r.pool.shots()[k];shot.active) {
    CHECK(near(shot.position.y,0,.02f) && std::fabs(shot.position.x)<=5.01f && std::fabs(shot.position.z)<=5.01f);
    widest=std::max(widest,std::max(std::fabs(shot.position.x),std::fabs(shot.position.z)));
   }
  }
  // One volley each interval and one frame of the original.
  CHECK(volleys>=16 && volleys<=20 && most>=24 && widest>4);
  r.run(3);CHECK(r.pool.activeCount()==0 && !r.pool.feed(r.owner,s.bullet,{0,0,0},{0,0,-1}));
 }
 // A body inside the volleys is struck once per hit record, by all of them together.
 {
  Range r;const auto& s=*spell(5110);auto spec=playerSpellSpec(s,100);
  std::vector<int> bodies;for(int i=0;i<7;++i)bodies.push_back(r.cw.add({.5f,1.7f,1},{float(i)*1.3f-3.9f,0,2.5f}));
  CHECK(r.pool.spawn(r.cw,r.owner,{0,0,0},{0,0,-1},spec));
  for(int i=0;i<60;++i){r.pool.feed(r.owner,s.bullet,{0,0,0},{0,0,-1});r.step();}
  unsigned struck=0;for(int b:bodies){CHECK(r.hits[b]<=2);struck+=r.hits[b];}
  CHECK(struck>=5);
 }
 // Chaos Fireball leaves a disc of lava which strikes with its own attack.
 {
  Range r;const auto& s=*spell(4500);const auto spec=playerSpellSpec(s,150);const auto after=spec.afterwards();
  CHECK(spec.after==2 && spec.lies==2 && spec.source_attack==13030 && near(spec.element[1],450) && after.source_attack==13040 && near(after.element[1],300) && after.damage_level==2);
  const int body=r.cw.add({.35f,1.7f,1},{0,0,-4});
  CHECK(r.pool.spawn(r.cw,r.owner,{0,1,-.6f},{0,0,-1},spec));
  bool pooled=false;unsigned first=0;
  for(int i=0;i<120;++i){r.step();if(!first)first=r.hits[body];for(unsigned k=0;k<ProjectilePool::kCapacity;++k)pooled|=r.pool.shots()[k].pool();}
  CHECK(pooled && first==1 && r.hits[body]>=2 && r.pool.activeCount()==0);
 }
 // The lava of a Chaos Storm shares the hit list of its volleys; the pools never fill the whole pool of shots.
 {
  Range r;const auto& s=*spell(4510);CHECK(r.pool.spawn(r.cw,r.owner,{0,0,0},{0,0,-1},playerSpellSpec(s,100)));
  unsigned most=0;
  for(int i=0;i<75;++i) {
   r.pool.feed(r.owner,s.bullet,{0,0,0},{0,0,-1});r.step();
   unsigned lying=0;for(unsigned k=0;k<ProjectilePool::kCapacity;++k)lying+=r.pool.shots()[k].pool();most=std::max(most,lying);
  }
  CHECK(most>=8 && most<=ProjectilePool::kLying && r.pool.rejected()==0);
  r.run(4);CHECK(r.pool.activeCount()==0);
 }
 // A mist hurts nobody: it only carries its effect, again and again, through bodies.
 {
  Range r;const auto spec=playerSpellSpec(*spell(4200),100);CHECK(spec.effect==1200 && !spec.source_attack && spec.lies==3);
  const int a=r.cw.add({.35f,1.7f,1},{0,0,-3}),b=r.cw.add({.35f,1.7f,1},{.8f,0,-3});
  CHECK(r.pool.spawn(r.cw,r.owner,{0,1.2f,-.5f},{0,-.25f,-.97f},spec));r.run(4);
  CHECK(r.hits[a]>=5 && r.hits[b]>=5 && r.pool.shotForSwing(-1)==nullptr);
 }
 // Fire Surge: a jet in front of the hand, one hit list for each flame.
 {
  Range r;const auto& s=*spell(4050);const int body=r.cw.add({.35f,1.7f,1},{0,0,-2});
  CHECK(r.pool.spawn(r.cw,r.owner,{0,1,-.6f},{0,0,-1},playerSpellSpec(s,100)));
  for(int i=0;i<30;++i){r.pool.feed(r.owner,s.bullet,{0,1,-.6f},{0,0,-1});r.step();}
  CHECK(r.hits[body]>=4 && r.hits[body]<=10);
 }
 // Aural Decoy is a lure that is heard; the skull is another.
 {
  Range r;CHECK(r.pool.spawn(r.cw,r.owner,{0,1.2f,0},{0,0,-1},playerSpellSpec(*spell(3520),100)));
  bool heard=false,seen=false;for(int i=0;i<60;++i){r.step();heard|=r.pool.newestLure(true)!=nullptr;seen|=r.pool.newestLure()!=nullptr;}
  CHECK(heard && !seen);
 }
 // Undead Rapport: one touch at the hand.
 {
  Range r;const int body=r.cw.add({.35f,1.7f,1},{0,0,-1.1f});const auto spec=playerSpellSpec(*spell(4360),100);
  CHECK(spec.effect==630 && spec.blast_at_origin && r.pool.spawn(r.cw,r.owner,{0,1,-.6f},{0,0,-1},spec));r.run(1);
  CHECK(r.hits[body]==1 && r.pool.activeCount()==0);
 }
}
// What the new effects on the caster do.
static void wards() {
 using namespace effect_source;
 PlayerEffects e;
 CHECK(e.apply(3300,1,1452000) && e.ward() && e.ward()->effect==1040 && !e.canApply(3300) && e.canApply(4300) && e.running(1040));
 CombatSettings c;c.physical_guard_fraction=1;c.source_guard[1]=.5f;c.block_stamina_per_damage=.4f;
 applyWard(e.ward(),&c);CHECK(near(c.source_guard[1],1-.5f*.3f) && near(c.block_stamina_per_damage,1-.6f*1.2f));
 CHECK(!e.synchronizeWard(1452000) && e.ward() && e.synchronizeWard(0) && !e.ward());
 CHECK(e.apply(3300,1,5));for(int i=0;i<15*60+4;++i)e.advance(1.f/60);CHECK(!e.ward());
 // Iron Flesh: the feet of an overloaded one; a third less from blows, more from lightning.
 CHECK(e.apply(4300) && e.movement()==PlayerEffects::Movement::Iron && near(e.activeEffect()->cut[0],.6f) && near(e.activeEffect()->cut[3],1.45f));
 CHECK(!e.canApply(5810));e.reset();CHECK(e.movement()==PlayerEffects::Movement::Free);
 // Vow of Silence and Fall Control are states; Repair gives back without a buff.
 CHECK(e.silence()==0 && e.apply(5810) && e.silence()==10);e.reset();
 CHECK(e.apply(3540) && e.has(kStateFeather) && !e.has(kStateRetort));e.reset();
 CHECK(effect(3530)->mend==150 && e.apply(3530) && !e.activeEffect());
 // Karmic Justice: the fifth blow, none more than 3 s after the one before.
 CHECK(e.retort(9,.1f)==0 && e.apply(5700,1.8f) && e.has(kStateRetort));
 for(int i=0;i<4;++i)CHECK(e.retort(1,1)==0);
 CHECK(near(e.retort(1,1),1.8f) && !e.activeEffect() && e.retort(5,1)==0);
 CHECK(e.apply(5700,1.8f));for(int i=0;i<9;++i)CHECK(e.retort(1,3.1f)==0);
 e.reset();CHECK(e.apply(5700,2) && e.retort(4,.1f)==0);e.reset();CHECK(e.apply(5700,2) && e.retort(1,.1f)==0);
 const auto answer=playerSpellSpec(magic_source::kRetort,200);
 CHECK(answer.source_attack==17000 && near(answer.element[0],600) && answer.blast_radius==4 && answer.blast_at_origin);
}
// Catalyst meshes come from the catalyst pack wp_a41: on R_Weapon for the right hand, on the
// left-hand skin for the left; the Pyromancy Flame has no mesh, and no other pack draws a catalyst.
static void catalyst_pack() {
 const uint8_t g=magic_source::kCatalystPackGroup;const uint64_t on=kCharacterMaskEnabled;
 CHECK(g==41 && catalystPackBit(1300000)==0);const auto talisman=catalystPackBit(1360000),canvas=catalystPackBit(1361000);
 CHECK(talisman<64 && canvas<64 && talisman!=canvas && talisman!=0 && canvas!=0);
 CHECK(catalystPackBit(1330000)==combat_source::kNoPackBit && catalystPackBit(202000)==combat_source::kNoPackBit);
 CHECK(packDisplayMask(g,1300000,0)==(1ull|on) && packDisplayMask(g,1330000,0)==0 && packDisplayMask(g,0,1360000)==0);
 CHECK(leftWeaponPackMask(g,1360000)==((1ull<<talisman)|on) && leftWeaponPackMask(g,1361000)==((1ull<<canvas)|on));
 CHECK(leftWeaponPackMask(g,1330000)==0 && leftWeaponPackMask(g,0)==0);
 CHECK(packDisplayMask(23,1300000,1360000)==0 && leftWeaponPackMask(23,1360000)==0 && packDisplayMask(0,1300000,0)==0);
 // a catalyst sets no c0000 bit
 CHECK(equipmentDisplayMask(1300000,1361000)==on);
 // A save with catalysts in both hands restores (restore() accepts what equip() accepts).
 ProgressionState p;p.newGame(0);CHECK(p.initializeKnightEquipment());
 CHECK(p.add(inventoryKey(ItemKind::Weapon,1300000),1) && p.add(inventoryKey(ItemKind::Weapon,1361000),1));
 CHECK(p.equip(EquipmentSlot(1),1300000) && p.equip(EquipmentSlot(2),1361000));
 ProgressionState q;q.newGame(0);CHECK(q.restore(p.snapshot()));
 CHECK(q.equipped(EquipmentSlot(1))==1300000 && q.equipped(EquipmentSlot(2))==1361000);
}
// A created caster's save goes through the production codec unchanged.
static void caster_save() {
 for(uint16_t id:{3006,3007,3008}) {
  CharacterDraft d;d.source_class=id;ProgressionState p;CHECK(buildCreatedCharacter(d,3,&p));
  AsylumSaveData saved,decoded;saved.progression=p.snapshot();
  std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
  const size_t n=AsylumSaveCodec::encode(saved,bytes.data(),bytes.size());CHECK(n);
  CHECK(n && AsylumSaveCodec::decode(bytes.data(),n,&decoded));
  ProgressionState q;CHECK(q.restore(decoded.progression));
  CHECK(q.sourceClass()==id && q.equipped(EquipmentSlot(1))==p.equipped(EquipmentSlot(1)) && q.selectedSpell()==p.selectedSpell());
  for(unsigned i=4;i<8;++i)CHECK(q.equipped(EquipmentSlot(i))==p.equipped(EquipmentSlot(i)));
 }
}
// CharaInitParam 3006..3008: the caster's catalyst in RightHand2, its spell owned and attuned,
// its outfit worn from armor packs (no c0000 armor bit), the Cleric bare-headed.
static void caster_classes() {
 struct Want {uint16_t id;uint32_t weapon,shield,catalyst,spell,armor[4];};
 const Want want[]={{3006,100000,1403000,1300000,3000,{220000,221000,222000,223000}},
                    {3007,700000,1406000,1330000,4000,{230000,231000,232000,233000}},
                    {3008,801000,1400000,1361000,5000,{0,311000,312000,313000}}};
 for(const auto& w:want) {
  CharacterDraft d;d.source_class=w.id;ProgressionState p;
  CHECK(buildCreatedCharacter(d,1,&p));
  CHECK(p.weapon()==w.weapon && p.shield()==w.shield && p.equipped(EquipmentSlot(1))==w.catalyst);
  CHECK(p.has(w.spell) && p.spellCount()==1 && p.selectedSpell()==w.spell && p.selectedSpellUses()>0);
  for(unsigned i=0;i<4;++i) {
   CHECK(p.equipped(EquipmentSlot(4+i))==w.armor[i]);
   if(w.armor[i])CHECK(creation_source::armorBit(w.armor[i])<0 && player_body_source::packArmor(w.armor[i]));
  }
  const WornArmor worn=equippedArmor(p);
  CHECK(worn.slots==(w.armor[0]?15:14));
  // c0000 shows no armor bit for them: only body groups, weapons, the enable bit.
  const uint64_t mask=equipmentDisplayMask(p);
  for(const auto& k:creation_source::kProfiles)if(k.armor_bit!=creation_source::kPackArmor)
   for(unsigned i=0;i<4;++i)CHECK(!(mask&(1ull<<creation_source::armorBit(k.armor[i]))));
  // The pack outfit hides at least one body group the bare body shows.
  CHECK(playerAppearanceMask(mask,true,worn)!=playerAppearanceMask(mask,true));
 }
}
int main() {
 data();every_spell();oolacile_sorceries();rotten_pine_resin();piercing();homing();bursts();self_effects();weapon_buffs();hidden_body();chameleon();cast_light();hidden_weapon();soul_masses();cast_costs();soul_items();attunement();bonfireAttunement();bonfireWarp();cast();flows();wards();catalyst_pack();caster_classes();caster_save();
 std::printf("player magic: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
