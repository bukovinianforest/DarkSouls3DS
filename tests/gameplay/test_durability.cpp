// Wear and repair: the rules of gameplay/progression/durability.h with real ids, then what the bag, the save, the
// combat numbers and the repair list make of them.
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <vector>
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/durability.h"
#include "gameplay/progression/equipment_improvement.h"
#include "gameplay/progression/player_status.h"
#include "gameplay/progression/progression_state.h"

using namespace ds::gameplay::durability;
namespace durability_source = ds::gameplay::durability_source;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++g_fail; } } while (0)

constexpr uint32_t kDagger = 100000;       // 200 / fixPrice 400
constexpr uint32_t kEagleShield = 1500000; // 300 / 600
constexpr uint32_t kCaduceus = 1410000;    // 180 / 360
constexpr uint32_t kCrystalDagger = 100100;// 20, disableRepair
constexpr uint32_t kStandardArrow = 2000000;// max 0, ammo
constexpr uint32_t kCatarinaHelm = 10000;  // 400 / 2000
constexpr uint32_t kBrigandHood = 50000;   // 200 / 600
constexpr uint32_t kEmptyHead = 1;         // max 0

static void tables() {
    CHECK(max(Kind::Weapon, kDagger) == 200);
    CHECK(max(Kind::Weapon, kDagger + 7) == 200);     // upgrade level does not change the row
    CHECK(max(Kind::Weapon, 101000) == 200);          // infusion row folded into the base row
    CHECK(max(Kind::Weapon, kEagleShield) == 300);
    CHECK(max(Kind::Weapon, kCaduceus) == 180);
    CHECK(max(Kind::Weapon, kCrystalDagger) == 20);   // an infusion row that differs is kept
    CHECK(max(Kind::Weapon, 12345678) == 0);          // unknown
    CHECK(max(Kind::Armour, kCatarinaHelm) == 400);
    CHECK(max(Kind::Armour, kCatarinaHelm + 5) == 400);
    CHECK(max(Kind::Armour, kBrigandHood) == 200);
    CHECK(max(Kind::Armour, kEmptyHead) == 0);
    CHECK(durability_source::find_weapon(kDagger)->price == 400);
    CHECK(durability_source::find_armour(kCatarinaHelm)->price == 2000);
    for (unsigned i = 1; i < sizeof(durability_source::kWeapons) / sizeof(durability_source::kWeapons[0]); ++i)
        CHECK(durability_source::kWeapons[i - 1].id < durability_source::kWeapons[i].id);
    for (unsigned i = 1; i < sizeof(durability_source::kArmour) / sizeof(durability_source::kArmour[0]); ++i)
        CHECK(durability_source::kArmour[i - 1].id < durability_source::kArmour[i].id);
    const Wear f = fresh(Kind::Weapon, kDagger);
    CHECK(f.points == 200 && f.uses == 0);
}

static void counter() {
    Wear w = fresh(Kind::Weapon, kDagger);
    for (int i = 0; i < 9; ++i) CHECK(!use(w, Kind::Weapon, kDagger, 1, 0));
    CHECK(w.points == 200 && w.uses == 9);
    CHECK(use(w, Kind::Weapon, kDagger, 1, 0));       // the tenth use
    CHECK(w.points == 199 && w.uses == 0);
    w.uses = 9;
    CHECK(use(w, Kind::Weapon, kDagger, 2, 0));       // 11 >= 10: the rest stays
    CHECK(w.points == 198 && w.uses == 1);
    w = fresh(Kind::Weapon, kDagger);
    for (int i = 0; i < 19; ++i) CHECK(!use(w, Kind::Weapon, kDagger, 1, 10));  // bonus 10: limit 20
    CHECK(w.points == 200 && w.uses == 19);
    CHECK(use(w, Kind::Weapon, kDagger, 1, 10));
    CHECK(w.points == 199 && w.uses == 0);
    w.points = 0; w.uses = 9;
    CHECK(use(w, Kind::Weapon, kDagger, 1, 0));       // not below 0
    CHECK(w.points == 0 && w.uses == 0);
    Wear z{0, 0};                                      // a row with maximum 0 never wears
    CHECK(!use(z, Kind::Armour, kEmptyHead, 2, 0) && z.uses == 0);
    Wear a = fresh(Kind::Weapon, kStandardArrow);
    CHECK(!use(a, Kind::Weapon, kStandardArrow, 1, 0) && a.uses == 0);
    Wear u{10, 0};                                     // bonus below the cut: limit is not below 1
    CHECK(use(u, Kind::Armour, kBrigandHood, 1, -50) && u.points == 9);
}

