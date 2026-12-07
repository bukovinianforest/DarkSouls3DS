#include "gameplay/progression/female_merchant.h"
#include "gameplay/progression/asylum_events.h"
#include "runtime/player_death.h"
#include "ui/ui_system.h"
#include "ui/ui_skin.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace ds;using namespace ds::gameplay;
using M=FemaleMerchant;
static std::vector<uint8_t> bytes(const ProgressionState& p) {
 AsylumSaveData d;d.progression=p.snapshot();std::vector<uint8_t>b(AsylumSaveCodec::kMaxEncodedBytes);
 const auto n=AsylumSaveCodec::encode(d,b.data(),b.size());assert(n);b.resize(n);return b;
}
static ProgressionState fresh() {
 ProgressionState p;p.newGame();assert(p.initializeKnightEquipment());assert(p.enterMap(1002));p.addSouls(100000);return p;
}
int main(int argc,char**argv) {
 auto p=fresh();const auto before=bytes(p);
 M m;assert(m.open(p));m.close();assert(bytes(p)==before);
 assert(m.open(p));assert(m.advance(p,1));assert(m.choose(0));assert(m.choose(0));
 const auto preview=bytes(p);m.adjust(1);m.adjust(1);assert(m.amount()==3&&bytes(p)==preview);
 m.back();assert(bytes(p)==preview);assert(m.choose(0));m.adjust(1);
 const auto souls=p.souls();assert(m.confirm(p)==M::Purchase::Bought);
 assert(p.quantity(270)==2&&p.souls()==souls-600);const auto bought=bytes(p);
 assert(m.confirm(p)==M::Purchase::Invalid&&bytes(p)==bought);
 assert(M::buy(0,p,0)==M::Purchase::Invalid&&bytes(p)==bought);
 assert(M::buy(0,p,UINT32_MAX)==M::Purchase::Invalid&&bytes(p)==bought);
 assert(M::buy(0,p,98)==M::Purchase::Capacity&&bytes(p)==bought);
 assert(M::buy(7,p,5)==M::Purchase::SoldOut&&bytes(p)==bought);
 assert(M::buy(7,p,4)==M::Purchase::Bought&&M::remaining(7,p)==0&&p.flag(11017190));
 const auto depleted=bytes(p);assert(M::buy(7,p)==M::Purchase::SoldOut&&bytes(p)==depleted);
 AsylumSaveData saved;assert(AsylumSaveCodec::decode(depleted.data(),depleted.size(),&saved));
 ProgressionState reload;assert(reload.restore(saved.progression));assert(bytes(reload)==depleted&&M::remaining(7,reload)==0);
 auto poor=fresh();auto snap=poor.snapshot();snap.souls=299;assert(poor.restore(snap));
 auto unchanged=bytes(poor);assert(M::buy(0,poor)==M::Purchase::NoSouls&&bytes(poor)==unchanged);
 auto full=fresh();while(full.add(900000u+full.snapshot().goods_count,1)){}
 unchanged=bytes(full);assert(M::buy(0,full,2)==M::Purchase::Capacity&&bytes(full)==unchanged);
 auto flags=fresh();for(unsigned i=0;i<ProgressionState::kMaxFlags+1;++i)flags.setFlag(900000000u+i);
 unchanged=bytes(flags);assert(M::buy(7,flags,4)==M::Purchase::Capacity&&bytes(flags)==unchanged);
 assert(p.setFlag(1411));unchanged=bytes(p);assert(M::buy(0,p)==M::Purchase::Invalid&&bytes(p)==unchanged);
 // Farewell is source40/43 only after leaving, once per completed line, not every buy.
 m.back();assert(m.leave(reload)&&m.state()==40);assert(m.advance(reload,1)&&!m.active()&&reload.flag(71000040));
 M noBuy;assert(noBuy.open(reload)&&noBuy.advance(reload,1));assert(noBuy.leave(reload)&&noBuy.state()==39);
 assert(noBuy.advance(reload,1)&&reload.flag(71000038)&&!reload.flag(71000039));
 // UI quantity controls cannot touch underlying quick slots or buy on a +/- press.
 ui::UiSkin skin;ui::DualScreenUI ui;ui::UiConfig cfg;
 if(argc>1){assert(skin.loadFile(argv[1])==ui::SkinError::None);cfg.skin=&skin;}
 assert(ui.initialize(cfg));ui::DialogueSnapshot d;d.active=d.vertical_choices=d.quantity_controls=true;d.choice_count=2;
 // Talk lines and closing the panel must invalidate both cached screens.
 ui::DialogueSnapshot talk;talk.active=true;std::strcpy(talk.text,"Merchant greeting");
 const auto upper=ui.upperRevision();ui.setDialogue(talk);assert(ui.upperRevision()!=upper);
 const auto shown=ui.upperRevision();ui.setDialogue(talk);assert(ui.upperRevision()==shown);
 if(argc>1){bool found=false;const auto& list=ui.upperHud();for(unsigned i=0;i<list.count();++i)
  if(list.cmd(i).op==ui::DrawOp::SkinText&&std::strstr(list.textAt(list.cmd(i).text),"Merchant greeting"))found=true;
  assert(found&&!list.overflowed());}
 ui.clearDialogue();assert(ui.upperRevision()!=shown);
 ui.setDialogue(d);ui::UIInput in;in.pressed=ui::kUiRight;ui.update(in,.03f);
 assert(ui.consumeAction().type==ui::UIActionType::DialogueMore);in.pressed=0;ui.update(in,.03f);assert(ui.consumeAction().type==ui::UIActionType::None);
 if(argc>1) {
  auto hit=ui.lowerScreen().hitTest(70,145);assert(hit&&hit->kind==ui::HitKind::DialogueAction&&hit->index==3);
  hit=ui.lowerScreen().hitTest(220,145);assert(hit&&hit->index==4);
  hit=ui.lowerScreen().hitTest(50,180);assert(hit&&hit->index==0);
  assert(skin.spriteIndex(ui::SkinSprite::DeathBanner)>=0&&skin.spriteIndex(ui::SkinSprite::SacrificeBanner)>=0);
 }
 runtime::DeathPresentation display;float age=-1;ProgressionState::DeathResult result;
 auto dead=fresh();assert(runtime::beginPlayerDeath(dead,{0,0,0},age,&result));
 display.begin(result==ProgressionState::DeathResult::Sacrifice);
 assert(!display.requestSound(-1.f)&&display.opacity(-1.f)==0);
 assert(display.requestSound(0.f)&&!display.requestSound(.1f)&&display.opacity(.5f)==255);
 assert(!runtime::beginPlayerDeath(dead,{0,0,0},age,&result));
 ui.setDeathPresentation(true,255,false);in.pressed=ui::kUiConfirm;in.touch_pressed=true;in.touch_x=50;in.touch_y=180;
 ui.update(in,.03f);assert(ui.pendingActions()==0&&!ui.dialogueActive()&&!ui.menuOpen());
 display.clear();ui.setDeathPresentation(false,0,false);assert(!display.requestSound(10.f)&&display.opacity(10.f)==0);
 auto ring=fresh();assert(ring.add(inventoryKey(ItemKind::Accessory,126),2));assert(ring.equip(EquipmentSlot::Ring1,126));
 const auto money=ring.souls();age=-1;assert(runtime::beginPlayerDeath(ring,{0,0,0},age,&result));
 display.begin(result==ProgressionState::DeathResult::Sacrifice);assert(display.sacrifice&&display.requestSound(1));
 assert(ring.souls()==money&&ring.quantity(ItemKind::Accessory,126)==1);
 ui.shutdown();skin.reset();
 puts("trade/death PASS: quantity/cancel/atomic stock/capacity/reload/repeated receipt; source farewells; UI edges/hit regions; one death request; Ring protection unchanged");
}
