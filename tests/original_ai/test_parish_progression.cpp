#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "gameplay/progression/world_maps.h"
#include "ui/ui_catalog.h"
#include "gameplay/progression/npc_loot_source.h"
#include <array>
#include <cstring>
#include <string>
#include <cassert>
#include <cstdio>

using namespace ds;
using namespace ds::gameplay;

namespace {
constexpr uint32_t guard=6010, boar=1010310, tower=1010351, early=1010350;
constexpr uint32_t closed_flag=61010610, guard_moved=11010607;
constexpr uint32_t unique[]={guard, boar, tower};
constexpr const char* ordinary[]={
    "c2500_0034","c2500_0038","c2500_0039","c2550_0030","c2550_0032",
    "c2550_0033","c2550_0034","c2550_0035","c2550_0036","c2550_0037"
};

ProgressionState fresh(unsigned seed) {
    ProgressionState p;
    p.newGame(seed);
    assert(p.initializeKnightEquipment());
    assert(p.enterMap(world_maps::Burg));
    return p;
}

void rest(ProgressionState& p) {
    const auto result=BonfireController().interact(burg_source::kBonfire,p);
    assert(result==BonfireController::Result::Rested || result==BonfireController::Result::AlreadyRested);
    p.resetEnemyDefeats();
}

ProgressionState resume(const ProgressionState& p, const char* path) {
    AsylumSaveData save, read;
    save.progression=p.snapshot();
    assert(AsylumSaveCodec::saveFile(path,save));
    assert(AsylumSaveCodec::loadFile(path,&read));
    ProgressionState result;
    assert(result.restore(read.progression));
    return result;
}

void checkNoReplay(ProgressionState& p) {
    const auto rng=p.snapshot().loot_rng, souls=p.souls(), rev=p.revision();
    for(auto key:unique)assert(p.oneTimeEnemy(key) && p.enemyDefeated(key) && p.defeatEnemy(key)==0);
    assert(p.flag(11010866) && p.flag(11010903) && p.flag(11010862));
    assert(p.souls()==souls && p.snapshot().loot_rng==rng && p.revision()==rev);
}

void route(bool closed,const char* path) {
    auto p=fresh(37);
    if(closed) {
        assert(p.setFlag(closed_flag));
        assert(p.setFlag(guard_moved));
    }
    const Vec3 floor(6.61f,17.75f,-23.56f);
    for(auto part:ordinary) {
        const auto* npc=burg_encounter::byPart(part);
        assert(npc && !p.oneTimeEnemy(npc->key) && p.defeatEnemy(npc->key,&floor)==npc->souls);
    }
    assert(p.defeatEnemy(guard,&floor)==80 && !p.enemyDefeated(boar));
    assert(p.defeatEnemy(boar,&floor)==750 && !p.enemyDefeated(tower));
    assert(p.defeatEnemy(tower,&floor)==800 && !p.enemyDefeated(early));
    assert(!p.flag(11010861) && p.quantity(1030)==1);
    p=resume(p,path);
    for(auto part:ordinary)assert(p.enemyDefeated(burg_encounter::byPart(part)->key));
    checkNoReplay(p);
    assert(p.flag(closed_flag)==closed && p.flag(guard_moved)==closed);
    rest(p);
    p=resume(p,path);
    assert(p.flag(closed_flag)==closed && p.flag(guard_moved)==closed);
    checkNoReplay(p);
    for(auto part:ordinary) {
        const auto* npc=burg_encounter::byPart(part);
        assert(!p.enemyDefeated(npc->key) && p.defeatEnemy(npc->key,&floor)==npc->souls);
    }
    assert(!p.enemyDefeated(early) && p.defeatEnemy(early,&floor)==800);
    assert(p.quantity(1030)==2 && p.flag(11010861) && p.flag(11010862));
    std::printf("gate_closed=%d guard_completed=%d ordinary_returned=10 unique_dead=3 independent_knights=2 chunks=2\n",closed,closed);
}
// Exercise every variable-sized save section at its bound. Build the 32 old
// pending records from real eligible slots with distinct entity/lot identities.
void saturated(const char* path) {
    using P=ProgressionState;
    auto p=fresh(15876); // all three source rolls select equipment; the fourth is the chunk.
    rest(p);
    for(unsigned i=0;p.snapshot().goods_count<P::kMaxGoods;++i)assert(p.add(900000+i,1));
    for(unsigned i=0;p.snapshot().flags_count<P::kMaxFlags;++i)assert(p.setFlag(20000000+i));
    auto s=p.snapshot();
    auto mark=[&](uint32_t key) {
        if(s.defeated_count==P::kMaxDefeatedEnemies || !p.enemySoulReward(key) ||
           key==guard || key==boar || key==tower || key==early)return;
        for(unsigned i=0;i<s.defeated_count;++i)if(s.defeated[i]==key)return;
        s.defeated[s.defeated_count++]=key;
    };
    for(unsigned ri=0;ri<sourceLootRowCount() && s.loot_count<P::kMaxEnemyLoot;++ri) {
        const auto& row=sourceLootRow(ri);
        if(row.flag || row.entity==guard || row.entity==early || p.oneTimeEnemy(row.entity))continue;
        for(unsigned si=0;si<row.count;++si) {
            const auto& slot=sourceLootSlot(row,si);
            if(!slot.weight || !slot.item || slot.flag)continue;
            s.loot[s.loot_count++]={row.entity,row.lot,inventoryKey(ItemKind(uint8_t(slot.category)),slot.item),slot.count,Vec3(0,0,0)};
            mark(row.entity);
            break;
        }
    }
    assert(s.loot_count==P::kMaxEnemyLoot);
    // Serialize this valid legacy-sized snapshot separately from the new reserve.
    assert(p.restore(s));
    const std::string prior=std::string(path)+".prior";
    p=resume(p,prior.c_str());
    // Saturating the rest of the transient defeat list cannot block the three source flags.
    for(const auto& n:burg_encounter::kNpcs)mark(n.key);
    for(const auto& n:asylum_source::kSoulRewards)mark(n.entity);
    for(const auto& n:firelink_encounter::kNpcs)mark(n.key);
    for(unsigned ri=0;ri<sourceLootRowCount();++ri)mark(sourceLootRow(ri).entity);
    for(uint32_t key=1000100;s.defeated_count<P::kMaxDefeatedEnemies;++key)s.defeated[s.defeated_count++]=key; // Depths
    assert(s.defeated_count==P::kMaxDefeatedEnemies && p.restore(s));

    assert(p.defeatEnemy(guard)==80 && p.defeatEnemy(boar)==750 && p.defeatEnemy(tower)==800);
    checkNoReplay(p);
    auto crowded=p.snapshot();
    assert(crowded.flags_count==P::kMaxSavedFlags && crowded.loot_count==P::kMaxSavedEnemyLoot &&
           crowded.goods_count==P::kMaxGoods && crowded.defeated_count==P::kMaxDefeatedEnemies);
    assert(!p.setFlag(70000000));
    // A syntactically valid flag still cannot borrow a dedicated source death slot.
    auto corrupt=crowded;
    corrupt.flags[corrupt.flags_count-1]=70000000;assert(!p.restore(corrupt));

    // Construct the 33rd non-Parish pending item from a distinct real loot row.
    bool extra=false;
    for(unsigned ri=0;ri<sourceLootRowCount()&&!extra;++ri) {
        const auto& row=sourceLootRow(ri);
        if(!p.enemyDefeated(row.entity) || p.oneTimeEnemy(row.entity) || row.flag)continue;
        bool seen=false;
        for(unsigned i=0;i<crowded.loot_count;++i)seen|=crowded.loot[i].entity==row.entity && crowded.loot[i].lot==row.lot;
        if(seen)continue;
        for(unsigned si=0;si<row.count && !extra;++si) {
            const auto& slot=sourceLootSlot(row,si);
            if(!slot.weight || !slot.item || slot.flag)continue;
            corrupt=crowded;
            corrupt.loot[corrupt.loot_count-1]={row.entity,row.lot,inventoryKey(ItemKind(uint8_t(slot.category)),slot.item),slot.count,Vec3()};
            assert(!p.restore(corrupt));
            extra=true;
        }
    }
    assert(extra);
    AsylumSaveData maximal;
    maximal.progression=crowded;
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    const auto maximum=AsylumSaveCodec::encode(maximal,bytes,sizeof(bytes));
    const auto persisted=std::string(path)+".max";
    assert(maximum && maximum<=sizeof(bytes));
    p=resume(p,persisted.c_str());
    checkNoReplay(p);
    rest(p);
    p=resume(p,path);
    const auto rng=p.snapshot().loot_rng;
    assert(p.enemyLootCount()==4 && p.snapshot().defeated_count==0 && p.souls()==1630);
    assert(!p.collectEnemyLoot(0));
    for(unsigned i=0;i<4;++i)assert(p.consume(900000+i));
    while(p.enemyLootCount())assert(p.collectEnemyLoot(0));
    assert(p.quantity(ItemKind::Weapon,1454000)==1 && p.quantity(ItemKind::Protector,620000)==1 &&
           p.quantity(ItemKind::Weapon,355000)==1 && p.quantity(1030)==1);
    p=resume(p,path);checkNoReplay(p);
    assert(p.snapshot().loot_rng==rng && !p.enemyLootCount());
    std::printf("all wire sections at maximum: goods=%u flags=%u defeats=%u pending=%u encoded=%u limit=%u. Reserved 3 flags + 4 rewards recovered once.\n",
                unsigned(crowded.goods_count),unsigned(crowded.flags_count),unsigned(crowded.defeated_count),
                unsigned(crowded.loot_count),maximum,unsigned(sizeof(bytes)));
}

}

