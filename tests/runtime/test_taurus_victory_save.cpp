// Read-only verification of actual GameApp victory/rest save bytes.
// No encounter, reward or inventory test API is invoked.
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/npc_loot_source.h"
#include "gameplay/boss/taurus_source_tables.h"
#include <cstdio>
#include <cstdlib>
using namespace ds::gameplay;
static void require(bool ok,const char* text){if(!ok){std::fprintf(stderr,"SAVE REQUIRE FAILED: %s\n",text);std::abort();}}
int main(int argc,char** argv) {
    if(argc!=4)return 2;
    AsylumSaveData initial{},victory{},rest{};
    require(AsylumSaveCodec::loadFile(argv[1],&initial),"actual initial save");
    require(AsylumSaveCodec::loadFile(argv[2],&victory),"actual victory save");
    require(AsylumSaveCodec::loadFile(argv[3],&rest),"actual rested/reloaded save");
    ProgressionState a,b,c;
    require(a.restore(initial.progression)&&b.restore(victory.progression)&&c.restore(rest.progression),"production restore");
    require(!a.flag(taurus_source::kDefeated)&&b.flag(taurus_source::kDefeated)&&c.flag(taurus_source::kDefeated),"source permanent flag");
    require(b.enemyDefeated(taurus_source::kEntity),"actual death transaction");
    require(b.souls()==a.souls()+taurus_source::kSouls && c.souls()==b.souls(),"one source reward");
    const auto& row=kTaurusLootRow;
    unsigned total=0;for(unsigned i=0;i<row.count;++i)total+=sourceLootSlot(row,i).weight;
    uint32_t next=initial.progression.loot_rng;next^=next<<13;next^=next>>17;next^=next<<5;
    require(victory.progression.loot_rng==next && rest.progression.loot_rng==next,"exactly one retained engineering RNG advance");
    unsigned roll=unsigned((uint64_t(next)*total)>>32);const ds::gameplay::asylum_source::EnemyLootSlot* selected=nullptr;
    for(unsigned i=0;i<row.count;++i){const auto& slot=sourceLootSlot(row,i);if(roll<slot.weight){selected=&slot;break;}roll-=slot.weight;}
    require(selected,"source weighted outcome");
    unsigned found=0;
    for(unsigned i=0;i<victory.progression.loot_count;++i){
        const auto& loot=victory.progression.loot[i];if(loot.entity!=taurus_source::kEntity)continue;
        ++found;require(loot.lot==row.lot&&loot.key==inventoryKey(ItemKind(uint8_t(selected->category)),selected->item)&&loot.count==selected->count,"source pending drop binding");
    }
    require(found==unsigned(selected->item!=0),"real source outcome, including empty95");
    require(initial.checkpoint_entity==1012962 && victory.checkpoint_entity==1012962 && rest.checkpoint_entity==1012962,"source checkpoint retained");
    std::printf("ACTUAL_TAURUS_SAVE source_lot=%u weights_total=%u selected_item=%u pending=%u initial_rng=%u victory_rng=%u rest_rng=%u souls=%u checkpoint=%u no_reroll=1\n",row.lot,total,selected->item,found,initial.progression.loot_rng,next,rest.progression.loot_rng,c.souls(),rest.checkpoint_entity);
}
