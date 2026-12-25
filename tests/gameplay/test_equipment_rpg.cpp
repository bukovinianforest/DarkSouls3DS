#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/level_up_service.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_views.h"
#include "ui/ui_catalog.h"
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
// Stage-1 weapon classes: kEquipment holds every item of the enabled classes (generated from
// weapon_class_source.ENABLED_GROUPS); each is accepted in its hand, and a melee weapon with
// EquipParamWeapon leftHandEquipable (kHandRules) also in the left hand (task 9). Shields and the bow
// stay in their own hand.
static void equipStageOneItems() {
    unsigned right=0,left=0;
    for(const auto& row:combat_source::kEquipment) {
        auto p=initial();
        CHECK(p.add(inventoryKey(ItemKind::Weapon,row.id),1));
        const auto own=row.left?EquipmentSlot::LeftHand2:EquipmentSlot::RightHand2;
        const auto other=row.left?EquipmentSlot::RightHand2:EquipmentSlot::LeftHand2;
        if(!row.left && leftHandItem(&row)) {  // melee weapons, crossbows and whips; bows need both hands
            CHECK(p.equip(other,row.id));CHECK(p.equipped(other)==row.id);
            CHECK(!p.equip(own,row.id));                                     // one owned, already held
            CHECK(p.equip(other,0));
        } else CHECK(!p.equip(other,row.id));
        CHECK(p.equip(own,row.id));CHECK(p.equipped(own)==row.id);
        CHECK(p.equip(own,0));(row.left?left:right)+=1;
        // pack_group: the pack holding the clips (0: c0000), of the class or of the weapon's own special
        // category (100 and up: class clips and special clips); pack_bit: mesh bit in that pack.
        CHECK(row.pack_group==0 || row.pack_group==row.motion || row.pack_group==row.special || row.pack_group>=100 ||
              (weaponBase(row.id)==kSkullLantern && row.pack_group==48));   // the lantern's own clips over a shield's
        CHECK(row.pack_bit==combat_source::kNoPackBit || row.display_bit==combat_source::kNoDisplayBit);
        CHECK(row.display_bit!=combat_source::kNoDisplayBit || row.pack_bit!=combat_source::kNoPackBit || weaponRigModel(row.id));
        if(!row.left)CHECK(supportedMelee(&row)!=(rangedWeapon(row.id)!=nullptr) && row.pack_group);
        CHECK((row.pack_bit==combat_source::kNoPackBit && row.display_bit==combat_source::kNoDisplayBit)==(weaponRigModel(row.id)!=0 && row.id!=1200000));
    }
    CHECK(right>=9 && left>=10);
    // Dagger (a20, not baked into c0000): the new row, drawn from pack wp_a20 bit 0.
    const auto* dagger=combat_source::equipment(100000);
    CHECK(dagger && !dagger->left && dagger->motion==20 && dagger->pack_group==20 && dagger->pack_bit==0 &&
          dagger->display_bit==combat_source::kNoDisplayBit && near(dagger->physical,56) &&
          dagger->required_strength==5 && dagger->required_dexterity==8);
    const auto* broadsword=combat_source::equipment(202000);
    CHECK(broadsword && broadsword->pack_group==23 && broadsword->pack_bit==combat_source::kNoPackBit && broadsword->display_bit==24);
    const auto* shield=combat_source::equipment(1452000);
    CHECK(shield && shield->pack_group==0 && shield->pack_bit==combat_source::kNoPackBit);
    // No c0000 mesh bit for a pack weapon: the display mask must not shift by 255.
    CHECK(equipmentDisplayMask(100000,0)==0x80000000u);
    CHECK((equipmentAttachmentBits()&(1ull<<24)) && equipmentAttachmentBits()==equipmentAttachmentBits());
    // The Dagger fights with its own a20 rows (requested ids, the ids the runtime builds).
    const auto p=initial();
    CHECK(equippedKnightAttackClip(100000,false,0,false)==203000);
    CHECK(equippedKnightAttackClip(100000,true,0,false,true)==204300);
    CHECK(equippedKnightAttack(100000,203800,p.stats()).supported);
    CHECK(equippedKnightAttack(100000,203000,p.stats()).supported);
}
static void heaterShieldEquippable() {
    const auto* info=ds::ui::gameItemCatalog().find({ds::ui::ItemSpace::Weapon,1450000});
    CHECK(info && (info->caps&ds::ui::kCapEquip) && info->equip_mask==ds::ui::kEquipShield);
    CHECK(info && !ds::ui::alphaItemLimitation(info->item));
    auto p=initial();CHECK(p.add(inventoryKey(ItemKind::Weapon,1450000),1));
    CHECK(p.equipHand(true,1450000));CHECK(p.shield()==1450000);
}
// The catalog's equip capability is the data's: kCapEquip iff a kEquipment row exists, in its hand.
static void catalogEquipFromData() {
    const auto& catalog=ds::ui::gameItemCatalog();unsigned weapons=0;
    for(uint32_t i=0;i<catalog.size();++i) {
        const auto& info=catalog.at(i);
        if(info.item.space!=ds::ui::ItemSpace::Weapon || (info.category!=ds::ui::ItemCategory::Weapon &&
           info.category!=ds::ui::ItemCategory::Shield))continue;
        ++weapons;const auto* row=combat_source::equipment(info.item.id);
        if(magic_source::catalyst(info.item.id)){CHECK(info.caps&ds::ui::kCapEquip);continue;}   // held in either hand, no weapon row
        CHECK(bool(info.caps&ds::ui::kCapEquip)==bool(row));
        if(row)CHECK(info.equip_mask==(row->left?ds::ui::kEquipShield:leftHandItem(row)?
            uint8_t(ds::ui::kEquipWeapon|ds::ui::kEquipLeftWeapon):ds::ui::kEquipWeapon));
        else CHECK(info.equip_mask==0 && info.description && !std::strcmp(info.description,"Equip is not supported in this alpha."));
        if(row && info.description)CHECK(std::strcmp(info.description,"Equip is not supported in this alpha."));
    }
    CHECK(weapons>=40);
    for(uint32_t id:{601000u,1405000u,1460000u}) {
        const auto* info=catalog.find({ds::ui::ItemSpace::Weapon,id});CHECK(info && info->name && info->name[0]);
    }
    CHECK(!std::strcmp(catalog.find({ds::ui::ItemSpace::Weapon,601000})->name,"Rapier"));
    CHECK(!std::strcmp(catalog.find({ds::ui::ItemSpace::Weapon,1405000})->name,"Buckler"));
    CHECK(!std::strcmp(catalog.find({ds::ui::ItemSpace::Weapon,1460000})->name,"Warrior's Round Shield"));
    const auto* dagger=catalog.find({ds::ui::ItemSpace::Weapon,100000});
    CHECK(dagger && (dagger->caps&ds::ui::kCapEquip) && dagger->equip_mask==(ds::ui::kEquipWeapon|ds::ui::kEquipLeftWeapon));
}
// main aa8c296's c0000 display bits of every item that existed before stage 1 (literal values, not
// read from the generated table): the 8 swords, the bow and the 10 shields.
struct BakedBit {uint32_t id;unsigned bit;};
constexpr BakedBit kMainRight[]={{202000,24},{203000,26},{201000,27},{206000,16},{200000,19},{400000,39},
                                 {103000,41},{211000,53},{1200000,29}};
