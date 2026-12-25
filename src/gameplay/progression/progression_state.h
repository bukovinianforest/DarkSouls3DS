#pragma once

#include "world_flag_table.h"
#include <cstdint>
#include "character_stats.h"
#include "player_effects.h"
#include "durability.h"
#include "../character/bow_source_tables.h"
#include "../../engine/math3d.h"

namespace ds::gameplay {

// Original ids used by the first Undead Asylum cell. The store is fixed-capacity and independent
// of rendering and platform APIs; AsylumSaveCodec serializes its compact snapshot separately.
constexpr uint32_t kDungeonCellKey = 2010;
constexpr uint32_t kStartingTreasureEntity = 1811600;
constexpr uint32_t kStartingTreasureLot = 1810000;
constexpr uint32_t kStartingTreasureFlag = 51810000;
constexpr uint32_t kAsylumCompletionFlag = 11810000;
bool asylumCharacterEnabledForVisit(uint32_t entity_id, bool return_visit);
constexpr uint32_t kStartingDoorEntity = 1811103;
constexpr uint32_t kStartingDoorActionFlag = 11810103;
constexpr uint32_t kAsylumGroundEncounterRegion = 1812996;
constexpr uint32_t kAsylumBalconyEncounterRegion = 1812350;
Vec3 msbPointToRuntime(float x, float y, float z);
float msbYawToRuntime(float degrees);

// Inventory keys: goods keep their raw id (the snapshot format predates the other categories);
// weapons, protectors and accessories set the top bits. Every DS1 item id is below 2^28.
enum class ItemKind : uint8_t { Weapon, Protector, Accessory, Goods };
// Stable slot identities, shared with the existing ten-row equipment menu.
enum class EquipmentSlot : uint8_t { RightHand1, RightHand2, LeftHand1, LeftHand2,
    Head, Chest, Hands, Legs, Ring1, Ring2, Count };
constexpr uint32_t inventoryKey(ItemKind kind, uint32_t id) {
    return kind == ItemKind::Goods ? id : ((uint32_t(kind) + 1u) << 28) | (id & 0x0FFFFFFFu);
}

class ProgressionState {
public:
    static constexpr uint16_t kMaxGoods = 512;
    // The flags without a bit in world_flag_table.h that a whole game can set (tests/runtime/test_map_encounters.cpp counts
    // them): one per one-time enemy and per piece of limited shop stock, the bonfires, the common ids, the modules' own.
    static constexpr uint16_t kMaxFlags = 768;
    // Every enemy killed since the last rest or death, over all maps walked through. The three neighbours with the most
    // enemies that come back (Blighttown 116, Demon Ruins and Lost Izalith 165, New Londo 78: 359) fit together. When it
    // is full all the same, the oldest kill of another map gives way (recordDefeat).
    static constexpr uint16_t kMaxDefeatedEnemies = 384;
    static constexpr uint8_t kMaxEnemyLoot = 32;
    static constexpr uint16_t kMaxWorn = 96; // a full list forgets the least worn item: that one is whole again
    // Preserve the old general limits even when all three Parish deaths occur
    // together. Their source events have three unique flags and four loot rows.
    static constexpr uint16_t kMaxSavedFlags = kMaxFlags + 3;
    static constexpr uint8_t kMaxSavedEnemyLoot = kMaxEnemyLoot + 4;
    static constexpr uint8_t kLegacyBonfireCount = 3; // frozen v7/v8 wire order: two Asylum, Firelink
    // Burg (v11), the Undead Parish (v16) and the other maps (v19) are appended, serialized by source
    // map/object identity.
    static constexpr uint8_t kBonfireCount = 43;
    enum class TreasureResult : uint8_t { Collected, AlreadyCollected, Disabled };
    enum class LotResult : uint8_t { Awarded, AlreadyAwarded, UnsupportedItem, UnknownLot, Capacity };

