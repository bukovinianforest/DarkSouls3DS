#include "gameplay/character/magic_source_tables.h"
#include "ui_catalog.h"

#include "ui_icons.h"
#include "gameplay/combat/equipment_source_tables.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/loadout_source_tables.h"
#include "gameplay/character/bow_source_tables.h"
#include "gameplay/progression/item_catalog.h"
#include "gameplay/progression/progression_state.h"

namespace ds::ui {
namespace {
constexpr const char* kEquipUnsupported = "Equip is not supported in this alpha.";
// Hand equipment is equippable iff the generated source rows have it (combat_source::kEquipment,
// built from the enabled weapon classes, weapon_class_source.ENABLED_GROUPS), in the row's hand.
// Names and descriptions stay hand-written; an item without a row shows the alpha limitation.
void deriveHandEquipment(ItemInfo& info) {
    if (info.item.space != ItemSpace::Weapon ||
        (info.category != ItemCategory::Weapon && info.category != ItemCategory::Shield)) return;
    if (gameplay::magic_source::catalyst(info.item.id)) {  // either hand casts (ProgressionState::equip)
        info.caps = uint8_t(info.caps | kCapEquip);
        info.equip_mask = uint8_t(kEquipWeapon | kEquipLeftWeapon);
        info.description = "Catalyst: casts the attuned spell from its hand (R right, L left).";
    } else if (const auto* row = gameplay::supportedEquipment(info.item.id)) {
        info.caps = uint8_t(info.caps | kCapEquip);
        info.equip_mask = row->left ? uint8_t(kEquipShield) :
            gameplay::leftHandItem(row) ? uint8_t(kEquipWeapon | kEquipLeftWeapon) : uint8_t(kEquipWeapon);
        if (const auto* launcher = gameplay::bow_source::launcher(row->id))
            info.description = launcher->bow ? "R draws, release fires. L + Circle Pad aims. Y changes arrows."
                                             : "R fires the right hand, L the left one. Y changes bolts.";
    } else {
        info.caps = uint8_t(info.caps & ~kCapEquip);
        info.equip_mask = 0;
        info.description = kEquipUnsupported;
    }
}

// Ammunition is selectable iff a launcher shoots it (bow_source::kAmmoTypes).
void deriveAmmo(ItemInfo& info) {
    const auto* ammo = info.item.space == ItemSpace::Weapon ? gameplay::bow_source::ammo(info.item.id) : nullptr;
    if (!ammo) return;
    info.caps = kCapAmmo;
    info.description = ammo->kind == gameplay::bow_source::AmmoKind::Arrow ? "Ammunition for bows. One arrow per shot." :
        ammo->kind == gameplay::bow_source::AmmoKind::GreatArrow ? "Ammunition for greatbows. One arrow per shot." :
                                                                   "Ammunition for crossbows.";
}

uint32_t sourceKey(ItemRef item) {
    const uint32_t kind = item.space == ItemSpace::Weapon ? 1 : item.space == ItemSpace::Armor ? 2 : item.space == ItemSpace::Ring ? 3 : 0;
    return kind << 28 | item.id;
}
const dsf::ItemRow* sourceRow(ItemRef item) {
    return item.valid() && item.id >> 28 == 0 ? gameplay::item_catalog::find(sourceKey(item)) : nullptr;
}
ItemCategory sourceCategory(const dsf::ItemRow& row) {
    switch (row.category) {
        case dsf::kItemConsumable: return ItemCategory::Consumable;
        case dsf::kItemKey:
        case dsf::kItemSpell: return ItemCategory::Key;
        case dsf::kItemWeapon: return ItemCategory::Weapon;
        case dsf::kItemShield: return ItemCategory::Shield;
        case dsf::kItemArmor: return ItemCategory::Armor;
        case dsf::kItemRing: return ItemCategory::Ring;
        default: return ItemCategory::Material;  // ammunition too, as in the table below
    }
}
// What the player can do with it follows from the gameplay tables alone.
const ItemInfo* made(ItemRef item, const dsf::ItemRow& row) {
    static ItemInfo entries[kMadeEntries];
    static char names[kMadeEntries][56];
    static unsigned next = 0;
    for (const auto& e : entries)
        if (e.item == item) return &e;
    const unsigned at = next++ % kMadeEntries;
    ItemInfo& e = entries[at];
    e = ItemInfo();
    e.item = item;
    gameplay::item_catalog::name(sourceKey(item), names[at], sizeof(names[at]));
    e.name = names[at];
    e.category = sourceCategory(row);
    switch (item.space) {
        case ItemSpace::Goods:
            if (gameplay::ProgressionState::quickItemSupported(item.id)) e.caps = kCapUse | kCapQuickSlot;
            break;
        case ItemSpace::Weapon:
            deriveHandEquipment(e);
            deriveAmmo(e);
            break;
        case ItemSpace::Armor:
            if (const auto* a = gameplay::supportedArmor(item.id)) {
                e.caps = kCapEquip;
                e.equip_mask = equipKindOfSlot(EquipSlot(a->slot));
            }
            break;
        default:
            if (const auto* r = gameplay::loadout_source::ring(item.id); r && r->supported) {
                e.caps = kCapEquip;
                e.equip_mask = kEquipRing;
            }
    }
    return &e;
}
}  // namespace

const ItemInfo* ItemCatalog::find(ItemRef item) const {
    if (!item.valid()) return nullptr;
    if (game_)
        if (const auto* row = sourceRow(item)) return made(item, *row);
    for (uint32_t i = 0; i < count_; ++i)
        if (items_[i].item == item) return &items_[i];
    return nullptr;
}

const ItemCatalog& gameItemCatalog() {
    // Names and key/consumable roles come from the extracted English item FMG and EquipParamGoods.
    // Hand equipment caps/equip masks below are overwritten from the source rows (deriveHandEquipment).
    static const ItemInfo kSource[] = {
        // Solaire's original common911 / ItemLot1000 gift. Ownership and FMG
        // name only: multiplayer use is intentionally unavailable.
        // Spells (Magic/EquipParamGoods ids): owned like goods, attuned at bonfires, cast with a catalyst.
        {goods(3000), "Soul Arrow", "Sorcery. Attuned at bonfire rest.", ItemCategory::Key, kIconNone, 0, 0, 0, nullptr},
        {goods(4000), "Fireball", "Pyromancy. Attuned at bonfire rest.", ItemCategory::Key, kIconNone, 0, 0, 0, nullptr},
        {goods(4100), "Combustion", "Pyromancy. Attuned at bonfire rest.", ItemCategory::Key, kIconNone, 0, 0, 0, nullptr},
        {goods(5000), "Heal", "Miracle. Attuned at bonfire rest.", ItemCategory::Key, kIconNone, 0, 0, 0, nullptr},
        {goods(100), "White Sign Soapstone", "Use is not supported in this alpha.", ItemCategory::Unknown, kIconNone, 0, 0, 0, nullptr},
        // Original ItemLot6000: only source-bound hand equipment has equip actions.
        {{ItemSpace::Armor,160000}, "Iron Helm", "Cannot equip: player armor model unavailable.", ItemCategory::Armor, kIconArmor, 0, 0, 0, nullptr},
        {{ItemSpace::Armor,161000}, "Armor of the Sun", "Cannot equip: player armor model unavailable.", ItemCategory::Armor, kIconArmor, 0, 0, 0, nullptr},
        {{ItemSpace::Armor,162000}, "Iron Bracelet", "Cannot equip: player armor model unavailable.", ItemCategory::Armor, kIconArmor, 0, 0, 0, nullptr},
        {{ItemSpace::Armor,163000}, "Iron Leggings", "Cannot equip: player armor model unavailable.", ItemCategory::Armor, kIconArmor, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,206000}, "Sunlight Straight Sword", "Source equipment; requirements and preview apply.", ItemCategory::Weapon, kIconSword, kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,1472000}, "Sunlight Shield", "Source equipment; requirements and preview apply.", ItemCategory::Shield, kIconShield, kCapEquip, kEquipShield, 0, nullptr},
        {{ItemSpace::Weapon,1365000}, "Sunlight Talisman", nullptr, ItemCategory::Weapon, kIconNone, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,202000}, "Broadsword", "Base attack: 82. STR/DEX scaling. Stamina: 20/32.", ItemCategory::Weapon, kIconSword,
         kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,1452000}, "Tower Kite Shield", "Physical block: 100%. Stability: 58.", ItemCategory::Shield, kIconShield,
         kCapEquip, kEquipShield, 0, nullptr},
        // Enemy ItemLotParam rewards, named by the English Weapon_name FMG.
        // Burg ItemLotParam / Weapon_name FMG. Ownership only until matching equipment assets exist.
        {{ItemSpace::Weapon,751000}, "Demon's Greataxe", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        // EMEVD11015301 -> ItemLot34310000 -> Weapon_name211000: model WP_A_0291, a23 moveset,
        // a53 one-handed heavies, a58_4300 two-handed shockwave (Bullet 1000 chain).
        {{ItemSpace::Weapon,211000}, "Drake Sword", "Base attack: 200, no scaling. Two-handed heavy: shockwave.", ItemCategory::Weapon, kIconSword,
         kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Armor,620000}, "Fang Boar Helm", nullptr, ItemCategory::Armor, kIconHelm, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,355000}, "Black Knight Greatsword", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,310000}, "Black Knight Sword", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1474000}, "Black Knight Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1456000}, "Crest Shield", "Physical block: 100%. Magic block: 80%. Stability: 55.", ItemCategory::Shield, kIconShield,
         kCapEquip, kEquipShield, 0, nullptr},
        {goods(1030), "Titanite Chunk", "Use is not supported in this alpha.", ItemCategory::Material, kIconNone, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,701000}, "Battle Axe", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        // EMEVD 11015397 -> ItemLot 53520000 -> weapon 705000 (owner-approved English UI name). Ownership only:
        // the Tail Axe has no motion category or model in this alpha.
        {{ItemSpace::Weapon,705000}, "Gargoyle Tail Axe", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        // EMEVD 11010750 -> ItemLots 53500000/01/02 and 53500100/01 (3 % rows) -> weapon 1103000, shield 1478000,
        // protector 630000 (owner-approved English UI names). Ownership only: no model or motion in this alpha.
        {{ItemSpace::Weapon,1103000}, "Gargoyle Halberd", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1478000}, "Gargoyle's Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Armor,630000}, "Gargoyle Helm", "Equip is not supported in this alpha.", ItemCategory::Armor, kIconHelm, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,200000}, "Shortsword", "Source equipment; requirements and preview apply.", ItemCategory::Weapon, kIconSword, kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,1401000}, "Wooden Shield", "Source equipment; requirements and preview apply.", ItemCategory::Shield, kIconShield, kCapEquip, kEquipShield, 0, nullptr},
        {{ItemSpace::Weapon,1406000}, "Cracked Round Shield", "Source equipment; requirements and preview apply.", ItemCategory::Shield, kIconShield, kCapEquip, kEquipShield, 0, nullptr},
        {{ItemSpace::Weapon,203000}, "Broken Straight Sword", nullptr, ItemCategory::Weapon, kIconSword, kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,1200000}, "Short Bow", "R draw/release. L + Circle Pad aim. Y change arrows. Requires STR 10 / DEX 12.", ItemCategory::Weapon, kIconNone, kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,2000000}, "Standard Arrow", "Ammunition for the Short Bow. One arrow per shot.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2001000}, "Large Arrow", "Supported physical ammunition for the Short Bow.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2002000}, "Feather Arrow", "Supported physical ammunition for the Short Bow.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2006000}, "Wooden Arrow", "Supported physical ammunition for the Short Bow.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,201000}, "Longsword", nullptr, ItemCategory::Weapon, kIconSword, kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,1454000}, "Hollow Soldier Shield", nullptr, ItemCategory::Shield, kIconShield, kCapEquip, kEquipShield, 0, nullptr},
        {goods(500), "Humanity", "Restores HP and grants 1 Humanity.", ItemCategory::Consumable, kIconNone,
         kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(501), "Twin Humanities", "Restores HP and grants 2 Humanity.", ItemCategory::Consumable, kIconNone,
         kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {{ItemSpace::Armor,390000}, "Knight Helm", "Physical defense: 14. Weight, poise and defenses apply while equipped.", ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHead, 0, nullptr},
        {{ItemSpace::Armor,391000}, "Knight Armor", "Physical defense: 37. Weight, poise and defenses apply while equipped.", ItemCategory::Armor, kIconArmor, kCapEquip, kEquipChest, 0, nullptr},
        {{ItemSpace::Armor,392000}, "Knight Gauntlets", "Physical defense: 17. Weight, poise and defenses apply while equipped.", ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHands, 0, nullptr},
        {{ItemSpace::Armor,393000}, "Knight Leggings", "Physical defense: 22. Weight, poise and defenses apply while equipped.", ItemCategory::Armor, kIconArmor, kCapEquip, kEquipLegs, 0, nullptr},
        {goods(2100), "Master Key", "Opens compatible basic locks.", ItemCategory::Key, kIconKey, 0, 0, 0, nullptr},
        {{ItemSpace::Armor,360000}, "Wanderer Hood", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHead, 0, nullptr},
        {{ItemSpace::Armor,361000}, "Wanderer Coat", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipChest, 0, nullptr},
        {{ItemSpace::Armor,362000}, "Wanderer Manchette", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHands, 0, nullptr},
        {{ItemSpace::Armor,363000}, "Wanderer Boots", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipLegs, 0, nullptr},
        {{ItemSpace::Armor,300000}, "Thief Mask", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHead, 0, nullptr},
        {{ItemSpace::Armor,301000}, "Black Leather Armor", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipChest, 0, nullptr},
        {{ItemSpace::Armor,302000}, "Black Leather Gloves", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHands, 0, nullptr},
        {{ItemSpace::Armor,303000}, "Black Leather Boots", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipLegs, 0, nullptr},
        // Caster-class outfits, drawn from armor packs (chars/c0000/ar_<id>.dsa).
        {{ItemSpace::Armor,220000}, "Sorcerer Hat", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHead, 0, nullptr},
        {{ItemSpace::Armor,221000}, "Sorcerer Cloak", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipChest, 0, nullptr},
        {{ItemSpace::Armor,222000}, "Sorcerer Gauntlets", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHands, 0, nullptr},
        {{ItemSpace::Armor,223000}, "Sorcerer Boots", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipLegs, 0, nullptr},
        {{ItemSpace::Armor,230000}, "Tattered Cloth Hood", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHead, 0, nullptr},
        {{ItemSpace::Armor,231000}, "Tattered Cloth Robe", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipChest, 0, nullptr},
        {{ItemSpace::Armor,232000}, "Tattered Cloth Manchette", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHands, 0, nullptr},
        {{ItemSpace::Armor,233000}, "Heavy Boots", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipLegs, 0, nullptr},
        {{ItemSpace::Armor,311000}, "Holy Robe", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipChest, 0, nullptr},
        {{ItemSpace::Armor,312000}, "Traveling Gloves", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipHands, 0, nullptr},
        {{ItemSpace::Armor,313000}, "Holy Trousers", nullptr, ItemCategory::Armor, kIconArmor, kCapEquip, kEquipLegs, 0, nullptr},
        {goods(2010), "Dungeon Cell Key", "Opens the starting cell door.", ItemCategory::Key, kIconKey, 0, 0, 0,
         nullptr},
        {goods(201), "Estus Flask", "Restores HP; replenished at a bonfire.", ItemCategory::Consumable, kIconFlask,
         kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(400), "Soul of a Lost Undead", "Use to acquire 200 souls.", ItemCategory::Consumable, kIconSoul,
         kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(2011), "Big Pilgrim's Key", "Opens the Asylum exit door.", ItemCategory::Key, kIconKey, 0, 0, 0,
         nullptr},
        {goods(2012), "Undead Asylum F2 East Key", "Opens the east wing door.", ItemCategory::Key, kIconKey, 0, 0, 0,
         nullptr},
        {goods(2016), "Undead Asylum F2 West Key", "Key item.", ItemCategory::Key, kIconKey, 0, 0, 0, nullptr},
        // Firelink ItemLots / English item FMG. Ownership is supported; actions remain
        // unavailable until their source combat/item bindings have been integrated.
        {goods(401), "Large Soul of a Lost Undead", "Use to acquire 400 souls.", ItemCategory::Consumable, kIconSoul, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(371), "Binoculars", "Look at distant places. Any button lowers them.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(292), "Firebomb", "Throw to inflict fire damage. Simplified effect.", ItemCategory::Consumable, kIconBomb, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {{ItemSpace::Weapon,1410000}, "Caduceus Round Shield", "Source equipment; requirements and preview apply.", ItemCategory::Shield, kIconShield, kCapEquip, kEquipShield, 0, nullptr},
        {{ItemSpace::Weapon,350000}, "Zweihander", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1001000}, "Winged Spear", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Ring,100}, "Havel's Ring", "Boosts maximum equipment load by 50%.", ItemCategory::Ring, kIconRing, kCapEquip, kEquipRing, 0, nullptr},
        {{ItemSpace::Ring,111}, "Tiny Being's Ring", "Small increase in maximum HP.", ItemCategory::Ring, kIconRing, kCapEquip, kEquipRing, 0, nullptr},
        {{ItemSpace::Ring,126}, "Ring of Sacrifice", "Preserves souls, Humanity and bloodstain on death; breaks.", ItemCategory::Ring, kIconRing, kCapEquip, kEquipRing, 0, nullptr},
        {{ItemSpace::Ring,147}, "Blue Tearstone Ring", "Boosts defense when HP is low.", ItemCategory::Ring, kIconRing, kCapEquip, kEquipRing, 0, nullptr},
        // Existing source awards and merchant stock: ownership metadata only.
        {{ItemSpace::Weapon,100000}, "Dagger", "Base attack: 56. Requires STR 5 / DEX 8.", ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,103000}, "Bandit's Knife", nullptr, ItemCategory::Weapon, kIconSword, kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,400000}, "Scimitar", nullptr, ItemCategory::Weapon, kIconSword, kCapEquip, kEquipWeapon, 0, nullptr},
        {{ItemSpace::Weapon,700000}, "Hand Axe", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,800000}, "Club", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,801000}, "Mace", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,802000}, "Morning Star", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,852000}, "Demon's Great Hammer", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1000000}, "Spear", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1250000}, "Light Crossbow", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1300000}, "Sorcerer's Catalyst", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1330000}, "Pyromancy Flame", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1360000}, "Talisman", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1361000}, "Canvas Talisman", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1400000}, "East-West Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1402000}, "Large Leather Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1403000}, "Small Leather Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1404000}, "Target Shield", nullptr, ItemCategory::Shield, kIconShield, kCapEquip, kEquipShield, 0, nullptr},
        {{ItemSpace::Weapon,1408000}, "Leather Shield", nullptr, ItemCategory::Shield, kIconShield, kCapEquip, kEquipShield, 0, nullptr},
        {{ItemSpace::Weapon,1409000}, "Plank Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1450000}, "Heater Shield", "Physical block: 100%. Stability: 55.", ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1462000}, "Spider Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,2003000}, "Fire Arrow", "Ammunition for bows. One arrow per shot.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2004000}, "Poison Arrow", "Ammunition for bows. One arrow per shot.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2100000}, "Standard Bolt", "Ammunition for crossbows.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2101000}, "Heavy Bolt", "Ammunition for crossbows.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2102000}, "Sniper Bolt", "Ammunition for crossbows.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Weapon,2103000}, "Wood Bolt", "Ammunition for crossbows.", ItemCategory::Material, kIconNone, kCapAmmo, 0, 0, nullptr},
        {{ItemSpace::Ring,125}, "Rusted Iron Ring", "Raises the equipment load; does nothing else.", ItemCategory::Ring, kIconRing, kCapEquip, kEquipRing, 0, nullptr},
        {goods(111), "Cracked Red Eye Orb", "Use is not supported in this alpha.", ItemCategory::Consumable, kIconNone, 0, 0, 0, nullptr},
        {goods(270), "Bloodred Moss Clump", "Cures bleeding and clears bleed buildup.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(271), "Purple Moss Clump", "Cures poison and clears poison buildup.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(272), "Blooming Purple Moss Clump", "Cures poison and clears poison buildup.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(274), "Purging Stone", "Cures curse and clears curse buildup.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(291), "Poison Throwing Knife", "Throw to build up poison on the target.", ItemCategory::Consumable, kIconBomb, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(293), "Dung Pie", "Throw to build up toxic on whoever the blast reaches, and on yourself.", ItemCategory::Consumable, kIconBomb, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(294), "Alluring Skull", "Throw to lure the Parish boar for a few seconds. Simplified effect.", ItemCategory::Consumable, kIconBomb, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(296), "Lloyd's Talisman", "Throw to keep enemies from drinking Estus for a while. Puts a mimic to sleep.", ItemCategory::Consumable, kIconBomb, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(297), "Black Firebomb", "Throw to inflict fire damage. Simplified effect.", ItemCategory::Consumable, kIconBomb, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(310), "Charcoal Pine Resin", "Temporarily adds fire damage to an enchantable right-hand weapon.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(311), "Gold Pine Resin", "Temporarily adds lightning damage to an enchantable right-hand weapon.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(312), "Transient Curse", "For a while, your attacks harm ghosts and spirits. Simplified effect.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(313), "Rotten Pine Resin", "Temporarily builds up poison on the enemies an enchantable right-hand weapon hits.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(117), "Darksign", "Returns to the last bonfire; all souls and Humanity are lost.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(330), "Homeward Bone", "Returns to the last bonfire without losing souls.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(370), "Prism Stone", "Drop a glowing stone to mark the way.", ItemCategory::Consumable, kIconNone, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(384), "Peculiar Doll", "Key item.", ItemCategory::Key, kIconKey, 0, 0, 0, nullptr},
        {goods(1070), "Titanite Slab", "Use is not supported in this alpha.", ItemCategory::Material, kIconNone, 0, 0, 0, nullptr},
        // Parish corpse treasures (MSB m10_01 / ItemLotParam 1010000..1010520). Keys and the Nameless
        // Soldier soul (SpEffect 3273: 1000 souls, same ESD/TAE path as goods 401) are bound; the rest is
        // ownership only until their equipment or bonfire actions exist.
        {goods(2017), "Mystery Key", "Opens the cell at the top of the Parish bell tower.", ItemCategory::Key, kIconKey, 0, 0, 0, nullptr},
        {goods(2001), "Basement Key", "Opens a locked door past the far end of the Hellkite bridge.", ItemCategory::Key, kIconKey, 0, 0, 0, nullptr},
        {goods(403), "Large Soul of a Nameless Soldier", "Use to acquire 1000 souls.", ItemCategory::Consumable, kIconSoul, kCapUse | kCapQuickSlot, 0, 0, nullptr},
        {goods(396), "Fire Keeper Soul", "Use is not supported in this alpha.", ItemCategory::Material, kIconNone, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1100000}, "Halberd", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1451000}, "Knight Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        // Stage-1 weapon classes (spec table) without an earlier entry: merchant stock and Burg/Parish
        // items, English Weapon_name FMG names. Equippable once their class is enabled.
        {{ItemSpace::Weapon,601000}, "Rapier", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,809000}, "Reinforced Club", nullptr, ItemCategory::Weapon, kIconSword, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1405000}, "Buckler", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
        {{ItemSpace::Weapon,1460000}, "Warrior's Round Shield", nullptr, ItemCategory::Shield, kIconShield, 0, 0, 0, nullptr},
    };
    constexpr uint32_t kCount = sizeof(kSource) / sizeof(kSource[0]);
    static ItemInfo kItems[kCount];
    static const ItemCatalog kCatalog = [] {
        for (uint32_t i = 0; i < kCount; ++i) {
            kItems[i] = kSource[i];
            deriveHandEquipment(kItems[i]);
            deriveAmmo(kItems[i]);
        }
        return ItemCatalog(kItems, kCount, true);
    }();
    return kCatalog;
}

