#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/level_up_service.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_views.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <unistd.h>
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
static bool near(float a,float b){return std::fabs(a-b)<.002f;}
static ProgressionState initial() {
    ProgressionState p;p.newGame(73);CHECK(p.initializeKnightEquipment());
    CHECK(p.enterMap(1002));p.setFlag(kAsylumCompletionFlag);
    BonfireController().interact(1021960,p);p.addSouls(10000);
    return p;
}
static void previews() {
    auto p=initial();CHECK(p.add(inventoryKey(ItemKind::Accessory,111),1));
    CHECK(p.equip(EquipmentSlot::Ring1,111));
    LevelUpService level;CHECK(level.begin(p,1021960));
    CHECK(level.adjust(Attribute::Vitality,1)==LevelUpService::Result::Ready);
    const auto before=p.snapshot();const auto revision=p.revision();
    auto d=ds::ui::levelUpPreview(level,p);
    CHECK(d.hp==unsigned(std::ceil(equippedMaxHealth(p)/kNpcPhysicalScale-.001f)));
    CHECK(d.next_hp>d.hp && d.cost==741 && d.affordable);
    CHECK(p.revision()==revision);
    CHECK(p.stats()==before.stats && p.souls()==before.souls);
    level.cancel();CHECK(p.stats()==before.stats && p.souls()==before.souls);
    CHECK(p.add(inventoryKey(ItemKind::Weapon,1200000),1));
    CHECK(p.add(inventoryKey(ItemKind::Weapon,2000000),30));
    CHECK(p.equipHand(false,1200000));CHECK(level.begin(p,1021960));
    CHECK(level.adjust(Attribute::Dexterity,1)==LevelUpService::Result::Ready);
    d=ds::ui::levelUpPreview(level,p,true);
    CHECK(near(d.attack,equippedKnightArrow(p.weapon(),p.ammo(),p.stats()).source_physical));
    CHECK(d.attack>0 && d.next_attack>d.attack);level.cancel();
    CHECK(p.equipHand(false,202000));CHECK(level.begin(p,1021960));
    CHECK(level.adjust(Attribute::Strength,1)==LevelUpService::Result::Ready);
    // Stance is an input to the production adapter, never a progression edit.
    d=ds::ui::levelUpPreview(level,p,true);
    CHECK(near(d.attack,equippedKnightAttack(202000,234000,p.stats(),true).source_physical));
    CHECK(d.next_attack>d.attack);
    CombatSettings armor;applyKnightArmor(p,&armor);
    CHECK(near(d.defense,armor.source_defense[0]));level.cancel();
    CHECK(p.add(inventoryKey(ItemKind::Weapon,206000),1));CHECK(p.equipHand(false,206000));
    auto e=ds::ui::equipmentFromProgression(p);ds::ui::equipmentDetails(&e,p,nullptr,false);
    CHECK(std::strchr(e.details[2],'!'));ds::ui::equipmentDetails(&e,p,nullptr,true);
    CHECK(std::strchr(e.details[2],'!')); // 2H strength does not waive DEX12.
    CHECK(level.begin(p,1021960));level.adjust(Attribute::Dexterity,1);
    CHECK(level.commit(p)==LevelUpService::Result::Applied);
    ds::ui::equipmentDetails(&e,p,nullptr,false);CHECK(std::strchr(e.details[2],'!'));
    ds::ui::equipmentDetails(&e,p,nullptr,true);
    CHECK(!std::strchr(e.details[2],'!'));
    // Blue Tearstone preview must use live HP and the runtime level-up delta.
    auto blue=initial();CHECK(blue.add(inventoryKey(ItemKind::Accessory,147),1));
    CHECK(blue.equip(EquipmentSlot::Ring1,147));CHECK(level.begin(blue,1021960));
    CHECK(level.adjust(Attribute::Vitality,1)==LevelUpService::Result::Ready);
    const float live=equippedMaxHealth(blue)*.2f;
    const auto conditional=ds::ui::levelUpPreview(level,blue,false,live);
    auto pending=blue;auto snap=blue.snapshot();snap.stats=level.preview();CHECK(pending.restore(snap));
    CombatSettings base_def,pending_def;applyKnightArmor(blue,&base_def,.2f);
    const float projected=live+equippedMaxHealth(pending)-equippedMaxHealth(blue);
    applyKnightArmor(pending,&pending_def,projected/equippedMaxHealth(pending));
    CHECK(near(conditional.defense,base_def.source_defense[0]));
    CHECK(near(conditional.next_defense,pending_def.source_defense[0]));
    CHECK(conditional.next_defense<conditional.defense);level.cancel();
}
static void transactions(const char* path) {
    auto p=initial();const auto original=p.stats();const auto souls=p.souls();
    CHECK(p.add(inventoryKey(ItemKind::Weapon,1401000),1));
    const auto quantity=p.quantity(ItemKind::Weapon,1401000);
    for(unsigned i=0;i<3;++i) {
        CHECK(p.equipHand(true,1401000));CHECK(p.equipHand(true,1401000));
        CHECK(p.quantity(ItemKind::Weapon,1401000)==quantity);
        CHECK(p.equipHand(true,0));CHECK(p.equipHand(true,1452000));
    }
    CHECK(p.add(inventoryKey(ItemKind::Accessory,111),1));
    const float hp=equippedMaxHealth(p);
    for(unsigned i=0;i<3;++i) {
        CHECK(p.equip(EquipmentSlot::Ring1,111));CHECK(p.equip(EquipmentSlot::Ring1,111));
        CHECK(near(equippedMaxHealth(p),hp*1.05f));CHECK(p.equip(EquipmentSlot::Ring1,0));CHECK(near(equippedMaxHealth(p),hp));
    }
    LevelUpService l;CHECK(l.begin(p,1021960));l.adjust(Attribute::Endurance,1);l.cancel();
    CHECK(p.stats()==original && p.souls()==souls);
    auto poor=p;auto empty=poor.snapshot();empty.souls=0;CHECK(poor.restore(empty));
    CHECK(l.begin(poor,1021960));l.adjust(Attribute::Endurance,1);
    CHECK(l.commit(poor)==LevelUpService::Result::InsufficientSouls && poor.stats()==original && poor.souls()==0);l.cancel();
    CHECK(l.begin(p,1021960));l.adjust(Attribute::Endurance,1);
    CHECK(l.commit(p)==LevelUpService::Result::Applied && p.souls()==souls-741);
    CHECK(l.commit(p)==LevelUpService::Result::Closed && p.souls()==souls-741);
    CHECK(p.equip(EquipmentSlot::Ring1,111));CHECK(p.equipHand(true,1401000));
    AsylumSaveData saved;saved.progression=p.snapshot();CHECK(AsylumSaveCodec::saveFile(path,saved));
    AsylumSaveData loaded;CHECK(AsylumSaveCodec::loadFile(path,&loaded));ProgressionState q;CHECK(q.restore(loaded.progression));
    CHECK(q.stats()==p.stats() && q.souls()==p.souls() && q.shield()==1401000 && q.equipped(EquipmentSlot::Ring1)==111);
    CHECK(near(equippedMaxHealth(q),equippedMaxHealth(p)) && near(equippedMaxStamina(q),equippedMaxStamina(p)));
    CHECK(near(equippedWeight(q),equippedWeight(p)) && near(equippedMaxLoad(q),equippedMaxLoad(p)));
    auto invalid=loaded.progression;invalid.weapon=310000;
    const auto prior=q.snapshot();CHECK(!q.restore(invalid));CHECK(q.stats()==prior.stats && q.souls()==prior.souls && q.weapon()==p.weapon());
    for(float boundary:{.25f,.5f,1.f}) {
        CHECK(equipmentWeightClass(50*boundary,50)==(boundary==.25f?1u:boundary==.5f?2u:3u));
        CHECK(equipmentWeightClass(std::nextafter(50*boundary,100.f),50)==(boundary==.25f?2u:boundary==.5f?3u:4u));
    }
}
static void activeHandViews() {
    auto p=initial();CHECK(p.add(inventoryKey(ItemKind::Weapon,201000),1));
    CHECK(p.equip(EquipmentSlot::RightHand2,201000));CHECK(p.activateHand(false,1));
    CHECK(p.add(inventoryKey(ItemKind::Weapon,1401000),1));
    CHECK(p.equip(EquipmentSlot::LeftHand2,1401000));CHECK(p.activateHand(true,1));
    ds::ui::UiModel model;model.catalog=&ds::ui::gameItemCatalog();model.equipment=ds::ui::equipmentFromProgression(p);
    ds::ui::DrawCmd commands[512];char text[8192];ds::ui::HitRegion hits[128];ds::ui::UiDrawList out;
    out.attach({commands,512,text,sizeof(text),hits,128});
    for(auto view:{ds::ui::buildDashboard,ds::ui::buildStatus}) {
        out.clear();view(model,out);bool sword=false,shield=false,stale=false;
        for(unsigned i=0;i<out.count();++i) {
            const auto& c=out.cmd(i);if(c.op!=ds::ui::DrawOp::Text)continue;
            const char* label=out.textAt(c.text);
            sword|=std::strstr(label,"Longsword")!=nullptr;shield|=std::strstr(label,"Wooden Shield")!=nullptr;
            stale|=std::strstr(label,"Broadsword")!=nullptr;
        }
        CHECK(sword && shield && !stale);CHECK(!out.overflowed());
    }
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    previews();transactions(argv[1]);activeHandViews();
    std::printf("equipment RPG: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