int main(int argc,char** argv) {
    assert(argc==2);
    route(false,argv[1]);
    route(true,argv[1]);
    saturated(argv[1]);
    {   // EMEVD 11010860 slot 3: the Parish Berenike Knight dies once and stays dead after rest and reload.
        constexpr uint32_t berenike=1010320;
        auto p=fresh(41);const Vec3 floor(10.7f,29.3f,-119.0f);
        assert(p.oneTimeEnemy(berenike) && !p.enemyDefeated(berenike) && !p.flag(11010863));
        assert(p.defeatEnemy(berenike,&floor)==800 && p.flag(11010863) && p.enemyDefeated(berenike));
        rest(p);p=resume(p,argv[1]);
        assert(p.flag(11010863) && p.enemyDefeated(berenike) && p.defeatEnemy(berenike,&floor)==0);
        std::puts("berenike: one death, no respawn after rest and reload");
    }

    auto early_first=fresh(31);
    assert(early_first.defeatEnemy(early)==800 && !early_first.enemyDefeated(tower));
    assert(early_first.enterMap(world_maps::Firelink));
    const auto wrong_rng=early_first.snapshot().loot_rng;
    for(auto key:unique)assert(!early_first.enemyDefeated(key) && early_first.defeatEnemy(key)==0);
    assert(early_first.snapshot().loot_rng==wrong_rng);

    unsigned helm=0, empty=0, sword=0, shield=0, no_weapon=0;
    for(unsigned i=1;i<=128;++i) {
        auto p=fresh(i*0x9e3779b9u);
        assert(p.defeatEnemy(boar)==750);
        if(p.enemyLootCount()) {
            const auto* drop=p.enemyLoot(0);
            assert(drop->lot==34600000 && drop->entity==boar);
            assert(p.quantity(ItemKind::Protector,620000)==0);
            if(!helm) {
                rest(p);
                p=resume(p,argv[1]);
                assert(p.enemyLootCount()==1 && p.enemyDefeated(boar));
            }
            assert(p.collectEnemyLoot(0) && p.quantity(ItemKind::Protector,620000)==1);
            ++helm;
        } else ++empty;
        assert(p.defeatEnemy(tower)==800 && p.enemyLootCount()==0 && p.quantity(1030)==1);
        const unsigned greatswords=p.quantity(ItemKind::Weapon,355000);
        const unsigned shields=p.quantity(ItemKind::Weapon,1474000);
        assert(greatswords+shields<=1);
        sword+=greatswords; shield+=shields; no_weapon+=!greatswords && !shields;
    }
    assert(helm && empty && sword && shield && no_weapon);
    assert(ui::gameItemCatalog().find({ui::ItemSpace::Armor,620000}));
    assert(ui::gameItemCatalog().find({ui::ItemSpace::Weapon,355000}));

    auto full=fresh(7);
    for(unsigned i=0;full.snapshot().goods_count<ProgressionState::kMaxGoods;++i)assert(full.add(900000+i,1));
    assert(full.defeatEnemy(tower)==800 && full.enemyLootCount()>0 && full.quantity(1030)==0);
    rest(full);
    full=resume(full,argv[1]);
    const auto rng=full.snapshot().loot_rng;
    assert(full.consume(900000) && full.consume(900001));
    while(full.enemyLootCount())assert(full.collectEnemyLoot(0));
    assert(full.defeatEnemy(tower)==0 && full.quantity(1030)==1 && full.snapshot().loot_rng==rng);
    std::printf("128 seeds: boar helm=%u empty=%u tower greatsword=%u shield=%u no_weapon=%u; full-inventory reward recovered once\n",helm,empty,sword,shield,no_weapon);
}