const char* alphaItemLimitation(ItemRef item) {
    const auto* info=gameItemCatalog().find(item);
    if(info && (info->caps || info->category==ItemCategory::Key))return nullptr;
    if(item.space==ItemSpace::Armor || item.space==ItemSpace::Ring ||
       (info && (info->category==ItemCategory::Weapon || info->category==ItemCategory::Shield)))
        return "Equip is not supported in this alpha.";
    return "Use is not supported in this alpha.";
}

ItemCategory ItemCatalog::category(ItemRef item) const {
    if (game_)
        if (const auto* row = sourceRow(item)) return sourceCategory(*row);
    const ItemInfo* info = find(item);
    return info ? info->category : ItemCategory::Unknown;
}

const char* itemDescription(const ItemCatalog* catalog, ItemRef item) {
    static char text[dsf::kItemCaptionBytes];
    static ItemRef held;
    const ItemInfo* info = catalog ? catalog->find(item) : nullptr;
    if (!info) return "No catalog data for this id.";
    if (catalog == &gameItemCatalog())
        if (const auto* row = sourceRow(item)) {
            if (held != item || !text[0]) gameplay::item_catalog::caption(*row, text);
            held = item;
            if (text[0]) return text;
        }
    return info->description ? info->description : "No description.";
}

int itemPictureIndex(ItemRef item) {
    const auto* row = sourceRow(item);
    return row && gameplay::item_catalog::active()->read_icon ? row->icon : -1;
}