static void states() {
    // Dagger max 200: 0.3 is 60 points.
    CHECK(state(Kind::Weapon, kDagger, {200, 0}) == State::Intact);
    CHECK(state(Kind::Weapon, kDagger, {61, 0}) == State::Intact);
    CHECK(state(Kind::Weapon, kDagger, {60, 0}) == State::Worn);   // exactly 0.3 is worn
    CHECK(state(Kind::Weapon, kDagger, {1, 0}) == State::Worn);
    CHECK(state(Kind::Weapon, kDagger, {0, 0}) == State::Broken);
    CHECK(state(Kind::Armour, kEmptyHead, {0, 0}) == State::Intact);  // max 0: nothing to wear
    CHECK(factor(State::Intact) == 1.0f && factor(State::Worn) == 0.7f && factor(State::Broken) == 0.5f);
    CHECK(state(Kind::Weapon, kCaduceus, {54, 0}) == State::Worn);    // 0.3 * 180
    CHECK(state(Kind::Weapon, kCaduceus, {55, 0}) == State::Intact);
}

static void changes() {
    Wear w{100, 3};
    change(w, Kind::Weapon, kDagger, -100);           // Repair Powder row: -100 repairs
    CHECK(w.points == 200 && w.uses == 3);            // clamped to max
    change(w, Kind::Weapon, kDagger, 30);             // positive wears
    CHECK(w.points == 170);
    change(w, Kind::Weapon, kDagger, 1000);
    CHECK(w.points == 0);                              // clamped to 0
    change(w, Kind::Weapon, kDagger, -150);           // Repair: -150
    CHECK(w.points == 150);
    Wear e{0, 0};
    change(e, Kind::Armour, kEmptyHead, -100);
    CHECK(e.points == 0);                              // max 0 row stays 0
    Wear big{0, 0};
    change(big, Kind::Weapon, kDagger, -2147483647 - 1);  // no overflow
    CHECK(big.points == 200);
}

static void repair() {
    Wear w{200, 0};
    CHECK(!repairable(Kind::Weapon, kDagger, w));     // full
    CHECK(repairPrice(Kind::Weapon, kDagger, w) == 0);
    w.points = 199;
    CHECK(repairable(Kind::Weapon, kDagger, w));
    CHECK(repairPrice(Kind::Weapon, kDagger, w) == 2);   // ceil(400 / 200)
    w.points = 100;
    CHECK(repairPrice(Kind::Weapon, kDagger, w) == 200);
    w.points = 0;
    CHECK(repairPrice(Kind::Weapon, kDagger, w) == 400);
    Wear h{333, 0};
    CHECK(repairPrice(Kind::Armour, kCatarinaHelm, h) == 335);  // ceil(67 * 2000 / 400) = 335
    Wear c{1, 0};
    CHECK(repairPrice(Kind::Weapon, kCaduceus, c) == 358);       // ceil(179 * 360 / 180) = 358
    Wear b{100, 0};
    CHECK(repairPrice(Kind::Armour, kBrigandHood, b) == 300);
    b.points = 199;
    CHECK(repairPrice(Kind::Armour, kBrigandHood, b) == 3);      // ceil(3 / 200 * 600 = 3)
    Wear d{19, 0};
    CHECK(repairPrice(Kind::Weapon, kCrystalDagger, d) == 0 && !repairable(Kind::Weapon, kCrystalDagger, d));  // disableRepair
    Wear arrow{0, 0};
    CHECK(!repairable(Kind::Weapon, kStandardArrow, arrow));
    Wear hands{0, 0};
    CHECK(!repairable(Kind::Weapon, kBareHands, hands) && !repairable(Kind::Weapon, kBareHands + 3, hands));
    Wear none{0, 0};
    CHECK(!repairable(Kind::Armour, kEmptyHead, none) && repairPrice(Kind::Armour, kEmptyHead, none) == 0);
    CHECK(!repairable(Kind::Weapon, 12345678, none));
}

using namespace ds::gameplay;
static bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

