// World state on every map: the bonfire table, rest, kindling and respawn, and the save envelope that names them.
// world_state_tests <scratch file> [<asylum_progress.bin>...]: extra files must load and re-encode unchanged.
#include "engine/core/crc32.h"
#include "gameplay/progression/bonfire_source_tables.h"
#include "gameplay/progression/map_encounters.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/world_maps.h"
#include "runtime/homeward_return.h"
#include <cstdio>
#include <cstring>
#include <set>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
namespace {
int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x);++failures;}}while(0)
using Codec=AsylumSaveCodec;
std::vector<uint8_t> encoded(const AsylumSaveData& d) {
    std::vector<uint8_t> b(Codec::kMaxEncodedBytes);b.resize(Codec::encode(d,b.data(),uint32_t(b.size())));return b;
}
bool decoded(const std::vector<uint8_t>& b,AsylumSaveData* d) { return !b.empty() && Codec::decode(b.data(),uint32_t(b.size()),d); }
AsylumSaveData saveOf(const ProgressionState& p,uint32_t checkpoint=0) {
    AsylumSaveData d;d.progression=p.snapshot();d.checkpoint_valid=checkpoint!=0;d.checkpoint_entity=checkpoint;return d;
}
// What follows the map flag words when no map has broken props: the covenants, then toxic, bleed and curse (21 bytes
// each), the count of broken-prop maps, the chosen great arrow and bolt, the count of kills beyond the first 128, and the
// count of worn items.
constexpr unsigned kWorn=2,kAppended=sizeof(ProgressionState::Snapshot::other_ammo)+2+kWorn;
constexpr unsigned kAfterFlags=3+sizeof(ProgressionState::Snapshot::devotion)+3*21+1+kAppended;
// The same save under envelope 17, without all the later ones append: the map flags (a count, then a word number and
// 32 bits each) and what follows them.
std::vector<uint8_t> relabelled(const AsylumSaveData& d,uint8_t envelope,uint8_t snapshot) {
    std::set<uint32_t> words;
    for(unsigned i=0;i<sizeof(world_flag_source::kFlags)/sizeof(world_flag_source::kFlags[0]);++i)
        if((d.progression.world_flags[i>>3]>>(i&7))&1)words.insert(world_flag_source::kFlags[i]/32);
    auto b=encoded(d);const size_t tail=kAfterFlags+8*words.size()+2;
    CHECK(b.size()>40+tail && b[b.size()-tail]==words.size() && !b[b.size()-tail+1]);
    b.resize(b.size()-tail);
    b[4]=envelope;b[37]=snapshot;b[6]=uint8_t(b.size()-12);b[7]=uint8_t((b.size()-12)>>8);
    const uint32_t c=crc32(b.data()+12,b.size()-12);
    for(unsigned i=0;i<4;++i)b[8+i]=uint8_t(c>>(8*i));
    return b;
}
ProgressionState fresh() {
    ProgressionState p;p.newGame(77);CHECK(p.initializeKnightEquipment());CHECK(p.setFlag(bonfire_source::kMenuGate));return p;
}

void table() {
    std::set<uint32_t> objects,flags,maps;unsigned hidden=0;
    for(const auto& b:world_maps::bonfires) {
        CHECK(world_maps::name(b.map));
        CHECK(objects.insert(b.object).second && flags.insert(b.flag).second);
        CHECK(b.spawn==b.object+1000 && world_maps::checkpointMap(b.spawn)==b.map);
        CHECK(b.initial_level>=1 && b.initial_level<=bonfire_source::kNormalMaxLevel);
        maps.insert(b.map);hidden+=b.required!=0;
    }
    // 44 with the Altar of Sunlight's. The lower Undead Burg has no bonfire of its own, and neither has the Asylum of the second visit: its place is 1801's.
    CHECK(objects.size()==44 && maps.size()==sizeof(world_maps::kMaps)/sizeof(world_maps::kMaps[0])-2 && hidden==8);
    CHECK(!maps.count(world_maps::LowerBurg) && !maps.count(world_maps::AsylumReturn) && maps.count(world_maps::Asylum));
    for(const auto& b:world_maps::bonfires)CHECK(world_maps::place(b.map)==b.map);
}