constexpr BakedBit kMainLeft[]={{1452000,25},{1454000,28},{1456000,22},{1472000,17},{1401000,18},{1406000,20},
                                {1410000,21},{1450000,36},{1408000,40},{1404000,42}};
// Baked items draw from c0000 exactly as on main and never from a pack; a pack weapon sets no base bit.
static void bakedMaskUnchangedForBakedWeapons() {
    for(const auto& r:kMainRight) {
        CHECK(equipmentDisplayMask(r.id,0)==(0x80000000ull|1ull<<r.bit));
        for(const auto& l:kMainLeft) {
            CHECK(equipmentDisplayMask(r.id,l.id)==(0x80000000ull|1ull<<r.bit|1ull<<l.bit));
            for(uint8_t g:{uint8_t(0),uint8_t(20),uint8_t(23),uint8_t(28),uint8_t(44),uint8_t(48)})
                CHECK(packDisplayMask(g,r.id,l.id)==0);
        }
    }
    for(const auto& l:kMainLeft)CHECK(equipmentDisplayMask(0,l.id)==(0x80000000ull|1ull<<l.bit));
    // Wrong hands set nothing, as on main.
    CHECK(equipmentDisplayMask(1452000,202000)==0x80000000ull);
    // The Dagger (pack mesh) leaves the base mask to the shield alone.
    CHECK(equipmentDisplayMask(100000,1452000)==(0x80000000ull|1ull<<25));
}
// One pack's mask holds only the equipped items whose mesh lives in that pack, plus the enable bit;
// zero (no draw) when the pack holds none of them.
static void packMaskSelectsOnlyEquipped() {
    CHECK(packDisplayMask(20,100000,0)==(ds::kCharacterMaskEnabled|1ull));
    CHECK(packDisplayMask(20,100000,1452000)==(ds::kCharacterMaskEnabled|1ull));  // a baked shield adds nothing
    CHECK(packDisplayMask(23,100000,0)==0 && packDisplayMask(28,100000,0)==0 && packDisplayMask(0,100000,0)==0);
    CHECK(packDisplayMask(20,0,100000)==0);           // a right-hand row never shows as the left item
    CHECK(packDisplayMask(20,202000,0)==0 && packDisplayMask(20,0,0)==0 && packDisplayMask(20,103000,0)==0);
    CHECK(packDisplayMask(20,999999,0)==0);
    unsigned pack_rows=0;
    for(const auto& row:combat_source::kEquipment) {
        const uint32_t right=row.left?0:row.id,left=row.left?row.id:0;
        if(row.pack_bit==combat_source::kNoPackBit) {
            for(unsigned g=0;g<256;++g)CHECK(packDisplayMask(uint8_t(g),right,left)==0);
            continue;
        }
        ++pack_rows;CHECK(row.pack_bit<64 && row.pack_bit!=31 && row.pack_group);
        for(unsigned g=0;g<256;++g)
            CHECK(packDisplayMask(uint8_t(g),right,left)==(g==row.pack_group?(ds::kCharacterMaskEnabled|1ull<<row.pack_bit):0));
        CHECK((equipmentDisplayMask(right,left)&~ds::kCharacterMaskEnabled)==0);
    }
    CHECK(pack_rows>=1);
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    previews();transactions(argv[1]);activeHandViews();
    equipStageOneItems();heaterShieldEquippable();catalogEquipFromData();
    bakedMaskUnchangedForBakedWeapons();packMaskSelectsOnlyEquipped();
    std::printf("equipment RPG: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
