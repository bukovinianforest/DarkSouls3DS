#include "visuals/treasure_presentation.h"
#include "gameplay/progression/npc_loot_source.h"
#include "gameplay/progression/asylum_events.h"
#include "gameplay/progression/chest_lifecycle.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace ds;using namespace ds::gameplay;using namespace ds::visuals;
static unsigned drops(const ProgressionState& p){const auto f=treasurePresentation(p,true);unsigned n=0;for(unsigned i=0;i<f.count;++i)n+=f.points[i].entity!=0;return n;}
static unsigned recovery(const ProgressionState& p){const auto f=treasurePresentation(p,true);unsigned n=0;for(unsigned i=0;i<f.count;++i)n+=f.points[i].recovery;return n;}
int main(int argc,char** argv) {
    assert(argc==2);ProgressionState p;p.newGame(7);assert(p.initializeKnightEquipment());
    assert(treasurePresentation(p,true).count==2);assert(treasurePresentation(p,false).count==1);
    assert(p.collectStartingKey(false)==ProgressionState::TreasureResult::Collected);
    assert(treasurePresentation(p,true).count==1);
    assert(p.collectStartingKey(false)==ProgressionState::TreasureResult::AlreadyCollected);
    assert(p.awardLot(1810070)==ProgressionState::LotResult::Awarded);assert(treasurePresentation(p,true).count==0);
    assert(p.enterMap(1002));assert(treasurePresentation(p,true).count==16);
    for(auto& t:firelink_source::kTreasures){bool matched=false;for(auto& a:treasure_source::kAnchors)matched|=a.map==1002&&a.lot==t.lot&&a.flag==t.flag&&!strcmp(a.part,t.part);assert(matched);}
    // Every existing drop provider has a verified rarity, including anonymous
    // keys. This fails if supported gameplay expands without provenance.
    for(unsigned i=0;i<sourceLootRowCount();++i)assert(treasureLotSupported(sourceLootRow(i).lot));
    // Burg: four o0500 corpses, the Alluring Skull corpse o0502_0010 and seven Parish corpses
    // (o0500_0000/0005/0011/0033, o0502_0012/0013, o0504_0000); both chests stay closed.
    assert(p.enterMap(1001));assert(treasurePresentation(p,true).count==12);
    for(auto& t:burg_encounter::kTreasures){bool matched=false;for(auto& a:treasure_source::kAnchors)matched|=a.map==1001&&a.lot==t.lot&&a.flag==t.flag&&!strcmp(a.part,t.part);assert(matched);}
    const Vec3 floor(-34.51f,4.08f,124.17f);
    assert(p.defeatEnemy(6001,&floor)==1000);assert(p.enemyLootCount()==9&&drops(p)==1);
    auto full=p;while(full.add(900000u+full.snapshot().goods_count,1)){}
    const auto revision=full.revision();const auto before=treasurePresentation(full,true);
    assert(!full.collectEnemyLoot(4)&&full.enemyLootCount()==9&&full.revision()==revision);
    assert(treasurePresentation(full,true).count==before.count&&drops(full)==1);
    // Saved permanent corpse must never become visible/collectible on another
    // map, including after actor unload, reset, death and codec reload.
    auto owned=p;assert(owned.enterMap(1801));
    assert(drops(owned)==0); // failing baseline: nine Burg rows presented here
    const auto offmap_revision=owned.revision();
    assert(!owned.collectEnemyLoot(4)&&owned.revision()==offmap_revision);
    owned.resetEnemyDefeats();assert(owned.enemyLootCount()==9&&drops(owned)==0);
    assert(owned.resolveDeath(floor)==ProgressionState::DeathResult::Bloodstain);
    AsylumSaveData map_save;map_save.progression=owned.snapshot();
    assert(AsylumSaveCodec::saveFile(argv[1],map_save));AsylumSaveData map_read;
    assert(AsylumSaveCodec::loadFile(argv[1],&map_read));ProgressionState returned;
    assert(returned.restore(map_read.progression));assert(drops(returned)==0);
    assert(returned.enterMap(1001)&&drops(returned)==1&&returned.enemyLootCount()==9);
    assert(returned.collectEnemyLoot(0)&&drops(returned)==0&&!returned.collectEnemyLoot(0));
    ProgressionState asylum;asylum.newGame(1);assert(asylum.initializeKnightEquipment());
    const Vec3 same_anchor=floor;assert(asylum.defeatEnemy(1813901,&same_anchor)>0);
    assert(asylum.enemyLootCount()==1&&drops(asylum)==1);
    assert(asylum.enterMap(1001)&&drops(asylum)==0&&!asylum.collectEnemyLoot(0));
    assert(asylum.enterMap(1801)&&drops(asylum)==1&&asylum.collectEnemyLoot(0));
    assert(p.collectEnemyLoot(4)&&p.enemyLootCount()==0&&drops(p)==0);assert(!p.collectEnemyLoot(4));
    p.addSouls(300);assert(p.resolveDeath(floor)==ProgressionState::DeathResult::Bloodstain);
    assert(recovery(p)==1);p.addSouls(700);const Vec3 next=floor+Vec3(1,0,0);
    assert(p.resolveDeath(next)==ProgressionState::DeathResult::Bloodstain&&p.recovery().souls==700);
    assert(recovery(p)==1);auto f=treasurePresentation(p,true);assert(f.points[f.count-1].position.x==next.x);
    assert(std::fabs(f.points[f.count-1].position.y-next.y-treasure_source::kRecoveryOffsetY)<1e-6);
    assert(p.enterMap(1002)&&recovery(p)==0);assert(p.enterMap(1001)&&recovery(p)==1);
    const auto ring=inventoryKey(ItemKind::Accessory,126);assert(p.add(ring,1));assert(p.equip(EquipmentSlot::Ring1,126));p.addSouls(50);
    assert(p.resolveDeath(next+Vec3(1,0,0))==ProgressionState::DeathResult::Sacrifice);
    assert(p.souls()==50&&p.recovery().souls==700&&recovery(p)==1);
    AsylumSaveData save;save.progression=p.snapshot();assert(AsylumSaveCodec::saveFile(argv[1],save));
    AsylumSaveData read;assert(AsylumSaveCodec::loadFile(argv[1],&read));ProgressionState reload;assert(reload.restore(read.progression));
    assert(recovery(reload)==1&&treasurePresentation(reload,true).count==treasurePresentation(p,true).count);
    assert(reload.recoverSouls()==700&&recovery(reload)==0);assert(reload.recoverSouls()==0);
    reload.resetEnemyDefeats();assert(drops(reload)==0);const auto serial=reload.revision();
    for(unsigned i=0;i<100;++i){auto frame=treasurePresentation(reload,true);assert(frame.overflow==0&&frame.unsupported==0);}
    assert(reload.revision()==serial);
    unsigned chests=0;
    for(const auto& c:world_source::kChests) {
        ProgressionState cp;cp.newGame();assert(cp.initializeKnightEquipment()&&cp.enterMap(c.map));
        auto count=[&](){auto f=treasurePresentation(cp,true);unsigned n=0;for(unsigned k=0;k<f.count;++k)n+=f.points[k].lot==c.lot;return n;};
        assert(count()==0);ChestLifecycle event;assert(event.begin(&c,0));
        assert(event.tick(c.delay*.5f,true,cp)==ChestLifecycle::Tick::None&&count()==0);
        assert(event.tick(c.delay*.5f,true,cp)==ChestLifecycle::Tick::Enabled&&count()==1);
        const auto saved=cp.snapshot();assert(cp.restore(saved)&&count()==1);
        assert(ChestLifecycle::collect(c,cp)==ProgressionState::LotResult::Awarded&&count()==0);
        assert(ChestLifecycle::collect(c,cp)==ProgressionState::LotResult::AlreadyAwarded&&count()==0);
        ++chests;
    }
    assert(chests==6);
    assert(sourceEnemyLootMap(0)==0&&sourceEnemyLootMap(0x12345678)==0);
    assert(!p.enemyLootOnCurrentMap(255));
    puts("PASS production progression -> world presentation: multiple static treasures, all drop rarities, corpse-chain deduplication, atomic capacity failure/collect, replacement and Ring-protected death, map mismatch, codec reload, recovery once, repeated read-only frames");
}