ItemCategory categoryOf(const ItemCatalog* catalog, ItemRef item) {
    const ItemCategory known = catalog ? catalog->category(item) : ItemCategory::Unknown;
    if (known != ItemCategory::Unknown) return known;
    switch (item.space) {
        case ItemSpace::Armor: return ItemCategory::Armor;
        case ItemSpace::Ring: return ItemCategory::Ring;
        default: return ItemCategory::Unknown;  // a weapon id may be a shield; goods may be anything
    }
}

uint8_t equipKindOfSlot(EquipSlot slot) {
    switch (slot) {
        case EquipSlot::RightHand1:
        case EquipSlot::RightHand2: return kEquipWeapon;
        case EquipSlot::LeftHand1:
        case EquipSlot::LeftHand2: return kEquipShield | kEquipLeftWeapon;
        case EquipSlot::Head: return kEquipHead;
        case EquipSlot::Chest: return kEquipChest;
        case EquipSlot::Hands: return kEquipHands;
        case EquipSlot::Legs: return kEquipLegs;
        case EquipSlot::Ring1:
        case EquipSlot::Ring2: return kEquipRing;
        default: return 0;
    }
}

const char* categoryName(ItemCategory c) {
    switch (c) {
        case ItemCategory::Consumable: return "Consumable";
        case ItemCategory::Key: return "Key item";
        case ItemCategory::Material: return "Material";
        case ItemCategory::Weapon: return "Weapon";
        case ItemCategory::Shield: return "Shield";
        case ItemCategory::Armor: return "Armor";
        case ItemCategory::Ring: return "Ring";
        default: return "Unknown";
    }
}

