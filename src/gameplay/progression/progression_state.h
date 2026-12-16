#pragma once

#include <cstdint>
#include "character_stats.h"
#include "player_effects.h"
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
    static constexpr uint8_t kMaxGoods = 64;
    static constexpr uint8_t kMaxFlags = 128;
    static constexpr uint8_t kMaxDefeatedEnemies = 64;
    static constexpr uint8_t kMaxEnemyLoot = 32;
    // Preserve the old general limits even when all three Parish deaths occur
    // together. Their source events have three unique flags and four loot rows.
    static constexpr uint8_t kMaxSavedFlags = kMaxFlags + 3;
    static constexpr uint8_t kMaxSavedEnemyLoot = kMaxEnemyLoot + 4;
    static constexpr uint8_t kLegacyBonfireCount = 3; // frozen v7/v8 wire order: two Asylum, Firelink
    // Burg (v11) and the Undead Parish (v16) are appended, serialized by source map/object identity.
    static constexpr uint8_t kBonfireCount = 5;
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
    static bool oneTimeEnemy(uint32_t entity);
    bool enemyDefeated(uint32_t entity) const;
    uint32_t defeatEnemy(uint32_t entity, const Vec3* loot_ground = nullptr); // one reward/roll per life
    void resetEnemyDefeats(); // rest/death; permanent boss flags are separate
    uint8_t enemyLootCount() const { return state_.loot_count; }
    const EnemyLoot* enemyLoot(uint8_t index) const { return index < state_.loot_count ? &state_.loot[index] : nullptr; }
    bool enemyLootOnCurrentMap(uint8_t index) const;
    bool collectEnemyLoot(uint8_t index); // atomic inventory transfer; retains drop when inventory is full
    bool ensureSolaireTreasure(const Vec3* ground = nullptr); // source mandatory corpse chain; retry after load/rest
    const Recovery& recovery() const { return state_.recovery; }
    bool hasRecovery() const { return state_.recovery.souls || state_.recovery.humanity; }
    bool loseSouls(Vec3 safe_ground); // moves souls/Humanity to one replacement bloodstain, including zero-soul deaths
    void clearSoulsAndHumanity(); // Darksign (SpEffect 3226 clearSoul, heroPointDamage 99): no bloodstain
    enum class DeathResult : uint8_t { Rejected, Bloodstain, Sacrifice };
    // One death receipt, called by the runtime death latch. Single revision, no I/O;
    // save retries serialize this result rather than replaying the transaction.
    DeathResult resolveDeath(Vec3 safe_ground);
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
    uint32_t ammo() const { return state_.ammo; }
    bool selectAmmo(uint32_t weapon_id);
    bool cycleAmmo(); // only owned supported arrows, never grants ammunition
    bool equipHand(bool left, uint32_t item); // 0 unequips; only converted supported items accepted
    bool selectConsumable(uint32_t goods);
    uint32_t revision() const { return mutation_serial_; }
    // Broken-prop bitset of map 1001 (m10_01, 51 bytes), 1801 (m18_01, 11) or 1002 (m10_02, 4);
    // nullptr for any other map. *bytes receives the byte length. A stored table hash that differs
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
    LotResult awardLot(uint32_t lot_id);
    // Weighted ItemLotParam chain of bell_gargoyle_source::kLots (the Bell Gargoyle death lots, 97 nothing /
    // 3 item per row). Every row whose getItemFlagId is off draws once from the saved loot_rng (the
    // xorshift32 step of rollEnemyLoot) and wins when (x*total)>>32 >= weight_none. Awarded with the
    // inventory key of the first won item in *awarded_item (0 otherwise); AlreadyAwarded when no row won
    // (the draws stay spent). All or nothing: Capacity and UnknownLot add nothing and keep loot_rng, so a
    // retry draws the same values and gives the same outcome unless another roll used the RNG meanwhile.
    LotResult awardWeightedLot(uint32_t lot_id, uint32_t* awarded_item);
    bool flag(uint32_t flag_id) const;
    bool setFlag(uint32_t flag_id, bool enabled = true);
    TreasureResult collectStartingKey(bool object_disabled);

    // Stable, versioned POD state. File IO and byte encoding live in AsylumSaveCodec.
    struct Snapshot {
        uint32_t magic = 0x33524750; // PGR3
        uint16_t version = 17;
        uint16_t goods_count = 0;
        uint16_t flags_count = 0;
        uint16_t estus_capacity = 0;
        uint32_t souls = 0;
        Recovery recovery{};
        bool knight_initialized = false;
        uint32_t weapon = 0, shield = 0, consumable = 201;
        uint8_t defeated_count = 0;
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
    };
    Snapshot snapshot() const;
    bool restore(const Snapshot& snapshot);

private:
    friend class BonfireController;
    friend class LevelUpService;
    void rollEnemyLoot(uint32_t entity, Vec3 ground);
    Snapshot state_{};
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
                                     PrimaryOpen, PrimaryValidation, BackupRemove, Rotate, Promote };
    struct SaveFailure { SaveStage stage = SaveStage::None; int error = 0; };
    static const char* stageName(SaveStage stage);
    static constexpr uint16_t kVersion = 16;
    static constexpr uint32_t kMaxEncodedBytes = 3072;
    // Returns the encoded byte count, or 0 if data is invalid / output is too small.
    static uint32_t encode(const AsylumSaveData& data, uint8_t* output, uint32_t capacity);
    static bool decode(const uint8_t* input, uint32_t size, AsylumSaveData* output);
    // File helpers use a sibling .tmp file and rename only after a complete successful write.
    static bool loadFile(const char* path, AsylumSaveData* output);
    static bool loadPrimaryFile(const char* path, AsylumSaveData* output);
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