void restEverywhere() {
    ProgressionState p=fresh();
    CHECK(p.add(201,1) && p.refillEstus());
    BonfireController c;
    for(const auto& b:world_maps::bonfires) {
        CHECK(p.enterMap(b.map));
        if(b.required) {
            CHECK(!BonfireController::revealed(b.object,p) && c.interact(b.object,p)==BonfireController::Result::InvalidBonfire);
            CHECK(!p.flag(b.flag) && p.setFlag(b.required));
        }
        CHECK(BonfireController::revealed(b.object,p) && c.interact(b.object,p)==BonfireController::Result::Rested);
        CHECK(p.restedBonfire()==b.object && p.bonfireLevel(b.object)==b.initial_level);
        CHECK(runtime::homewardDestination(p)==b.spawn);
        AsylumSaveData d;CHECK(decoded(encoded(saveOf(p,b.spawn)),&d));
        CHECK(d.progression.current_map==b.map && d.progression.rested_bonfire==b.object && d.checkpoint_entity==b.spawn);
    }
    // Every bonfire kindled once, the ritual cost paid from carried humanity.
    auto s=p.snapshot();s.human=true;s.humanity=ProgressionState::kMaxHumanity;s.recovery_map=1000;s.recovery.souls=5;CHECK(p.restore(s));
    CHECK(p.setFlag(bonfire_source::kRiteFlag));
    for(const auto& b:world_maps::bonfires)CHECK(c.perform(b.object,BonfireController::Action::Kindle,p)==BonfireController::ActionResult::Kindled);
    const auto wire=encoded(saveOf(p));
    AsylumSaveData d;CHECK(decoded(wire,&d));
    ProgressionState q;CHECK(q.restore(d.progression) && q.recoveryMap()==1000);
    for(const auto& b:world_maps::bonfires)CHECK(q.bonfireLevel(b.object)==b.initial_level+1);
    CHECK(encoded(d)==wire);
    // An older build never wrote those rows. A save without them does load under its envelope.
    CHECK(decoded(relabelled(saveOf(fresh()),17,18),&d));
    CHECK(!decoded(relabelled(saveOf(p),17,18),&d));
    // A kindled bonfire that was never lit is not a state the game can reach.
    ProgressionState unlit=fresh();auto bad=unlit.snapshot();bad.kindling[5]=1;CHECK(!unlit.restore(bad));
}

void enemiesOfOtherMaps() {
    // 1810100: the Asylum's second visit keeps its dead in the list (map 1802 has no module of its own).
    for(uint32_t key:{1000201u,1020203u,1200011u,1210900u,1410200u,1800100u,1010100u,1810100u,1810200u,1820000u,6731u,0x40000001u,0x5fffffffu})CHECK(map_encounter::savedKey(key));
    for(uint32_t key:{0u,1u,5999u,7000u,1910000u,1220000u,2000000u,0x60000000u,11000992u})CHECK(!map_encounter::savedKey(key));
    ProgressionState p=fresh();CHECK(p.enterMap(1000) && p.setFlag(1000209));
    auto s=p.snapshot();
    s.defeated[s.defeated_count++]=1000201;s.defeated[s.defeated_count++]=0x40001234;
    s.loot[s.loot_count++]={1000201,33000000,240,2,Vec3(1,2,3)};
    s.loot[s.loot_count++]={1000209,33000000,240,1,Vec3(1,2,3)};
    ProgressionState q;CHECK(q.restore(s));
    AsylumSaveData d;CHECK(decoded(encoded(saveOf(q)),&d) && d.progression.defeated_count==2 && d.progression.loot_count==2);
    CHECK(!q.enemyLootOnCurrentMap(0));
    // Only the later envelopes may hold them.
    CHECK(!decoded(relabelled(saveOf(q),17,18),&d));
    // The drop of one of another map's enemies whose death nobody recorded (a script killed it, or drops the treasure of a
    // person who only went away) stays; with the hand-written maps it is damage.
    auto bad=s;bad.defeated[0]=1000202;CHECK(q.restore(bad) && q.enemyLootCount()==2);
    bad=s;bad.loot[0].count=0;CHECK(!q.restore(bad));
    bad=s;bad.defeated[0]=1910000;bad.loot[0]=bad.loot[1];bad.loot_count=1;CHECK(!q.restore(bad));
    // Rest clears the ordinary kill and its drop; the one-time enemy's drop stays.
    q.resetEnemyDefeats();CHECK(q.snapshot().defeated_count==0 && q.enemyLootCount()==1 && q.enemyLoot(0)->entity==1000209);
}