    static constexpr uint32_t kMaxSouls = 999999999; // bounded display/save policy
    static constexpr uint32_t kMaxHumanity = 99; // port counter/display cap; not extracted from SpEffect
    struct Recovery { uint32_t souls = 0; Vec3 position{}; uint32_t humanity = 0; };
    struct ResourceItemResult { bool consumed=false; uint32_t souls=0, humanity=0; float heal_fraction=0; };
    struct EnemyLoot { uint32_t entity = 0, lot = 0, key = 0, count = 0; Vec3 position{}; };
    void newGame(uint32_t loot_seed = 0x6d2b79f5u);
    const CharacterStats& stats() const { return state_.stats; }
    uint32_t souls() const { return state_.souls; }
    uint32_t humanity() const { return state_.humanity; }
    bool human() const { return state_.human; }
    uint32_t currentMap() const { return state_.current_map; }
    uint32_t recoveryMap() const { return state_.recovery_map; }
    bool enterMap(uint32_t map); // only after successful resource load and placement
    bool recoveryOnCurrentMap() const { return hasRecovery() && state_.recovery_map==state_.current_map; }
    uint32_t addSouls(uint32_t amount); // returns the amount actually credited
    uint32_t enemySoulReward(uint32_t entity) const;
    static bool oneTimeEnemy(uint32_t entity); // a roster enemy only while its map is loaded
    bool enemyDefeated(uint32_t entity) const;
    uint32_t defeatEnemy(uint32_t entity, const Vec3* loot_ground = nullptr); // one reward/roll per life
    // The enemy whose kill gave way to a newer one since the last call, 0 without one: it stands again on its map's next load.
    uint32_t takeForgottenDefeat() { const uint32_t entity=forgotten_;forgotten_=0;return entity; }
    // A script killed it without souls or a roll of its lots: one that never comes back stays dead. True: newly recorded.
    bool recordScriptedDeath(uint32_t entity);
    void beginLife(uint32_t entity);                                          // a spawner brought it back
    void resetEnemyDefeats(); // rest/death; permanent boss flags are separate
    uint8_t enemyLootCount() const { return state_.loot_count; }
    const EnemyLoot* enemyLoot(uint8_t index) const { return index < state_.loot_count ? &state_.loot[index] : nullptr; }
    bool enemyLootOnCurrentMap(uint8_t index) const;
    // Atomic inventory transfer of the drop and of those of its enemy that share its flag, in their order; retains
    // them all when the inventory is full. *taken: what was given.
    struct LotItems;
    bool collectEnemyLoot(uint8_t index, LotItems* taken = nullptr);
    // The last drop since the last call that found no room, or gave its place to a newer one; entity 0 without one.
    EnemyLoot takeLostDrop() { const EnemyLoot drop=lost_drop_;lost_drop_=EnemyLoot();return drop; }
    bool ensureSolaireTreasure(const Vec3* ground = nullptr); // source mandatory corpse chain; retry after load/rest
    const Recovery& recovery() const { return state_.recovery; }
    bool hasRecovery() const { return state_.recovery.souls || state_.recovery.humanity; }
    bool loseSouls(Vec3 safe_ground); // moves souls/Humanity to one replacement bloodstain, including zero-soul deaths
    bool moveRecovery(Vec3 ground); // the bloodstain lies elsewhere on its map
    bool moveEnemyLoot(uint8_t index,Vec3 ground);
    void clearSoulsAndHumanity(); // Darksign (SpEffect 3226 clearSoul, heroPointDamage 99): no bloodstain
    enum class DeathResult : uint8_t { Rejected, Bloodstain, Sacrifice };
    // One death receipt, called by the runtime death latch. Single revision, no I/O;
    // save retries serialize this result rather than replaying the transaction.
    // petrified: a curse broke out (PlayerEffects::petrified).
    DeathResult resolveDeath(Vec3 safe_ground,bool petrified=false);
    uint32_t recoverSouls(); // recovers both atomically; return value is credited souls (possibly 0)
    // Source class profile. Legacy API/wire name retained; initializes ownership once.
    bool initializeKnightEquipment();
    const char* characterName() const { return state_.character_name; }
    uint16_t sourceClass() const { return state_.source_class; }
    uint8_t hair() const { return state_.hair; }
    uint16_t face() const { return state_.face; }
    uint32_t weapon() const { return state_.active_right ? state_.weapon2 : state_.weapon; }
    uint32_t shield() const { return state_.active_left ? state_.shield2 : state_.shield; }
    uint32_t equipped(EquipmentSlot slot) const;
    bool equip(EquipmentSlot slot,uint32_t item); // inventory ownership is retained
    bool activateHand(bool left,unsigned slot); // 0/1; runtime owns action admission
    unsigned activeHand(bool left) const { return left ? state_.active_left : state_.active_right; }
    static constexpr uint8_t kQuickSlots = 5;
    static bool quickItemSupported(uint32_t id);
    uint32_t consumable() const { return state_.quick_items[state_.active_quick]; }
    uint32_t quickItem(unsigned slot) const { return slot<kQuickSlots ? state_.quick_items[slot] : 0; }
    unsigned activeQuickSlot() const { return state_.active_quick; }
    bool assignQuickSlot(unsigned slot,uint32_t goods); // 0 clears; never moves quantities
    bool selectQuickSlot(unsigned slot); // assigned zero-count stacks remain selectable
    bool cycleQuickSlot(); // skips unassigned slots, one call per press edge
    // The chosen arrow, great arrow and bolt. A launcher shoots its own kind; ammo(): the right hand's launcher's,
    // else the left's, else the arrow.
    uint32_t ammo(bow_source::AmmoKind kind) const {
        return kind==bow_source::AmmoKind::Arrow ? state_.ammo : state_.other_ammo[unsigned(kind)-1];
    }
    uint32_t ammo() const;
    bool selectAmmo(uint32_t weapon_id);
    bool cycleAmmo(bow_source::AmmoKind kind); // only owned ammunition of this kind, never grants any
    // A kind whose chosen ammunition is not in the bag takes one that is: on a find and on equipping a launcher.
    void chooseOwnedAmmo(bow_source::AmmoKind kind) {if(!quantity(ItemKind::Weapon,ammo(kind)))cycleAmmo(kind);}
    bool equipHand(bool left, uint32_t item); // 0 unequips; only converted supported items accepted
    bool selectConsumable(uint32_t goods);
    uint32_t revision() const { return mutation_serial_; }
    // Broken-prop bitset of map 1001 (m10_01, 51 bytes), 1801 (m18_01, 11) or 1002 (m10_02, 4), and of any other map of
    // the game (kLastPropBytes): those keep the kLastPropMaps maps entered last, so the pointer is good until the next
    // map asks. nullptr for no map. *bytes receives the byte length. A stored table hash that differs
    // from table_hash (the data was reconverted) zeroes the bitset and stores the new hash. Zero
    // means "unset", so a v16 save gets its hash on first use and keeps its zero bits. Callers that
    // change bits call markPlayerStateChanged().
    uint8_t* brokenBits(uint32_t map_id, uint32_t table_hash, uint32_t* bytes);
    // Discrete session-owned vitals changes share the existing save revision.
    // Simulation clocks alone never request an SD write.
    void markPlayerStateChanged() { ++mutation_serial_; }
    uint32_t quantity(uint32_t goods_id) const;
    bool has(uint32_t goods_id) const { return quantity(goods_id) != 0; }
    uint32_t quantity(ItemKind kind, uint32_t id) const { return quantity(inventoryKey(kind, id)); }
    // The inventory's stacks; an index holds until something is added or taken.
    unsigned stackCount() const { return state_.goods_count; }
    uint32_t stackKey(unsigned i) const { return i<state_.goods_count ? state_.goods[i] : 0; }
    // One held weapon or armour piece (inventoryKey) becomes `next_id`, one of its upgradeOptions, for the option's
    // souls and materials. All or nothing. A worn copy is improved first and stays worn.
    enum class ImproveResult : uint8_t { Unknown, Ready, Improved, Souls, Materials, Capacity };
    ImproveResult canImprove(uint32_t key, uint32_t next_id) const;
    ImproveResult improveEquipment(uint32_t key, uint32_t next_id);
    // Whoever has once held the Lordvessel keeps its flag, also after it is given away (common event 710).
    static constexpr uint32_t kLordvessel=2510,kLordvesselTaken=710;
    bool add(uint32_t goods_id, uint32_t quantity);
    bool consume(uint32_t goods_id, uint32_t quantity = 1);
    uint32_t consumeSoulItem(uint32_t goods_id); // atomic item -> source souls; rejects overflow
    bool canConsumeResourceItem(uint32_t goods_id) const;
    ResourceItemResult consumeResourceItem(uint32_t goods_id); // atomic item -> source resources/heal receipt
    // Current checkpoint's refill limit; extra carried charges may temporarily exceed it.
    uint32_t estusCapacity() const { return state_.estus_capacity; }
    // Rest keeps any extra carried charges; death can explicitly discard them.
    bool refillEstus(bool discard_excess = false);
    uint8_t bonfireLevel(uint32_t entity) const;
    uint32_t restedBonfire() const { return state_.rested_bonfire; }
    // ItemLotParam row and its chain (asylum_source::kLotRows): every row whose getItemFlagId is
    // off is awarded and its flag set, all or nothing. AlreadyAwarded when no row was due.
    // Rows the hand-written tables lack come from the item catalogue: each row gives one of its slots by weight.
    // What was given is written to *awarded.
    struct LotItems {
        static constexpr unsigned kMax = 16;
        struct Item { uint32_t key, count; } items[kMax];
        unsigned count = 0;
    };
    LotResult awardLot(uint32_t lot_id, LotItems* awarded = nullptr);
    // Some row of the lot's chain has not been taken yet. Rows without a flag never end.
    bool lotDue(uint32_t lot_id) const;
    // Script command 2004[37]: what a dead or departed character must leave. Its lot rows with a flag that is not set,
    // a single item each and not on the ground yet, are dropped at `ground`.
    bool dropMandatoryLoot(uint32_t entity, Vec3 ground);
    // What the weight of a lucky lot slot is multiplied by (native 0x2E0BE0): humanity and worn state-66 items.
    float itemDiscovery() const;
    // Weighted ItemLotParam chain of bell_gargoyle_source::kLots (the Bell Gargoyle death lots, 97 nothing /
    // 3 item per row). Every row whose getItemFlagId is off draws once from the saved loot_rng (the
    // xorshift32 step of rollEnemyLoot) and wins when (x*total)>>32 >= weight_none. Awarded with the
    // inventory key of the first won item in *awarded_item (0 otherwise); AlreadyAwarded when no row won
    // (the draws stay spent). All or nothing: Capacity and UnknownLot add nothing and keep loot_rng, so a
    // retry draws the same values and gives the same outcome unless another roll used the RNG meanwhile.
    LotResult awardWeightedLot(uint32_t lot_id, uint32_t* awarded_item);
    // Event flags of the maps that run their original scripts (world_flag_table.h) are bits beside the list, which
    // keeps every other id: those two calls serve both.
    bool flag(uint32_t flag_id) const;
    bool setFlag(uint32_t flag_id, bool enabled = true);
    TreasureResult collectStartingKey(bool object_disabled);

