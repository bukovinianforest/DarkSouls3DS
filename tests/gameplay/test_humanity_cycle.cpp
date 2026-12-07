#include "gameplay/character/player_items.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/progression/bonfire_menu.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/progression/world_maps.h"
#include "gameplay/combat/equipment_combat.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"
#include "ui/ui_catalog.h"
#include <cstdio>
#include <cstring>
#include <vector>
using namespace ds; using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}} while(0)
static bool near(float a,float b){return std::fabs(a-b)<.002f;}
// HOST collision double, never used by a native fixture.
struct Floor final:WorldCollision {
    bool valid()const override{return true;}
    bool raycast(const Vec3&p,const Vec3&d,float length,SurfaceHit*h)const override {
        if(d.y>=0||p.y<0||-p.y/d.y>length)return false;
        if(h){h->distance=-p.y/d.y;h->point=p+d*h->distance;h->normal={0,1,0};}return true;
    }
    int resolveCapsule(Vec3*p,float,float)const override{if(p->y<0)p->y=0;return 0;}
};
static Floor floor_world;
static CharacterController::ActionClip clip(const CharacterData& d,uint32_t id) {
    CharacterController::ActionClip c;
    for(unsigned i=0;i<d.anim_count;++i)if(d.anims[i].id==id) {
        c.clip_id=id;c.duration=d.anims[i].duration;if(id!=7700&&id!=7701)CHECK(sourceActionWindows(d,i,&c));return c;
    }
    CHECK(false);return c;
}
static ProgressionState prepared(){ProgressionState p;p.newGame();CHECK(p.initializeKnightEquipment());
    CHECK(p.setFlag(11810000));CHECK(p.add(201,5));CHECK(p.add(500,3));
    CHECK(BonfireController().interact(1811960,p)==BonfireController::Result::Rested);return p;}