// The first 128 kills stay where every older envelope has them, the others follow at the end of envelope 23.
void manyKills() {
    ProgressionState p=fresh();auto s=p.snapshot();
    for(uint32_t key=1000100;s.defeated_count<128;++key)s.defeated[s.defeated_count++]=key;
    AsylumSaveData d=saveOf(p),back;d.progression=s;
    auto old=encoded(d);
    CHECK(decoded(old,&back) && back.progression.defeated_count==128 && encoded(back)==old);
    const auto sign=[](std::vector<uint8_t>& b) {
        b[6]=uint8_t(b.size()-12);b[7]=uint8_t((b.size()-12)>>8);
        const uint32_t c=crc32(b.data()+12,b.size()-12);for(unsigned i=0;i<4;++i)b[8+i]=uint8_t(c>>(8*i));
    };
    // Envelope 21 (snapshot 22) ends before what 22 appends, and loads as it did.
    old.resize(old.size()-kAppended);old[4]=21;old[37]=22;sign(old);
    CHECK(decoded(old,&back) && back.progression.defeated_count==128 && back.progression.defeated[127]==s.defeated[127]);
    // Every record of a longer list comes back in its order.
    for(uint32_t key=1000100+128;s.defeated_count<ProgressionState::kMaxDefeatedEnemies;++key)s.defeated[s.defeated_count++]=key;
    d.progression=s;const auto full=encoded(d);
    CHECK(decoded(full,&back) && back.progression.defeated_count==s.defeated_count &&
          !std::memcmp(back.progression.defeated,s.defeated,sizeof(s.defeated)) && encoded(back)==full);
    // More of them than the state holds, or a second part without a full first one, is damage.
    const unsigned more=4*(ProgressionState::kMaxDefeatedEnemies-128);
    auto bad=full;++bad[bad.size()-more-2-kWorn];bad.insert(bad.end()-kWorn,{1,0,0,0x40});sign(bad);CHECK(!decoded(bad,&back));
    d.progression.defeated_count=0;auto few=encoded(d);few[few.size()-2-kWorn]=1;few.insert(few.end()-kWorn,{1,0,0,0x40});sign(few);CHECK(!decoded(few,&back));
}

// A person of the Burg or Firelink provoked in a build that forgot the event's own flag: the save gets it at load, once,
// unless the quarrel was with the same person elsewhere. The new build's own saves are taken as they are.
void oldQuarrels() {
    struct Row { uint32_t flag,with,own; };
    const Row rows[]={{1461,0,11020520},{1197,0,11020502},{1195,0,11020503},{1176,0,11020501},{1223,0,11020501},{1096,0,11020510},{1114,0,11020511},
        {1253,0,11020516},{1314,0,11020517},{1434,0,11020519},{1512,0,11020521},{1547,0,11020522},{1627,0,11020524},{1574,1572,11020523},
        {1574,0,11010516},{1179,0,11010501},{1321,0,11010513},{1401,0,11010514},{1701,0,11010517}};
    const auto aged=[](const ProgressionState& p,AsylumSaveData* back) {   // envelope 21, snapshot 22, as the last release wrote it
        auto b=encoded(saveOf(p));b.resize(b.size()-kAppended);b[4]=21;b[37]=22;b[6]=uint8_t(b.size()-12);b[7]=uint8_t((b.size()-12)>>8);
        const uint32_t c=crc32(b.data()+12,b.size()-12);for(unsigned i=0;i<4;++i)b[8+i]=uint8_t(c>>(8*i));
        return decoded(b,back);
    };
    AsylumSaveData d;ProgressionState q;
    for(const Row& r:rows) {
        ProgressionState p=fresh();CHECK(p.setFlag(r.flag));if(r.with)CHECK(p.setFlag(r.with));
        CHECK(aged(p,&d) && q.restore(d.progression) && q.flag(r.flag) && q.flag(r.own));
        unsigned own=0;for(const Row& o:rows)own+=q.flag(o.own)&&(&o==rows || o.own!=(&o-1)->own);
        CHECK(own==1);
        CHECK(decoded(encoded(saveOf(p)),&d) && q.restore(d.progression) && !q.flag(r.own));   // not an old save
        CHECK(p.setFlag(r.own) && decoded(encoded(saveOf(p)),&d) && q.restore(d.progression) && q.flag(r.own));
    }
    // Provoked in the Depths, the pyromancer is away from Firelink until he is forgiven.
    ProgressionState p=fresh();CHECK(p.setFlag(1253) && p.setFlag(11000510));
    CHECK(aged(p,&d) && q.restore(d.progression) && !q.flag(11020516) && q.flag(11000510));
    CHECK(aged(fresh(),&d) && q.restore(d.progression));for(const Row& r:rows)CHECK(!q.flag(r.own));
}

