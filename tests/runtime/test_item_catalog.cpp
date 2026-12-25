// The item catalogue (gameplay/progression/item_catalog.h) and the awards it adds to ProgressionState, on a small
// synthetic file, then the converted one: every lot can be awarded and names its items.
//   item_catalog_tests <scratch dir> [<data>/items [gaps]]      gaps: also print every item the port gives no use yet
#include "gameplay/progression/item_catalog.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/world_flag_table.h"
#include "gameplay/character/bow_source_tables.h"
#include "gameplay/character/magic_source_tables.h"
#include "gameplay/combat/equipment_resolve.h"
#include "gameplay/combat/loadout_source_tables.h"
#include "engine/core/crc32.h"
#include "ui/ui_catalog.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;
using Lot=ProgressionState::LotResult;using Items=ProgressionState::LotItems;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
namespace {
struct Sample {
    struct Slot { uint32_t key;unsigned weight,count;uint32_t flag=0;unsigned luck=0; };
    std::vector<dsf::ItemRow> rows;std::string names;
    std::vector<dsf::ItemLot> lots;std::vector<dsf::ItemLotSlot> slots;
    Sample& item(uint32_t key,const char* name,uint8_t category=dsf::kItemConsumable) {
        rows.push_back({key,uint32_t(names.size()),0,1,category,0,0});names.append(name).push_back('\0');return *this;
    }
    Sample& lot(uint32_t id,uint32_t flag,std::initializer_list<Slot> s) {
        lots.push_back({id,flag,uint16_t(slots.size()),uint8_t(s.size()),0});
        for(const auto& x:s)slots.push_back({x.key,x.flag,uint16_t(x.weight),uint8_t(x.count),uint8_t(x.luck)});
        return *this;
    }
    std::vector<uint8_t> bytes() const {
        std::vector<uint8_t> b(sizeof(dsf::FileHeader)+4*sizeof(dsf::SectionEntry));unsigned n=0;
        const auto add=[&](uint32_t type,const void* data,size_t size,size_t count) {
            const dsf::SectionEntry s{type,uint32_t(b.size()),uint32_t(size),uint32_t(count)};
            std::memcpy(b.data()+sizeof(dsf::FileHeader)+n++*sizeof(s),&s,sizeof(s));
            b.insert(b.end(),static_cast<const uint8_t*>(data),static_cast<const uint8_t*>(data)+size);
            b.resize((b.size()+3)&~size_t(3));
        };
        add(dsf::kSecItems,rows.data(),rows.size()*sizeof(rows[0]),rows.size());
        add(dsf::kSecItemNames,names.data(),names.size(),names.size());
        add(dsf::kSecItemLots,lots.data(),lots.size()*sizeof(lots[0]),lots.size());
        add(dsf::kSecItemLotSlots,slots.data(),slots.size()*sizeof(slots[0]),slots.size());
        dsf::FileHeader h{};
        h.magic=dsf::kItemMagic;h.version=dsf::kItemVersion;h.header_size=sizeof(h);h.file_size=h.meta_end=uint32_t(b.size());
        h.section_count=n;h.section_table_offset=sizeof(h);h.meta_crc32=crc32(b.data()+sizeof(h),b.size()-sizeof(h));
        std::memcpy(b.data(),&h,sizeof(h));
        return b;
    }
};
LoadError stored(const std::string& dir,const std::vector<uint8_t>& b) {
    FILE* f=std::fopen((dir+"/catalog.dsi").c_str(),"wb");std::fwrite(b.data(),1,b.size(),f);std::fclose(f);
    return item_catalog::load(dir.c_str());
}
constexpr uint32_t weapon(uint32_t id) { return inventoryKey(ItemKind::Weapon,id); }
constexpr uint32_t armor(uint32_t id) { return inventoryKey(ItemKind::Protector,id); }
// Lots of the sample use ids and flags of real rows, so that the flags are bits of the save.
constexpr uint32_t kFlagA=51000000,kFlagB=51000010;
Sample sample() {
    Sample s;
    s.item(240,"Blessing").item(1000,"Shard",dsf::kItemMaterial).item(weapon(201000),"Longsword",dsf::kItemWeapon)
     .item(weapon(1331100),"Flame +11",dsf::kItemWeapon).item(armor(311000),"Mail",dsf::kItemArmor);
    s.lot(10,kFlagA,{{240,100,2}}).lot(11,kFlagA,{{1000,100,1}})
     .lot(20,0,{{0,100,0},{1000,100,3}}).lot(30,kFlagB,{{0,900,0},{weapon(201000),100,1,0,1}})
     .lot(40,0,{{240,100,1,51000020},{1000,100,1,51000030}}).lot(50,0,{});
    return s;
}
}
static void rows(const std::string& dir) {
    CHECK(item_catalog::load((dir+"/none").c_str())==LoadError::FileNotFound && !item_catalog::active());
    char name[48];CHECK(!item_catalog::find(240) && !item_catalog::lot(10) && !item_catalog::name(240,name,sizeof(name)) && !name[0]);
    CHECK(stored(dir,sample().bytes())==LoadError::None && item_catalog::active());
    CHECK(item_catalog::find(240) && !item_catalog::find(241) && item_catalog::find(1000)->category==dsf::kItemMaterial);
    const auto named=[&](uint32_t key,const char* want) { return item_catalog::name(key,name,sizeof(name)) && !std::strcmp(name,want); };
    CHECK(named(weapon(201000),"Longsword") && named(weapon(201007),"Longsword +7") && named(weapon(201805),"Fire Longsword +5"));
    CHECK(named(armor(311010),"Mail +10") && named(weapon(1331100),"Flame +11"));
    CHECK(!item_catalog::find(1001) && !named(weapon(202000),""));  // goods have no levels
    char tiny[6];CHECK(item_catalog::name(weapon(201000),tiny,sizeof(tiny)) && !std::strcmp(tiny,"Longs"));
    char caption[dsf::kItemCaptionBytes];CHECK(!item_catalog::caption(*item_catalog::find(240),caption) && !caption[0]);
    // damaged files leave no catalogue
    const auto good=sample().bytes();
    for(size_t at:{size_t(0),size_t(4),size_t(8),sizeof(dsf::FileHeader)+4,good.size()-1}) {
        auto b=good;b[at]^=0x40;CHECK(stored(dir,b)!=LoadError::None && !item_catalog::active());
    }
    auto wild=sample();wild.lots[0].first=60000;CHECK(stored(dir,wild.bytes())==LoadError::BadReference);
    wild=sample();std::swap(wild.rows[0],wild.rows[1]);CHECK(stored(dir,wild.bytes())==LoadError::BadReference);
    wild=sample();wild.rows[1].name=60000;CHECK(stored(dir,wild.bytes())==LoadError::BadReference);
}
// The menus' view of it: names, categories and what the gameplay tables allow.
static void menus(const std::string& dir) {
    using namespace ds::ui;
    const auto& game=gameItemCatalog();
    const ItemRef blessing=goods(240),sword{ItemSpace::Weapon,201000},better{ItemSpace::Weapon,201005},unknown=goods(123456);
    CHECK(game.find(sword) && !game.find(better) && itemPictureIndex(sword)<0);
    CHECK(stored(dir,sample().bytes())==LoadError::None);
    CHECK(!std::strcmp(game.find(better)->name,"Longsword +5") && game.find(better)->category==ui::ItemCategory::Weapon);
    CHECK((game.find(sword)->caps&kCapEquip) && (game.find(sword)->equip_mask&kEquipWeapon));
    CHECK(game.find(blessing)->category==ui::ItemCategory::Consumable && categoryOf(&game,goods(1000))==ui::ItemCategory::Material);
    CHECK(!game.find(unknown) && categoryOf(&game,unknown)==ui::ItemCategory::Unknown && itemPictureIndex(blessing)<0);
    CHECK(itemDescription(&game,sword)!=nullptr && !std::strcmp(itemDescription(&game,unknown),"No catalog data for this id."));
}
static void awards(const std::string& dir) {
    CHECK(stored(dir,sample().bytes())==LoadError::None);
    ProgressionState p;p.newGame();Items got;
    // a chain goes on through consecutive ids, rows that share a flag are all given
    CHECK(p.lotDue(10));
    CHECK(p.awardLot(10,&got)==Lot::Awarded && p.quantity(240)==2 && p.flag(kFlagA));
    CHECK(got.count==2 && p.quantity(1000)==1 && got.items[0].key==240 && got.items[0].count==2 && got.items[1].key==1000);
    CHECK(!p.lotDue(10) && p.awardLot(10,&got)==Lot::AlreadyAwarded && got.count==0 && p.quantity(240)==2);
    CHECK(p.awardLot(12)==Lot::UnknownLot && p.awardLot(50)==Lot::AlreadyAwarded);
    // weights: half of the draws give nothing, none is spent on a row with one slot
    const auto fresh=[] { ProgressionState q;q.newGame();return q; };
    CHECK(fresh().snapshot().loot_rng==[&]{ auto q=fresh();q.awardLot(10);return q.snapshot().loot_rng; }());
    unsigned won=0;auto q=fresh();
    for(int i=0;i<2000;++i)won+=q.awardLot(20)==Lot::Awarded;
    CHECK(q.quantity(1000)==won*3 && won>900 && won<1100);
    // item discovery multiplies the lucky slots only: 100 of 1000 becomes 210 of 1110 at ten humanities
    const auto rate=[&](unsigned humanity) {
        unsigned n=0;auto r=fresh();auto s=r.snapshot();s.humanity=humanity;CHECK(r.restore(s));
        for(int i=0;i<4000;++i){n+=r.awardLot(30)==Lot::Awarded;r.setFlag(kFlagB,false);}
        return float(n)/4000;
    };
    CHECK(std::fabs(rate(0)-.1f)<.02f && std::fabs(rate(10)-210.f/1110)<.025f);
    auto s=fresh().snapshot();const float want[][2]={{0,1},{1,1.5f},{3,1.65f},{5,1.8f},{9,2.04f},{10,2.1f},{99,2.1f}};
    for(const auto& w:want){s.humanity=uint32_t(w[0]);auto r=fresh();CHECK(r.restore(s) && std::fabs(r.itemDiscovery()-w[1])<1e-4f);}
    // a slot with a flag of its own is given once, whatever the row says
    auto t=fresh();
    CHECK(t.awardLot(40)==Lot::Awarded && t.awardLot(40)==Lot::Awarded && t.awardLot(40)==Lot::AlreadyAwarded);
    CHECK(t.quantity(240)==1 && t.quantity(1000)==1 && t.flag(51000020) && t.flag(51000030));
    // a full inventory takes nothing and spends nothing
    auto full=fresh();for(uint32_t i=0;full.snapshot().goods_count<ProgressionState::kMaxGoods;++i)CHECK(full.add(900000+i,1));
    const auto rng=full.snapshot().loot_rng;
    CHECK(full.awardLot(10,&got)==Lot::Capacity && !got.count && !full.flag(kFlagA) && full.snapshot().loot_rng==rng && full.lotDue(10));
    // hand-written lots report their items too
    CHECK(p.awardLot(kStartingTreasureLot,&got)==Lot::Awarded && got.count==1 && got.items[0].key==kDungeonCellKey);
}
static void saves() {
    // The previous build kept the flags of the item lots in its list.
    ProgressionState p;p.newGame();CHECK(p.setFlag(900001));
    AsylumSaveData d;d.progression=p.snapshot();auto& s=d.progression;s.version=19;
    s.flags[s.flags_count++]=kFlagA;s.flags[s.flags_count++]=900002;
    ProgressionState q;CHECK(q.restore(s) && q.flag(kFlagA) && q.flag(900001) && q.flag(900002) && q.snapshot().flags_count==2);
    CHECK(q.setFlag(kFlagA,false) && !q.flag(kFlagA));
}
static void converted(const char* dir) {
    CHECK(item_catalog::load(dir)==LoadError::None);
    const auto* c=item_catalog::active();if(!c)return;
    unsigned captions=0,icons=0,unnamed=0;std::set<uint32_t> flags;char text[dsf::kItemCaptionBytes],name[64];
    std::vector<uint8_t> texels(item_catalog::kIconBytes);
    for(uint32_t i=0;i<c->count;++i) {
        CHECK(item_catalog::name(c->rows[i].key,name,sizeof(name)) && std::strlen(name)<40);
        captions+=item_catalog::caption(c->rows[i],text);icons+=item_catalog::icon(c->rows[i].icon,texels.data());
    }
    unsigned usable=0;
    for(uint32_t i=0;i<c->count;++i) {
        const uint32_t key=c->rows[i].key;
        const ui::ItemRef item{key>>28==1?ui::ItemSpace::Weapon:key>>28==2?ui::ItemSpace::Armor:key>>28==3?ui::ItemSpace::Ring:ui::ItemSpace::Goods,key&0x0FFFFFFFu};
        const auto* info=ui::gameItemCatalog().find(item);
        CHECK(info && info->category!=ui::ItemCategory::Unknown && ui::itemPictureIndex(item)>=0);usable+=info && info->caps;
    }
    std::printf("the player can use or equip %u of them\n",usable);
    CHECK(icons==c->count && !item_catalog::icon(60000,texels.data()));
    unsigned awarded=0,empty=0;
    for(uint32_t i=0;i<c->lot_count;++i) {
        const auto& lot=c->lots[i];
        for(unsigned k=0;k<lot.count;++k) {
            const auto& slot=item_catalog::slot(lot,k);
            if(slot.key && !item_catalog::find(slot.key))++unnamed;
            for(uint32_t f:{slot.flag,lot.flag})if(f>=10000)flags.insert(f);
        }
        ProgressionState p;p.newGame();Items got;
        const auto r=p.awardLot(lot.id,&got);
        CHECK(r==Lot::Awarded || r==Lot::AlreadyAwarded);
        CHECK((r==Lot::Awarded)==(got.count>0));
        (got.count?awarded:empty)++;
        for(unsigned k=0;k<got.count;++k)CHECK(p.quantity(got.items[k].key)>=got.items[k].count);
    }
    // every flag an award sets is a bit of the save, not an entry of its short list
    std::set<uint32_t> bits(std::begin(world_flag_source::kFlags),std::end(world_flag_source::kFlags));
    for(uint32_t f:flags)CHECK(bits.count(f));
    std::printf("catalogue: %u items, %u captions, %u lots (%u gave something, %u nothing), %u slots without a name, %u lot flags\n",
                c->count,captions,c->lot_count,awarded,empty,unnamed,unsigned(flags.size()));
}
namespace {
// The rules the menus follow: what can be worn, held, cast or used. Keys and materials need no use of their own.
bool hasUse(const dsf::ItemRow& r) {
    const uint32_t id=r.key&0x0FFFFFFFu;
    switch(r.key>>28) {
    case 1:return supportedEquipment(id) || magic_source::catalyst(id) || bow_source::ammo(id);
    case 2:return supportedArmor(id);
    case 3:{const auto* ring=loadout_source::ring(id);return ring && ring->supported;}
    default:break;
    }
    if(r.category==dsf::kItemSpell)return magic_source::spell(id);
    return r.category!=dsf::kItemConsumable || ProgressionState::quickItemSupported(id);
}
void gaps(const char* dir) {
    CHECK(item_catalog::load(dir)==LoadError::None);
    const auto* c=item_catalog::active();
    for(uint32_t i=0;c && i<c->count;++i)
        if(!hasUse(c->rows[i]))std::printf("no use yet: %u %u\n",unsigned(c->rows[i].key>>28),unsigned(c->rows[i].key&0x0FFFFFFFu));
}
}

int main(int argc,char** argv) {
    if(argc<2){std::puts("item_catalog_tests <scratch dir> [<data>/items [gaps]]");return 2;}
    rows(argv[1]);item_catalog::unload();menus(argv[1]);awards(argv[1]);item_catalog::unload();saves();
    if(argc>2)converted(argv[2]);
    if(argc>3 && !std::strcmp(argv[3],"gaps"))gaps(argv[2]);
    item_catalog::unload();
    std::printf("item_catalog_tests: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