    // Attuned spells (EquipMagicData.equippedMagicList, MagicSlot[12]: spell id + remaining uses).
    // A spell is known when its Magic id is in the inventory as goods (EquipParamGoods goodsType 5).
    static constexpr uint8_t kMaxSpells = 12;
    unsigned spellCount() const { return state_.spell_count; }
    uint32_t spell(unsigned i) const { return i<state_.spell_count?state_.spells[i]:0; }
    // The casts left with what is worn. A use is kUseUnits units and a cast takes castCost() of them, so the ring of many
    // casts makes three casts of two uses; what a cast leaves of a use stays for the next one.
    uint16_t spellUses(unsigned i) const { return i<state_.spell_count?uint16_t(spellUnits(i)/castCost()):0; }
    uint16_t spellMaximum(uint32_t spell) const; // the casts after a rest, 0 for no spell
    unsigned castCost() const;
    unsigned activeSpell() const { return state_.active_spell; }
    uint32_t selectedSpell() const { return spell(state_.active_spell); }
    uint16_t selectedSpellUses() const { return spellUses(state_.active_spell); }
    unsigned usedSpellSlots() const;
    unsigned attunementSlots() const;   // the stat's slots and those of the worn pieces
    // Replaces the attuned list: every spell known, meeting its stat requirement, the slots within
    // attunementSlots(); each starts with its full uses. All or nothing.
    bool attuneSpells(const uint32_t* spells, unsigned count);
    // The spells held (goods that are Magic rows this port can cast) in inventory order; returns how many there are.
    static constexpr unsigned kMaxKnownSpells=80;
    unsigned knownSpells(uint32_t* out,unsigned capacity) const;
    enum class AttuneResult : uint8_t { Unknown, Attuned, Removed, Stats, Slots };
    // One spell in or out of the attuned list, as a bonfire's attunement menu does; the selected spell stays.
    AttuneResult toggleSpell(uint32_t spell);
    // Wear and repair (durability.h). The bag keeps quantities, not single items: copies of one item wear together.
    // The state a hand or a body part has is what the combat settings are made of: ask for them again when it changes.
    durability::Wear wear(ItemKind kind,uint32_t id) const;
    durability::State wearState(ItemKind kind,uint32_t id) const;
    float wearFactor(ItemKind kind,uint32_t id) const { return durability::factor(wearState(kind,id)); }
    bool wearWeapon(uint32_t id,bool twice);        // one use of a held weapon or shield; true: its state changed
    bool wearArmor();                               // one contact of the body: every worn piece
    bool changeWear(ItemKind kind,uint32_t id,int delta); // an effect's insideDurability: below 0 mends
    // The same for what is worn (native 0x362750): the weapon in the right hand, or all four held ones and the armour.
    // A weapon that cannot be repaired (crystal) is worn by it but not mended.
    void changeEquipmentWear(int delta,bool right_hand_only);
    int32_t repairPrice(ItemKind kind,uint32_t id) const { return owns(kind,id)?durability::repairPrice(durabilityKind(kind),id,wear(kind,id)):0; }
    bool repair(ItemKind kind,uint32_t id);         // pays the price in souls and makes the item whole
    void refillSpells();   // rest: every attuned spell back to Magic.maxQuantity
    bool selectSpell(unsigned i);
    bool cycleSpell();
    bool consumeSpellUse(); // one cast of the selected spell; false when none is left