// The second visit of the Asylum is the map 1802 of the same place: one identity for bonfires and checkpoints, one set of
// flags, one list of the dead, and a save made on either visit loads on the other.
void asylumReturn() {
    namespace wm=world_maps;
    CHECK(wm::AsylumReturn==1802 && wm::Asylum==1801 && wm::place(1802)==1801 && wm::place(1801)==1801);
    unsigned others=0;
    for(const auto& m:wm::kMaps){CHECK(wm::place(m.id)==(m.id==1802?1801u:m.id));others+=wm::place(m.id)!=m.id;}
    CHECK(others==1);
    CHECK(!std::strcmp(wm::name(1802),"m18_02_00_00") && wm::id("m18_02_00_00")==1802 && wm::id("m18_01_00_00")==1801);
    CHECK(!std::strcmp(wm::sceneName(1802),"m18_01_00_00") && !std::strcmp(wm::sceneName(1801),"m18_01_00_00"));
    CHECK(wm::hasModule(1801) && !wm::hasModule(1802) && !wm::hasZone(1802) && !wm::hasZone(1801));
    CHECK(wm::otherSide(1802)==0 && wm::otherSide(1801)==0);                      // not a zone of 1801: no floors to swap
    CHECK(wm::otherSide(wm::LowerBurg)==wm::Burg && wm::otherSide(wm::Burg)==wm::LowerBurg); // the real zone still is
    CHECK(wm::is("m18_02_00_00",1802) && !wm::is("m18_02_00_00",1801) && !wm::is("m18_01_00_00",1802));
    uint32_t seen=0;
    for(const auto& m:wm::kMaps){CHECK(wm::bit(m.id) && !(seen&wm::bit(m.id)));seen|=wm::bit(m.id);}
    CHECK(wm::bit(1234)==0);
    // Every checkpoint of the Asylum names the place 1801, never the second visit's id.
    unsigned asylum_rows=0;
    for(const auto& b:wm::bonfires)if(b.map==wm::Asylum){++asylum_rows;CHECK(wm::checkpointMap(b.spawn)==wm::place(1802));}
    CHECK(asylum_rows==2 && wm::checkpointMap(1812900)==1801);

    ProgressionState p=fresh();
    for(uint32_t f:{16u,11810001u,11810000u,11020001u,1073u})CHECK(p.setFlag(f));
    CHECK(p.enterMap(1801) && p.add(201,1) && p.refillEstus());
    BonfireController c;
    CHECK(c.interact(1811961,p)==BonfireController::Result::Rested && p.restedBonfire()==1811961);
    CHECK(p.addSouls(777)==777);
    auto s=p.snapshot();s.defeated[s.defeated_count++]=1810200;s.defeated[s.defeated_count++]=1810213;s.defeated[s.defeated_count++]=1810203;CHECK(p.restore(s));
    CHECK(p.enemyDefeated(1810200) && p.enemyDefeated(1810213) && p.enemyDefeated(1810203) && !p.enemyDefeated(1810201));
    const auto first=encoded(saveOf(p,1812961));
    AsylumSaveData d;CHECK(decoded(first,&d) && d.progression.current_map==1801 && d.checkpoint_entity==1812961);
    // Entering the second visit changes only the map: flags, rest, dead, souls and the way home stay.
    ProgressionState q;CHECK(q.restore(d.progression) && q.enterMap(wm::AsylumReturn) && q.currentMap()==1802);
    for(uint32_t f:{16u,11810001u,11810000u,11020001u,1073u})CHECK(q.flag(f));
    CHECK(q.restedBonfire()==1811961 && q.bonfireLevel(1811961)==p.bonfireLevel(1811961) && q.souls()==777);
    CHECK(q.enemyDefeated(1810200) && q.enemyDefeated(1810213) && q.enemyDefeated(1810203) && q.quantity(201)==p.quantity(201));
    CHECK(runtime::homewardDestination(q)==1812961 && runtime::homewardDestination(q)==runtime::homewardDestination(p));
    CHECK(wm::checkpointMap(runtime::homewardDestination(q))==wm::place(q.currentMap()));
    // The Asylum's own flags are the same bits on both visits: set on 1802, read after going back to 1801.
    CHECK(q.setFlag(11810850) && q.setFlag(11810900) && q.setFlag(51810850));
    // The rest at the second visit's bonfire and the save made there.
    CHECK(c.interact(1811960,q)==BonfireController::Result::Rested && q.restedBonfire()==1811960);
    const auto second=encoded(saveOf(q,1812960));
    AsylumSaveData e;CHECK(decoded(second,&e) && e.progression.current_map==1802 && e.checkpoint_entity==1812960);
    CHECK(e.progression.rested_bonfire==1811960 && encoded(e)==second);
    ProgressionState r;CHECK(r.restore(e.progression) && r.currentMap()==1802 && r.restedBonfire()==1811960);
    for(uint32_t f:{16u,11810001u,11810000u,11810850u,11810900u,51810850u})CHECK(r.flag(f));
    CHECK(r.enemyDefeated(1810200) && r.souls()==777);
    CHECK(r.enterMap(wm::Asylum) && r.flag(11810850) && r.flag(11810900) && r.enemyDefeated(1810213));
    // Rest wipes the ordinary dead of the second visit as it does of any map; a one-time kill keeps its own flag.
    q.resetEnemyDefeats();CHECK(!q.enemyDefeated(1810203) && q.enemyDefeated(1810200) && q.flag(11810850));  // the Black Knights stay dead
    // No bonfire row names 1802 (the place's own rows serve both visits); a state on 1802 is a valid save.
    auto bad=q.snapshot();bad.current_map=1802;CHECK(r.restore(bad));
    unsigned bonfire_maps=0;for(const auto& b:wm::bonfires)bonfire_maps+=b.map==1802;CHECK(bonfire_maps==0);
}