static void bag() {
    ProgressionState p;p.newGame(41);CHECK(p.initializeKnightEquipment());
    const uint32_t sword=p.weapon(),shield=p.shield();
    const unsigned most=max(Kind::Weapon,sword),guard=max(Kind::Weapon,shield);
    CHECK(sword && shield && most>10 && guard>10);
    CHECK(p.wear(ItemKind::Weapon,sword).points==most && p.wearFactor(ItemKind::Weapon,sword)==1);
    const auto whole=equippedKnightAttack(sword,equippedKnightAttackClip(sword,false,0,false),p.stats(),false,0,attackModifiers(p,1,sword));
    CombatSettings held,armour;
    applyKnightGuard(shield,&held,p.stats(),false,p.wearFactor(ItemKind::Weapon,shield));applyKnightArmor(p,&armour);
    // Ten uses take one point; the uses alone do not touch the save's revision.
    const uint32_t revision=p.revision();
    for(int i=0;i<9;++i)CHECK(!p.wearWeapon(sword,false));
    CHECK(p.revision()==revision && p.wear(ItemKind::Weapon,sword).points==most);
    CHECK(!p.wearWeapon(sword,false) && p.wear(ItemKind::Weapon,sword).points==most-1 && p.revision()!=revision);
    // A blow against what bounces it counts twice.
    for(int i=0;i<5;++i)p.wearWeapon(sword,true);
    CHECK(p.wear(ItemKind::Weapon,sword).points==most-2);
    // The state turns once at 30 %, once at nothing left.
    int turns=0;
    while(p.wear(ItemKind::Weapon,sword).points)turns+=p.wearWeapon(sword,false);
    CHECK(turns==2 && p.wearState(ItemKind::Weapon,sword)==State::Broken);
    const auto broken=equippedKnightAttack(sword,equippedKnightAttackClip(sword,false,0,false),p.stats(),false,0,attackModifiers(p,1,sword));
    CHECK(whole.supported && near(broken.total(),whole.total()*.5f) && near(broken.stamina_damage,whole.stamina_damage*.5f));
    // The shield keeps away less, its stability stays.
    CHECK(!p.changeWear(ItemKind::Weapon,shield,int(guard)-int(guard*3/10)-1) || p.wearState(ItemKind::Weapon,shield)==State::Worn);
    p.changeWear(ItemKind::Weapon,shield,1);
    CHECK(p.wearState(ItemKind::Weapon,shield)==State::Worn);
    CombatSettings worn=held;applyKnightGuard(shield,&worn,p.stats(),false,p.wearFactor(ItemKind::Weapon,shield));
    for(int i=0;i<4;++i)CHECK(near(worn.source_guard[i],held.source_guard[i]*.7f));
    CHECK(worn.block_stamina_per_damage==held.block_stamina_per_damage);
    // Armour: every piece at once; its defence, poise and resistances follow its state.
    const uint32_t chest=p.equipped(EquipmentSlot::Chest);CHECK(max(Kind::Armour,chest)>0);
    const unsigned poison=equippedResistance(p,ailment_source::kPoison);
    CHECK(p.changeWear(ItemKind::Protector,chest,1000) && p.wearState(ItemKind::Protector,chest)==State::Broken);
    CombatSettings torn;applyKnightArmor(p,&torn);
    const auto* piece=supportedArmor(chest);
    CHECK(near(torn.source_defense[0],armour.source_defense[0]-piece->defense[0]*.5f) && near(torn.poise_max,armour.poise_max-piece->poise*.5f));
    CHECK(equippedResistance(p,ailment_source::kPoison)<=poison);
    const unsigned legs=p.wear(ItemKind::Protector,p.equipped(EquipmentSlot::Legs)).points;
    for(int i=0;i<10;++i)p.wearArmor();
    CHECK(p.wear(ItemKind::Protector,p.equipped(EquipmentSlot::Legs)).points==legs-1);

    // The save keeps points and uses; an older one has everything whole.
    p.wearWeapon(shield,false);
    AsylumSaveData d,back;d.progression=p.snapshot();
    std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);bytes.resize(AsylumSaveCodec::encode(d,bytes.data(),uint32_t(bytes.size())));
    CHECK(!bytes.empty() && AsylumSaveCodec::decode(bytes.data(),uint32_t(bytes.size()),&back));
    ProgressionState q;CHECK(q.restore(back.progression));
    for(const uint32_t id:{sword,shield}) {
        const auto a=p.wear(ItemKind::Weapon,id),b=q.wear(ItemKind::Weapon,id);CHECK(a.points==b.points && a.uses==b.uses);
    }
    CHECK(q.wear(ItemKind::Protector,chest).points==0);
    auto old=back.progression;old.version=24;ProgressionState o;
    CHECK(o.restore(old) && o.wear(ItemKind::Weapon,sword).points==most && o.wearState(ItemKind::Protector,chest)==State::Intact);
    // Wear of something that is not in the bag, or more points than it can have, is damage.
    for(int bad=0;bad<3;++bad) {
        auto s=back.progression;
        if(bad==0)s.worn[0].item=inventoryKey(ItemKind::Weapon,1505000);
        if(bad==1)s.worn[0].wear.points=5000;
        if(bad==2)s.worn[1]=s.worn[0];
        CHECK(!o.restore(s));
    }

    // The smith: every worn piece once, its price, the souls, and the piece is whole and off the list.
    ImproveMenu menu;menu.open(ImproveList::Repair);
    const unsigned rows=menu.rows(p,0,nullptr,0);CHECK(rows>=3);
    ImproveRow row;CHECK(menu.selected(p,&row));
    const auto kind=ItemKind((row.key>>28)-1);const uint32_t price=row.option.cost.souls;
    CHECK(price && int32_t(price)==p.repairPrice(kind,row.id()));
    menu.pick(p);CHECK(!menu.asking() && menu.result()==ImproveMenu::Result::Souls);
    p.addSouls(100000);const uint32_t purse=p.souls();
    menu.pick(p);CHECK(menu.asking() && !menu.answer(false,p) && p.souls()==purse);
    menu.pick(p);CHECK(menu.answer(true,p) && p.souls()==purse-price && menu.rows(p,0,nullptr,0)==rows-1 && !p.repairPrice(kind,row.id()));
    while(menu.selected(p,&row)){menu.pick(p);CHECK(menu.answer(true,p));}
    CHECK(p.wearFactor(ItemKind::Weapon,sword)==1 && p.wearFactor(ItemKind::Protector,chest)==1);

    // The powder mends the right hand, the spell all that is worn; corrosion takes from everything.
    p.changeEquipmentWear(30,false);
    CHECK(p.wear(ItemKind::Weapon,sword).points==most-30 && p.wear(ItemKind::Weapon,shield).points==guard-30 &&
          p.wear(ItemKind::Protector,chest).points==max(Kind::Armour,chest)-30);
    p.changeEquipmentWear(kPowderChange,true);
    CHECK(p.wear(ItemKind::Weapon,sword).points==most && p.wear(ItemKind::Weapon,shield).points==guard-30);
    p.changeEquipmentWear(-150,false);
    CHECK(p.wear(ItemKind::Weapon,shield).points==guard && p.wear(ItemKind::Protector,chest).points==max(Kind::Armour,chest));
    // A crystal weapon wears and cannot be mended.
    CHECK(p.add(inventoryKey(ItemKind::Weapon,kCrystalDagger),1) && p.equip(EquipmentSlot::RightHand1,kCrystalDagger));
    p.changeEquipmentWear(5,false);p.changeEquipmentWear(kPowderChange,true);
    CHECK(p.weapon()==kCrystalDagger && p.wear(ItemKind::Weapon,kCrystalDagger).points==15 && !p.repairPrice(ItemKind::Weapon,kCrystalDagger));
    // Taken off, it can be thrown away, and a new one is whole.
    CHECK(p.equip(EquipmentSlot::RightHand1,sword) && p.consume(inventoryKey(ItemKind::Weapon,kCrystalDagger)));
    CHECK(p.add(inventoryKey(ItemKind::Weapon,kCrystalDagger),1) && p.wear(ItemKind::Weapon,kCrystalDagger).points==20);
    // Bare hands wear nothing.
    CHECK(p.equip(EquipmentSlot::RightHand1,0) && !p.wearWeapon(0,true) && !p.wearWeapon(900000,true));
}