    // Covenants as the original numbers them: 0 none, 1 Way of White, 2 Princess's Guard, 3 Warrior of Sunlight,
    // 4 Darkwraith, 5 Path of the Dragon, 6 Gravelord Servant, 7 Forest Hunter, 8 Darkmoon Blade, 9 Chaos Servant.
    // 3..9 count devotion, 0..100 points; 10, 30 and 80 are ranks (native 0x75F760).
    static constexpr unsigned kLastPropMaps = 3, kLastPropBytes = 65;   // the Great Hollow has 516 props
    static constexpr unsigned kCovenants = 10, kFirstDevoted = 3, kMaxDevotion = 100;
    unsigned covenant() const { return state_.covenant; }
    bool joinCovenant(unsigned covenant);           // 0: none
    bool covenantKnown(unsigned covenant) const { return covenant<kCovenants && (state_.covenants_known>>covenant&1u); }
    void learnCovenant(unsigned covenant);
    unsigned devotion(unsigned covenant) const {
        return covenant>=kFirstDevoted && covenant<kCovenants ? state_.devotion[covenant-kFirstDevoted] : 0;
    }
    static constexpr unsigned devotionRank(unsigned points) { return points<10 ? 0 : points<30 ? 1 : points<80 ? 2 : 3; }
    bool setDevotion(unsigned covenant, unsigned points);
    void betrayCovenant();                          // half the present covenant's points are lost (native 0x4DA920 case 60)
    bool spendSouls(uint32_t amount);               // false, and nothing spent, when there are fewer
    bool loseHumanity(uint32_t amount);