void unknownMap() {
    ProgressionState p=fresh();CHECK(!p.enterMap(1234));
    auto s=p.snapshot();s.current_map=1234;CHECK(!p.restore(s));
    s=p.snapshot();s.recovery_map=99;CHECK(!p.restore(s));
    for(const auto& m:world_maps::kMaps){s=p.snapshot();s.current_map=s.recovery_map=m.id;CHECK(p.restore(s));}
    AsylumSaveData d=saveOf(p,1234567);CHECK(encoded(d).empty());
}

// Flags of the maps' own scripts: bits beside the list, saved by id.
void mapFlags(const char* path) {
    using world_flag_source::kFlags;
    ProgressionState p=fresh();const auto lists=p.snapshot().flags_count;
    CHECK(!p.flag(11000100) && p.setFlag(11000100) && p.setFlag(61000500) && p.flag(11000100));
    CHECK(p.snapshot().flags_count==lists && !p.flag(11000101));
    AsylumSaveData d;const auto wire=encoded(saveOf(p));
    CHECK(decoded(wire,&d));ProgressionState q;CHECK(q.restore(d.progression));
    CHECK(q.flag(11000100) && q.flag(61000500) && !q.flag(11000120));
    CHECK(q.setFlag(11000100,false) && !q.flag(11000100) && q.flag(61000500));
    // An id a later table drops is skipped, an unordered or empty word is damage.
    const auto patched=[&](unsigned from_end,uint32_t value) {
        from_end+=kAfterFlags;auto b=wire;for(unsigned i=0;i<4;++i)b[b.size()-from_end+i]=uint8_t(value>>(8*i));
        const uint32_t c=crc32(b.data()+12,b.size()-12);for(unsigned i=0;i<4;++i)b[8+i]=uint8_t(c>>(8*i));
        return b;
    };
    CHECK(decoded(patched(4,1u<<31),&d));CHECK(q.restore(d.progression) && q.flag(11000100) && !q.flag(61000500));
    CHECK(!decoded(patched(4,0),&d) && !decoded(patched(8,5),&d));
    for(uint32_t f:kFlags)CHECK(p.setFlag(f));
    CHECK(p.snapshot().flags_count==lists);
    CHECK(Codec::saveFile(path,saveOf(p)) && Codec::loadFile(path,&d) && q.restore(d.progression));
    for(uint32_t f:kFlags)CHECK(q.flag(f));
    for(const auto& b:world_maps::bonfires)CHECK(!q.flag(b.flag)); // the bonfires' own flags stay in the list
}

