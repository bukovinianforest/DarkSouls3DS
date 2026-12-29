#include "progression_state.h"
#include "../character/magic_source_tables.h"
#include "character_creation.h"
#include "../character/bomb_source_tables.h"
#include "../character/guide_items.h"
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
#include "item_catalog.h"
#include "npc_loot_source.h"
#include "black_knights.h"
#include "optional_encounters.h"
#include "../combat/equipment_source_tables.h"
#include "../combat/equipment_combat.h"
#include "../combat/loadout_source_tables.h"
#include "../character/bow_source_tables.h"
#include "../../engine/core/crc32.h"
#include <algorithm>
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
    // The two serpents wait at the Firelink Altar while the player is there, not in their own places: common events 822
    // and 823, half a second after the player is on another map.
    if(map!=world_maps::Altar)for(const uint32_t guide:{830u,831u})if(flag(guide))setFlag(guide,false);
    return true;
}

bool ProgressionState::initializeKnightEquipment() {
    if (state_.knight_initialized) return true;
    const auto* profile=creation_source::profile(state_.source_class);if(!profile)return false;
    const Snapshot before = state_;
    const uint32_t revision = mutation_serial_;
    auto own = [&](ItemKind kind,uint32_t id) { return quantity(kind,id) || add(inventoryKey(kind,id),1); };
    bool ok = own(ItemKind::Weapon,profile->weapon) && own(ItemKind::Weapon,profile->shield);
    if(profile->catalyst) ok = own(ItemKind::Weapon,profile->catalyst) && ok;
    for(uint32_t id : profile->armor) if(id) ok = own(ItemKind::Protector,id) && ok;
    if(!ok) {state_=before;mutation_serial_=revision;return false;}
    state_.weapon=profile->weapon;state_.shield=profile->shield;
    if(profile->catalyst)state_.weapon2=profile->catalyst;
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

uint32_t* ProgressionState::equippedField(unsigned i) {
    return i==0?&state_.weapon:i==1?&state_.weapon2:i==2?&state_.shield:i==3?&state_.shield2:
           i<8?&state_.armor[i-4]:&state_.rings[i-8];
}

bool ProgressionState::equip(EquipmentSlot slot,uint32_t id) {
    const unsigned i=unsigned(slot);
    if(i>=10 || !state_.knight_initialized)return false;
    ItemKind kind=i<4?ItemKind::Weapon:i<8?ItemKind::Protector:ItemKind::Accessory;
    if(id) {
        if(!quantity(kind,id))return false;
        if(i<4) {
            const auto* e=supportedEquipment(id);  // any reinforcement level and infusion
            // Left slots: shields and the weapons the original lets the left hand hold (leftHandEquipable).
            // Catalysts (talismans, the Pyromancy Flame) go in either hand; the hand casts the spells.
            if(!magic_source::catalyst(id) && (!e || (i>=2 ? !leftHandItem(e) : e->left)))return false;
        } else if(i<8) {
            const auto* a=supportedArmor(id);if(!a || a->slot!=i)return false;
        } else {
            // Every ring can be worn; the menu says when its effect does not exist yet (Ring::supported).
            if(!loadout_source::ring(id) || state_.rings[1-(i-8)]==id)return false;
        }
        unsigned references=1;
        for(unsigned k=0;k<10;++k)if(k!=i && (k<4?ItemKind::Weapon:k<8?ItemKind::Protector:ItemKind::Accessory)==kind && equipped(EquipmentSlot(k))==id)++references;
        if(references>quantity(kind,id))return false;
    }
    uint32_t* target=equippedField(i);
    if(*target!=id) {
        const uint32_t removed=*target;*target=id;++mutation_serial_;
        if(const auto* launcher=i<4?bow_source::launcher(weaponBase(id)):nullptr)chooseOwnedAmmo(launcher->ammo);
        const auto* ring=i>=8?loadout_source::ring(removed):nullptr;
        if(ring && ring->break_on_remove)loseItem(ItemKind::Accessory,removed);
        // Fewer attunement slots (a removed ring): the last spells are not attuned any more.
        if(i>=4)trimSpells();
    }
    return true;
}

bool ProgressionState::activateHand(bool left,unsigned slot) {
    if(!state_.knight_initialized || slot>1)return false;
    auto& active=left?state_.active_left:state_.active_right;
    if(active!=slot){active=uint8_t(slot);++mutation_serial_;}return true;
}

bool ProgressionState::quickItemSupported(uint32_t id) {
    return id==201 || id==durability::kPowder || guide_items::guide(id) || id==status_source::kMossGoods || id==homeward_source::kGoods || id==darksign_source::kGoods || player_source::resourceItem(id) || bomb_source::item(id) || coating_source::resin(id) || effect_source::goods(id);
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

uint32_t ProgressionState::ammo() const {
    for(const uint32_t item:{weapon(),shield()})
        if(const auto* l=bow_source::launcher(weaponBase(item)))return ammo(l->ammo);
    return state_.ammo;
}
bool ProgressionState::selectAmmo(uint32_t id) {
    const auto* a=bow_source::ammo(id);
    if(!a || !quantity(ItemKind::Weapon,id))return false;
    uint32_t& chosen=a->kind==bow_source::AmmoKind::Arrow?state_.ammo:state_.other_ammo[unsigned(a->kind)-1];
    if(chosen!=id){chosen=id;++mutation_serial_;}return true;
}
bool ProgressionState::cycleAmmo(bow_source::AmmoKind kind) {
    constexpr unsigned count=sizeof(bow_source::kAmmoTypes)/sizeof(bow_source::kAmmoTypes[0]);
    unsigned current=0;
    for(unsigned i=0;i<count;++i)if(bow_source::kAmmoTypes[i].id==ammo(kind))current=i;
    for(unsigned step=1;step<count;++step) {
        const auto& next=bow_source::kAmmoTypes[(current+step)%count];
        if(next.kind==kind && quantity(ItemKind::Weapon,next.id))return selectAmmo(next.id);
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

namespace {
// The hand-written maps' own tables, whatever roster is loaded: restore() asks nothing else, because the save thread
// checks its copy with it while a map change loads and frees rosters.
uint32_t compiledSouls(uint32_t entity) {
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
}

uint32_t ProgressionState::enemySoulReward(uint32_t entity) const {
    const auto* source=map_encounter::byKey(entity);
    return source?source->souls:compiledSouls(entity);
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
const ParishDeath* parishRow(uint32_t entity) {
    for (const auto& death : parishDeaths) if (death.entity == entity) return &death;
    return nullptr;
}
// 6010 is a soldier of the Parish and a character of Anor Londo: while a roster names the number, it is the roster's.
const ParishDeath* parishDeath(uint32_t entity) { return map_encounter::byKey(entity)?nullptr:parishRow(entity); }
bool parishDeathFlag(uint32_t flag) {
    for (const auto& death : parishDeaths) if (death.flag == flag) return true;
    return false;
}
unsigned generalLootCount(const ProgressionState::Snapshot& s) {
    unsigned count = 0;
    for (unsigned i=0; i<s.loot_count; ++i) count += !(parishRow(s.loot[i].entity) && compiledLot(s.loot[i].entity,s.loot[i].lot));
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
uint32_t compiledDefeatFlag(uint32_t entity) {
    if(const auto* parish=parishRow(entity))return parish->flag;
    if(const auto* knight=black_knights::byKey(entity))return knight->defeat_flag;
    if(entity==optional_encounter::kHollowOscar)return optional_encounter::kOscarDefeated;
    if(entity==neutral_source::kEntity)return neutral_source::kDead;
    if(entity==kParishBerenike)return kParishBerenikeDefeated;
    return entity==6001?1005u:0u;
}
uint32_t permanentEnemyDefeatFlag(uint32_t entity) {
    if(const uint32_t flag=parishRow(entity) && !parishDeath(entity)?0:compiledDefeatFlag(entity))return flag;
    // NpcParam.disableRespawn of a roster enemy: no event names such a death, so the port keeps it under
    // the enemy's own key, which no EMEVD or ItemLotParam flag uses.
    return map_encounter::flags(entity)&dsf::kEncounterNoRespawn?entity:0;
}
}
bool ProgressionState::oneTimeEnemy(uint32_t entity) {
    return permanentEnemyDefeatFlag(entity)!=0;
}

bool ProgressionState::enemyDefeated(uint32_t entity) const {
    const uint32_t permanent=permanentEnemyDefeatFlag(entity);
    if(permanent && flag(permanent))return true;
    if(parishDeath(entity))return false;        // never recorded in the list: this number there is another map's character
    for (uint16_t i=0;i<state_.defeated_count;++i) if(state_.defeated[i]==entity)return true;
    return false;
}

namespace {
// Its death outlives rest: a one-time enemy, or one whose map is not loaded and that kept its death under its own key.
bool staysDead(const ProgressionState& p,uint32_t entity) {
    return ProgressionState::oneTimeEnemy(entity) || (map_encounter::savedKey(entity) && p.flag(entity));
}
}

// A full list never costs a kill its souls or its loot: the oldest record gives way that is neither of the map being
// played nor the owner of a drop still on the ground (restore() wants its owner dead). Those two are 180 and 36 at most.
void ProgressionState::recordDefeat(uint32_t entity) {
    for(uint16_t i=0;i<state_.defeated_count;++i)if(state_.defeated[i]==entity)return;
    if(state_.defeated_count==kMaxDefeatedEnemies) {
        const auto needed=[&](uint32_t key) {
            if(sourceEnemyLootMap(key)==currentMap())return true;
            for(uint8_t i=0;i<state_.loot_count;++i)if(state_.loot[i].entity==key)return true;
            return false;
        };
        uint16_t old=0;
        while(old+1<state_.defeated_count && needed(state_.defeated[old]))++old;
        if(!staysDead(*this,state_.defeated[old]))forgotten_=state_.defeated[old];
        --state_.defeated_count;
        std::memmove(state_.defeated+old,state_.defeated+old+1,sizeof(state_.defeated[0])*(state_.defeated_count-old));
    }
    state_.defeated[state_.defeated_count++]=entity;
}

uint32_t ProgressionState::defeatEnemy(uint32_t entity, const Vec3* loot_ground) {
    const auto* knight=map_encounter::byKey(entity)?nullptr:black_knights::byKey(entity); // a roster has its own row
    const bool oscar=entity==optional_encounter::kHollowOscar && !map_encounter::byKey(entity);
    const auto* parish=parishDeath(entity);
    if(parish && currentMap()!=world_maps::Burg)return 0;
    if(knight && (currentMap()!=knight->map ||
       (knight->map==1801 && !firstAsylumJourneyCompleted(*this))))return 0;
    if(entity==6001 && currentMap()!=1001)return 0;
    if(entity==neutral_source::kEntity && currentMap()!=neutral_source::kMap)return 0;
    if(oscar && (currentMap()!=1801 || !flag(optional_encounter::kOscarHollow)))return 0;
    const uint32_t reward=enemySoulReward(entity);
    unsigned reborn=0;
    while(reborn<reborn_count_ && reborn_[reborn]!=entity)++reborn;
    const bool again=reborn<reborn_count_;
    if((!reward && !map_encounter::byKey(entity)) || (!again && enemyDefeated(entity)))return 0;
    // Reserve the source permanent flag before the death transaction. A failed
    // capacity check must not commit half a death or advance the loot RNG.
    const Snapshot before=state_;const uint32_t serial=mutation_serial_;
    const EnemyLoot lost=lost_drop_;
    const auto refuse=[&]() { state_=before;mutation_serial_=serial;lost_drop_=lost;return 0u; };
    const uint32_t permanent=permanentEnemyDefeatFlag(entity);
    // Two chained BK rows can each create one item. Refuse an incomplete
    // transaction before changing flags/RNG if durable pending storage is full.
    const bool award_on_death=knight || (parish && parish->award_on_death);
    if((award_on_death && !makeLootRoom(entity,2)) ||
       ((parish || oscar) && !makeLootRoom(entity,1)))return refuse();
    if(permanent && !setFlag(permanent))return refuse();
    if(entity==6001) {
        for(uint32_t f=1000;f<=1029;++f)if(f!=permanent)setFlag(f,false);
        if(!setFlag(11010520))return refuse();
        // Full pending storage must not make a living NPC invulnerable. The
        // source death event persists; its mandatory treasure retries on rest/load.
        ensureSolaireTreasure(loot_ground);
    }
    if(entity==neutral_source::kEntity) {
        for(uint32_t f=neutral_source::kFirst;f<=neutral_source::kLast;++f)if(f!=permanent)setFlag(f,false);
        if(!setFlag(neutral_source::kDeadEvent))return refuse();
    }
    if(oscar) {
        for(unsigned f=1060;f<=1074;++f)if(f!=permanent)setFlag(f,false);
        if(!setFlag(optional_encounter::kOscarDeathEvent))return refuse();
    }
    if(again)reborn_[reborn]=reborn_[--reborn_count_];
    // The three Parish deaths are fully represented by their source flags.
    if(!parish)recordDefeat(entity);
    const uint8_t loot_before=state_.loot_count;
    const float* home=knight ? knight->home : parish ? parish->home : nullptr;
    if(oscar)home=optional_encounter::kOscarHome;
    if(home)rollEnemyLoot(entity,loot_ground?*loot_ground:Vec3(home[0],home[1],home[2]));
    else if(entity!=6001 && loot_ground)rollEnemyLoot(entity,*loot_ground);
    // EMEVD AwardItemLot collects the roll immediately. If inventory is full,
    // keep each pending item in the save for subsequent collection.
    if(award_on_death) {
        uint8_t i=loot_before;
        while(i<state_.loot_count)if(!collectEnemyLoot(i))++i;
    }
    ++mutation_serial_;
    return addSouls(uint32_t(float(reward)*equippedSoulRate(*this)+.001f));
}

bool ProgressionState::recordScriptedDeath(uint32_t entity) {
    return map_encounter::flags(entity)&dsf::kEncounterNoRespawn && !enemyDefeated(entity) && setFlag(permanentEnemyDefeatFlag(entity));
}

void ProgressionState::beginLife(uint32_t entity) {
    if(!enemyDefeated(entity) || reborn_count_==kMaxReborn)return;
    for(unsigned i=0;i<reborn_count_;++i)if(reborn_[i]==entity)return;
    reborn_[reborn_count_++]=entity;
}
void ProgressionState::resetEnemyDefeats() {
    reborn_count_=0;
    if(!state_.defeated_count && !state_.loot_count)return;
    state_.defeated_count=0;
    std::memset(state_.defeated,0,sizeof(state_.defeated));
    // Unique enemy drops remain recoverable after rest/death. The permanent
    // flag prevents another source ItemLot roll, including an empty outcome.
    uint8_t kept=0;
    for(uint8_t i=0;i<state_.loot_count;++i) {
        const auto& drop=state_.loot[i];
        if(staysDead(*this,drop.entity))state_.loot[kept++]=drop;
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
// The lot row and slot a drop came from. `rows`: kRosterLootStart asks the compiled tables alone.
const asylum_source::EnemyLootSlot* lootSource(const ProgressionState::EnemyLoot& drop,
                                              const asylum_source::EnemyLootRow** source, unsigned rows) {
    using namespace asylum_source;
    for (unsigned ri=0;ri<rows;++ri) {
        const auto& row=sourceLootRow(ri);
        if (row.entity != drop.entity || row.lot != drop.lot) continue;
        for (unsigned i = 0; i < row.count; ++i) {
            const auto& slot = sourceLootSlot(row,i);
            if (slot.item && slot.weight && drop.count == slot.count &&
                drop.key == inventoryKey(ItemKind(uint8_t(slot.category)), slot.item)) {
                *source = &row;
                return &slot;
            }
        }
    }
    return nullptr;
}
// Nothing is lost for good with it: its owner stands again at the next rest, which clears its drops anyway, and no flag
// says that the lot can be had once only.
bool replaceable(const ProgressionState& p,const ProgressionState::EnemyLoot& drop) {
    if(staysDead(p,drop.entity))return false;
    const asylum_source::EnemyLootRow* row=nullptr;
    if(const auto* slot=lootSource(drop,&row,sourceLootRowCount()))return !row->flag && !slot->flag;
    const auto* lot=item_catalog::lot(drop.lot);   // of a map that is not loaded
    if(!lot || lot->flag)return false;
    for(unsigned i=0;i<lot->count;++i)if(item_catalog::slot(*lot,i).flag)return false;
    return true;
}
}

// Room for `need` drops of an enemy; when the ground is full, the oldest replaceable ones of others give way.
bool ProgressionState::makeLootRoom(uint32_t entity,unsigned need) {
    if(lootRoom(state_,entity)>=need)return true;
    const auto free=[&](const EnemyLoot& drop) { return drop.entity!=entity && replaceable(*this,drop); };
    if(lootRoom(state_,entity)+unsigned(std::count_if(state_.loot,state_.loot+state_.loot_count,free))<need)return false;
    while(lootRoom(state_,entity)<need) {
        uint8_t old=0;
        while(!free(state_.loot[old]))++old;
        lost_drop_=state_.loot[old];
        for(--state_.loot_count;old<state_.loot_count;++old)state_.loot[old]=state_.loot[old+1];
        state_.loot[state_.loot_count]=EnemyLoot();
    }
    return true;
}

float ProgressionState::itemDiscovery() const {
    // Native 0x2E0BE0; the bonus is SpEffect state 66: ring 121 (effect 2100) and helmet 570000 (effect 6960).
    const float humanity=float(state_.humanity);
    const float base=humanity<1 ? 1.f : humanity<5 ? (humanity-1)*.075f+1.5f : humanity<10 ? (humanity-5)*.06f+1.8f : 2.1f;
    const bool worn=state_.rings[0]==121 || state_.rings[1]==121 || state_.armor[0]/1000==570;
    return worn ? base+2.f : base;
}

uint32_t ProgressionState::rollLoot(uint32_t total) {
    // Engineering RNG policy, not a reconstruction of DSR's generator. Saved before any
    // pickup; a repeated death callback or reload cannot retry an empty result.
    uint32_t x = state_.loot_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    state_.loot_rng = x;
    return uint32_t((uint64_t(x) * total) >> 32);
}

namespace {
uint32_t lotWeight(uint32_t weight,float discovery) {  // native 0x3F5D40: hundredths, at least one
    const float w=float(weight*100)*discovery;
    return w<=0 ? 0 : w<1 ? 1 : uint32_t(w);
}
}

void ProgressionState::rollEnemyLoot(uint32_t entity, Vec3 ground) {
    using namespace asylum_source;
    if (!validLootPoint(ground)) return;
    const auto rows=sourceLootRows(entity);
    for (unsigned ri=rows.first;ri<rows.end;++ri) {
        const auto& row=sourceLootRow(ri);
        if (row.entity != entity || (row.flag && flag(row.flag))) continue;
        // An enemy a spawner brought back: what its last life dropped still lies there and stays. The save holds one
        // drop of an enemy and a lot (restore()), and no other may take its place unseen.
        bool pending = false;
        for (uint8_t i = 0; i < state_.loot_count; ++i) pending |= state_.loot[i].entity == entity && state_.loot[i].lot == row.lot;
        if (pending) continue;
        // Item discovery comes from the row's slots in the catalogue; without it every weight counts as it is.
        const auto* lucky=item_catalog::lot(row.lot);
        if(lucky && lucky->count!=row.count)lucky=nullptr;
        const auto weight=[&](unsigned i) {
            return lotWeight(sourceLootSlot(row,i).weight,lucky && item_catalog::slot(*lucky,i).luck?itemDiscovery():1.f);
        };
        uint32_t total = 0;
        for (unsigned i = 0; i < row.count; ++i) {
            const auto& slot = sourceLootSlot(row,i);
            if (!slot.flag || !flag(slot.flag)) total += weight(i);
        }
        if (!total) continue;
        uint32_t roll = rollLoot(total);
        for (unsigned i = 0; i < row.count; ++i) {
            const auto& slot = sourceLootSlot(row,i);
            if (slot.flag && flag(slot.flag)) continue;
            if (roll >= weight(i)) { roll -= weight(i); continue; }
            if (slot.item) {
                const EnemyLoot drop={entity, row.lot, inventoryKey(ItemKind(uint8_t(slot.category)), slot.item), slot.count, ground};
                if (makeLootRoom(entity,1)) state_.loot[state_.loot_count++] = drop;
                else lost_drop_ = drop;
            }
            break;
        }
    }
}

bool ProgressionState::dropMandatoryLoot(uint32_t entity,Vec3 ground) {
    if(!validLootPoint(ground))return false;
    bool dropped=false;
    const auto rows=sourceLootRows(entity);
    for(unsigned ri=rows.first;ri<rows.end;++ri) {
        const auto& row=sourceLootRow(ri);
        if(row.entity!=entity || !row.flag || flag(row.flag) || row.count!=1)continue;
        const auto& slot=sourceLootSlot(row,0);
        bool pending=!slot.item || !slot.weight;
        for(unsigned i=0;i<state_.loot_count;++i)pending|=state_.loot[i].entity==entity && state_.loot[i].lot==row.lot;
        if(pending || !makeLootRoom(entity,1))continue;       // without room: again at the next load
        state_.loot[state_.loot_count++]={entity,row.lot,inventoryKey(ItemKind(uint8_t(slot.category)),slot.item),slot.count,ground};
        dropped=true;
    }
    if(dropped)++mutation_serial_;
    return dropped;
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
    return drop && sourceDropMap(drop->entity,drop->lot)==currentMap();
}

// Several lots of one enemy can share a flag, and Solaire's nine rows are one corpse: such drops are taken together or not
// at all, since none of the others could be had once the flag is set. A save of an older build can hold what is left of
// such a corpse under a flag that is set already; that is still the player's.
bool ProgressionState::collectEnemyLoot(uint8_t index,LotItems* taken) {
    if(taken)taken->count=0;
    if (!enemyLootOnCurrentMap(index)) return false;
    const EnemyLoot drop = state_.loot[index];
    const asylum_source::EnemyLootRow* row = nullptr;
    const auto* slot = lootSource(drop, &row, sourceLootRowCount());
    if (!slot) return false;
    const Snapshot before = state_;
    const uint32_t serial = mutation_serial_;
    uint8_t kept = 0;
    for (uint8_t i = 0; i < before.loot_count; ++i) {
        const EnemyLoot& d = before.loot[i];
        const asylum_source::EnemyLootRow* r = nullptr;
        const auto* s = d.entity == drop.entity ? lootSource(d, &r, sourceLootRowCount()) : nullptr;
        if (!s || !(i == index || drop.entity == 6001 || (row->flag && r->flag == row->flag) || (slot->flag && s->flag == slot->flag))) {
            state_.loot[kept++] = d;
            continue;
        }
        if (!add(d.key, d.count) || (r->flag && !setFlag(r->flag)) || (s->flag && !setFlag(s->flag))) {
            state_ = before; mutation_serial_ = serial;
            if (taken) taken->count = 0;
            return false;
        }
        if (taken && taken->count < LotItems::kMax) taken->items[taken->count++] = {d.key, d.count};
    }
    state_.loot_count = kept;
    for (unsigned i = kept; i < kMaxSavedEnemyLoot; ++i) state_.loot[i] = EnemyLoot();
    ++mutation_serial_;
    return true;
}

bool ProgressionState::loseItem(ItemKind kind, uint32_t id) {
    const uint32_t key = inventoryKey(kind, id);
    for (unsigned i = 0; i < state_.goods_count; ++i) {
        if (state_.goods[i] != key || !state_.quantities[i]) continue;
        if (!--state_.quantities[i]) {
            const unsigned last = --state_.goods_count;
            state_.goods[i] = state_.goods[last];
            state_.quantities[i] = state_.quantities[last];
            state_.goods[last] = state_.quantities[last] = 0;
            forgetWear(key);
        }
        ++mutation_serial_;
        return true;
    }
    return false;
}

durability::Wear ProgressionState::wear(ItemKind kind,uint32_t id) const {
    const uint32_t key=inventoryKey(kind,id);
    for(unsigned i=0;i<state_.worn_count;++i)if(state_.worn[i].item==key)return state_.worn[i].wear;
    return durability::fresh(durabilityKind(kind),id);
}

durability::State ProgressionState::wearState(ItemKind kind,uint32_t id) const {
    return id ? durability::state(durabilityKind(kind),id,wear(kind,id)) : durability::State::Intact;
}

bool ProgressionState::setWear(ItemKind kind,uint32_t id,durability::Wear now) {
    const uint32_t key=inventoryKey(kind,id);const auto k=durabilityKind(kind);
    const auto before=wear(kind,id);
    if(now.points>=durability::max(k,id) && !now.uses)forgetWear(key);
    else {
        unsigned i=0;
        while(i<state_.worn_count && state_.worn[i].item!=key)++i;
        if(i==state_.worn_count) {
            if(i<kMaxWorn)++state_.worn_count;
            else {
                // Full: the item that misses the least gives way.
                const auto missing=[&](const Snapshot::Worn& w) {
                    return int(durability::max(durabilityKind(ItemKind((w.item>>28)-1)),w.item&0x0fffffffu))-int(w.wear.points);
                };
                i=0;for(unsigned n=1;n<kMaxWorn;++n)if(missing(state_.worn[n])<missing(state_.worn[i]))i=n;
            }
        }
        state_.worn[i].item=key;state_.worn[i].wear=now;
    }
    // The use counter alone is no reason to write the save or to show the menus anew.
    if(now.points==before.points)return false;
    ++mutation_serial_;return true;
}

void ProgressionState::forgetWear(uint32_t key) {
    for(unsigned i=0;i<state_.worn_count;++i)if(state_.worn[i].item==key) {
        state_.worn[i]=state_.worn[--state_.worn_count];state_.worn[state_.worn_count]={};return;
    }
}

bool ProgressionState::wearWeapon(uint32_t id,bool twice) {
    if(!id || id/100*100==durability::kBareHands || !owns(ItemKind::Weapon,id))return false;
    const auto before=wearState(ItemKind::Weapon,id);
    auto w=wear(ItemKind::Weapon,id);
    durability::use(w,durability::Kind::Weapon,id,twice?2:1,wearBonus());
    setWear(ItemKind::Weapon,id,w);
    return wearState(ItemKind::Weapon,id)!=before;
}

bool ProgressionState::wearArmor() {
    bool changed=false;
    for(unsigned slot=0;slot<4;++slot) {
        const uint32_t id=state_.armor[slot];
        if(!id || !owns(ItemKind::Protector,id))continue;
        const auto before=wearState(ItemKind::Protector,id);
        auto w=wear(ItemKind::Protector,id);
        durability::use(w,durability::Kind::Armour,id,1,wearBonus());
        setWear(ItemKind::Protector,id,w);
        changed|=wearState(ItemKind::Protector,id)!=before;
    }
    return changed;
}

int ProgressionState::wearBonus() const {
    int bonus=0;
    for(uint32_t ring:state_.rings)if(ring==durability::kThriftyRing)bonus+=durability::kThriftyUses;
    return bonus;
}

bool ProgressionState::changeWear(ItemKind kind,uint32_t id,int delta) {
    if(!id || !owns(kind,id) || (kind==ItemKind::Weapon && id/100*100==durability::kBareHands))return false;
    const auto before=wearState(kind,id);
    auto w=wear(kind,id);
    durability::change(w,durabilityKind(kind),id,delta);
    setWear(kind,id,w);
    return wearState(kind,id)!=before;
}

void ProgressionState::changeEquipmentWear(int delta,bool right_hand_only) {
    for(unsigned slot=0;slot<8;++slot) {
        const auto kind=slot<4?ItemKind::Weapon:ItemKind::Protector;
        const uint32_t id=right_hand_only?(slot?0:weapon()):equipped(EquipmentSlot(slot));
        bool seen=!id;
        // Copies share one record: once is enough.
        for(unsigned before=slot<4?0:4;before<slot && !right_hand_only;++before)seen|=equipped(EquipmentSlot(before))==id;
        if(seen)continue;
        const auto* row=durability::row(durabilityKind(kind),id);
        if(delta<0 && slot<4 && row && row->flags&durability_source::kNoRepair)continue;
        changeWear(kind,id,delta);
    }
}

bool ProgressionState::repair(ItemKind kind,uint32_t id) {
    const int32_t price=repairPrice(kind,id);
    if(!price || !spendSouls(uint32_t(price)))return false;
    forgetWear(inventoryKey(kind,id));++mutation_serial_;
    return true;
}

ProgressionState::DeathResult ProgressionState::resolveDeath(Vec3 ground,bool petrified) {
    // EquipParamAccessory126 -> SpEffect2130/state159. The original solo death
    // skips UpDateBloodMark: retain current resources/form AND the previous stain.
    // The rare ring 127 (SpEffect2131/state160) does the same; worn together, 126 breaks first (native 0x401DD0,
    // 0x362160). A petrified death passes 126 by, which stays whole, and leaves the curse behind (SpEffect 71,
    // common event 750 -> flag 751) unless 127 breaks: it lifts the curse at every death.
    // Only the worn copy breaks. Do not equip a spare from the inventory.
    for (const uint32_t ring : {126u, 127u}) for (unsigned slot = 0; slot < 2; ++slot) {
        if (state_.rings[slot] != ring || (petrified && ring == 126)) continue;
        if (loseItem(ItemKind::Accessory, ring)) {
            state_.rings[slot] = 0;
            if (ring == 127) setFlag(bonfire_source::kCurseFlag, false);
            return DeathResult::Sacrifice;
        }
        // Restore/equip reject an unowned ring; never grant protection for one.
        return DeathResult::Rejected;
    }
    if (!loseSouls(ground)) return DeathResult::Rejected;
    if (petrified) setFlag(bonfire_source::kCurseFlag);
    return DeathResult::Bloodstain;
}

static bool onAMap(const Vec3& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::fabs(p.x)<=10000 && std::fabs(p.y)<=10000 &&
        std::fabs(p.z)<=10000;
}
bool ProgressionState::loseSouls(Vec3 ground) {
    if (!onAMap(ground)) return false;
    state_.recovery_map = state_.current_map;
    state_.recovery = {state_.souls, ground, state_.humanity};
    state_.souls = state_.humanity = 0;
    state_.human = false;
    ++mutation_serial_;
    return true;
}

bool ProgressionState::moveRecovery(Vec3 ground) {
    if(!hasRecovery() || !onAMap(ground))return false;
    state_.recovery.position=ground;++mutation_serial_;
    return true;
}
bool ProgressionState::moveEnemyLoot(uint8_t index,Vec3 ground) {
    if(index>=state_.loot_count || !onAMap(ground))return false;
    state_.loot[index].position=ground;++mutation_serial_;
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
    if (!put(id, amount)) return false;
    if (id == kLordvessel) setFlag(kLordvesselTaken);
    return true;
}

bool ProgressionState::put(uint32_t id, uint32_t amount) {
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
    if(const auto* found=(id>>28)==1u?bow_source::ammo(id&0x0FFFFFFFu):nullptr)chooseOwnedAmmo(found->kind);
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
            forgetWear(id);
        }
        ++mutation_serial_;
        return true;
    }
    return false;
}

namespace {
bool upgradeTo(uint32_t key,uint32_t next_id,UpgradeOption* out) {
    const uint32_t kind=key>>28;
    if(kind!=1 && kind!=2)return false;
    UpgradeOption options[kMaxUpgradeOptions];
    const unsigned n=upgradeOptions(kind==1?EquipmentKind::Weapon:EquipmentKind::Protector,key&0x0fffffffu,options,kMaxUpgradeOptions);
    for(unsigned i=0;i<n && i<kMaxUpgradeOptions;++i)if(options[i].next_id==next_id){*out=options[i];return true;}
    return false;
}
}

ProgressionState::ImproveResult ProgressionState::canImprove(uint32_t key,uint32_t next_id) const {
    UpgradeOption option;
    if(!quantity(key) || !upgradeTo(key,next_id,&option))return ImproveResult::Unknown;
    bool frees=quantity(key)==1;
    for(unsigned i=0;i<option.cost.material_count;++i) {
        const auto& m=option.cost.materials[i];
        const uint32_t held=quantity(m.goods);
        if(held<m.count)return ImproveResult::Materials;
        frees|=held==m.count;
    }
    if(option.cost.souls>state_.souls)return ImproveResult::Souls;
    if(!frees && state_.goods_count==kMaxGoods && !quantity((key&0xf0000000u)|next_id))return ImproveResult::Capacity;
    return ImproveResult::Ready;
}

ProgressionState::ImproveResult ProgressionState::improveEquipment(uint32_t key,uint32_t next_id) {
    const auto result=canImprove(key,next_id);
    if(result!=ImproveResult::Ready)return result;
    UpgradeOption option;
    upgradeTo(key,next_id,&option);
    const ItemKind kind=ItemKind((key>>28)-1);
    for(unsigned i=kind==ItemKind::Weapon?0:4,end=i+4;i<end;++i)
        if(uint32_t* worn=equippedField(i);*worn==(key&0x0fffffffu)){*worn=next_id;break;}
    for(unsigned i=0;i<option.cost.material_count;++i)
        for(unsigned n=0;n<option.cost.materials[i].count;++n)loseItem(ItemKind::Goods,option.cost.materials[i].goods);
    const auto worn=wear(kind,key&0x0fffffffu);
    loseItem(kind,key&0x0fffffffu);
    add(inventoryKey(kind,next_id),1);
    // The better item is as worn as the one it was made of (its maximum may be another).
    if(auto now=wear(kind,next_id);worn.points<now.points)setWear(kind,next_id,worn);
    state_.souls-=option.cost.souls;++mutation_serial_;
    return ImproveResult::Improved;
}

unsigned ProgressionState::usedSpellSlots() const {
    unsigned n=0;
    for(unsigned i=0;i<state_.spell_count;++i)if(const auto* m=magic_source::spell(state_.spells[i]))n+=m->slots;
    return n;
}

bool ProgressionState::attuneSpells(const uint32_t* spells, unsigned count) {
    if(count>kMaxSpells || (count && !spells))return false;
    unsigned slots=0;
    for(unsigned i=0;i<count;++i) {
        const auto* m=magic_source::spell(spells[i]);
        if(!m || !has(spells[i]) || state_.stats.get(Attribute::Intelligence)<m->intelligence ||
           state_.stats.get(Attribute::Faith)<m->faith)return false;
        for(unsigned j=0;j<i;++j)if(spells[j]==spells[i])return false;
        slots+=m->slots;
    }
    if(slots>attunementSlots())return false;
    state_.spell_count=uint8_t(count);
    for(unsigned i=0;i<kMaxSpells;++i) {
        state_.spells[i]=i<count?spells[i]:0;
        state_.spell_uses[i]=i<count?magic_source::spell(spells[i])->uses:0;state_.spell_units[i]=0;
    }
    state_.active_spell=0;++mutation_serial_;
    return true;
}

unsigned ProgressionState::attunementSlots() const { return state_.stats.attunementSlots()+equippedAttunementSlots(*this); }

void ProgressionState::trimSpells() {
    unsigned slots=0,n=0;
    while(n<state_.spell_count && slots+magic_source::spell(state_.spells[n])->slots<=attunementSlots())
        slots+=magic_source::spell(state_.spells[n++])->slots;
    if(n==state_.spell_count)return;
    for(unsigned i=n;i<state_.spell_count;++i)state_.spells[i]=state_.spell_uses[i]=state_.spell_units[i]=0;
    state_.spell_count=uint8_t(n);
    if(state_.active_spell>=n)state_.active_spell=0;
    ++mutation_serial_;
}

unsigned ProgressionState::knownSpells(uint32_t* out,unsigned capacity) const {
    unsigned n=0;
    for(uint32_t i=0;i<state_.goods_count;++i) {
        const uint32_t key=state_.goods[i];
        if(key>>28 || !magic_source::spell(key))continue;
        if(out && n<capacity)out[n]=key;
        ++n;
    }
    return n;
}

ProgressionState::AttuneResult ProgressionState::toggleSpell(uint32_t spell) {
    const auto* m=magic_source::spell(spell);
    if(!m || !has(spell))return AttuneResult::Unknown;
    uint32_t list[kMaxSpells];unsigned n=0;
    const uint32_t selected=selectedSpell();
    bool attuned=false;
    for(unsigned i=0;i<state_.spell_count;++i)
        if(state_.spells[i]==spell)attuned=true;
        else list[n++]=state_.spells[i];
    if(!attuned) {
        if(state_.stats.get(Attribute::Intelligence)<m->intelligence || state_.stats.get(Attribute::Faith)<m->faith)
            return AttuneResult::Stats;
        if(n==kMaxSpells || usedSpellSlots()+m->slots>attunementSlots())return AttuneResult::Slots;
        list[n++]=spell;
    }
    if(!attuneSpells(list,n))return AttuneResult::Stats;   // an attuned spell the player no longer meets
    for(unsigned i=0;i<n;++i)if(list[i]==selected)selectSpell(i);
    return attuned?AttuneResult::Removed:AttuneResult::Attuned;
}

void ProgressionState::refillSpells() {
    for(unsigned i=0;i<state_.spell_count;++i) {
        const uint16_t full=magic_source::spell(state_.spells[i])->uses;
        if(state_.spell_uses[i]!=full || state_.spell_units[i]){state_.spell_uses[i]=full;state_.spell_units[i]=0;++mutation_serial_;}
    }
}

bool ProgressionState::selectSpell(unsigned i) {
    if(i>=state_.spell_count)return false;
    if(state_.active_spell!=i){state_.active_spell=uint8_t(i);++mutation_serial_;}
    return true;
}

bool ProgressionState::cycleSpell() {
    if(state_.spell_count<2)return false;
    return selectSpell((state_.active_spell+1u)%state_.spell_count);
}

bool ProgressionState::consumeSpellUse() {
    const unsigned i=state_.active_spell,cost=castCost();
    if(i>=state_.spell_count || spellUnits(i)<cost)return false;
    const unsigned left=spellUnits(i)-cost;
    state_.spell_uses[i]=uint16_t(left/loadout_source::kUseUnits);state_.spell_units[i]=uint8_t(left%loadout_source::kUseUnits);
    ++mutation_serial_;
    return true;
}
// Native 0x2D94A0: states 194 and 203 on the caster, both together as neither.
unsigned ProgressionState::castCost() const {
    const bool cheap=state_.rings[0]==loadout_source::kManyCastsRing || state_.rings[1]==loadout_source::kManyCastsRing;
    const bool dear=weapon()==loadout_source::kDearCatalyst || shield()==loadout_source::kDearCatalyst;
    return cheap==dear?loadout_source::kCastCost:cheap?loadout_source::kCheapCastCost:loadout_source::kDearCastCost;
}
unsigned ProgressionState::spellUnits(unsigned i) const {
    return state_.spell_uses[i]*unsigned(loadout_source::kUseUnits)+state_.spell_units[i];
}
uint16_t ProgressionState::spellMaximum(uint32_t spell) const {
    const auto* m=magic_source::spell(spell);
    return m?uint16_t(m->uses*unsigned(loadout_source::kUseUnits)/castCost()):uint16_t(0);
}

bool ProgressionState::joinCovenant(unsigned covenant) {
    if(covenant>=kCovenants)return false;
    learnCovenant(covenant);
    if(state_.covenant!=covenant){state_.covenant=uint8_t(covenant);++mutation_serial_;}
    return true;
}
void ProgressionState::learnCovenant(unsigned covenant) {
    if(!covenant || covenant>=kCovenants || covenantKnown(covenant))return;
    state_.covenants_known=uint16_t(state_.covenants_known|1u<<covenant);++mutation_serial_;
}
bool ProgressionState::setDevotion(unsigned covenant,unsigned points) {
    if(covenant<kFirstDevoted || covenant>=kCovenants)return false;
    uint8_t& p=state_.devotion[covenant-kFirstDevoted];
    if(points>kMaxDevotion)points=kMaxDevotion;
    if(p!=points){p=uint8_t(points);++mutation_serial_;}
    return true;
}
void ProgressionState::betrayCovenant() { setDevotion(state_.covenant,devotion(state_.covenant)/2); }
bool ProgressionState::spendSouls(uint32_t amount) {
    if(amount>state_.souls)return false;
    if(amount){state_.souls-=amount;++mutation_serial_;}
    return true;
}
bool ProgressionState::loseHumanity(uint32_t amount) {
    if(amount>state_.humanity)return false;
    if(amount){state_.humanity-=amount;++mutation_serial_;}
    return true;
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

bool ProgressionState::lotDue(uint32_t lot_id) const {
    for(const auto* row=item_catalog::lot(lot_id);row;row=item_catalog::lot(++lot_id))
        for(unsigned i=0;i<row->count;++i) {
            const auto& slot=item_catalog::slot(*row,i);
            const uint32_t taken=slot.flag?slot.flag:row->flag;
            if(slot.key && (!taken || !flag(taken)))return true;
        }
    return false;
}

ProgressionState::LotResult ProgressionState::awardCatalogLot(uint32_t lot_id,LotItems* awarded) {
    const auto* row=item_catalog::lot(lot_id);
    if(!row)return LotResult::UnknownLot;
    const Snapshot before=state_;const uint32_t serial_before=mutation_serial_;
    LotItems given;uint32_t taken[LotItems::kMax];
    // Native 0x3F5910: the lot's row and every consecutive id after it, each giving one slot by weight. A slot already
    // taken has no weight; all rows are drawn before the first flag is set, so rows that share one all count.
    for(;row;row=item_catalog::lot(++lot_id)) {
        const auto mark=[&](const dsf::ItemLotSlot& slot) { return slot.flag?slot.flag:row->flag; };
        const auto weight=[&](unsigned i)->uint32_t {
            const auto& slot=item_catalog::slot(*row,i);
            return mark(slot) && flag(mark(slot)) ? 0 : lotWeight(slot.weight,slot.luck?itemDiscovery():1.f);
        };
        uint32_t total=0;unsigned open=0,pick=0;
        for(unsigned i=0;i<row->count;++i)if(const uint32_t w=weight(i))total+=w,++open,pick=i;
        if(!open)continue;
        if(open>1) {
            uint32_t roll=rollLoot(total);
            for(pick=0;roll>=weight(pick);++pick)roll-=weight(pick);
        }
        const auto& slot=item_catalog::slot(*row,pick);
        if(!slot.key || !slot.count || given.count==LotItems::kMax)continue;
        taken[given.count]=mark(slot);
        given.items[given.count++]={slot.key,slot.count};
    }
    for(unsigned i=0;i<given.count;++i)
        if(!add(given.items[i].key,given.items[i].count) || (taken[i] && !setFlag(taken[i]))) {
            state_=before;mutation_serial_=serial_before;  // the draws too: a retry rolls the same values
            return LotResult::Capacity;
        }
    if(state_.loot_rng!=before.loot_rng)++mutation_serial_;  // the spent draws are saved state
    if(awarded)*awarded=given;
    return given.count ? LotResult::Awarded : LotResult::AlreadyAwarded;
}

ProgressionState::LotResult ProgressionState::awardLot(uint32_t lot_id,LotItems* awarded) {
    if(awarded)awarded->count=0;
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
    if (!view.row) return awardCatalogLot(lot_id,awarded);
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
                if (awarded) awarded->count = 0;
                return LotResult::Capacity;
            }
            if (awarded && awarded->count < LotItems::kMax)
                awarded->items[awarded->count++] = {inventoryKey(ItemKind(uint8_t(item.category)), item.item), uint32_t(item.count)};
        }
    }
    for (unsigned i = 0; i < due_count; ++i) {
        if (due[i].row->flag && !setFlag(due[i].row->flag)) {
            state_ = before;
            mutation_serial_ = serial_before;
            if (awarded) awarded->count = 0;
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

namespace {
constexpr unsigned kWorldFlags=sizeof(world_flag_source::kFlags)/sizeof(world_flag_source::kFlags[0]);
// The kills an envelope holds in their first place, the most an older one has; envelope22 appends the others at its end.
constexpr uint16_t kFirstDefeats=128;
constexpr bool worldFlagsAscend() {
    for(unsigned i=1;i<kWorldFlags;++i)if(world_flag_source::kFlags[i-1]>=world_flag_source::kFlags[i])return false;
    return true;
}
constexpr unsigned worldFlagWords() {  // ids of one saved word: id/32
    unsigned n=0;
    for(unsigned i=0;i<kWorldFlags;++i)n+=!i || world_flag_source::kFlags[i-1]/32!=world_flag_source::kFlags[i]/32;
    return n;
}
static_assert(worldFlagsAscend(),"world_flag_table.h is searched");
static_assert(4864+4*(ProgressionState::kMaxFlags-384)+8*(ProgressionState::kMaxGoods-64)+2+8*worldFlagWords()+2+4*(ProgressionState::kMaxDefeatedEnemies-kFirstDefeats)+2+7*ProgressionState::kMaxWorn<=AsylumSaveCodec::kMaxEncodedBytes,"raise kMaxEncodedBytes");
int worldFlag(uint32_t id) {
    const uint32_t* end=world_flag_source::kFlags+kWorldFlags;
    const uint32_t* at=std::lower_bound(world_flag_source::kFlags,end,id);
    return at!=end && *at==id ? int(at-world_flag_source::kFlags) : -1;
}
// The table of world flags grows (v20: the item lots, then the characters): an older save lists what are bits now.
void listedFlagsToBits(ProgressionState::Snapshot* s) {
    uint16_t kept=0;
    for(uint16_t i=0;i<s->flags_count;++i) {
        const int k=worldFlag(s->flags[i]);
        if(k<0)s->flags[kept++]=s->flags[i];
        else s->world_flags[k>>3]=uint8_t(s->world_flags[k>>3]|1u<<(k&7));
    }
    for(uint16_t i=kept;i<s->flags_count;++i)s->flags[i]=0;
    s->flags_count=kept;
}
bool savedFlag(const ProgressionState::Snapshot& s,uint32_t id) {
    if(!id)return false;
    const int k=worldFlag(id);
    if(k>=0 && (s.world_flags[k>>3]>>(k&7))&1)return true;
    for(uint16_t i=0;i<s.flags_count;++i)if(s.flags[i]==id)return true;
    return false;
}
// People of the Burg and Firelink whom the player provoked. The events 11010510 and 11020510 set the flag of the quarrel
// and then their own; at the next load the first without the second means that the person was provoked elsewhere, and
// DisableCharacter hides this one until absolution. Before envelope 23 nothing kept the events' own flags of these two
// maps (envelopes 20 to 22 did keep those of the others): such a save gets the one of the place where the person was.
struct Quarrel { uint16_t flag, place; uint32_t own; };
constexpr Quarrel kQuarrels[]={
    {1096,0,11020510},{1114,0,11020511},                  // m10_02 6031, 6041
    {1176,0,11020501},{1213,0,11020501},{1223,0,11020501},// m10_02 6070, 6090, 6100: one event for the whole party
    {1179,0,11010501},{1195,0,11020503},{1197,0,11020502},// m10_01 6072, m10_02 6080 in two states
    {1253,0,11020516},{1314,0,11020517},                  // m10_02 6131, 6181
    {1321,0,11010513},{1401,0,11010514},                  // m10_01 6190, 6230
    {1434,0,11020519},{1461,0,11020520},{1512,0,11020521},{1547,0,11020522}, // m10_02 6261, 6270, 6287, 6292
    {1574,1572,11020523},{1574,1577,11020523},{1574,0,11010516},             // m10_02 6301 while he is there, else m10_01 6300
    {1627,0,11020524},{1701,0,11010517}};                 // m10_02 6322, m10_01 6370
constexpr struct { uint16_t flag; uint32_t own; } kQuarrelsElsewhere[]={
    {1096,11500510},{1096,11700510},{1114,11010511},{1176,11310502},{1179,11310503},{1253,11000510},{1314,11600510},
    {1434,11000511},{1512,11400514},{1512,11410501},{1512,11500512},{1512,11510515},{1547,11320511},{1547,11700512},
    {1627,11300511},{1627,11310501}};
void keepQuarrels(ProgressionState::Snapshot* s) {
    for(const auto& q:kQuarrels) {
        if(!savedFlag(*s,q.flag) || (q.place && !savedFlag(*s,q.place)))continue;
        bool known=false;
        for(const auto& r:kQuarrels)known|=r.flag==q.flag && savedFlag(*s,r.own);
        for(const auto& r:kQuarrelsElsewhere)known|=r.flag==q.flag && savedFlag(*s,r.own);
        const int k=worldFlag(q.own);
        if(!known && k>=0)s->world_flags[k>>3]=uint8_t(s->world_flags[k>>3]|1u<<(k&7));
    }
}
// What only older saves need, once their fields are in place.
void bringUpToDate(ProgressionState::Snapshot* s) {
    listedFlagsToBits(s);
    if(s->version<24)keepQuarrels(s);
    if(s->version<25){s->worn_count=0;for(auto& w:s->worn)w={};}
    s->version=25;
}
}

bool ProgressionState::flag(uint32_t id) const {
    const int world=worldFlag(id);
    if(world>=0)return (state_.world_flags[world>>3]>>(world&7))&1;
    for (uint16_t i = 0; i < state_.flags_count; ++i)
        if (state_.flags[i] == id) return true;
    return false;
}

bool ProgressionState::setFlag(uint32_t id, bool enabled) {
    if (!id) return false;
    const int world=worldFlag(id);
    if(world>=0) {
        uint8_t& bits=state_.world_flags[world>>3];
        const uint8_t next=uint8_t(enabled ? bits|1u<<(world&7) : bits&~(1u<<(world&7)));
        if(next!=bits){bits=next;++mutation_serial_;}
        return true;
    }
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
        default: {
            if(!world_maps::sceneName(map_id))return nullptr;
            auto* last=state_.last_props;
            unsigned at=0;
            while(at+1<kLastPropMaps && last[at].map!=map_id)++at;
            Snapshot::LastProps mine=last[at];
            if(mine.map!=map_id || mine.hash!=table_hash){mine={};mine.map=map_id;mine.hash=table_hash;++mutation_serial_;}
            for(;at;--at)last[at]=last[at-1];
            last[0]=mine;
            if(bytes)*bytes=kLastPropBytes;
            return last[0].bits;
        }
    }
    if(state_.broken_hash[slot]!=table_hash) {
        std::memset(bits,0,size);state_.broken_hash[slot]=table_hash;++mutation_serial_;
    }
    if(bytes)*bytes=size;
    return bits;
}

bool ProgressionState::restore(const Snapshot& s) {
    if (s.magic != 0x33524750 || s.version < 3 || s.version > 25 || s.goods_count > kMaxGoods || s.flags_count > kMaxSavedFlags ||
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
        for(uint16_t i=0;i<s.defeated_count;++i) {
            if(!compiledSouls(s.defeated[i]) && !(s.version>=19 && map_encounter::savedKey(s.defeated[i])))return false;
            for(uint16_t j=0;j<i;++j)if(s.defeated[j]==s.defeated[i])return false;
        }
        auto owned=[&](uint32_t id){for(uint16_t i=0;i<s.goods_count;++i)if(s.goods[i]==inventoryKey(ItemKind::Weapon,id))return true;return false;};
        const auto* weapon=supportedEquipment(s.weapon);const auto* shield=supportedEquipment(s.shield);
        const bool right_catalyst=magic_source::catalyst(s.weapon),left_catalyst=magic_source::catalyst(s.shield);
        if((s.weapon && ((!right_catalyst && (!weapon || weapon->left)) || !owned(s.weapon))) ||
           (s.shield && ((!left_catalyst && (!shield || !leftHandItem(shield))) || !owned(s.shield))) ||
           (s.version<14 && s.consumable!=201 && (s.version<6 ? s.consumable!=player_source::kSoulGoods :
                                  (!player_source::resourceItem(s.consumable) && !bomb_source::item(s.consumable))))) return false;
    }
    if (s.version >= 5) {
        if (!s.loot_rng || s.loot_count > kMaxSavedEnemyLoot ||
            (s.loot_count>kMaxEnemyLoot && generalLootCount(s)>kMaxEnemyLoot)) return false;
        for (uint8_t i = 0; i < s.loot_count; ++i) {
            const auto& drop = s.loot[i];
            const asylum_source::EnemyLootRow* row = nullptr;
            const auto* slot = lootSource(drop, &row, kRosterLootStart);
            // A drop of a roster enemy is checked against its lot when collected: its map may not be
            // loaded, and reconverted data must not make the save unreadable. Its owner need not be a recorded
            // death: a script can make a character who left leave its belongings (2004[37]).
            const bool roster = !slot && s.version>=19 && map_encounter::savedKey(drop.entity) &&
                                drop.key && drop.count && drop.count<=99;
            if (!validLootPoint(drop.position) || (!slot && !roster)) return false;
            if (slot) {
                bool defeated = savedFlag(s,compiledDefeatFlag(drop.entity));
                for (uint16_t k = 0; k < s.defeated_count; ++k) defeated |= s.defeated[k] == drop.entity;
                if (!defeated || savedFlag(s,row->flag) || savedFlag(s,slot->flag)) return false;
            }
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
        for(uint8_t i=0;i<(s.version>=19?kBonfireCount:s.version>=16?5:s.version>=11?4:s.version>=9?kLegacyBonfireCount:2);++i)
            if(unsigned(s.kindling[i])+world_maps::bonfires[i].initial_level>bonfire_source::kMaxLevel ||
               (s.kindling[i] && !lit(world_maps::bonfires[i].object)))return false;
    }
    if(s.version>=8)for(unsigned k=0;k<(s.version>=23?bow_source::kAmmoKinds:1);++k) {
        const auto* a=bow_source::ammo(k?s.other_ammo[k-1]:s.ammo);
        if(!a || unsigned(a->kind)!=k)return false;
    }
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
            const auto* e=supportedEquipment(hands[i]);
            // A catalyst goes in either hand, as in equip().
            if(!magic_source::catalyst(hands[i]) && (!e || (i>=2 ? !leftHandItem(e) : e->left)))return false;
            unsigned refs=0;for(auto id:hands)refs+=id==hands[i];
            if(refs>quantity(ItemKind::Weapon,hands[i]))return false;
        }
        for(unsigned i=0;i<4;++i)if(s.armor[i]) {
            const auto* a=supportedArmor(s.armor[i]);
            if(!a || a->slot!=i+4 || !quantity(ItemKind::Protector,s.armor[i]))return false;
        }
        for(auto id:s.rings)if(id) {
            if(!loadout_source::ring(id) || !quantity(ItemKind::Accessory,id))return false;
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
    if(s.version>=25) {
        if(s.worn_count>kMaxWorn)return false;
        for(unsigned i=0;i<s.worn_count;++i) {
            const auto& w=s.worn[i];const uint32_t kind=w.item>>28,id=w.item&0x0fffffffu;
            if(kind!=1 && kind!=2)return false;
            if(w.wear.points>durability::max(durabilityKind(ItemKind(kind-1)),id))return false;
            bool held=false;
            for(unsigned k=0;k<s.goods_count;++k)held|=s.goods[k]==w.item;
            for(unsigned k=0;k<i;++k)held&=s.worn[k].item!=w.item;
            if(!held)return false;
        }
    }
    if(s.version>=21) {
        if(s.covenant>=kCovenants || s.covenants_known>>kCovenants)return false;
        for(const uint8_t p:s.devotion)if(p>kMaxDevotion)return false;
    }
    if(s.version>=18) {
        if(s.spell_count>kMaxSpells || (s.spell_count ? s.active_spell>=s.spell_count : s.active_spell!=0))return false;
        for(unsigned i=0;i<kMaxSpells;++i) {
            if(i>=s.spell_count){if(s.spells[i] || s.spell_uses[i] || s.spell_units[i])return false;continue;}
            const auto* m=magic_source::spell(s.spells[i]);
            if(!m || s.spell_units[i]>=loadout_source::kUseUnits || s.spell_uses[i]>m->uses ||
               (s.spell_units[i] && s.spell_uses[i]==m->uses))return false;
            for(unsigned j=0;j<i;++j)if(s.spells[j]==s.spells[i])return false;
        }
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
    if(s.version<18){state_.spell_count=state_.active_spell=0;for(auto& x:state_.spells)x=0;for(auto& x:state_.spell_uses)x=0;for(auto& x:state_.spell_units)x=0;}
    if(s.version<19)for(unsigned i=5;i<kBonfireCount;++i)state_.kindling[i]=0;
    if(s.version<21){state_.covenant=0;state_.covenants_known=0;for(auto& x:state_.devotion)x=0;}
    if(s.version<22)for(auto& x:state_.last_props)x={};
    if(s.version<23)for(unsigned k=0;k+1<bow_source::kAmmoKinds;++k)state_.other_ammo[k]=bow_source::kFirstAmmo[k+1];
    bringUpToDate(&state_);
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
    return data.player_health>0 || PlayerEffects::clean(data.player_effects);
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
    payload.u16(ProgressionState::Snapshot{}.version); // every snapshot is written in the newest layout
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
    const uint16_t defeats=s.version>=4 ? s.defeated_count : 0,first_defeats=std::min(defeats,kFirstDefeats);
    payload.u8(uint8_t(first_defeats));
    for(uint16_t i=0;i<first_defeats;++i)payload.u32(s.defeated[i]);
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
    // v9 appends only the newly supported bonfires (Burg; envelope15 adds the Parish, envelope18 the
    // kindled ones of the other maps). Never reinterpret the legacy slots. The wire identity is source
    // map/object, not actor/residency order.
    auto kindled=[&](unsigned i)->uint8_t { return s.version>=(i==3?11:i==4?16:19)?s.kindling[i]:0; };
    uint8_t bonfires=2;
    for(unsigned i=5;i<ProgressionState::kBonfireCount;++i)bonfires+=kindled(i)!=0;
    payload.u8(bonfires);
    for(unsigned i=ProgressionState::kLegacyBonfireCount;i<ProgressionState::kBonfireCount;++i)
        if(i<5 || kindled(i)) {
            const auto& b=world_maps::bonfires[i];
            payload.u32(b.map);payload.u32(b.object);payload.u8(kindled(i));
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
    const auto writeAilment=[&](const PlayerEffects::Ailment& a) {
        payload.u16(a.capacity);payload.u16(a.tolerance);payload.f32(a.carry);payload.f32(a.remaining);
        payload.f32(a.tick_wait);payload.u32(a.effect);payload.u8(a.expiring?1:0);
    };
    writeAilment(data.player_effects.ailments[ailment_source::kPoison]);payload.f32(data.player_health);
    payload.u16(s.version>=15?s.face:0);
    // Envelope16 appends the broken-prop bitsets, each map's table hash first.
    for(unsigned i=0;i<3;++i)payload.u32(s.version>=17?s.broken_hash[i]:0);
    for(unsigned i=0;i<sizeof(s.broken_m10_01);++i)payload.u8(s.version>=17?s.broken_m10_01[i]:0);
    for(unsigned i=0;i<sizeof(s.broken_m18_01);++i)payload.u8(s.version>=17?s.broken_m18_01[i]:0);
    for(unsigned i=0;i<sizeof(s.broken_m10_02);++i)payload.u8(s.version>=17?s.broken_m10_02[i]:0);
    // Envelope17 appends the attuned spells: count, selection, then id + remaining uses per spell, the units of a use
    // that is not whole in the top two bits.
    const uint8_t spells=s.version>=18?s.spell_count:0;
    payload.u8(spells);payload.u8(spells?s.active_spell:0);
    for(unsigned i=0;i<spells;++i){payload.u32(s.spells[i]);payload.u16(uint16_t(s.spell_uses[i]|s.spell_units[i]<<14));}
    // Envelope18 also appends the map scripts' flags by id: words of 32 ids (id/32, bits), empty ones left out.
    const auto worldWords=[&](auto each) {
        for(unsigned i=0;i<kWorldFlags;) {
            const uint32_t word=world_flag_source::kFlags[i]/32;uint32_t bits=0;
            for(;i<kWorldFlags && world_flag_source::kFlags[i]/32==word;++i)
                if((s.world_flags[i>>3]>>(i&7))&1)bits|=1u<<(world_flag_source::kFlags[i]%32);
            if(bits)each(word,bits);
        }
    };
    uint16_t words=0;
    if(s.version>=19)worldWords([&](uint32_t,uint32_t){++words;});
    payload.u16(words);
    if(words)worldWords([&](uint32_t word,uint32_t bits){payload.u32(word);payload.u32(bits);});
    // Envelope20: the covenants.
    payload.u8(s.version>=21?s.covenant:0);payload.u16(s.version>=21?s.covenants_known:0);
    for(unsigned i=0;i<sizeof(s.devotion);++i)payload.u8(s.version>=21?s.devotion[i]:0);
    // Envelope21: toxic, bleed and curse as the poison above; the broken props of the maps entered last, empty bitsets left out.
    for(unsigned k=ailment_source::kToxic;k<ailment_source::kKinds;++k)writeAilment(data.player_effects.ailments[k]);
    const auto used=[&](const ProgressionState::Snapshot::LastProps& p) {
        if(s.version<22 || !p.map)return false;
        for(const uint8_t b:p.bits)if(b)return true;
        return false;
    };
    unsigned maps=0;
    for(const auto& p:s.last_props)maps+=used(p);
    payload.u8(uint8_t(maps));
    for(const auto& p:s.last_props)if(used(p)){payload.u32(p.map);payload.u32(p.hash);for(const uint8_t b:p.bits)payload.u8(b);}
    // Envelope22: the chosen great arrow and bolt, the kills beyond the first ones.
    for(unsigned k=0;k+1<bow_source::kAmmoKinds;++k)payload.u32(s.version>=23?s.other_ammo[k]:bow_source::kFirstAmmo[k+1]);
    payload.u16(uint16_t(defeats-first_defeats));
    for(uint16_t i=first_defeats;i<defeats;++i)payload.u32(s.defeated[i]);
    // Envelope24: what use has worn.
    payload.u16(s.version>=25?s.worn_count:0);
    if(s.version>=25)for(unsigned i=0;i<s.worn_count;++i){const auto& w=s.worn[i];payload.u32(w.item);payload.u16(w.wear.points);payload.u8(w.wear.uses);}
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
        if (s.version != (version>=24?25:version>=23?24:version>=22?23:version>=21?22:version>=20?21:version>=19?20:version>=18?19:version>=17?18:version>=16?17:version>=15?16:version>=14?15:version>=13?14:version+2)) return false;
        s.souls = payload.u32();
        s.recovery.souls = payload.u32();
        s.recovery.position.x = payload.f32();
        s.recovery.position.y = payload.f32();
        s.recovery.position.z = payload.f32();
        const uint8_t initialized=payload.u8();if(initialized>1)return false;
        s.knight_initialized=initialized!=0;
        s.weapon=payload.u32();s.shield=payload.u32();s.consumable=payload.u32();
        s.defeated_count=payload.u8();
        if(s.defeated_count>kFirstDefeats)return false;
        for(uint16_t i=0;i<s.defeated_count;++i)s.defeated[i]=payload.u32();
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
        // Envelopes 9..14 carry the Burg slot only; 15 adds the Parish slot; 18 any kindled bonfire after them.
        constexpr unsigned kRows=ProgressionState::kBonfireCount-ProgressionState::kLegacyBonfireCount;
        if(version>=18 ? count<2 || count>kRows : count!=(version>=15?2u:1u))return false;
        bool seen[ProgressionState::kBonfireCount]{};
        for(unsigned n=0;n<count;++n) {
            const uint32_t map=payload.u32(),object=payload.u32();const uint8_t level=payload.u8();
            unsigned slot=ProgressionState::kLegacyBonfireCount;
            for(;slot<ProgressionState::kBonfireCount;++slot)
                if(world_maps::bonfires[slot].map==map && world_maps::bonfires[slot].object==object)break;
            if(slot==ProgressionState::kBonfireCount || seen[slot] || (version<18 && slot>=5))return false;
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
    const auto readAilment=[&](PlayerEffects::Ailment& a) {
        a.capacity=payload.u16();a.tolerance=payload.u16();a.carry=payload.f32();a.remaining=payload.f32();
        a.tick_wait=payload.f32();a.effect=payload.u32();
        const uint8_t expiring=payload.u8();a.expiring=expiring!=0;return expiring<=1;
    };
    if(version>=13) {
        if(!readAilment(candidate.player_effects.ailments[ailment_source::kPoison]))return false;
        candidate.player_health=payload.f32();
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
    if(version>=17) {
        s.spell_count=payload.u8();s.active_spell=payload.u8();
        if(s.spell_count>ProgressionState::kMaxSpells)return false;
        for(unsigned i=0;i<s.spell_count;++i){s.spells[i]=payload.u32();s.spell_uses[i]=payload.u16();s.spell_units[i]=uint8_t(s.spell_uses[i]>>14);s.spell_uses[i]&=0x3FFF;}
    }
    if(version>=18) {
        const unsigned words=payload.u16();uint32_t last=0;
        for(unsigned n=0;n<words && payload.ok;++n) {
            const uint32_t word=payload.u32(),bits=payload.u32();
            if((n && word<=last) || !bits || word>UINT32_MAX/32)return false;
            last=word;
            // An id this build's table no longer lists is read by no script: dropped.
            for(unsigned b=0;b<32;++b)if((bits>>b)&1) {
                const int k=worldFlag(word*32+b);
                if(k>=0)s.world_flags[k>>3]=uint8_t(s.world_flags[k>>3]|1u<<(k&7));
            }
        }
    }
    if(version>=20){s.covenant=payload.u8();s.covenants_known=payload.u16();for(auto& x:s.devotion)x=payload.u8();}
    if(version>=21) {
        for(unsigned k=ailment_source::kToxic;k<ailment_source::kKinds;++k)if(!readAilment(candidate.player_effects.ailments[k]))return false;
        const unsigned maps=payload.u8();
        if(maps>ProgressionState::kLastPropMaps)return false;
        for(unsigned i=0;i<maps;++i) {
            auto& p=s.last_props[i];
            p.map=payload.u32();p.hash=payload.u32();for(auto& b:p.bits)b=payload.u8();
            if(!p.map)return false;
        }
    }
    if(version>=22) {
        for(auto& id:s.other_ammo)id=payload.u32();
        const unsigned more=payload.u16();
        if(more && (s.defeated_count!=kFirstDefeats || more>ProgressionState::kMaxDefeatedEnemies-kFirstDefeats))return false;
        for(unsigned i=0;i<more;++i)s.defeated[s.defeated_count++]=payload.u32();
    }
    if(version>=24) {
        s.worn_count=payload.u16();
        if(s.worn_count>ProgressionState::kMaxWorn)return false;
        for(unsigned i=0;i<s.worn_count;++i){auto& w=s.worn[i];w.item=payload.u32();w.wear.points=payload.u16();w.wear.uses=payload.u8();}
    }
    if (!payload.ok || payload.at != payload.size || !validSaveState(candidate) || !validCheckpoint(candidate)) return false;
    // Legacy saves acquire the new fields in memory; no source file is rewritten by decode.
    bringUpToDate(&s);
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
// Reads a whole file of fewer than `capacity` bytes; 0 with errno set when it cannot.
uint32_t readSaveFile(const char* path, uint8_t* bytes, uint32_t capacity, const FileTrace* trace = nullptr) {
    const int fd = observeFile(trace, FileOperation::Open, 0, [&]{return ::open(path, O_RDONLY);});
    if (fd < 0) return 0;
    uint32_t count = 0;
    bool eof = false;
    int read_error=0;
    while (count < capacity) {
        const ssize_t n = observeFile(trace, FileOperation::Read, capacity - count,
                                     [&]{return ::read(fd, bytes + count, capacity - count);});
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { eof = n == 0;read_error=n<0?errno:0;break; }
        count += uint32_t(n);
    }
    const bool closed = observeFile(trace, FileOperation::Close, 0, [&]{return ::close(fd);}) == 0;
    const int close_error=closed?0:errno;
    if(read_error || !closed){errno=read_error?read_error:close_error;return 0;}
    if(!eof || !count){errno=EINVAL;return 0;}
    return count;
}
bool loadSaveFile(const char* path, AsylumSaveData* output, const FileTrace* trace = nullptr) {
    if (!path || !*path || !output) return false;
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes + 1];
    const uint32_t count = readSaveFile(path, bytes, sizeof(bytes), trace);
    if (!count) return false;
    if (!AsylumSaveCodec::decode(bytes, count, output)) {errno=EINVAL;return false;}
    return true;
}
// Only the header prefix: a newer envelope may have any size or checksum layout.
AsylumSaveCodec::SlotStatus checkVersion(const char* name, const FileTrace* trace) {
    using SlotStatus = AsylumSaveCodec::SlotStatus;
    const int fd = observeFile(trace, FileOperation::Open, 0, [&]{return ::open(name, O_RDONLY);});
    if (fd < 0) return errno == ENOENT ? SlotStatus::NoNewerVersion : SlotStatus::IoError;
    uint8_t prefix[6];
    uint32_t count = 0;
    int read_error = 0;
    while (count < sizeof(prefix)) {
        const ssize_t n = observeFile(trace, FileOperation::Read, uint32_t(sizeof(prefix) - count),
                                     [&]{return ::read(fd, prefix + count, sizeof(prefix) - count);});
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { read_error = n < 0 ? errno : 0; break; }
        count += uint32_t(n);
    }
    const bool closed = observeFile(trace, FileOperation::Close, 0, [&]{return ::close(fd);}) == 0;
    const int close_error = closed ? 0 : errno;
    if (read_error) { errno = read_error; return SlotStatus::IoError; }
    if (!closed) { errno = close_error; return SlotStatus::IoError; }
    SaveReader header{prefix, count};
    if (count == sizeof(prefix) && header.u32() == kAsylumSaveMagic && header.u16() > AsylumSaveCodec::kVersion) {
        errno = ENOTSUP;
        return SlotStatus::NewerVersion;
    }
    return SlotStatus::NoNewerVersion;
}
}

AsylumSaveCodec::SlotStatus AsylumSaveCodec::checkSlotVersion(const char* path, const FileTrace* trace) {
    if (!path || !*path) return SlotStatus::IoError;
    for (const char* suffix : {"", ".bak", ".tmp"}) {
        char name[256];
        const int length = std::snprintf(name, sizeof(name), "%s%s", path, suffix);
        if (length < 0 || size_t(length) >= sizeof(name)) return SlotStatus::IoError;
        const SlotStatus status = checkVersion(name, trace);
        if (status != SlotStatus::NoNewerVersion) return status;
    }
    return SlotStatus::NoNewerVersion;
}

bool AsylumSaveCodec::unknownDevelopmentFile(const char* path) {
    uint8_t bytes[kMaxEncodedBytes + 1];
    const uint32_t count = path && *path ? readSaveFile(path, bytes, sizeof(bytes)) : 0;
    SaveReader header{bytes, count};
    if (count < kSaveHeaderBytes || header.u32() != kAsylumSaveMagic || header.u16() != kDevelopmentVersion) return false;
    const uint32_t payload = header.u16(), checksum = header.u32();
    AsylumSaveData ignored;
    return payload == count - kSaveHeaderBytes && crc32(bytes + kSaveHeaderBytes, payload) == checksum && !decode(bytes, count, &ignored);
}

bool AsylumSaveCodec::loadPrimaryFile(const char* path, AsylumSaveData* output) {
    return loadSaveFile(path, output);
}

bool AsylumSaveCodec::loadFile(const char* path, AsylumSaveData* output) {
    // Never fall back to the .bak (or report a primary) of a slot that a newer build wrote.
    if (checkSlotVersion(path) != SlotStatus::NoNewerVersion) return false;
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
    case SaveStage::VersionGuard: return "newer_version_slot";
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
    // Before anything is truncated, removed or rotated: a slot holding a newer build's primary,
    // .bak or .tmp is left untouched (the .tmp open truncates, the rotation removes the .bak).
    errno=0;
    switch(checkSlotVersion(path,trace)) {
    case SlotStatus::NoNewerVersion: break;
    case SlotStatus::NewerVersion: return fail(SaveStage::VersionGuard,ENOTSUP);
    case SlotStatus::IoError: return fail(SaveStage::VersionGuard,errno?errno:EIO);
    }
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
        // Reuse readback: the fixed worker stack holds one snapshot here (save_worker_3ds.cpp).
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

bool BonfireController::revealed(uint32_t entity_id, const ProgressionState& state) {
    // Firelink's is out from the death of its keeper until their soul is back (EMEVD 11020105, 11020106).
    if (entity_id == 1021960 && state.flag(11020100) && !state.flag(11020101)) return false;
    for (const auto& b : world_maps::bonfires) if (b.object == entity_id) return !b.required || state.flag(b.required);
    return false;
}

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
    if (!revealed(entity_id, state)) return Result::InvalidBonfire;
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
    state.refillSpells();
    if(before.rested_bonfire!=state.state_.rested_bonfire || before.estus_capacity!=state.state_.estus_capacity)
        ++state.mutation_serial_;
    return already_lit ? Result::AlreadyRested : Result::Rested;
}

uint8_t ProgressionState::bonfireLevel(uint32_t entity) const {
    // EMEVD event 0 registers these two anew with initial_kindle_level=30, the most there is: the altar once its door is
    // open, Firelink's once its keeper has her soul back.
    if((entity==1801960 && flag(11800210)) || (entity==1021960 && flag(11020108)))return bonfire_source::kMaxLevel;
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