    // Stable, versioned POD state. File IO and byte encoding live in AsylumSaveCodec.
    struct Snapshot {
        uint32_t magic = 0x33524750; // PGR3
        uint16_t version = 25;
        uint16_t goods_count = 0;
        uint16_t flags_count = 0;
        uint16_t estus_capacity = 0;
        uint32_t souls = 0;
        Recovery recovery{};
        bool knight_initialized = false;
        uint32_t weapon = 0, shield = 0, consumable = 201;
        uint16_t defeated_count = 0;
        uint32_t defeated[kMaxDefeatedEnemies]{};
        uint32_t loot_rng = 0x6d2b79f5u;
        uint8_t loot_count = 0;
        EnemyLoot loot[kMaxSavedEnemyLoot]{};
        uint32_t goods[kMaxGoods]{};
        uint32_t quantities[kMaxGoods]{};
        uint32_t flags[kMaxSavedFlags]{};
        uint32_t humanity = 0;
        bool human = false;
        uint32_t rested_bonfire = 0;
        uint8_t kindling[kBonfireCount]{}; // upgrades beyond source lit level 1
        uint32_t ammo=2000000; // Standard Arrow, also the default for legacy saves
        uint32_t current_map=1801, recovery_map=1801;
        CharacterStats stats{};
        uint32_t weapon2=0,shield2=0,armor[4]{},rings[2]{};
        uint8_t active_right=0,active_left=0;
        char character_name[17] = "Chosen Undead";
        uint16_t source_class=3001;
        uint8_t hair=0;
        uint16_t face=0;
        uint32_t quick_items[kQuickSlots]{};
        uint8_t active_quick=0; // authoritative selection; consumable is legacy wire data only
        // v17: broken props, one bit per breakable-table index, hash of that map's table beside it.
        uint32_t broken_hash[3]{};                       // m10_01, m18_01, m10_02
        uint8_t broken_m10_01[51]{}, broken_m18_01[11]{}, broken_m10_02[4]{};
        // v18: attuned spells, their remaining uses and the selected one.
        uint8_t spell_count=0, active_spell=0;
        uint32_t spells[kMaxSpells]{};
        uint16_t spell_uses[kMaxSpells]{};
        uint8_t spell_units[kMaxSpells]{};   // of the use that is not whole: 0 to kUseUnits-1. In the save above spell_uses.
        // v19: one bit per world_flag_source::kFlags row. The save names the flags, not the rows. v20: the item
        // lots' flags are among them.
        uint8_t world_flags[(sizeof(world_flag_source::kFlags)/sizeof(uint32_t)+7)/8]{};
        // v21: the present covenant, those the player has heard of (one bit each) and the points of 3..9.
        uint8_t covenant=0, devotion[7]{};
        uint16_t covenants_known=0;
        // v22: broken props of the maps without a bitset above, the last one entered first. The original keeps them for
        // the maps it has in memory; a map that falls out of this list is whole again.
        struct LastProps { uint32_t map=0,hash=0; uint8_t bits[kLastPropBytes]{}; } last_props[kLastPropMaps];
        // v23: the chosen great arrow and bolt beside the arrow above.
        uint32_t other_ammo[bow_source::kAmmoKinds-1]={bow_source::kFirstAmmo[1],bow_source::kFirstAmmo[2]};
        // v25: the weapons and armour that use has worn, by inventory key; whatever is not listed is whole.
        uint16_t worn_count=0;
        struct Worn { uint32_t item=0; durability::Wear wear{0,0}; } worn[kMaxWorn]{};
    };
    Snapshot snapshot() const;
    bool restore(const Snapshot& snapshot);

private:
    static constexpr durability::Kind durabilityKind(ItemKind kind) { return kind==ItemKind::Weapon?durability::Kind::Weapon:durability::Kind::Armour; }
    bool put(uint32_t goods_id,uint32_t quantity);
    bool owns(ItemKind kind,uint32_t id) const { return (kind==ItemKind::Weapon || kind==ItemKind::Protector) && quantity(kind,id); }
    bool setWear(ItemKind kind,uint32_t id,durability::Wear wear); // true: the points changed
    void forgetWear(uint32_t key);              // the last copy has left the bag
    int wearBonus() const;                      // more uses to a point: the worn ring's maxDurability
    bool loseItem(ItemKind kind, uint32_t id);  // one of the stack
    uint32_t* equippedField(unsigned slot);     // slot < 10
    unsigned spellUnits(unsigned i) const;      // loadout_source::kUseUnits to a use
    void trimSpells();                          // drops the last attuned spells beyond attunementSlots()
    friend class BonfireController;
    friend class LevelUpService;
    void rollEnemyLoot(uint32_t entity, Vec3 ground);
    LotResult awardCatalogLot(uint32_t lot_id, LotItems* awarded);
    uint32_t rollLoot(uint32_t total);
    bool makeLootRoom(uint32_t entity, unsigned need);
    Snapshot state_{};
    // Defeated enemies a spawner of the map has brought back: they give their reward again. Not saved.
    static constexpr unsigned kMaxReborn=32;
    uint32_t reborn_[kMaxReborn]{};
    uint8_t reborn_count_=0;
    uint32_t forgotten_=0;
    EnemyLoot lost_drop_{};
    void recordDefeat(uint32_t entity);
    uint32_t mutation_serial_ = 0;
};

// Stable on-disk envelope for the asylum progression snapshot and last respawn anchor.
// Encoding is explicit little-endian; it never writes C++ struct padding to disk.
struct AsylumSaveData {
    ProgressionState::Snapshot progression{};
    bool checkpoint_valid = false;
    uint32_t checkpoint_entity = 0;
    Vec3 checkpoint_position{};
    float checkpoint_yaw = 0.0f;
    PlayerEffects::Snapshot player_effects{};
    float player_health = -1.0f; // legacy/new-game full HP; zero is a completed death receipt
};

class AsylumSaveCodec {
public:
    // Optional worker-owned observation, with no global state or I/O of its own.
    // Raw failed attempts (including ENOENT/EINTR) remain distinguishable from commit success.
    struct FileTrace {
        enum class Operation : uint8_t { Open, Read, Write, Close, Remove, Rename };
        uint64_t (*clockUs)() = nullptr;
        void (*record)(Operation, uint64_t, uint64_t, uint32_t, uint32_t, bool) = nullptr;
    };
    enum class SaveStage : uint8_t { None, Path, Encode, Open, Write, Close, Readback,
                                     PrimaryOpen, PrimaryValidation, BackupRemove, Rotate, Promote,
                                     VersionGuard };
    struct SaveFailure { SaveStage stage = SaveStage::None; int error = 0; };
    static const char* stageName(SaveStage stage);
    static constexpr uint16_t kVersion = 24;
    static constexpr uint32_t kMaxEncodedBytes = 16640;
    // Returns the encoded byte count, or 0 if data is invalid / output is too small.
    static uint32_t encode(const AsylumSaveData& data, uint8_t* output, uint32_t capacity);
    static bool decode(const uint8_t* input, uint32_t size, AsylumSaveData* output);
    // A slot is the primary file and its .bak and .tmp siblings. A file with this magic and a
    // newer envelope version was written by a newer build whose size and checksum layout are
    // unknown here: nothing may load, recover, archive or overwrite over it (reads 6 bytes each).
    enum class SlotStatus : uint8_t { NoNewerVersion, NewerVersion, IoError };
    static SlotStatus checkSlotVersion(const char* path, const FileTrace* trace = nullptr);
    // File helpers use a sibling .tmp file and rename only after a complete successful write.
    // loadFile and saveFile refuse a slot that checkSlotVersion does not report NoNewerVersion.
    static bool loadFile(const char* path, AsylumSaveData* output);
    static bool loadPrimaryFile(const char* path, AsylumSaveData* output);
    // No release wrote envelope 22; builds in development did, with several layouts under the one number. The last of
    // them loads. True: the file is such a save and whole (its checksum holds), but of a layout before that.
    static constexpr uint16_t kDevelopmentVersion = 22;
    static bool unknownDevelopmentFile(const char* path);
    static bool saveFile(const char* path, const AsylumSaveData& data);
    static bool saveFile(const char* path, const AsylumSaveData& data, const FileTrace* trace, SaveFailure* failure = nullptr);
};

// Player ObjAct availability of an Asylum door (asylum_source::kDoors plus the event-driven gates).
bool canOpenDoor(uint32_t entity_id, const ProgressionState& state);
// False for doors that only events animate (no ObjAct, no prompt).
bool asylumDoorPlayerOperable(uint32_t entity_id);

class BonfireController {
public:
    enum class Result : uint8_t { Rested, AlreadyRested, InvalidBonfire, Capacity };
    Result interact(uint32_t entity_id, ProgressionState& state) const;
    enum class Action : uint8_t { ReverseHollowing, Kindle };
    enum class ActionResult : uint8_t {
        Ready, Reversed, Kindled, InvalidBonfire, Unlit, Locked, AlreadyHuman,
        Hollow, NoHumanity, Cursed, Maximum, NeedsRite, Capacity
    };
    static bool actionsAvailable(uint32_t entity_id, const ProgressionState& state);
    static ActionResult checkAction(uint32_t entity_id, Action action, const ProgressionState& state);
    ActionResult perform(uint32_t entity_id, Action action, ProgressionState& state) const;
    static uint32_t messageFor(ActionResult result);
    static bool known(uint32_t entity_id);
    static bool revealed(uint32_t entity_id, const ProgressionState& state); // some appear after a boss or an event
    static uint32_t flagFor(uint32_t entity_id);
    static uint32_t spawnFor(uint32_t entity_id);
};

// Source-derived first-boss encounter boundary (region 1812996, base-anchored). This only records
// entry; AsylumEventCoordinator runs the encounter events.
class AsylumEncounterBoundary {
public:
    uint32_t update(Vec3 runtime_position);
    void reset() { entered_region_ = 0; }
    bool entered() const { return entered_region_ != 0; }
    uint32_t enteredRegion() const { return entered_region_; }
private:
    uint32_t entered_region_ = 0;
};

// EMEVD event 11810350 disables the corpse object after the completion flag is set. The MSB treasure
// remains a separate interaction; gameplay must gate it by its own state and the source phase, not
// by a blanket exception for disabled objects.

}  // namespace ds::gameplay