const char* slotName(EquipSlot s) {
    switch (s) {
        case EquipSlot::RightHand1: return "Right hand 1";
        case EquipSlot::RightHand2: return "Right hand 2";
        case EquipSlot::LeftHand1: return "Left hand 1";
        case EquipSlot::LeftHand2: return "Left hand 2";
        case EquipSlot::Head: return "Head";
        case EquipSlot::Chest: return "Chest";
        case EquipSlot::Hands: return "Hands";
        case EquipSlot::Legs: return "Legs";
        case EquipSlot::Ring1: return "Ring 1";
        case EquipSlot::Ring2: return "Ring 2";
        default: return "?";
    }
}

const char* activityName(PlayerActivity a, PlayerAction action) {
    if(a==PlayerActivity::Acting)switch(action) {
        case PlayerAction::BowDraw:return "Drawing bow";
        case PlayerAction::BowHold:return "Holding bow";
        case PlayerAction::BowFire:return "Firing bow";
        case PlayerAction::BowReload:return "Reloading";
        case PlayerAction::BowEmpty:return "No ammunition";
        case PlayerAction::BonfireEnter:return "Sitting down";
        case PlayerAction::BonfireRest:return "Resting";
        case PlayerAction::BonfireExit:return "Standing up";
        default:break;
    }
    switch (a) {
        case PlayerActivity::Idle: return "Idle";
        case PlayerActivity::Moving: return "Walking";
        case PlayerActivity::Running: return "Running";
        case PlayerActivity::Rolling: return "Rolling";
        case PlayerActivity::Staggered: return "Staggered";
        case PlayerActivity::Dead: return "Dead";
        case PlayerActivity::Jumping: return "Jumping";
        case PlayerActivity::Acting: return "Acting";
        case PlayerActivity::Climbing: return "Climbing";
        default: return "-";
    }
}

}  // namespace ds::ui