// Every list at its bound still fits the envelope, writes and reads back through the file path.
void fullest(const char* path) {
    ProgressionState p=fresh();
    for(const auto& b:world_maps::bonfires)CHECK(p.setFlag(b.flag));
    CHECK(p.setFlag(bonfire_source::kRiteFlag));
    for(uint32_t f=71000000;p.snapshot().flags_count<ProgressionState::kMaxFlags;++f)CHECK(p.setFlag(f));
    CHECK(!p.setFlag(72000000));
    for(uint32_t f:world_flag_source::kFlags)CHECK(p.setFlag(f));
    for(uint32_t id=900000;p.snapshot().goods_count<ProgressionState::kMaxGoods;++id)CHECK(p.add(id,1));
    auto s=p.snapshot();
    for(uint32_t key=1000100;s.defeated_count<ProgressionState::kMaxDefeatedEnemies;++key)s.defeated[s.defeated_count++]=key;
    for(unsigned i=0;s.loot_count<ProgressionState::kMaxEnemyLoot;++i)s.loot[s.loot_count++]={1000100+i,33000000,240,1,Vec3(1,2,3)};
    for(unsigned i=0;i<ProgressionState::kBonfireCount;++i)s.kindling[i]=uint8_t(bonfire_source::kMaxLevel-world_maps::bonfires[i].initial_level);
    CHECK(p.restore(s));
    const AsylumSaveData full=saveOf(p,1002960);const auto wire=encoded(full);
    std::printf("fullest save: %u of %u bytes, snapshot %u\n",unsigned(wire.size()),Codec::kMaxEncodedBytes,unsigned(sizeof(AsylumSaveData)));
    // The three Parish flags, their four loot rows and twelve spells come on top (checked by their own suites).
    CHECK(!wire.empty() && wire.size()+3*4+4*28+12*6<=Codec::kMaxEncodedBytes);
    AsylumSaveData d;CHECK(Codec::saveFile(path,full) && Codec::saveFile(path,full) && Codec::loadFile(path,&d) && encoded(d)==wire);
}

void existing(int count,char** files) {
    int envelopes[256]{},opened=0,refused=0;
    for(int i=0;i<count;++i) {
        std::vector<uint8_t> b(Codec::kMaxEncodedBytes+1);
        FILE* f=std::fopen(files[i],"rb");if(!f){CHECK(!"cannot open");continue;}
        b.resize(std::fread(b.data(),1,b.size(),f));std::fclose(f);
        AsylumSaveData a,again;
        if(!decoded(b,&a)){++refused;std::printf("refused %s\n",files[i]);continue;}
        ++opened;++envelopes[b[4]];
        const auto wire=encoded(a);
        CHECK(decoded(wire,&again) && encoded(again)==wire);
        // The previous build's envelope differs by its two version numbers and the empty map flags.
        if(b[4]==17)CHECK(relabelled(a,17,18)==b);
    }
    if(count) {
        std::printf("existing saves: opened=%d refused=%d by envelope:",opened,refused);
        for(int v=0;v<256;++v)if(envelopes[v])std::printf(" %d:%d",v,envelopes[v]);
        std::puts("");
    }
}
} // namespace
int main(int argc,char** argv) {
    if(argc<2){std::fprintf(stderr,"usage: %s SCRATCH_FILE [SAVE...]\n",argv[0]);return 2;}
    table();asylumReturn();restEverywhere();enemiesOfOtherMaps();manyKills();oldQuarrels();unknownMap();mapFlags(argv[1]);fullest(argv[1]);existing(argc-2,argv+2);
    std::printf("world state: %d failures\n",failures);return failures!=0;
}
