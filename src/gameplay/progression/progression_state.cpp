#include "progression_state.h"
#include "character_creation.h"
#include "../character/bomb_source_tables.h"
#include "world_interaction_source_tables.h"
#include "neutral_npc_source_tables.h"
#include "gameplay/boss/taurus_source_tables.h"
#include "gameplay/boss/hellkite_battle_source.h"
#include "gameplay/boss/bell_gargoyle_source_tables.h"
#include "bonfire_source_tables.h"
#include "world_maps.h"
static_assert(ds::gameplay::ProgressionState::kBonfireCount==sizeof(ds::gameplay::world_maps::bonfires)/sizeof(ds::gameplay::world_maps::bonfires[0]),"save bonfire bindings must be reviewed when adding a map");
static_assert(ds::gameplay::world_maps::bonfires[0].object==1811960 && ds::gameplay::world_maps::bonfires[1].object==1811961 && ds::gameplay::world_maps::bonfires[2].object==1021960,"legacy bonfire wire identities must never be reordered");
#include "asylum_events.h"
#include "asylum_source_tables.h"
#include "player_source_tables.h"
#include "npc_loot_source.h"
#include "black_knights.h"
#include "optional_encounters.h"
#include "../combat/equipment_source_tables.h"
#include "../combat/equipment_combat.h"
#include "../combat/loadout_source_tables.h"
#include "../character/bow_source_tables.h"
#include "../../engine/core/crc32.h"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <fcntl.h>
#include <unistd.h>