// The Ring of the thrifty hand: 20 uses to a point.
static void ring() {
    ProgressionState p;p.newGame(42);CHECK(p.initializeKnightEquipment());
    CHECK(p.add(inventoryKey(ItemKind::Accessory,kThriftyRing),1) && p.equip(EquipmentSlot::Ring1,kThriftyRing));
    const uint32_t sword=p.weapon();const unsigned most=max(Kind::Weapon,sword);
    for(int i=0;i<19;++i)p.wearWeapon(sword,false);
    CHECK(p.wear(ItemKind::Weapon,sword).points==most);
    p.wearWeapon(sword,false);CHECK(p.wear(ItemKind::Weapon,sword).points==most-1);
}

// The player's own blows: what a guard takes, what breaks it, what goes past it, and a missile.
static void contacts() {
    CharacterController c;c.setStart(ds::Vec3(0,0,0),0,nullptr);
    CombatSettings s=c.combatSettings();s.native_stamina=true;c.setCombatSettings(s);
    HitInfo h;h.damage=10;h.from=ds::Vec3(0,0,5);
    CHECK(c.hit(h)!=HitResult::Ignored);
    auto w=c.takeWearContacts();CHECK(w.body==1 && !w.guard && !w.broken);
    w=c.takeWearContacts();CHECK(!w.body);
}

int main() {
    tables(); counter(); states(); changes(); repair(); bag(); ring(); contacts();
    if (g_fail) { std::printf("durability: %d check(s) failed\n", g_fail); return 1; }
    std::printf("durability: all checks passed\n");
    return 0;
}
