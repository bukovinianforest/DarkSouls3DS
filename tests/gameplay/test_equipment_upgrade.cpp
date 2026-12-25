// Upgraded equipment ids: id arithmetic, options and costs, resolved rows, worn and saved ids.
// Expected numbers are the source rows of EquipParamWeapon, ReinforceParamWeapon, EquipParamProtector,
// ReinforceParamProtector and EquipMtrlSetParam, not values read back from the generated table.
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/character/magic_source_tables.h"
#include "gameplay/progression/equipment_upgrade.h"
#include "gameplay/progression/progression_state.h"
#include <cmath>
#include <cstdio>
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
static bool near(float a,float b){return std::fabs(a-b)<.01f;}

static void ids() {
    CHECK(weaponBase(201415)==201000 && weaponInfusion(201415)==4 && weaponLevel(201415)==15);
    CHECK(protectorBase(311007)==311000 && protectorLevel(311007)==7);
    CHECK(weaponRow(201015) && !weaponRow(201016) && weaponRow(201105) && !weaponRow(201106) && weaponRow(201410) && !weaponRow(201411));
    CHECK(weaponRow(205000) && !weaponRow(205001));   // no reinforcement at all
    CHECK(protectorRow(311010) && !protectorRow(311011) && protectorRow(190000) && !protectorRow(190001));
}
static void cost(uint32_t id,uint32_t next,uint32_t goods,unsigned count,uint32_t souls,EquipmentKind kind=EquipmentKind::Weapon) {
    uint32_t to=0;UpgradeCost c;
    CHECK(upgradeOption(kind,id,&to,&c));
    CHECK(to==next && c.souls==souls && c.material_count==1 && c.materials[0].goods==goods && c.materials[0].count==count);
}
static void options() {
    // Longsword (reinforceTypeId 0, materialSetId 0, 200 souls): EquipMtrlSetParam 1, 2, 3.
    cost(201000,201001,1000,1,200);cost(201001,201002,1000,1,200);cost(201002,201003,1000,2,200);
    uint32_t to=0;UpgradeCost c;
    CHECK(!upgradeOption(EquipmentKind::Weapon,201015,&to,&c) && !upgradeOption(EquipmentKind::Weapon,205000,&to,&c));
    CHECK(!upgradeOption(EquipmentKind::Weapon,201016,&to,&c) && !upgradeOption(EquipmentKind::Weapon,1,&to,&c));
    // +5 opens +6, and the rows whose originEquipWep is 201005 (raw 300, magic 400, divine 600, fire 800).
    UpgradeOption o[kMaxUpgradeOptions];
    unsigned n=upgradeOptions(EquipmentKind::Weapon,201005,o,kMaxUpgradeOptions);
    unsigned made=0,reset=0;
    CHECK(n>=5 && n<=kMaxUpgradeOptions && o[0].next_id==201006 && o[0].step==UpgradeStep::Ascend);
    for(unsigned i=1;i<n;++i) {
        if(o[i].step==UpgradeStep::Ascend) {
            ++made;CHECK(o[i].next_id==201300 || o[i].next_id==201400 || o[i].next_id==201600 || o[i].next_id==201800);
        } else reset+=o[i].step==UpgradeStep::Reset;
    }
    CHECK(made==4 && reset==0);
    // +10: +11, crystal (100) and lightning (200, EquipMtrlSetParam 200 = one 1030).
    n=upgradeOptions(EquipmentKind::Weapon,201010,o,kMaxUpgradeOptions);bool crystal=false,lightning=false;
    for(unsigned i=0;i<n && i<kMaxUpgradeOptions;++i) {
        crystal|=o[i].next_id==201100;
        if(o[i].next_id==201200){lightning=true;CHECK(o[i].cost.material_count==1 && o[i].cost.materials[0].goods==1030 && o[i].cost.materials[0].count==1);}
    }
    CHECK(crystal && lightning);
    // Magic +0 goes back to the +5 it was made from.
    n=upgradeOptions(EquipmentKind::Weapon,201400,o,kMaxUpgradeOptions);
    CHECK(n>=2 && o[0].next_id==201401 && o[n-1].step==UpgradeStep::Reset && o[n-1].next_id==201005);
    // Armor: 311000 (materialSetId 7000) and 200000 (7100: one, then four of 1130 at +5).
    CHECK(upgradeOption(EquipmentKind::Protector,311000,&to,&c) && to==311001 && c.souls==200 && c.material_count==1);
    cost(200000,200001,1130,1,200,EquipmentKind::Protector);cost(200004,200005,1130,4,200,EquipmentKind::Protector);
    CHECK(!upgradeOption(EquipmentKind::Protector,190000,&to,&c) && !upgradeOption(EquipmentKind::Protector,311010,&to,&c));
    // Every step ends at an id that exists, and following +1 from the base reaches the last level.
    for(const auto& row:upgrade_source::kWeaponRows)for(int level=0;level<=(row.max_level>0?row.max_level:0);++level) {
        n=upgradeOptions(EquipmentKind::Weapon,row.id+uint32_t(level),o,kMaxUpgradeOptions);
        CHECK(n<=kMaxUpgradeOptions);
        for(unsigned i=0;i<n && i<kMaxUpgradeOptions;++i)CHECK(weaponRow(o[i].next_id));
        CHECK(upgradeOption(EquipmentKind::Weapon,row.id+uint32_t(level),&to,&c)==(level<row.max_level));
    }
}
static void rows() {
    const auto* base=supportedEquipment(201000);const auto* top=supportedEquipment(201015);
    CHECK(base && top && base==combat_source::equipment(201000));
    if(!base || !top)return;
    CHECK(near(base->physical,80) && near(top->physical,200));   // 80 x 2.5
    CHECK(near(base->strength_scaling,51) && near(top->strength_scaling,61.2f));   // 51 x 1.2
    CHECK(near(top->stability,base->stability));
    const auto* magic=supportedEquipment(201410);const auto* lightning=supportedEquipment(201202);
    CHECK(magic && lightning);
    if(magic)CHECK(near(magic->physical,150) && near(magic->element[0],162.5f) && magic->element[1]==0 && magic->magic_scaling>0);
    if(lightning)CHECK(near(lightning->physical,166.4f) && lightning->element[2]>80 && lightning->strength_scaling==0);
    CHECK(!supportedEquipment(201016) && !supportedEquipment(201106) && !supportedEquipment(201050) && !supportedEquipment(1));
    // The same id gives the same row again, also after the 16 cached rows were replaced.
    const auto first=*top;
    for(unsigned level=1;level<=15;++level){CHECK(supportedEquipment(200000+level));CHECK(supportedEquipment(202000+level));}
    const auto* again=supportedEquipment(201015);
    CHECK(again && again->physical==first.physical && again->strength_scaling==first.strength_scaling && again->id==201015);
    // Hand rule, clips and motions come from the base weapon.
    CHECK(equipmentHandRule(201015)==combat_source::handRule(201000));
    const auto plain=equippedKnightAttack(203000,233000),better=equippedKnightAttack(203015,233000);
    CHECK(plain.supported && better.supported && better.attack==plain.attack && better.damage>plain.damage && better.stamina==plain.stamina);
    // Flames: 1330000 + 100 * level are rows of their own, held as catalysts; each is made from the one
    // before it for souls only (basicPrice 500 at +1), the ascended flame 1332000 from the last.
    for(uint32_t id=1330000;id<=1331500;id+=100) {
        CHECK(magic_source::catalyst(id) && weaponRow(id));
        UpgradeOption o[kMaxUpgradeOptions];const unsigned n=upgradeOptions(EquipmentKind::Weapon,id,o,kMaxUpgradeOptions);
        CHECK(n>=1 && o[0].step==UpgradeStep::Ascend && o[0].next_id==(id==1331500?1332000:id+100) && o[0].cost.material_count==0 && o[0].cost.souls>=500);
        for(unsigned i=1;i<n;++i)CHECK(o[i].step==UpgradeStep::Reset);
    }
    CHECK(!magic_source::catalyst(1331600) && !weaponRow(1331600));
    cost(201010,201011,1030,1,200);
    // Armor: physical and elemental defense x 2.42 at +10; weight and poise stay.
    const auto* a0=supportedArmor(391000);const auto* a10=supportedArmor(391010);
    CHECK(a0 && a10 && !supportedArmor(391011) && !supportedArmor(190001));
    if(a0 && a10)CHECK(a10->defense[0]>a0->defense[0]*1.5f && a10->weight==a0->weight && a10->poise==a0->poise && a10->slot==a0->slot);
    unsigned weapons=0,pieces=0;
    for(const auto& row:upgrade_source::kWeaponRows)if(baseEquipment(row.id))
        for(int level=0;level<=(row.max_level>0?row.max_level:0);++level){CHECK(supportedEquipment(row.id+uint32_t(level)));++weapons;}
    for(const auto& row:upgrade_source::kProtectorRows)if(baseArmor(row.id))
        for(int level=0;level<=(row.max_level>0?row.max_level:0);++level){CHECK(supportedArmor(row.id+uint32_t(level)));++pieces;}
    std::printf("ids that resolve: %u weapons and shields, %u armor pieces\n",weapons,pieces);
}
static void worn() {
    ProgressionState p;p.newGame(73);CHECK(p.initializeKnightEquipment());
    const uint32_t weapon=201007,shield=1452003,chest=391004;
    CHECK(p.add(inventoryKey(ItemKind::Weapon,weapon),1) && p.add(inventoryKey(ItemKind::Weapon,shield),1));
    CHECK(p.add(inventoryKey(ItemKind::Protector,chest),1));
    CHECK(p.equip(EquipmentSlot::RightHand1,weapon) && p.weapon()==weapon);
    CHECK(p.equip(EquipmentSlot::LeftHand1,shield) && p.shield()==shield);
    CHECK(p.equip(EquipmentSlot::Chest,chest) && p.equipped(EquipmentSlot::Chest)==chest);
    CHECK(!p.equip(EquipmentSlot::RightHand1,201016));
    CHECK(p.add(inventoryKey(ItemKind::Weapon,1330300),1) && p.equip(EquipmentSlot::LeftHand2,1330300));
    const auto saved=p.snapshot();ProgressionState q;
    CHECK(q.restore(saved) && q.weapon()==weapon && q.shield()==shield && q.equipped(EquipmentSlot::Chest)==chest);
    auto broken=saved;broken.weapon=201016;CHECK(!q.restore(broken));
    CHECK(equippedArmor(p).slots>>1&1);
}
int main() {
    ids();options();rows();worn();
    std::printf("%u checks, %u failures\n",checks,failures);
    return failures!=0;
}