namespace ds::gameplay {
namespace {
// bell_gargoyle_source::kLots rows whose item slot is certain (weight_none 0: the tail lot 53520000 and
// lot 9020) as asylum_source rows for awardLot's generic lookup. The weighted death rows (97 nothing /
// 3 item) are not awarded here.
namespace gls = bell_gargoyle_source;
constexpr unsigned gargoyleSureLots() {
    unsigned n = 0;
    for (const auto& row : gls::kLots) n += row.weight_none == 0 && row.weight_item > 0;
    return n;
}
struct GargoyleLotTable {
    asylum_source::LotRow rows[gargoyleSureLots()];
    asylum_source::LotItem items[gargoyleSureLots()];
};
constexpr GargoyleLotTable makeGargoyleLots() {
    GargoyleLotTable t{};
    unsigned n = 0;
    for (const auto& row : gls::kLots) {
        if (row.weight_none != 0 || row.weight_item == 0) continue;
        t.rows[n] = asylum_source::LotRow{row.lot, row.flag, row.next, uint8_t(n), 1};
        t.items[n] = asylum_source::LotItem{asylum_source::ItemCategory(row.category), row.item, uint16_t(row.count)};
        ++n;
    }
    return t;
}
constexpr GargoyleLotTable kGargoyleLots = makeGargoyleLots();
static_assert(gargoyleSureLots() == 2, "bell_gargoyle_source::kLots: the tail lot and 9020 are certain");
}  // namespace

Vec3 msbPointToRuntime(float x, float y, float z) { return Vec3(x, y, -z); }
float msbYawToRuntime(float degrees) { return -degrees * 0.01745329251994329577f; }

void ProgressionState::newGame(uint32_t loot_seed) {
    state_ = Snapshot();
    state_.loot_rng = loot_seed ? loot_seed : 0x6d2b79f5u;
    ++mutation_serial_;
}

bool ProgressionState::enterMap(uint32_t map) {
    if(!world_maps::name(map))return false;
    if(state_.current_map!=map){state_.current_map=map;++mutation_serial_;}
    return true;
}

bool ProgressionState::initializeKnightEquipment() {
    if (state_.knight_initialized) return true;
    const auto* profile=creation_source::profile(state_.source_class);if(!profile)return false;
    const Snapshot before = state_;
    const uint32_t revision = mutation_serial_;
    auto own = [&](ItemKind kind,uint32_t id) { return quantity(kind,id) || add(inventoryKey(kind,id),1); };
    bool ok = own(ItemKind::Weapon,profile->weapon) && own(ItemKind::Weapon,profile->shield);
    for(uint32_t id : profile->armor) ok = own(ItemKind::Protector,id) && ok;
    if(!ok) {state_=before;mutation_serial_=revision;return false;}
    state_.weapon=profile->weapon;state_.shield=profile->shield;
    for(unsigned i=0;i<4;++i)state_.armor[i]=profile->armor[i];
    state_.knight_initialized=true;++mutation_serial_;return true;
}

bool ProgressionState::equipHand(bool left,uint32_t id) {
    return equip(EquipmentSlot((left?2u:0u)+activeHand(left)),id);
}

uint32_t ProgressionState::equipped(EquipmentSlot slot) const {
    const unsigned i=unsigned(slot);
    if(i==0)return state_.weapon;if(i==1)return state_.weapon2;
    if(i==2)return state_.shield;if(i==3)return state_.shield2;
    if(i<8)return state_.armor[i-4];if(i<10)return state_.rings[i-8];return 0;
}

bool ProgressionState::equip(EquipmentSlot slot,uint32_t id) {
    const unsigned i=unsigned(slot);
    if(i>=10 || !state_.knight_initialized)return false;
    ItemKind kind=i<4?ItemKind::Weapon:i<8?ItemKind::Protector:ItemKind::Accessory;
    if(id) {
        if(!quantity(kind,id))return false;
        if(i<4) {
            const auto* e=combat_source::equipment(id);
            // Left slots: shields and the weapons the original lets the left hand hold (leftHandEquipable).
            if(!e || (i>=2 ? !leftHandItem(e) : e->left))return false;
        } else if(i<8) {
            const auto* a=loadout_source::armor(id);if(!a || a->slot!=i)return false;
        } else {
            const auto* r=loadout_source::ring(id);
            if(!r || !r->supported || state_.rings[1-(i-8)]==id)return false;
        }
        unsigned references=1;
        for(unsigned k=0;k<10;++k)if(k!=i && (k<4?ItemKind::Weapon:k<8?ItemKind::Protector:ItemKind::Accessory)==kind && equipped(EquipmentSlot(k))==id)++references;
        if(references>quantity(kind,id))return false;
    }
    uint32_t* target=i==0?&state_.weapon:i==1?&state_.weapon2:i==2?&state_.shield:i==3?&state_.shield2:
                     i<8?&state_.armor[i-4]:&state_.rings[i-8];
    if(*target!=id){*target=id;++mutation_serial_;}return true;
}

bool ProgressionState::activateHand(bool left,unsigned slot) {
    if(!state_.knight_initialized || slot>1)return false;
    auto& active=left?state_.active_left:state_.active_right;
    if(active!=slot){active=uint8_t(slot);++mutation_serial_;}return true;
}

bool ProgressionState::quickItemSupported(uint32_t id) {
    return id==201 || id==status_source::kMossGoods || id==homeward_source::kGoods || id==darksign_source::kGoods || player_source::resourceItem(id) || bomb_source::item(id) || coating_source::item(id);
}
bool ProgressionState::assignQuickSlot(unsigned slot,uint32_t id) {
    if(slot>=kQuickSlots || (id && (!quickItemSupported(id) || (id==201 ? !state_.estus_capacity : !has(id)))))return false;
    for(unsigned q=0;q<kQuickSlots;++q)if(id && q!=slot && state_.quick_items[q]==id)return false;
    if(state_.quick_items[slot]==id)return true;
    state_.quick_items[slot]=id;
    if(!consumable()) {
        bool found=false;
        for(unsigned n=1;n<=kQuickSlots;++n) {
            const unsigned q=(state_.active_quick+n)%kQuickSlots;
            if(state_.quick_items[q]){state_.active_quick=uint8_t(q);found=true;break;}
        }
        if(!found)state_.active_quick=0;
    }
    ++mutation_serial_;return true;
}
bool ProgressionState::selectQuickSlot(unsigned slot) {
    if(slot>=kQuickSlots || !state_.quick_items[slot])return false;
    if(state_.active_quick!=slot){state_.active_quick=uint8_t(slot);++mutation_serial_;}return true;
}
bool ProgressionState::cycleQuickSlot() {
    for(unsigned n=1;n<kQuickSlots;++n) {
        const unsigned q=(state_.active_quick+n)%kQuickSlots;
        if(state_.quick_items[q])return selectQuickSlot(q);
    }
    return false;
}
bool ProgressionState::selectConsumable(uint32_t id) {
    // Compatibility for existing callers: resolve through the same authoritative slots.
    for(unsigned q=0;q<kQuickSlots;++q)if(id && state_.quick_items[q]==id)return selectQuickSlot(q);
    return id && assignQuickSlot(state_.active_quick,id);
}

bool ProgressionState::selectAmmo(uint32_t id) {
    if(!bow_source::ammo(id) || !quantity(ItemKind::Weapon,id))return false;
    if(state_.ammo!=id){state_.ammo=id;++mutation_serial_;}return true;
}
bool ProgressionState::cycleAmmo() {
    constexpr unsigned count=sizeof(bow_source::kAmmoTypes)/sizeof(bow_source::kAmmoTypes[0]);
    unsigned current=0;
    for(unsigned i=0;i<count;++i)if(bow_source::kAmmoTypes[i].id==state_.ammo)current=i;
    for(unsigned step=1;step<count;++step) {
        const uint32_t id=bow_source::kAmmoTypes[(current+step)%count].id;
        if(quantity(ItemKind::Weapon,id))return selectAmmo(id);
    }
    return false;
}

uint32_t ProgressionState::consumeSoulItem(uint32_t id) {
    return id==player_source::kSoulGoods ? consumeResourceItem(id).souls : 0;
}

bool ProgressionState::canConsumeResourceItem(uint32_t id) const {
    const auto* item=player_source::resourceItem(id);
    return item && has(id) && item->souls<=kMaxSouls-state_.souls;
}

ProgressionState::ResourceItemResult ProgressionState::consumeResourceItem(uint32_t id) {
    if(!canConsumeResourceItem(id) || !consume(id))return {};
    const auto& item=*player_source::resourceItem(id);
    ResourceItemResult result;result.consumed=true;result.souls=addSouls(item.souls);
    result.humanity=item.humanity>kMaxHumanity-state_.humanity?kMaxHumanity-state_.humanity:item.humanity;
    if(result.humanity){state_.humanity+=result.humanity;++mutation_serial_;}
    result.heal_fraction=item.heal_fraction;
    return result;
}

uint32_t ProgressionState::addSouls(uint32_t amount) {
    const uint32_t credited = amount > kMaxSouls - state_.souls ? kMaxSouls - state_.souls : amount;
    if (credited) { state_.souls += credited; ++mutation_serial_; }
    return credited;
}

uint32_t ProgressionState::enemySoulReward(uint32_t entity) const {
    if(entity==6001)return 1000; // NpcParam6000, original Solaire binding
    if(entity==neutral_source::kEntity)return neutral_source::kSouls;
    if(entity==optional_encounter::kHollowOscar)return optional_encounter::kOscarSouls;
    if(const auto* source=black_knights::profile(entity))return source->souls;
    if(const auto* source=parish_special::byKey(entity))return source->souls;
    for (const auto& reward : asylum_source::kSoulRewards) if (reward.entity == entity) return reward.souls;
    if(entity==taurus_source::kEntity)return taurus_source::kSouls;
    if(const auto* source=burg_encounter::byKey(entity))return source->souls;
    if(const auto* source=burg_ambush_source::byKey(entity))return source->souls;
    if(const auto* source=firelink_encounter::byKey(entity))return source->souls;
    return 0;
}

namespace {
// m10_01_00_00 EMEVD and MSB. A failed floor query uses the source home
// when placing a durable drop, as for the existing optional encounters.
struct ParishDeath {
    uint32_t entity, flag;
    float home[3];
    bool award_on_death;
};
constexpr ParishDeath parishDeaths[] = {
    {6010,    11010860+6, {4.74f, 17.75f, -24.854f}, false},
    {1010310, 11010903,   {6.61f, 17.75f, -23.56f}, false},
    {1010351, 11010860+2, {13.58f, 32.47f, 8.65f}, true},
};
// EMEVD 11010860 slot 3 (RestartOnRest): once the Parish Berenike Knight 1010320 has died, every
// later run disables and kills it again, so it never respawns. Its event lot argument is 0: the
// drop is NpcParam 257001 itemLotId_1 (25700100). The flag uses the general pool like the Black
// Knights, so the save's dedicated Parish reserve stays the three entries above.
constexpr uint32_t kParishBerenike=1010320, kParishBerenikeDefeated=11010860+3;
const ParishDeath* parishDeath(uint32_t entity) {
    for (const auto& death : parishDeaths) if (death.entity == entity) return &death;
    return nullptr;
}
bool parishDeathFlag(uint32_t flag) {
    for (const auto& death : parishDeaths) if (death.flag == flag) return true;
    return false;
}
unsigned generalLootCount(const ProgressionState::Snapshot& s) {
    unsigned count = 0;
    for (unsigned i=0; i<s.loot_count; ++i) count += !parishDeath(s.loot[i].entity);
    return count;
}
unsigned generalFlagCount(const ProgressionState::Snapshot& s) {
    unsigned count = 0;
    for (unsigned i=0; i<s.flags_count; ++i) count += !parishDeathFlag(s.flags[i]);
    return count;
}
unsigned lootRoom(const ProgressionState::Snapshot& s, uint32_t entity) {
    if (parishDeath(entity)) return ProgressionState::kMaxSavedEnemyLoot - s.loot_count;
    return ProgressionState::kMaxEnemyLoot - generalLootCount(s);
}
uint32_t permanentEnemyDefeatFlag(uint32_t entity) {
    if(const auto* parish=parishDeath(entity))return parish->flag;
    if(const auto* knight=black_knights::byKey(entity))return knight->defeat_flag;
    if(entity==optional_encounter::kHollowOscar)return optional_encounter::kOscarDefeated;
    if(entity==neutral_source::kEntity)return neutral_source::kDead;
    if(entity==kParishBerenike)return kParishBerenikeDefeated;
    return entity==6001?1005u:0u;
}
}
bool ProgressionState::oneTimeEnemy(uint32_t entity) {
    return permanentEnemyDefeatFlag(entity)!=0;
}

bool ProgressionState::enemyDefeated(uint32_t entity) const {
    const uint32_t permanent=permanentEnemyDefeatFlag(entity);
    if(permanent && flag(permanent))return true;
    for (uint8_t i=0;i<state_.defeated_count;++i) if(state_.defeated[i]==entity)return true;
    return false;
}

uint32_t ProgressionState::defeatEnemy(uint32_t entity, const Vec3* loot_ground) {
    const auto* knight=black_knights::byKey(entity);
    const auto* parish=parishDeath(entity);
    if(parish && currentMap()!=world_maps::Burg)return 0;
    if(knight && (currentMap()!=knight->map ||
       (knight->map==1801 && !firstAsylumJourneyCompleted(*this))))return 0;
    if(entity==6001 && currentMap()!=1001)return 0;
    if(entity==neutral_source::kEntity && currentMap()!=neutral_source::kMap)return 0;
    if(entity==optional_encounter::kHollowOscar && (currentMap()!=1801 || !flag(optional_encounter::kOscarHollow)))return 0;
    const uint32_t reward=enemySoulReward(entity);
    if(!reward || enemyDefeated(entity) || (!parish && state_.defeated_count==kMaxDefeatedEnemies))return 0;
    // Reserve the source permanent flag before the death transaction. A failed
    // capacity check must not commit half a death or advance the loot RNG.
    const Snapshot before=state_;const uint32_t serial=mutation_serial_;
    const uint32_t permanent=permanentEnemyDefeatFlag(entity);
    // Two chained BK rows can each create one item. Refuse an incomplete
    // transaction before changing flags/RNG if durable pending storage is full.
    const bool award_on_death=knight || (parish && parish->award_on_death);
    if(award_on_death && lootRoom(state_,entity)<2)return 0;
    if((parish || entity==optional_encounter::kHollowOscar) && !lootRoom(state_,entity))return 0;
    if(permanent && !setFlag(permanent)){state_=before;mutation_serial_=serial;return 0;}
    if(entity==6001) {
        for(uint32_t f=1000;f<=1029;++f)if(f!=permanent)setFlag(f,false);
        if(!setFlag(11010520)){state_=before;mutation_serial_=serial;return 0;}
        // Full pending storage must not make a living NPC invulnerable. The
        // source death event persists; its mandatory treasure retries on rest/load.
        ensureSolaireTreasure(loot_ground);
    }
    if(entity==neutral_source::kEntity) {
        for(uint32_t f=neutral_source::kFirst;f<=neutral_source::kLast;++f)if(f!=permanent)setFlag(f,false);
        if(!setFlag(neutral_source::kDeadEvent)){state_=before;mutation_serial_=serial;return 0;}
    }
    if(entity==optional_encounter::kHollowOscar) {
        for(unsigned f=1060;f<=1074;++f)if(f!=permanent)setFlag(f,false);
        if(!setFlag(optional_encounter::kOscarDeathEvent)){state_=before;mutation_serial_=serial;return 0;}
    }
    // These three deaths are fully represented by their source flags.
    if(!parish)state_.defeated[state_.defeated_count++]=entity;
    const uint8_t loot_before=state_.loot_count;
    const float* home=knight ? knight->home : parish ? parish->home : nullptr;
    if(entity==optional_encounter::kHollowOscar)home=optional_encounter::kOscarHome;
    if(home)rollEnemyLoot(entity,loot_ground?*loot_ground:Vec3(home[0],home[1],home[2]));
    else if(entity!=6001 && loot_ground)rollEnemyLoot(entity,*loot_ground);
    // EMEVD AwardItemLot collects the roll immediately. If inventory is full,
    // keep each pending item in the save for subsequent collection.
    if(award_on_death) {
        uint8_t i=loot_before;
        while(i<state_.loot_count)if(!collectEnemyLoot(i))++i;
    }
    ++mutation_serial_;
    return addSouls(reward);
}

void ProgressionState::resetEnemyDefeats() {
    if(!state_.defeated_count && !state_.loot_count)return;
    state_.defeated_count=0;
    std::memset(state_.defeated,0,sizeof(state_.defeated));
    // Unique enemy drops remain recoverable after rest/death. The permanent
    // flag prevents another source ItemLot roll, including an empty outcome.
    uint8_t kept=0;
    for(uint8_t i=0;i<state_.loot_count;++i) {
        const auto& drop=state_.loot[i];
        if(oneTimeEnemy(drop.entity))
            state_.loot[kept++]=drop;
    }
    state_.loot_count=kept;
    for(unsigned i=kept;i<kMaxSavedEnemyLoot;++i)state_.loot[i]=EnemyLoot();
    ++mutation_serial_;
}

namespace {
bool validLootPoint(Vec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
           std::fabs(p.x) <= 10000 && std::fabs(p.y) <= 10000 && std::fabs(p.z) <= 10000;
}
const asylum_source::EnemyLootSlot* lootSource(const ProgressionState::EnemyLoot& drop,
                                              const asylum_source::EnemyLootRow** source = nullptr) {
    using namespace asylum_source;
    for (unsigned ri=0;ri<sourceLootRowCount();++ri) {
        const auto& row=sourceLootRow(ri);
        if (row.entity != drop.entity || row.lot != drop.lot) continue;
        for (unsigned i = 0; i < row.count; ++i) {
            const auto& slot = sourceLootSlot(row,i);
            if (slot.item && slot.weight && drop.count == slot.count &&
                drop.key == inventoryKey(ItemKind(uint8_t(slot.category)), slot.item)) {
                if (source) *source = &row;
                return &slot;
            }
        }
    }
    return nullptr;
}
}

void ProgressionState::rollEnemyLoot(uint32_t entity, Vec3 ground) {
    using namespace asylum_source;
    if (!validLootPoint(ground)) return;
    for (unsigned ri=0;ri<sourceLootRowCount();++ri) {
        const auto& row=sourceLootRow(ri);
        if (row.entity != entity || (row.flag && flag(row.flag))) continue;
        uint32_t total = 0;
        for (unsigned i = 0; i < row.count; ++i) {
            const auto& slot = sourceLootSlot(row,i);
            if (!slot.flag || !flag(slot.flag)) total += slot.weight;
        }
        if (!total) continue;
        // Engineering RNG policy, not a reconstruction of DSR's generator. Saved before any
        // pickup; a repeated death callback or reload cannot retry an empty result.
        uint32_t x = state_.loot_rng;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        state_.loot_rng = x;
        uint32_t roll = uint32_t((uint64_t(x) * total) >> 32);
        for (unsigned i = 0; i < row.count; ++i) {
            const auto& slot = sourceLootSlot(row,i);
            if (slot.flag && flag(slot.flag)) continue;
            if (roll >= slot.weight) { roll -= slot.weight; continue; }
            if (slot.item && lootRoom(state_,entity)) {
                state_.loot[state_.loot_count++] = {entity, row.lot,
                    inventoryKey(ItemKind(uint8_t(slot.category)), slot.item), slot.count, ground};
            }
            break;
        }
    }
}

bool ProgressionState::ensureSolaireTreasure(const Vec3* ground) {
    if(currentMap()!=world_maps::Burg || !flag(1005))return false;
    const Vec3 point=ground?*ground:Vec3(solaire_loot::kHome[0],solaire_loot::kHome[1],solaire_loot::kHome[2]);
    if(!validLootPoint(point))return false;
    unsigned required=0;
    auto pending=[&](uint32_t lot) {
        for(unsigned i=0;i<state_.loot_count;++i)if(state_.loot[i].entity==6001 && state_.loot[i].lot==lot)return true;
        return false;
    };
    for(const auto& row:solaire_loot::kRows)if(!flag(row.flag) && !pending(row.lot))++required;
    if(required>lootRoom(state_,6001))return false;
    // NpcParam6000 dropType1 / EMEVD11010520 mandatory treasure: deterministic
    // rows, not independent lottery rerolls. Already collected flag groups stay absent.
    for(const auto& row:solaire_loot::kRows)if(!flag(row.flag) && !pending(row.lot)) {
        const auto& item=solaire_loot::kSlots[row.first];
        state_.loot[state_.loot_count++]={6001,row.lot,inventoryKey(ItemKind(uint8_t(item.category)),item.item),item.count,point};
    }
    if(required)++mutation_serial_;
    return true;
}

bool ProgressionState::enemyLootOnCurrentMap(uint8_t index) const {
    const auto* drop=enemyLoot(index);
    return drop && sourceEnemyLootMap(drop->entity)==currentMap();
}

bool ProgressionState::collectEnemyLoot(uint8_t index) {
    if (!enemyLootOnCurrentMap(index)) return false;
    const EnemyLoot drop = state_.loot[index];
    const asylum_source::EnemyLootRow* row = nullptr;
    const auto* slot = lootSource(drop, &row);
    if (!slot || (row->flag && flag(row->flag)) || (slot->flag && flag(slot->flag))) return false;
    const Snapshot before = state_;
    const uint32_t serial = mutation_serial_;
    if(drop.entity==6001) {
        // Decide every due source row before setting shared flags50006000/1.
        // Inventory/flag backpressure leaves the entire saved corpse intact.
        for(unsigned i=0;i<before.loot_count;++i)if(before.loot[i].entity==6001) {
            const auto& item=before.loot[i];const asylum_source::EnemyLootRow* source=nullptr;
            if(!lootSource(item,&source) || flag(source->flag) || !add(item.key,item.count)) {
                state_=before;mutation_serial_=serial;return false;
            }
        }
        for(unsigned i=0;i<before.loot_count;++i)if(before.loot[i].entity==6001) {
            const asylum_source::EnemyLootRow* source=nullptr;lootSource(before.loot[i],&source);
            if(!setFlag(source->flag)){state_=before;mutation_serial_=serial;return false;}
        }
        uint8_t kept=0;
        for(unsigned i=0;i<state_.loot_count;++i)if(state_.loot[i].entity!=6001)state_.loot[kept++]=state_.loot[i];
        state_.loot_count=kept;
        for(unsigned i=kept;i<kMaxSavedEnemyLoot;++i)state_.loot[i]=EnemyLoot();
        ++mutation_serial_;return true;
    }
    if (!add(drop.key, drop.count) || (row->flag && !setFlag(row->flag)) ||
        (slot->flag && !setFlag(slot->flag))) {
        state_ = before; mutation_serial_ = serial;
        return false;
    }
    state_.loot[index] = state_.loot[--state_.loot_count];
    state_.loot[state_.loot_count] = EnemyLoot();
    ++mutation_serial_;
    return true;
}

ProgressionState::DeathResult ProgressionState::resolveDeath(Vec3 ground) {
    // EquipParamAccessory126 -> SpEffect2130/state159. The original solo death
    // skips UpDateBloodMark: retain current resources/form AND the previous stain.
    // Only the worn copy breaks. Do not equip a spare from the inventory.
    constexpr uint32_t ring = 126;
    const uint32_t key = inventoryKey(ItemKind::Accessory, ring);
    for (unsigned slot = 0; slot < 2; ++slot) {
        if (state_.rings[slot] != ring) continue;
        for (unsigned i = 0; i < state_.goods_count; ++i) {
            if (state_.goods[i] != key || !state_.quantities[i]) continue;
            state_.rings[slot] = 0;
            if (!--state_.quantities[i]) {
                const unsigned last = --state_.goods_count;
                state_.goods[i] = state_.goods[last];
                state_.quantities[i] = state_.quantities[last];
                state_.goods[last] = state_.quantities[last] = 0;
            }
            ++mutation_serial_;
            return DeathResult::Sacrifice;
        }
        // Restore/equip reject an unowned ring; never grant protection for one.
        return DeathResult::Rejected;
    }
    return loseSouls(ground) ? DeathResult::Bloodstain : DeathResult::Rejected;
}

bool ProgressionState::loseSouls(Vec3 ground) {
    if (!std::isfinite(ground.x) || !std::isfinite(ground.y) || !std::isfinite(ground.z) ||
        std::fabs(ground.x) > 10000 || std::fabs(ground.y) > 10000 || std::fabs(ground.z) > 10000) return false;
    state_.recovery_map = state_.current_map;
    state_.recovery = {state_.souls, ground, state_.humanity};
    state_.souls = state_.humanity = 0;
    state_.human = false;
    ++mutation_serial_;
    return true;
}

void ProgressionState::clearSoulsAndHumanity() {
    if (!state_.souls && !state_.humanity) return;
    state_.souls = state_.humanity = 0;
    ++mutation_serial_;
}

uint32_t ProgressionState::recoverSouls() {
    const uint32_t amount = state_.recovery.souls;
    if (!recoveryOnCurrentMap()) return 0;
    const uint32_t humanity=state_.recovery.humanity;
    state_.recovery = Recovery();
    state_.humanity+=humanity>kMaxHumanity-state_.humanity?kMaxHumanity-state_.humanity:humanity;
    ++mutation_serial_;
    return addSouls(amount);
}

uint32_t ProgressionState::quantity(uint32_t id) const {
    for (uint16_t i = 0; i < state_.goods_count; ++i)
        if (state_.goods[i] == id) return state_.quantities[i];
    return 0;
}

bool ProgressionState::add(uint32_t id, uint32_t amount) {
    if (!id || !amount) return false;
    if (id == 201 && (amount > 20u - state_.estus_capacity || amount > 20u - quantity(201))) return false;
    for (uint16_t i = 0; i < state_.goods_count; ++i) {
        if (state_.goods[i] != id) continue;
        if (amount > UINT32_MAX - state_.quantities[i]) return false;
        state_.quantities[i] += amount;
        if (id == 201) {
            const bool first=!state_.estus_capacity;
            state_.estus_capacity = static_cast<uint16_t>(state_.estus_capacity + amount);
            if(first)for(unsigned q=0;q<kQuickSlots;++q)if(!quickItem(q)){assignQuickSlot(q,201);break;}
        }
        ++mutation_serial_;
        return true;
    }
    if (state_.goods_count == kMaxGoods) return false;
    const uint16_t i = state_.goods_count++;
    state_.goods[i] = id;
    state_.quantities[i] = amount;
    if (id == 201) {
            const bool first=!state_.estus_capacity;
            state_.estus_capacity = static_cast<uint16_t>(state_.estus_capacity + amount);
            if(first)for(unsigned q=0;q<kQuickSlots;++q)if(!quickItem(q)){assignQuickSlot(q,201);break;}
        }
    ++mutation_serial_;
    return true;
}

bool ProgressionState::consume(uint32_t id, uint32_t amount) {
    if (!id || !amount) return false;
    for (uint16_t i = 0; i < state_.goods_count; ++i) {
        if (state_.goods[i] != id || state_.quantities[i] < amount) continue;
        if((id>>28)>=1 && (id>>28)<=3) {
            const ItemKind kind=ItemKind((id>>28)-1);const uint32_t raw=id&0x0fffffffu;
            unsigned references=0;
            for(unsigned slot=0;slot<10;++slot)if((slot<4?ItemKind::Weapon:slot<8?ItemKind::Protector:ItemKind::Accessory)==kind && equipped(EquipmentSlot(slot))==raw)++references;
            if(state_.quantities[i]-amount<references)return false;
        }
        state_.quantities[i] -= amount;
        if (!state_.quantities[i]) {
            state_.goods[i] = state_.goods[--state_.goods_count];
            state_.quantities[i] = state_.quantities[state_.goods_count];
            state_.goods[state_.goods_count] = state_.quantities[state_.goods_count] = 0;
        }
        ++mutation_serial_;
        return true;
    }
    return false;
}

bool ProgressionState::refillEstus(bool discard_excess) {
    if (!state_.estus_capacity) return true;
    for (uint16_t i = 0; i < state_.goods_count; ++i) {
        if (state_.goods[i] == 201) {
            const uint32_t target=discard_excess || state_.quantities[i]<state_.estus_capacity ?
                                  state_.estus_capacity : state_.quantities[i];
            const bool changed = state_.quantities[i] != target;
            state_.quantities[i] = target;
            if (changed) ++mutation_serial_;
            return true;
        }
    }
    if (state_.goods_count == kMaxGoods) return false;
    const uint16_t i = state_.goods_count++;
    state_.goods[i] = 201;
    state_.quantities[i] = state_.estus_capacity;
    ++mutation_serial_;
    return true;
}

ProgressionState::LotResult ProgressionState::awardLot(uint32_t lot_id) {
    using namespace asylum_source;
    struct LotView { const LotRow* row; const LotItem* items; };
    auto find = [](uint32_t lot) -> LotView {
        if(lot==hellkite_source::kTailLot)return {&hellkite_source::kTailLotRow,hellkite_source::kTailItems};
        for (const LotRow& row : kLotRows) if (row.lot == lot) return {&row,kLotItems};
        for (const LotRow& row : world_source::kChestLotRows)
            if (row.lot == lot) return {&row,world_source::kChestLotItems};
        for (const LotRow& row : kGargoyleLots.rows)
            if (row.lot == lot) return {&row,kGargoyleLots.items};
        return {nullptr,nullptr};
    };
    LotView view = find(lot_id);
    if (!view.row) return LotResult::UnknownLot;
    // Rows are decided before any mutation: a chain whose rows share one flag (an MSB treasure with
    // two lots) awards both rows.
    LotView due[8];
    unsigned due_count = 0;
    for (unsigned hops = 0; view.row && hops < 8; ++hops) {
        const auto* row=view.row;
        if (!row->flag || !flag(row->flag)) due[due_count++] = view;
        if (!row->next) { view.row = nullptr; break; }
        view = find(row->next);
        if (!view.row) return LotResult::UnknownLot;
    }
    if (view.row) return LotResult::UnknownLot; // chain longer than the bound
    if (!due_count) return LotResult::AlreadyAwarded;
    const Snapshot before = state_;
    const uint32_t serial_before = mutation_serial_;
    for (unsigned i = 0; i < due_count; ++i) {
        for (unsigned k = 0; k < due[i].row->item_count; ++k) {
            const LotItem& item = due[i].items[due[i].row->first_item + k];
            if (!add(inventoryKey(ItemKind(uint8_t(item.category)), item.item), item.count)) {
                state_ = before;
                mutation_serial_ = serial_before;
                return LotResult::Capacity;
            }
        }
    }
    for (unsigned i = 0; i < due_count; ++i) {
        if (due[i].row->flag && !setFlag(due[i].row->flag)) {
            state_ = before;
            mutation_serial_ = serial_before;
            return LotResult::Capacity;
        }
    }
    return LotResult::Awarded;
}

ProgressionState::LotResult ProgressionState::awardWeightedLot(uint32_t lot_id, uint32_t* awarded_item) {
    if (awarded_item) *awarded_item = 0;
    auto find = [](uint32_t lot) -> const gls::LotRow* {
        for (const auto& row : gls::kLots) if (row.lot == lot) return &row;
        return nullptr;
    };
    // The chain is resolved before any draw: an unknown link or an over-long chain spends nothing.
    const gls::LotRow* chain[8];
    unsigned count = 0;
    for (const gls::LotRow* row = find(lot_id); row; row = row->next ? find(row->next) : nullptr) {
        if (count == 8) return LotResult::UnknownLot;
        chain[count++] = row;
        if (row->next && !find(row->next)) return LotResult::UnknownLot;
    }
    if (!count) return LotResult::UnknownLot;
    const Snapshot before = state_;
    const uint32_t serial_before = mutation_serial_;
    uint32_t first = 0;
    for (unsigned i = 0; i < count; ++i) {
        const gls::LotRow& row = *chain[i];
        if (row.flag && flag(row.flag)) continue;
        const uint32_t total = row.weight_none + row.weight_item;
        if (!total) continue;
        // ItemLotParam lotItemBasePoint: the nothing slot first, then the item slot. The RNG is the engineering
        // policy of rollEnemyLoot (xorshift32 on the saved loot_rng), not DSR's generator.
        uint32_t x = state_.loot_rng;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        state_.loot_rng = x;
        if (uint32_t((uint64_t(x) * total) >> 32) < row.weight_none || !row.item) continue;
        const uint32_t key = inventoryKey(ItemKind(row.category), row.item);
        if (!add(key, row.count) || (row.flag && !setFlag(row.flag))) {
            state_ = before;  // the draws too: a retry rolls the same values
            mutation_serial_ = serial_before;
            return LotResult::Capacity;
        }
        if (!first) first = key;
    }
    if (state_.loot_rng != before.loot_rng) ++mutation_serial_;  // the spent draws are saved state
    if (!first) return LotResult::AlreadyAwarded;
    if (awarded_item) *awarded_item = first;
    return LotResult::Awarded;
}

bool ProgressionState::flag(uint32_t id) const {
    for (uint16_t i = 0; i < state_.flags_count; ++i)
        if (state_.flags[i] == id) return true;
    return false;
}

bool ProgressionState::setFlag(uint32_t id, bool enabled) {
    if (!id) return false;
    for (uint16_t i = 0; i < state_.flags_count; ++i) {
        if (state_.flags[i] != id) continue;
        if (!enabled) {
            state_.flags[i] = state_.flags[--state_.flags_count];
            state_.flags[state_.flags_count] = 0;
            ++mutation_serial_;
        }
        return true;
    }
    if (!enabled) return true;
    if (state_.flags_count >= kMaxFlags &&
        (state_.flags_count == kMaxSavedFlags || (!parishDeathFlag(id) && generalFlagCount(state_) == kMaxFlags)))
        return false;
    state_.flags[state_.flags_count++] = id;
    ++mutation_serial_;
    return true;
}

ProgressionState::TreasureResult ProgressionState::collectStartingKey(bool object_disabled) {
    if (flag(kStartingTreasureFlag)) return TreasureResult::AlreadyCollected;
    if (object_disabled || flag(kAsylumCompletionFlag)) return TreasureResult::Disabled;
    const LotResult result = awardLot(kStartingTreasureLot);
    return result == LotResult::Awarded ? TreasureResult::Collected : TreasureResult::Disabled;
}

ProgressionState::Snapshot ProgressionState::snapshot() const {
    Snapshot out=state_;out.consumable=consumable();return out;
}

uint8_t* ProgressionState::brokenBits(uint32_t map_id, uint32_t table_hash, uint32_t* bytes) {
    unsigned slot;uint8_t* bits;uint32_t size;
    switch(map_id) {
        case 1001: slot=0;bits=state_.broken_m10_01;size=sizeof(state_.broken_m10_01);break;
        case 1801: slot=1;bits=state_.broken_m18_01;size=sizeof(state_.broken_m18_01);break;
        case 1002: slot=2;bits=state_.broken_m10_02;size=sizeof(state_.broken_m10_02);break;
        default: return nullptr;
    }
    if(state_.broken_hash[slot]!=table_hash) {
        std::memset(bits,0,size);state_.broken_hash[slot]=table_hash;++mutation_serial_;
    }
    if(bytes)*bytes=size;
    return bits;
}

bool ProgressionState::restore(const Snapshot& s) {
    if (s.magic != 0x33524750 || s.version < 3 || s.version > 17 || s.goods_count > kMaxGoods || s.flags_count > kMaxSavedFlags ||
        s.estus_capacity > 20)
        return false;
    if(s.flags_count>kMaxFlags && generalFlagCount(s)>kMaxFlags)return false;
    for (uint16_t i = 0; i < s.goods_count; ++i) {
        if (!s.goods[i] || !s.quantities[i]) return false;
        for (uint16_t j = 0; j < i; ++j) if (s.goods[j] == s.goods[i]) return false;
    }
    for (uint16_t i = 0; i < s.flags_count; ++i) {
        if (!s.flags[i]) return false;
        for (uint16_t j = 0; j < i; ++j) if (s.flags[j] == s.flags[i]) return false;
    }
    uint32_t estus = 0;
    for (uint16_t i = 0; i < s.goods_count; ++i) if (s.goods[i] == 201) estus = s.quantities[i];
    // New saves can carry extra charges from a stronger bonfire, while retaining
    // the current checkpoint's lower refill limit. Legacy saves keep their contract.
    if (s.version<7 ? estus>s.estus_capacity : (estus>20 || (estus && !s.estus_capacity))) return false;
    if (s.version >= 4 && (s.souls > kMaxSouls || s.recovery.souls > kMaxSouls ||
        !std::isfinite(s.recovery.position.x) || !std::isfinite(s.recovery.position.y) ||
        !std::isfinite(s.recovery.position.z) || std::fabs(s.recovery.position.x) > 10000 ||
        std::fabs(s.recovery.position.y) > 10000 || std::fabs(s.recovery.position.z) > 10000)) return false;
    if(s.version>=4) {
        if(s.defeated_count>kMaxDefeatedEnemies)return false;
        for(uint8_t i=0;i<s.defeated_count;++i) {
            if(!enemySoulReward(s.defeated[i]))return false;
            for(uint8_t j=0;j<i;++j)if(s.defeated[j]==s.defeated[i])return false;
        }
        auto owned=[&](uint32_t id){for(uint16_t i=0;i<s.goods_count;++i)if(s.goods[i]==inventoryKey(ItemKind::Weapon,id))return true;return false;};
        const auto* weapon=combat_source::equipment(s.weapon);const auto* shield=combat_source::equipment(s.shield);
        if((s.weapon && (!weapon || weapon->left || !owned(s.weapon))) ||
           (s.shield && (!shield || !leftHandItem(shield) || !owned(s.shield))) ||
           (s.version<14 && s.consumable!=201 && (s.version<6 ? s.consumable!=player_source::kSoulGoods :
                                  (!player_source::resourceItem(s.consumable) && !bomb_source::item(s.consumable))))) return false;
    }
    if (s.version >= 5) {
        if (!s.loot_rng || s.loot_count > kMaxSavedEnemyLoot ||
            (s.loot_count>kMaxEnemyLoot && generalLootCount(s)>kMaxEnemyLoot)) return false;
        for (uint8_t i = 0; i < s.loot_count; ++i) {
            const auto& drop = s.loot[i];
            const asylum_source::EnemyLootRow* row = nullptr;
            const auto* slot = lootSource(drop, &row);
            if (!validLootPoint(drop.position) || !slot) return false;
            bool defeated = false;
            for (uint8_t k = 0; k < s.defeated_count; ++k) defeated |= s.defeated[k] == drop.entity;
            const uint32_t permanent=permanentEnemyDefeatFlag(drop.entity);
            if(permanent)for(uint16_t k=0;k<s.flags_count;++k)defeated|=s.flags[k]==permanent;
            if (!defeated) return false;
            for (uint16_t k = 0; k < s.flags_count; ++k)
                if (s.flags[k] == row->flag || s.flags[k] == slot->flag) return false;
            for (uint8_t k = 0; k < i; ++k)
                if (s.loot[k].entity == drop.entity && s.loot[k].lot == drop.lot) return false;
        }
    }
    if(s.version>=6 && (s.humanity>kMaxHumanity || s.recovery.humanity>kMaxHumanity))return false;
    if(s.version>=7) {
        auto lit=[&](uint32_t entity) {
            const uint32_t flag=BonfireController::flagFor(entity);
            if(!flag)return false;
            for(uint16_t i=0;i<s.flags_count;++i)if(s.flags[i]==flag)return true;
            return false;
        };
        if(s.rested_bonfire && !lit(s.rested_bonfire))return false;
        for(uint8_t i=0;i<(s.version>=16?kBonfireCount:s.version>=11?4:s.version>=9?kLegacyBonfireCount:2);++i)
            if(unsigned(s.kindling[i])+world_maps::bonfires[i].initial_level>bonfire_source::kMaxLevel ||
               (s.kindling[i] && !lit(world_maps::bonfires[i].object)))return false;
    }
    if(s.version>=8 && !bow_source::ammo(s.ammo))return false;
    if(s.version>=9 && (!world_maps::name(s.current_map) || !world_maps::name(s.recovery_map)))return false;
    if(s.version>=10 && !s.stats.valid(s.version>=13?s.source_class:3001))return false;
    if(s.version>=12) {
        if(s.active_right>1 || s.active_left>1)return false;
        auto quantity=[&](ItemKind kind,uint32_t id)->uint32_t {
            for(unsigned k=0;k<s.goods_count;++k) {
                if(s.goods[k]==inventoryKey(kind,id))return s.quantities[k];
            }
            return 0;
        };
        const uint32_t hands[]={s.weapon,s.weapon2,s.shield,s.shield2};
        for(unsigned i=0;i<4;++i)if(hands[i]) {
            const auto* e=combat_source::equipment(hands[i]);
            if(!e || (i>=2 ? !leftHandItem(e) : e->left))return false;
            unsigned refs=0;for(auto id:hands)refs+=id==hands[i];
            if(refs>quantity(ItemKind::Weapon,hands[i]))return false;
        }
        for(unsigned i=0;i<4;++i)if(s.armor[i]) {
            const auto* a=loadout_source::armor(s.armor[i]);
            if(!a || a->slot!=i+4 || !quantity(ItemKind::Protector,s.armor[i]))return false;
        }
        for(auto id:s.rings)if(id) {
            const auto* r=loadout_source::ring(id);
            if(!r || !r->supported || !quantity(ItemKind::Accessory,id))return false;
        }
        if(s.rings[0] && s.rings[0]==s.rings[1])return false;
    }
    if(s.version>=13 && (!creationNameValid(s.character_name) || !creation_source::profile(s.source_class) || s.hair>1))return false;
    if(s.version>=15 && !appearance_source::valid(s.face))return false;
    if(s.version>=14) {
        if(s.active_quick>=kQuickSlots || s.consumable!=s.quick_items[s.active_quick])return false;
        bool any=false;
        for(unsigned q=0;q<kQuickSlots;++q)if(s.quick_items[q]) {
            any=true;if(!quickItemSupported(s.quick_items[q]))return false;
            for(unsigned j=0;j<q;++j)if(s.quick_items[j]==s.quick_items[q])return false;
        }
        if(any ? !s.quick_items[s.active_quick] : s.active_quick!=0)return false;
    }
    state_ = s;
    if(s.version<10)state_.stats=CharacterStats{};
    if (s.version == 3) { state_.souls = 0; state_.recovery = Recovery();
        state_.knight_initialized=false;state_.weapon=state_.shield=0;state_.consumable=201;
        state_.defeated_count=0;std::memset(state_.defeated,0,sizeof(state_.defeated)); }
    if (s.version < 5) {
        state_.loot_rng = 0x6d2b79f5u;
        state_.loot_count = 0;
        for (auto& drop : state_.loot) drop = EnemyLoot();
    }
    if(s.version<6){state_.humanity=0;state_.recovery.humanity=0;}
    if(s.version<7){state_.human=false;state_.rested_bonfire=0;for(auto& k:state_.kindling)k=0;}
    if(s.version<8)state_.ammo=bow_source::kAmmo;
    if(s.version<9){state_.current_map=state_.recovery_map=world_maps::Asylum;state_.kindling[2]=0;}
    if(s.version<11)state_.kindling[3]=0;
    if(s.version<12) {
        state_.weapon2=state_.shield2=0;state_.active_right=state_.active_left=0;
        state_.rings[0]=state_.rings[1]=0;
        for(unsigned i=0;i<4;++i)state_.armor[i]=state_.knight_initialized && quantity(ItemKind::Protector,player_source::kKnightArmor[i])?player_source::kKnightArmor[i]:0;
    }
    if(s.version<13){std::strcpy(state_.character_name,"Chosen Undead");state_.source_class=3001;state_.hair=0;}
    if(s.version<14) {
        for(auto& id:state_.quick_items)id=0;
        state_.quick_items[0]=state_.consumable;state_.active_quick=0;
    }
    state_.consumable=0; // never read for runtime selection
    if(s.version<15)state_.face=0;
    if(s.version<16)state_.kindling[4]=0;
    if(s.version<17) {
        for(auto& h:state_.broken_hash)h=0;
        std::memset(state_.broken_m10_01,0,sizeof(state_.broken_m10_01));
        std::memset(state_.broken_m18_01,0,sizeof(state_.broken_m18_01));
        std::memset(state_.broken_m10_02,0,sizeof(state_.broken_m10_02));
    }
    state_.version = 17;
    ++mutation_serial_;
    return true;
}

bool asylumDoorPlayerOperable(uint32_t entity_id) {
    // The arena side door has no ObjAct: only events 11810311 / 11810312 / 11810001 animate it.
    return entity_id != 1811115;
}

bool canOpenDoor(uint32_t entity_id, const ProgressionState& state) {
    using namespace asylum_source;
    switch (entity_id) {
        // EMEVD 11810111 lets the player open the front gate. Its activation is disabled by the
        // constructor after ObjAct flag 61810105, by the escape event 11810312 and by the defeat
        // event 11810001 (16); 11810112 records that it has been opened during this load.
        case 1811111: return !state.flag(61810105) && !state.flag(11810312) &&
                             !state.flag(11810112) && !state.flag(16);
        case 1811115: return false;
        default: break;
    }
    for (const Door& door : kDoors) {
        if (door.object != entity_id) continue;
        if (door.constructor_disables_activation) return false; // event 0 DisableObjectActivation
        if (state.flag(door.obj_act)) return false;             // already opened (event slot flag)
        switch (door.requirement) {
            case DoorRequirement::Goods: return state.has(door.requirement_id);
            // ObjActParam 8538 uses SpEffect 4150; the runtime has no SpEffect state, so the door
            // stays openable (INFERRED from its placement on the courtyard side).
            case DoorRequirement::SpEffect: return true;
            case DoorRequirement::None: return true;
        }
    }
    return true;
}

namespace {
constexpr uint32_t kAsylumSaveMagic = 0x53415344u; // DSAS on disk
constexpr uint32_t kSaveHeaderBytes = 12;

struct SaveWriter {
    uint8_t* bytes;
    uint32_t capacity;
    uint32_t at = 0;
    bool ok = true;
    void u8(uint8_t value) {
        if (at >= capacity) { ok = false; return; }
        bytes[at++] = value;
    }
    void u16(uint16_t value) { u8(uint8_t(value)); u8(uint8_t(value >> 8)); }
    void u32(uint32_t value) { u16(uint16_t(value)); u16(uint16_t(value >> 16)); }
    void f32(float value) {
        static_assert(sizeof(float) == sizeof(uint32_t), "save format requires 32-bit float");
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        u32(bits);
    }
};

struct SaveReader {
    const uint8_t* bytes;
    uint32_t size;
    uint32_t at = 0;
    bool ok = true;
    uint8_t u8() {
        if (at >= size) { ok = false; return 0; }
        return bytes[at++];
    }
    uint16_t u16() { uint16_t lo = u8(); return uint16_t(lo | (uint16_t(u8()) << 8)); }
    uint32_t u32() { uint32_t lo = u16(); return lo | (uint32_t(u16()) << 16); }
    float f32() {
        uint32_t bits = u32();
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
};

bool validCheckpoint(const AsylumSaveData& data) {
    if (!data.checkpoint_valid) return true;
    // Travelling across a map seam does not activate a new checkpoint. The
    // existing entity already qualifies its map; the binary layout is unchanged.
    if (data.progression.version >= 9 && !world_maps::checkpointMap(data.checkpoint_entity)) return false;
    constexpr float kMaxCoordinate = 10000.0f;
    return std::isfinite(data.checkpoint_position.x) && std::isfinite(data.checkpoint_position.y) &&
           std::isfinite(data.checkpoint_position.z) && std::isfinite(data.checkpoint_yaw) &&
           std::fabs(data.checkpoint_position.x) <= kMaxCoordinate &&
           std::fabs(data.checkpoint_position.y) <= kMaxCoordinate &&
           std::fabs(data.checkpoint_position.z) <= kMaxCoordinate &&
           std::fabs(data.checkpoint_yaw) <= 1000.0f;
}

bool validSaveState(const AsylumSaveData& data) {
    ProgressionState verifier;
    if(!verifier.restore(data.progression) || !PlayerEffects::valid(data.player_effects) ||
       !ds::isFinite(data.player_health) || data.player_health < -1.f ||
       (data.player_health<0 && data.player_health!=-1.f) ||
       data.player_health>equippedMaxHealth(verifier))return false;
    // A legacy/new-game or completed-death load cannot carry poison while
    // restoring full HP. Positive saved HP and effect phase resume together.
    return data.player_health>0 || (!data.player_effects.poison_effect &&
        data.player_effects.poison_tolerance==data.player_effects.poison_capacity);
}
} // namespace

uint32_t AsylumSaveCodec::encode(const AsylumSaveData& data, uint8_t* output, uint32_t capacity) {
    if (!output || capacity < kSaveHeaderBytes ||
        !validSaveState(data) || !validCheckpoint(data)) return 0;
    SaveWriter payload{output + kSaveHeaderBytes, capacity - kSaveHeaderBytes};
    payload.u8(data.checkpoint_valid ? 1 : 0);
    payload.u32(data.checkpoint_entity);
    payload.f32(data.checkpoint_position.x);
    payload.f32(data.checkpoint_position.y);
    payload.f32(data.checkpoint_position.z);
    payload.f32(data.checkpoint_yaw);
    const auto& s = data.progression;
    payload.u32(s.magic);
    payload.u16(17);
    payload.u16(s.goods_count);
    payload.u16(s.flags_count);
    payload.u16(s.estus_capacity);
    for (uint16_t i = 0; i < s.goods_count; ++i) payload.u32(s.goods[i]);
    for (uint16_t i = 0; i < s.goods_count; ++i) payload.u32(s.quantities[i]);
    for (uint16_t i = 0; i < s.flags_count; ++i) payload.u32(s.flags[i]);
    payload.u32(s.version >= 4 ? s.souls : 0);
    payload.u32(s.version >= 4 ? s.recovery.souls : 0);
    payload.f32(s.version >= 4 ? s.recovery.position.x : 0);
    payload.f32(s.version >= 4 ? s.recovery.position.y : 0);
    payload.f32(s.version >= 4 ? s.recovery.position.z : 0);
    payload.u8(s.version>=4 && s.knight_initialized ? 1 : 0);
    payload.u32(s.version>=4 ? s.weapon : 0);
    payload.u32(s.version>=4 ? s.shield : 0);
    payload.u32(s.version>=4 ? s.consumable : 201);
    payload.u8(s.version>=4 ? s.defeated_count : 0);
    if(s.version>=4)for(uint8_t i=0;i<s.defeated_count;++i)payload.u32(s.defeated[i]);
    payload.u32(s.version >= 5 ? s.loot_rng : 0x6d2b79f5u);
    payload.u8(s.version >= 5 ? s.loot_count : 0);
    if (s.version >= 5) for (uint8_t i = 0; i < s.loot_count; ++i) {
        const auto& drop = s.loot[i];
        payload.u32(drop.entity); payload.u32(drop.lot); payload.u32(drop.key); payload.u32(drop.count);
        payload.f32(drop.position.x); payload.f32(drop.position.y); payload.f32(drop.position.z);
    }
    payload.u32(s.version>=6?s.humanity:0);
    payload.u32(s.version>=6?s.recovery.humanity:0);
    payload.u8(s.version>=7 && s.human ? 1 : 0);
    payload.u32(s.version>=7 ? s.rested_bonfire : 0);
    for(unsigned i=0;i<ProgressionState::kLegacyBonfireCount;++i)payload.u8(s.version>=7 && (i<2 || s.version>=9) ? s.kindling[i] : 0);
    payload.u32(s.version>=8 ? s.ammo : bow_source::kAmmo);
    payload.u32(s.version>=9 ? s.current_map : world_maps::Asylum);
    payload.u32(s.version>=9 ? s.recovery_map : world_maps::Asylum);
    const CharacterStats stats=s.version>=10?s.stats:CharacterStats{};
    payload.u16(stats.level);for(auto v:stats.values)payload.u8(v);
    // v9 appends only the newly supported bonfires (Burg; envelope15 adds the Parish). Never
    // reinterpret the legacy slots. The wire identity is source map/object, not actor/residency order.
    payload.u8(ProgressionState::kBonfireCount-ProgressionState::kLegacyBonfireCount);
    for(unsigned i=ProgressionState::kLegacyBonfireCount;i<ProgressionState::kBonfireCount;++i) {
        const auto& b=world_maps::bonfires[i];
        const uint16_t since=i==3?11:16;
        payload.u32(b.map);payload.u32(b.object);payload.u8(s.version>=since?s.kindling[i]:0);
    }
    // v10 appends the eight previously absent source slot identities and active hands.
    // Primary hands retain their old byte locations. No transient array/index is saved.
    payload.u8(8);
    payload.u8(1);payload.u32(s.version>=12?s.weapon2:0);
    payload.u8(3);payload.u32(s.version>=12?s.shield2:0);
    for(unsigned i=0;i<4;++i) {
        uint32_t id=s.version>=12?s.armor[i]:0;
        if(s.version<12 && s.knight_initialized)for(unsigned k=0;k<s.goods_count;++k)
            if(s.goods[k]==inventoryKey(ItemKind::Protector,player_source::kKnightArmor[i]))id=player_source::kKnightArmor[i];
        payload.u8(uint8_t(i+4));payload.u32(id);
    }
    for(unsigned i=0;i<2;++i){payload.u8(uint8_t(i+8));payload.u32(s.version>=12?s.rings[i]:0);}
    payload.u8(s.version>=12?s.active_right:0);payload.u8(s.version>=12?s.active_left:0);
    const char* name=s.version>=13?s.character_name:"Chosen Undead";
    for(unsigned i=0;i<17;++i)payload.u8(i<=std::strlen(name)?uint8_t(name[i]):0);
    payload.u16(s.version>=13?s.source_class:3001);payload.u8(s.version>=13?s.hair:0);
    payload.u8(ProgressionState::kQuickSlots);
    for(unsigned q=0;q<ProgressionState::kQuickSlots;++q)
        payload.u32(s.version>=14?s.quick_items[q]:q==0?(s.version>=4?s.consumable:201):0);
    payload.u8(s.version>=14?s.active_quick:0);
    // Envelope13 appended session-owned vitals. Envelope14 adds the source
    // face identity at the end; no legacy field changes its wire position.
    const auto& e=data.player_effects;
    payload.u16(e.poison_capacity);payload.u16(e.poison_tolerance);
    payload.f32(e.poison_recovery_carry);payload.f32(e.poison_remaining);
    payload.f32(e.poison_tick_wait);payload.u32(e.poison_effect);
    payload.u8(e.poison_expiring?1:0);payload.f32(data.player_health);
    payload.u16(s.version>=15?s.face:0);
    // Envelope16 appends the broken-prop bitsets, each map's table hash first.
    for(unsigned i=0;i<3;++i)payload.u32(s.version>=17?s.broken_hash[i]:0);
    for(unsigned i=0;i<sizeof(s.broken_m10_01);++i)payload.u8(s.version>=17?s.broken_m10_01[i]:0);
    for(unsigned i=0;i<sizeof(s.broken_m18_01);++i)payload.u8(s.version>=17?s.broken_m18_01[i]:0);
    for(unsigned i=0;i<sizeof(s.broken_m10_02);++i)payload.u8(s.version>=17?s.broken_m10_02[i]:0);
    if (!payload.ok || payload.at > UINT16_MAX || kSaveHeaderBytes + payload.at > kMaxEncodedBytes) return 0;
    SaveWriter header{output, kSaveHeaderBytes};
    header.u32(kAsylumSaveMagic);
    header.u16(kVersion);
    header.u16(uint16_t(payload.at));
    header.u32(crc32(output + kSaveHeaderBytes, payload.at));
    return header.ok ? kSaveHeaderBytes + payload.at : 0;
}

bool AsylumSaveCodec::decode(const uint8_t* input, uint32_t size, AsylumSaveData* output) {
    if (!input || !output || size < kSaveHeaderBytes || size > kMaxEncodedBytes) return false;
    SaveReader header{input, kSaveHeaderBytes};
    const uint32_t magic = header.u32();
    const uint16_t version = header.u16();
    const uint16_t payload_size = header.u16();
    const uint32_t checksum = header.u32();
    if (!header.ok || magic != kAsylumSaveMagic || version < 1 || version > kVersion ||
        payload_size != size - kSaveHeaderBytes || crc32(input + kSaveHeaderBytes, payload_size) != checksum)
        return false;

    AsylumSaveData candidate{};
    SaveReader payload{input + kSaveHeaderBytes, payload_size};
    const uint8_t has_checkpoint = payload.u8();
    candidate.checkpoint_valid = has_checkpoint == 1;
    if (has_checkpoint > 1) return false;
    candidate.checkpoint_entity = payload.u32();
    candidate.checkpoint_position.x = payload.f32();
    candidate.checkpoint_position.y = payload.f32();
    candidate.checkpoint_position.z = payload.f32();
    candidate.checkpoint_yaw = payload.f32();
    auto& s = candidate.progression;
    s.magic = payload.u32();
    s.version = payload.u16();
    s.goods_count = payload.u16();
    s.flags_count = payload.u16();
    s.estus_capacity = payload.u16();
    if (!payload.ok || s.goods_count > ProgressionState::kMaxGoods ||
        s.flags_count > ProgressionState::kMaxSavedFlags) return false;
    for (uint16_t i = 0; i < s.goods_count; ++i) s.goods[i] = payload.u32();
    for (uint16_t i = 0; i < s.goods_count; ++i) s.quantities[i] = payload.u32();
    for (uint16_t i = 0; i < s.flags_count; ++i) s.flags[i] = payload.u32();
    if (version >= 2) {
        if (s.version != (version>=16?17:version>=15?16:version>=14?15:version>=13?14:version+2)) return false;
        s.souls = payload.u32();
        s.recovery.souls = payload.u32();
        s.recovery.position.x = payload.f32();
        s.recovery.position.y = payload.f32();
        s.recovery.position.z = payload.f32();
        const uint8_t initialized=payload.u8();if(initialized>1)return false;
        s.knight_initialized=initialized!=0;
        s.weapon=payload.u32();s.shield=payload.u32();s.consumable=payload.u32();
        s.defeated_count=payload.u8();
        if(s.defeated_count>ProgressionState::kMaxDefeatedEnemies)return false;
        for(uint8_t i=0;i<s.defeated_count;++i)s.defeated[i]=payload.u32();
    } else if (s.version != 3) return false;
    if (version >= 3) {
        s.loot_rng = payload.u32(); s.loot_count = payload.u8();
        if (s.loot_count > ProgressionState::kMaxSavedEnemyLoot) return false;
        for (uint8_t i = 0; i < s.loot_count; ++i) {
            auto& drop = s.loot[i];
            drop.entity = payload.u32(); drop.lot = payload.u32(); drop.key = payload.u32(); drop.count = payload.u32();
            drop.position.x = payload.f32(); drop.position.y = payload.f32(); drop.position.z = payload.f32();
        }
    }
    if(version>=4){s.humanity=payload.u32();s.recovery.humanity=payload.u32();}
    if(version>=5) {
        const uint8_t human=payload.u8();if(human>1)return false;
        s.human=human!=0;s.rested_bonfire=payload.u32();
        for(unsigned i=0;i<(version>=7 ? ProgressionState::kLegacyBonfireCount : 2u);++i)s.kindling[i]=payload.u8();
    }
    if(version>=6)s.ammo=payload.u32();
    if(version>=7){s.current_map=payload.u32();s.recovery_map=payload.u32();}
    if(version>=8){s.stats.level=payload.u16();for(auto& v:s.stats.values)v=payload.u8();}
    if(version>=9) {
        const unsigned count=payload.u8();
        // Envelopes 9..14 carry the Burg slot only; envelope 15 adds the Parish slot.
        if(count!=(version>=15?2u:1u))return false;
        bool seen[ProgressionState::kBonfireCount]{};
        for(unsigned n=0;n<count;++n) {
            const uint32_t map=payload.u32(),object=payload.u32();const uint8_t level=payload.u8();
            unsigned slot=ProgressionState::kLegacyBonfireCount;
            for(;slot<ProgressionState::kBonfireCount;++slot)
                if(world_maps::bonfires[slot].map==map && world_maps::bonfires[slot].object==object)break;
            if(slot==ProgressionState::kBonfireCount || seen[slot])return false;
            seen[slot]=true;s.kindling[slot]=level;
        }
    }
    if(version>=10) {
        if(payload.u8()!=8)return false;
        bool seen[10]{};
        for(unsigned n=0;n<8;++n) {
            const unsigned slot=payload.u8();const uint32_t id=payload.u32();
            if(slot>=10 || slot==0 || slot==2 || seen[slot])return false;
            seen[slot]=true;
            if(slot==1)s.weapon2=id;else if(slot==3)s.shield2=id;
            else if(slot<8)s.armor[slot-4]=id;else s.rings[slot-8]=id;
        }
        s.active_right=payload.u8();s.active_left=payload.u8();
    } else if(s.knight_initialized) {
        for(unsigned i=0;i<4;++i)for(unsigned k=0;k<s.goods_count;++k)
            if(s.goods[k]==inventoryKey(ItemKind::Protector,player_source::kKnightArmor[i]))s.armor[i]=player_source::kKnightArmor[i];
    }
    if(version>=11){for(auto& c:s.character_name)c=char(payload.u8());s.source_class=payload.u16();s.hair=payload.u8();}
    else {if(s.version>12)return false;std::strcpy(s.character_name,"Chosen Undead");s.source_class=3001;s.hair=0;}
    if(version>=12) {
        if(payload.u8()!=ProgressionState::kQuickSlots)return false;
        for(auto& id:s.quick_items)id=payload.u32();
        s.active_quick=payload.u8();
    } else {
        for(auto& id:s.quick_items)id=0;
        s.quick_items[0]=s.consumable;s.active_quick=0;
    }
    if(version>=13) {
        auto& e=candidate.player_effects;
        e.poison_capacity=payload.u16();e.poison_tolerance=payload.u16();
        e.poison_recovery_carry=payload.f32();e.poison_remaining=payload.f32();
        e.poison_tick_wait=payload.f32();e.poison_effect=payload.u32();
        const uint8_t expiring=payload.u8();if(expiring>1)return false;
        e.poison_expiring=expiring!=0;candidate.player_health=payload.f32();
    }
    if(version>=14)s.face=payload.u16();
    else if(s.version>14)return false;
    if(s.version<15 && s.face)return false;
    if(s.version<16 && s.kindling[4])return false;
    if(version>=16) {
        for(auto& h:s.broken_hash)h=payload.u32();
        for(auto& b:s.broken_m10_01)b=payload.u8();
        for(auto& b:s.broken_m18_01)b=payload.u8();
        for(auto& b:s.broken_m10_02)b=payload.u8();
    }
    if (!payload.ok || payload.at != payload.size || !validSaveState(candidate) || !validCheckpoint(candidate)) return false;
    // Legacy saves acquire the new fields in memory; no source file is rewritten by decode.
    s.version = 17;
    *output = candidate;
    return true;
}

namespace {
using FileTrace = AsylumSaveCodec::FileTrace;
using FileOperation = FileTrace::Operation;
template<class Call> auto observeFile(const FileTrace* trace, FileOperation op, uint32_t requested, Call call) -> decltype(call()) {
    if (!trace || !trace->clockUs || !trace->record) return call();
    const int previous_error = errno;
    const uint64_t start = trace->clockUs();
    errno = previous_error;
    const auto result = call();
    const int error = errno;
    const uint64_t end = trace->clockUs();
    const bool bytes = op == FileOperation::Read || op == FileOperation::Write;
    trace->record(op, start, end, requested, bytes && result > 0 ? uint32_t(result) : 0,
                  result >= 0 && !(op == FileOperation::Write && requested && result == 0));
    errno = error; // Observers must not change retry, absence or rollback decisions.
    return result;
}
bool loadSaveFile(const char* path, AsylumSaveData* output, const FileTrace* trace = nullptr) {
    if (!path || !*path || !output) return false;
    const int fd = observeFile(trace, FileOperation::Open, 0, [&]{return ::open(path, O_RDONLY);});
    if (fd < 0) return false;
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes + 1];
    size_t count = 0;
    bool eof = false;
    int read_error=0;
    while (count < sizeof(bytes)) {
        const ssize_t n = observeFile(trace, FileOperation::Read, uint32_t(sizeof(bytes) - count),
                                     [&]{return ::read(fd, bytes + count, sizeof(bytes) - count);});
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { eof = n == 0;read_error=n<0?errno:0;break; }
        count += size_t(n);
    }
    const bool closed = observeFile(trace, FileOperation::Close, 0, [&]{return ::close(fd);}) == 0;
    const int close_error=closed?0:errno;
    if(read_error){errno=read_error;return false;}
    if(!closed){errno=close_error;return false;}
    if(!eof || !AsylumSaveCodec::decode(bytes,uint32_t(count),output)){errno=EINVAL;return false;}
    return true;
}
}

bool AsylumSaveCodec::loadPrimaryFile(const char* path, AsylumSaveData* output) {
    return loadSaveFile(path, output);
}

bool AsylumSaveCodec::loadFile(const char* path, AsylumSaveData* output) {
    if (loadSaveFile(path, output)) return true;
    if (!path || !*path) return false;
    char backup[256];
    const int length = std::snprintf(backup, sizeof(backup), "%s.bak", path);
    return length >= 0 && size_t(length) < sizeof(backup) && loadSaveFile(backup, output);
}

bool AsylumSaveCodec::saveFile(const char* path, const AsylumSaveData& data) {
    return saveFile(path, data, nullptr);
}
const char* AsylumSaveCodec::stageName(SaveStage stage) {
    switch(stage) {
    case SaveStage::None: return "none";
    case SaveStage::Path: return "path";
    case SaveStage::Encode: return "encode_validation";
    case SaveStage::Open: return "open_tmp";
    case SaveStage::Write: return "write_tmp";
    case SaveStage::Close: return "close_tmp";
    case SaveStage::Readback: return "readback_validation";
    case SaveStage::PrimaryOpen: return "open_primary";
    case SaveStage::PrimaryValidation: return "validate_primary";
    case SaveStage::BackupRemove: return "remove_backup";
    case SaveStage::Rotate: return "rename_primary_backup";
    case SaveStage::Promote: return "rename_tmp_primary";
    }
    return "unknown";
}
bool AsylumSaveCodec::saveFile(const char* path, const AsylumSaveData& data,
                               const FileTrace* trace, SaveFailure* failure) {
    if(failure)*failure={};
    auto fail = [&](SaveStage stage, int error) {
        // Capture the original failure before cleanup/rollback/observers can overwrite errno.
        if(failure)*failure={stage,error};
        errno=error;return false;
    };
    if (!path || !*path) return fail(SaveStage::Path,EINVAL);
    char temporary[256], backup[256];
    const int path_length = std::snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    const int backup_length = std::snprintf(backup, sizeof(backup), "%s.bak", path);
    if (path_length < 0 || size_t(path_length) >= sizeof(temporary) ||
        backup_length < 0 || size_t(backup_length) >= sizeof(backup)) return fail(SaveStage::Path,ENAMETOOLONG);
    uint8_t bytes[kMaxEncodedBytes];
    const uint32_t count = encode(data, bytes, sizeof(bytes));
    if (!count) return fail(SaveStage::Encode,EINVAL);
    const int fd = observeFile(trace, FileOperation::Open, 0, [&]{return ::open(temporary, O_WRONLY | O_CREAT | O_TRUNC, 0644);});
    if (fd < 0) return fail(SaveStage::Open,errno);
    uint32_t written = 0;
    int write_error=0;
    while (written < count) {
        const ssize_t n = observeFile(trace, FileOperation::Write, count - written,
                                     [&]{return ::write(fd, bytes + written, count - written);});
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {write_error=n<0?errno:EIO;break;}
        written += uint32_t(n);
    }
    const bool closed = observeFile(trace, FileOperation::Close, 0, [&]{return ::close(fd);}) == 0;
    const int close_error=closed?0:errno;
    auto discard = [&](SaveStage stage,int error) {
        observeFile(trace, FileOperation::Remove, 0, [&]{return std::remove(temporary);});
        return fail(stage,error);
    };
    if(written!=count)return discard(SaveStage::Write,write_error);
    if(!closed)return discard(SaveStage::Close,close_error);
    AsylumSaveData readback{};
    errno=0;
    if(!loadSaveFile(temporary,&readback,trace))return discard(SaveStage::Readback,errno?errno:EINVAL);
    // Preserve the last valid save until the validated temporary can be promoted.
    bool had_primary = false;
    const int previous = observeFile(trace, FileOperation::Open, 0, [&]{return ::open(path, O_RDONLY);});
    if (previous >= 0) {
        had_primary = true;
        observeFile(trace, FileOperation::Close, 0, [&]{return ::close(previous);});
    } else if (errno != ENOENT) return discard(SaveStage::PrimaryOpen,errno);
    if (had_primary) {
        // Reuse readback: two snapshots crowd the fixed 16 KiB worker stack.
        errno=0;
        if(!loadSaveFile(path,&readback,trace))return discard(SaveStage::PrimaryValidation,errno?errno:EINVAL);
        if(observeFile(trace, FileOperation::Remove, 0, [&]{return std::remove(backup);}) != 0 && errno != ENOENT)
            return discard(SaveStage::BackupRemove,errno);
        if(observeFile(trace, FileOperation::Rename, 0, [&]{return std::rename(path, backup);}) != 0)
            return discard(SaveStage::Rotate,errno);
    }
    if (observeFile(trace, FileOperation::Rename, 0, [&]{return std::rename(temporary, path);}) != 0) {
        const int promotion_error=errno;
        if (had_primary) observeFile(trace, FileOperation::Rename, 0, [&]{return std::rename(backup, path);});
        return discard(SaveStage::Promote,promotion_error);
    }
    return true;
}

bool BonfireController::known(uint32_t entity_id) { return flagFor(entity_id) != 0; }

uint32_t BonfireController::flagFor(uint32_t entity_id) {
    for (const auto& b : world_maps::bonfires) if (b.object == entity_id) return b.flag;
    return 0;
}

uint32_t BonfireController::spawnFor(uint32_t entity_id) {
    for (const auto& b : world_maps::bonfires)
        if (b.object == entity_id) return b.spawn;
    return 0;
}

BonfireController::Result BonfireController::interact(uint32_t entity_id, ProgressionState& state) const {
    if (!known(entity_id)) return Result::InvalidBonfire;
    const bool already_lit = state.flag(flagFor(entity_id));
    const ProgressionState::Snapshot before = state.snapshot();
    const uint32_t serial=state.mutation_serial_;
    state.state_.rested_bonfire=entity_id;
    if(state.state_.estus_capacity)
        state.state_.estus_capacity=state.bonfireLevel(entity_id)*bonfire_source::kChargesPerLevel;
    if (!state.setFlag(flagFor(entity_id)) || !state.refillEstus()) {
        state.state_=before;state.mutation_serial_=serial;
        return Result::Capacity;
    }
    if(before.rested_bonfire!=state.state_.rested_bonfire || before.estus_capacity!=state.state_.estus_capacity)
        ++state.mutation_serial_;
    return already_lit ? Result::AlreadyRested : Result::Rested;
}

uint8_t ProgressionState::bonfireLevel(uint32_t entity) const {
    for(unsigned i=0;i<sizeof(world_maps::bonfires)/sizeof(world_maps::bonfires[0]);++i)
        if(world_maps::bonfires[i].object==entity)return uint8_t(world_maps::bonfires[i].initial_level+
            (i<kBonfireCount ? state_.kindling[i] : 0));
    return 0;
}

bool BonfireController::actionsAvailable(uint32_t entity,const ProgressionState& state) {
    return known(entity) && state.flag(flagFor(entity)) && state.flag(bonfire_source::kMenuGate);
}

BonfireController::ActionResult BonfireController::checkAction(uint32_t entity,Action action,
                                                              const ProgressionState& state) {
    if(!known(entity))return ActionResult::InvalidBonfire;
    if(!state.flag(flagFor(entity)))return ActionResult::Unlit;
    if(!state.flag(bonfire_source::kMenuGate))return ActionResult::Locked;
    if(action==Action::ReverseHollowing) {
        if(state.flag(bonfire_source::kCurseFlag))return ActionResult::Cursed;
        if(state.human())return ActionResult::AlreadyHuman;
    } else if(action==Action::Kindle) {
        if(!state.human())return ActionResult::Hollow;
    } else return ActionResult::Locked;
    if(state.humanity()<bonfire_source::kHumanityCost)return ActionResult::NoHumanity;
    if(action==Action::Kindle) {
        const uint8_t level=state.bonfireLevel(entity);
        if(level>=bonfire_source::kMaxLevel)return ActionResult::Maximum;
        if(level>=bonfire_source::kNormalMaxLevel && !state.flag(bonfire_source::kRiteFlag))
            return ActionResult::NeedsRite;
    }
    return ActionResult::Ready;
}

BonfireController::ActionResult BonfireController::perform(uint32_t entity,Action action,ProgressionState& state) const {
    const auto allowed=checkAction(entity,action,state);
    if(allowed!=ActionResult::Ready)return allowed;
    const auto before=state.state_;
    const uint32_t serial=state.mutation_serial_;
    if(action==Action::ReverseHollowing)state.state_.human=true;
    else {
        for(unsigned i=0;i<ProgressionState::kBonfireCount;++i)
            if(world_maps::bonfires[i].object==entity)++state.state_.kindling[i];
        if(state.state_.rested_bonfire==entity && state.state_.estus_capacity) {
            state.state_.estus_capacity=state.bonfireLevel(entity)*bonfire_source::kChargesPerLevel;
            if(!state.refillEstus()) {
                state.state_=before;state.mutation_serial_=serial;return ActionResult::Capacity;
            }
        }
    }
    state.state_.humanity-=bonfire_source::kHumanityCost;
    ++state.mutation_serial_;
    return action==Action::ReverseHollowing ? ActionResult::Reversed : ActionResult::Kindled;
}

uint32_t BonfireController::messageFor(ActionResult result) {
    switch(result) {
        case ActionResult::AlreadyHuman:return 10010730;
        case ActionResult::NoHumanity:return 10010731;
        case ActionResult::Hollow:return 10010725;
        case ActionResult::Maximum:return 10010723;
        case ActionResult::NeedsRite:return 10010724;
        case ActionResult::Cursed:return 10010736;
        default:return 0;
    }
}

bool asylumCharacterEnabledForVisit(uint32_t entity_id, bool return_visit) {
    for (uint32_t id : asylum_source::kFirstVisitCharacters) if (entity_id == id) return !return_visit;
    for (uint32_t id : asylum_source::kReturnVisitCharacters) if (entity_id == id) return return_visit;
    // Oscar and always-present noncombat NPCs are not visit-phase Hollows.
    return true;
}

uint32_t AsylumEncounterBoundary::update(Vec3 p) {
    if (entered_region_) return entered_region_;
    if (insideAsylumRegion(kAsylumGroundEncounterRegion, p))
        return entered_region_ = kAsylumGroundEncounterRegion;
    return 0;
}

}  // namespace ds::gameplay