static void rest_resources() {
    CharacterController p;p.setResourceMaximums(180,140);p.setStart({2,0,3},.4f,&floor_world);
    CHECK(p.damage(150));for(int i=0;i<120;++i)p.update({},0,1.f/60,&floor_world);
    // Reproduce the exact previous call with a legal RPG maximum above100.
    auto old=p;CHECK(near(old.heal(100),100));CHECK(near(old.health(),130)&&old.health()<old.maxHealth());
    std::printf("BASELINE fixed100 rest reproduced: HP %.1f/%.1f\n",old.health(),old.maxHealth());
    CharacterController::ActionClip cost;cost.clip_id=233000;cost.duration=.1f;cost.stamina_cost=80;
    CHECK(p.startAction(cost,p.position(),p.yaw()));for(int i=0;i<10;++i)p.update({},0,1.f/60,&floor_world);CHECK(p.stamina()<p.maxStamina());
    const auto pos=p.position();const float yaw=p.yaw();CHECK(near(p.restoreAtBonfire(),150));
    CHECK(near(p.health(),180)&&near(p.stamina(),140)&&near(p.staminaCarry(),0));
    CHECK(near(length(p.position()-pos),0)&&near(p.yaw(),yaw)&&p.grounded());CHECK(!p.guarding());
    CHECK(p.restoreAtBonfire()==0&&near(p.stamina(),140)); // repeated rest adds nothing
    CHECK(p.startAction(cost,p.position(),p.yaw()));const float sp=p.stamina();
    CHECK(p.restoreAtBonfire()==0&&p.actionClipId()==cost.clip_id&&p.stamina()==sp);
    CHECK(p.kill());CHECK(p.restoreAtBonfire()==0&&p.health()==0&&p.state()==CharacterState::Dead);
}
static void item_and_ui(const CharacterData& d) {
    auto p=prepared();CharacterController c;c.setResourceMaximums(180,140);c.setStart({},0,&floor_world);
    SoulItemUse use;CHECK(use.configure(clip(d,7501),player_source::kSoulConsumeTime));
    CHECK(p.selectConsumable(500));CHECK(use.begin(c,p,500));CHECK(!use.begin(c,p,500));
    for(int i=0;i<60;++i){c.update({},0,1.f/60,&floor_world);CHECK(!use.updateItem(1.f/60,c,p).consumed);}
    CHECK(c.damage(5));CHECK(!use.updateItem(1.f/60,c,p).consumed);CHECK(!use.active()&&p.quantity(500)==3);
    for(int i=0;i<120;++i)c.update({},0,1.f/60,&floor_world);
    CHECK(use.begin(c,p,500));unsigned receipts=0;
    for(int i=0;i<420;++i){c.update({},0,1.f/60,&floor_world);receipts+=use.updateItem(1.f/60,c,p).consumed;}
    CHECK(receipts==1&&p.quantity(500)==2&&p.humanity()==1&&near(c.health(),c.maxHealth()));
    CHECK(!use.updateItem(1,c,p).consumed);CHECK(p.consume(500,1));
    CHECK(use.begin(c,p,500));for(int i=0;i<116;++i){c.update({},0,1.f/60,&floor_world);use.updateItem(1.f/60,c,p);}
    CHECK(!p.has(500)&&p.humanity()==2);CHECK(c.damage(5));use.updateItem(1.f/60,c,p);CHECK(!use.active());
    CHECK(!use.begin(c,p,500));CHECK(p.consumable()==500); // supported empty selection, quantity0
    auto equipment=ds::ui::equipmentFromProgression(p);CHECK(equipment.quick_capacity==5&&equipment.quick[0].id==500);
    ds::ui::DualScreenUI ui;CHECK(ui.initialize());ui.setEquipment(equipment);
    CHECK(ui.model().equipment.quick_capacity==5&&!ui.model().equipment.quick[1].valid());
    auto snapshot=p.snapshot();snapshot.humanity=99;CHECK(p.restore(snapshot));CHECK(p.add(501,1));
    const auto last=p.consumeResourceItem(501);CHECK(last.consumed&&last.humanity==0&&last.heal_fraction==1&&!p.has(501));
}
static void quick_selection() {
    using namespace ds::ui;
    auto p=prepared();CHECK(p.selectConsumable(201));
    DualScreenUI ui;CHECK(ui.initialize());InventorySnapshot inv;inv.count=1;inv.entries[0]={goods(500),3};
    ui.setInventory(inv);ui.setEquipment(equipmentFromProgression(p));ui.openMenu(UiScreen::Inventory);
    UIInput input;input.pressed=kUiConfirm;ui.update(input,1.f/30);
    CHECK(ui.model().popup_count==2&&ui.model().popup_entries[1].slot==1);
    input.pressed=kUiDown;ui.update(input,1.f/30);input.pressed=kUiConfirm;ui.update(input,1.f/30);
    CHECK(ui.model().popup==PopupKind::QuickAssign);ui.update(input,1.f/30);
    const auto action=ui.consumeAction();CHECK(action.type==UIActionType::AssignQuickSlot&&action.slot==0&&action.item.id==500);
    CHECK(p.selectConsumable(action.item.id)&&p.quantity(500)==3);ui.setEquipment(equipmentFromProgression(p));
    CHECK(ui.model().equipment.quick[0].id==500);ui.shutdown();
}
static void rituals(const CharacterData& d) {
    auto p=prepared();CHECK(p.consumeResourceItem(500).consumed);CHECK(p.consumeResourceItem(500).consumed);
    CharacterController c;c.setStart({},0,&floor_world);BonfireMenu m;
    CHECK(m.configure(clip(d,7697),clip(d,7701),clip(d,7699),clip(d,7702)));CHECK(m.configureEnter(clip(d,7700)));
    auto tick=[&](int n){for(int i=0;i<n;++i){c.update({},0,1.f/60,&floor_world);m.update(1.f/60,c,p);}};
    CHECK(m.open(1811960,p,c));tick(180);CHECK(m.stage()==BonfireMenu::Stage::Actions);
    m.choose(0,p,&c);auto ui=ds::ui::bonfireDialogue(m,p);CHECK(std::strstr(ui.text,"Cost: 1 Humanity"));
    m.choose(1,p,&c);CHECK(p.humanity()==2&&!p.human()); // No
    m.choose(0,p,&c);m.choose(0,p,&c);tick(100);m.interrupt(c);CHECK(p.humanity()==2&&!p.human());
    CHECK(m.open(1811960,p,c));tick(180);m.choose(0,p,&c);m.choose(0,p,&c);tick(212);
    CHECK(p.human()&&p.humanity()==1);const auto rev=p.revision();tick(190);CHECK(p.revision()==rev);
    m.back(&c);m.choose(1,p,&c);m.choose(0,p,&c);tick(219);m.interrupt(c);
    CHECK(p.humanity()==1&&p.bonfireLevel(1811960)==1);
    CHECK(m.open(1811960,p,c));tick(180);m.choose(1,p,&c);m.choose(0,p,&c);tick(221);
    CHECK(p.humanity()==0&&p.quantity(201)==10&&p.bonfireLevel(1811960)==2);m.interrupt(c);
    CHECK(!m.active()&&c.state()==CharacterState::Idle);CHECK(p.consumeResourceItem(500).consumed);
    using A=BonfireController::Action;using R=BonfireController::ActionResult;
    CHECK(BonfireController::checkAction(1811960,A::Kindle,p)==R::NeedsRite);
    CHECK(BonfireController::checkAction(1811960,A::ReverseHollowing,p)==R::AlreadyHuman);
    CHECK(p.enterMap(world_maps::Burg));CHECK(BonfireController().interact(1011962,p)==BonfireController::Result::Rested);
    CHECK(p.estusCapacity()==5&&p.quantity(201)==10&&p.bonfireLevel(1811960)==2&&p.bonfireLevel(1011962)==1);
    CHECK(p.setFlag(16)&&p.setFlag(11010901)&&p.setFlag(11010100)&&p.setFlag(51020110));
    p.addSouls(1234);CHECK(p.loseSouls({1,0,2}));CHECK(!p.human()&&p.humanity()==0&&p.recovery().humanity==1&&p.recovery().souls==1234);
    p.resetEnemyDefeats();CHECK(p.flag(16)&&p.flag(11010901)&&p.flag(11010100)&&p.flag(51020110));
    AsylumSaveData save;save.progression=p.snapshot();save.checkpoint_valid=true;save.checkpoint_entity=1012962;
    save.checkpoint_position={3.2f,-9.52f,61.2f};std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto n=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());CHECK(n);
    AsylumSaveData read;CHECK(AsylumSaveCodec::decode(bytes.data(),n,&read));ProgressionState q;CHECK(q.restore(read.progression));
    CHECK(read.checkpoint_entity==1012962&&q.restedBonfire()==1011962&&q.recoveryMap()==world_maps::Burg);
    CHECK(q.enterMap(world_maps::Firelink));CHECK(q.recoverSouls()==0&&q.hasRecovery());CHECK(q.enterMap(world_maps::Burg));
    CHECK(q.recoverSouls()==1234&&q.humanity()==1&&!q.human());const auto recovered=q.revision();
    CHECK(q.recoverSouls()==0&&q.revision()==recovered);CHECK(q.loseSouls({1,0,2}));CHECK(q.loseSouls({2,0,3}));CHECK(!q.hasRecovery());
    CHECK(q.restedBonfire()==1011962&&q.bonfireLevel(1811960)==2&&q.flag(11010100));
    CHECK(BonfireController::checkAction(1011962,A::ReverseHollowing,q)==R::NoHumanity);
}
int main(int argc,char**argv) {
    if(argc!=2)return 2;
    CharacterData data;CHECK(loadCharacter(argv[1],&data)==LoadError::None);
    if(!failures){rest_resources();item_and_ui(data);quick_selection();rituals(data);}freeCharacter(&data);
    std::printf("Humanity cycle focused HOST: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
