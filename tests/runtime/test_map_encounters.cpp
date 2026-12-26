// The map_encounters roster: file checks, the source lookups it takes over and gives back, and, for every converted map
// directory given (encounters.dse + chars/), that each placed enemy binds to its model: map_encounter_tests [<map dir>...]
#include "../engine/person_file.h"
#include "engine/anim/character.h"
#include "engine/combat/character_volumes.h"
#include "engine/core/crc32.h"
#include "gameplay/combat/npc_projectiles.h"
#include "gameplay/combat/player_bombs.h"
#include "gameplay/combat/weapon_coating.h"
#include "gameplay/combat/npc_source.h"
#include "gameplay/events/event_data.h"
#include "gameplay/events/talk_script.h"
#include "gameplay/progression/map_encounters.h"
#include "gameplay/progression/merchant_transaction.h"
#include "gameplay/progression/npc_loot_source.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/world_maps.h"
#include "runtime/game_runtime.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
using namespace ds::runtime;
namespace {
int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x);++failures;}}while(0)

struct File {
    std::vector<uint8_t> bytes=std::vector<uint8_t>(sizeof(dsf::FileHeader)+7*sizeof(dsf::SectionEntry));
    uint32_t sections=0;
    template<class T> void add(uint32_t type,const std::vector<T>& rows) {
        dsf::SectionEntry s{type,uint32_t(bytes.size()),uint32_t(rows.size()*sizeof(T)),uint32_t(rows.size())};
        std::memcpy(bytes.data()+sizeof(dsf::FileHeader)+sections++*sizeof(s),&s,sizeof(s));
        const auto* p=reinterpret_cast<const uint8_t*>(rows.data());bytes.insert(bytes.end(),p,p+s.size);
    }
    void write(const char* path) {
        dsf::FileHeader h{dsf::kEncounterMagic,dsf::kEncounterVersion,sizeof(h),uint32_t(bytes.size()),sections,sizeof(h),
                          uint32_t(bytes.size()),0,0};
        h.meta_crc32=crc32(bytes.data()+sizeof(h),bytes.size()-sizeof(h));
        std::memcpy(bytes.data(),&h,sizeof(h));
        FILE* f=std::fopen(path,"wb");std::fwrite(bytes.data(),1,bytes.size(),f);std::fclose(f);
    }
};
dsf::EncounterNpc npc(const char* part,uint32_t key,uint32_t flags) {
    dsf::EncounterNpc n{};
    std::strcpy(n.part,part);std::strcpy(n.model,"c1201");
    n.entity=int32_t(key);n.key=key;n.souls=20;n.goal=120100;n.think=120100;n.npc=120100;n.flags=flags;
    n.attack_count=2;n.clips[0]=3000;n.clips[1]=3001;
    n.hp=80;n.eye=20;n.fov=120;n.radius=.6f;n.height=1.6f;n.poise=30;
    return n;
}
File sample(std::vector<dsf::EncounterNpc> rows) {
    File f;
    f.add(dsf::kSecEncounterNpcs,rows);
    f.add(dsf::kSecEncounterAttacks,std::vector<dsf::EncounterAttack>{{25000,99,10,0,0,0,5,1,2,3,0},{120100,50,20,0,0,0,10,0,1,1,0}});
    f.add(dsf::kSecEncounterShots,std::vector<dsf::EncounterShot>{{32700,120100,0,4,2,10,0,15,2,0,.67f,.7f,15,0,0,0,0,5,1}});
    f.add(dsf::kSecEncounterLots,std::vector<dsf::EncounterLot>{{1000201,33000000,0,0,1,1}});
    f.add(dsf::kSecEncounterSlots,std::vector<dsf::EncounterSlot>{{3,240,2,100,0}});
    return f;
}

void roster(const char* path) {
    const unsigned base=sourceLootRowCount();
    // 1010310 (the Parish boar) and bullet 25000 belong to the compiled tables; a roster hides them on its map only.
    const auto* boar=sourceEncounter(1010310);
    CHECK(boar && !map_encounter::active() && !map_encounter::byKey(1000200));
    CHECK(map_encounter::load("/nonexistent.dse",1000)==LoadError::FileNotFound && !map_encounter::active());

    sample({npc("c1201_0001",1000200,dsf::kEncounterHeld),npc("c1201_0002",1000201,dsf::kEncounterNoRespawn|dsf::kEncounterAdmirer),
            npc("c1201_0003",1000202,dsf::kEncounterHidden)}).write(path);
    CHECK(map_encounter::load(path,1000)==LoadError::None && map_encounter::active());
    const auto* n=map_encounter::byPart("c1201_0002");
    CHECK(n && n==map_encounter::byKey(1000201) && n==sourceEncounter(1000201) && n==sourcePoiseEncounter(1000201));
    CHECK(n->profile.no_respawn && n->profile.admirer && n->profile.poise==30 && n->count==2 && n->clips[1]==3001);
    CHECK(sourceNpcVariant(1000201)==&n->profile && !sourceNpcVariant(1010310) && !sourceEncounter(1010310));
    CHECK(!map_encounter::byKey(1000199) && !map_encounter::byKey(1000203) && !map_encounter::byPart("c1201_0009"));
    CHECK(map_encounter::flags(1000200)==dsf::kEncounterHeld && !map_encounter::flags(1));
    CHECK(map_encounter::usesModel("c1201") && !map_encounter::usesModel("c1200"));
    const auto* a=sourceNpcAttack(25000);
    CHECK(a && a->physical==99 && a->unblockable && a->attribute==2 && a->damage_level==3 && !sourceNpcAttack(5110));
    const auto spec=npcProjectileSpec(32700);
    CHECK(spec.speed==4 && spec.source_attack==120100 && spec.radius==.3f && spec.radius_max==.7f); // enemy_bullet: it grows
    CHECK(spec.pitch==15 && npcProjectileAim(Vec3(0,0,5),32700,Vec3(1,0,0)).z==5); // at its target, the row's pitch on top

    ProgressionState p;
    CHECK(sourceLootRowCount()==base+1 && sourceEnemyLootMap(1000201)==1000 && sourceLootRow(base).lot==33000000);
    CHECK(p.enemySoulReward(1000201)==20);
    const Vec3 ground(1,2,3);const uint32_t souls=p.souls();
    CHECK(p.defeatEnemy(1000201,&ground)==20 && p.souls()==souls+20 && p.enemyDefeated(1000201) && p.enemyLootCount()==1);
    CHECK(!p.defeatEnemy(1000201,&ground));
    CHECK(p.defeatEnemy(1000200)==20);
    // Kills and drops outlive the map; NpcParam.disableRespawn (1000201) outlives a rest too.
    map_encounter::unload();
    ProgressionState q;
    CHECK(q.restore(p.snapshot()) && q.enemyDefeated(1000200) && q.enemyDefeated(1000201) && q.enemyLootCount()==1);
    CHECK(!q.enemyLootOnCurrentMap(0) && !q.collectEnemyLoot(0));
    q.resetEnemyDefeats();
    CHECK(q.enemyLootCount()==1 && !q.enemyDefeated(1000200));
    CHECK(map_encounter::load(path,1000)==LoadError::None && q.enemyDefeated(1000201) && !q.defeatEnemy(1000201,&ground));
    CHECK(q.enterMap(1000) && q.enemyLootOnCurrentMap(0) && q.collectEnemyLoot(0) && !q.enemyLootCount());
    map_encounter::unload();
    CHECK(!map_encounter::active() && sourceEncounter(1010310)==boar && sourceLootRowCount()==base && !p.enemySoulReward(1000201));

    // Broken files leave no roster.
    auto rejected=[&](File f,LoadError want) {
        f.write(path);CHECK(map_encounter::load(path,1000)==want && !map_encounter::active());
    };
    rejected(sample({npc("a",5,0),npc("b",5,0)}),LoadError::BadReference); // keys ascend
    rejected(sample({npc("a",5,0)}),LoadError::BadReference);              // the lot's actor is missing
    // An effect that mends: found by its id; one that would mend for nothing, without an end or out of order is refused.
    auto mends=[](std::vector<dsf::EncounterHeal> rows){File g=sample({npc("a",1000201,0)});g.add(dsf::kSecEncounterHeals,rows);return g;};
    mends({{5444,.001f,.2f,1},{5500,.5f,1,2}}).write(path);
    CHECK(map_encounter::load(path,1000)==LoadError::None && map_encounter::heal(5500) && map_encounter::heal(5500)->seconds==2 && !map_encounter::heal(5445));
    rejected(mends({{5444,0,.2f,1}}),LoadError::BadReference);
    rejected(mends({{5444,.001f,0,1}}),LoadError::BadReference);
    rejected(mends({{5500,.5f,1,2},{5444,.001f,.2f,1}}),LoadError::BadReference);
    auto blind=npc("a",1000201,0);blind.eye=blind.fov=0;
    sample({blind}).write(path);CHECK(map_encounter::load(path,1000)==LoadError::None);
    auto broken=npc("a",1000201,0);broken.hp=0;rejected(sample({broken}),LoadError::BadReference);
    broken=npc("a",1000201,0);broken.attack_count=16;rejected(sample({broken}),LoadError::BadReference);
    broken=npc("a",1000201,0);std::memset(broken.part,'x',sizeof(broken.part));rejected(sample({broken}),LoadError::BadReference);
    File f;f.add(dsf::kSecEncounterNpcs,std::vector<dsf::EncounterNpc>{npc("a",1,0)});rejected(f,LoadError::MissingSection);
    sample({npc("a",1000201,0)}).write(path);
    FILE* file=std::fopen(path,"r+b");std::fseek(file,200,SEEK_SET);std::fputc(0x5a,file);std::fclose(file);
    CHECK(map_encounter::load(path,1000)==LoadError::CrcMismatch && !map_encounter::active());
    std::remove(path);
}

// The standing effects of an NpcParam row (section RATE): two enemies share an attack and not its strength, a human's
// numbers are multiplied after they are computed, and a file from before the section leaves everything as it is.
void strength(const char* path) {
    constexpr uint32_t kPlain=1000200,kStrong=1000201,kHuman=1000202;
    auto strong=npc("c1201_0002",kStrong,0),human=npc("c0000_0001",kHuman,dsf::kEncounterHuman);
    strong.npc=120104;human.npc=6530;
    dsf::EncounterHuman body{};
    body.key=kHuman;body.level=40;body.humanity=1;body.weapons[0]=200000;body.armor[1]=11000;
    for(auto& v:body.stats)v=20;
    const dsf::EncounterRates area{120104,1.4f,1.15f,{1.375f,1.5f,2,1},1.11f,{1.67f,1.67f,1.67f,1.67f},{1,0,.5f}},
                              helper{6530,1.85f,2,{1.15f,1,1,1},1,{1.85f,1.85f,1.85f,1.85f},{1,.2f,1}};
    const auto file=[&](const std::vector<dsf::EncounterRates>* rates) {
        File f=sample({npc("c1201_0001",kPlain,0),strong,human});
        f.add(dsf::kSecEncounterHumans,std::vector<dsf::EncounterHuman>{body});
        if(rates)f.add(dsf::kSecEncounterRates,*rates);
        f.write(path);
        return map_encounter::load(path,1000);
    };
    const auto hit=[](uint32_t attack,uint32_t key){return sourceNpcHit(attack,Vec3(),1,nullptr,key);};
    CHECK(file(nullptr)==LoadError::None && !map_encounter::rates(kStrong) && hit(25000,kStrong).damage==99);
    const auto* p=people::byKey(kHuman);
    if(!p || !p->attack_count){CHECK(!"the human has attacks");return;}
    const auto before=*sourceNpcVariant(kHuman);const uint32_t swing=p->attacks[0].id;const float blow=hit(swing,kHuman).damage;
    const uint32_t stamina=p->profile.stamina;
    CHECK(before.hp>1 && blow>0 && playerBombDamage(100,kHuman)>0);

    const std::vector<dsf::EncounterRates> rows{helper,area};
    CHECK(file(&rows)==LoadError::None && !map_encounter::rates(kPlain) && !map_encounter::rates(1) && map_encounter::rates(kStrong));
    // 99 physical and 10 stamina of the shared row; the bullet 32700 carries the attack 120100 (50, 20).
    CHECK(hit(25000,kPlain).damage==99 && hit(25000,kPlain).stamina_damage==10);
    CHECK(hit(25000,kStrong).damage==136.125f && hit(25000,kStrong).stamina_damage==10*1.11f && hit(25000,kStrong).poise_damage==5);
    CHECK(sourceNpcAttack(25000,kStrong)->physical==99);
    const uint32_t shot=npcProjectileSpec(32700).source_attack;
    CHECK(bulletOwner(kStrong)==kStrong && hit(shot,bulletOwner(kStrong)).damage==68.75f && hit(shot,bulletOwner(kPlain)).damage==50);
    // Fire does nothing to it and lightning half; magic is whole.
    const float raw[3]={100,100,100};
    const auto taken=sourceElementalDamage(raw,nullptr,kStrong),whole=sourceElementalDamage(raw,nullptr,kPlain);
    CHECK(playerBombDamage(100,kStrong)==0 && playerBombDamage(100,kPlain)>0);
    CHECK(taken.channel[0]==whole.channel[0] && taken.channel[1]==0 && taken.channel[2]==whole.channel[2]*.5f && whole.channel[1]>0);
    // A human: computed first, multiplied then, once.
    const auto& after=*sourceNpcVariant(kHuman);p=people::byKey(kHuman);
    CHECK(after.hp==std::floor(before.hp*1.85f) && after.stamina==float(stamina*2) && p->profile.stamina==stamina*2);
    for(unsigned k=0;k<7;++k)CHECK(std::fabs(after.defense[k]-before.defense[k]*1.85f)<.001f);
    CHECK(std::fabs(hit(swing,kHuman).damage-blow*1.15f)<.001f && after.poise==before.poise);

    auto bad=area;bad.health=0;
    for(const auto& broken:std::vector<std::vector<dsf::EncounterRates>>{{area,helper},{area,area},{bad},{[&]{auto r=area;r.attack[1]=-1;return r;}()},
                                                                        {[&]{auto r=area;r.taken[2]=NAN;return r;}()}})
        CHECK(file(&broken)==LoadError::BadReference && !map_encounter::active());
    std::remove(path);
}

// Numbers of the original on finished maps, by hand from NpcParam, AtkParam_Npc and SpEffectParam 7003 to 7012 and 7100:
// base times rate, and health cut to a whole number.
struct Known { const char* map; uint32_t key; float hp; uint32_t attack; float physical,stamina; };
constexpr Known kKnown[]={
    {"m10_00_00_00",1000090,672,266006,398.75f,0},           // 480 x 1.4; 290 x 1.375
    {"m10_00_00_00",1000905,1344,266006,717.75f,0},          // the same as a black phantom: x 2.0 and x 1.8 more
    {"m10_00_00_00",1000800,4660,526220,558,0},              // Gaping Dragon: 2589 x 1.8 = 4660.2; 310 x 1.8
    {"m10_03_00_00",1010750,1176,224004,405,0},              // Capra Demon: 980 x 1.2; 324 x 1.25
    {"m14_00_00_00",1400800,3139,528012,604.8f,0},           // Quelaag: 1744 x 1.8 = 3139.2; 336 x 1.8
    {"m14_00_00_00",1102298169,124,33800,180,55.2f},         // the dart of the bullet 33800: 100 x 1.8, 40 x 1.38
    {"m13_02_00_00",1320700,3864,35310,550,313.2f}};         // the hydra: 1680 x 2.3; its water ball 250 x 2.2, 180 x 1.74
void knownStrengths(const std::string& dir) {
    const std::string name=dir.substr(dir.rfind('/')+1);
    if(map_encounter::load((dir+"/encounters.dse").c_str(),world_maps::id(name.c_str()))!=LoadError::None)return;
    const auto* r=map_encounter::loaded();
    // The hand-written maps keep their numbers, their people too.
    if(!r->whole)CHECK(!r->rate_count);
    else if(!r->rate_count){std::printf("FAIL %s: encounters.dse is from before the strengths of the areas, convert it again\n",name.c_str());++failures;}
    else for(const auto& k:kKnown)if(name==k.map) {
        const auto* n=sourceNpcVariant(k.key);const auto hit=sourceNpcHit(k.attack,Vec3(),1,nullptr,k.key);
        const auto* row=sourceNpcAttack(k.attack,k.key);
        const bool good=n && row && n->hp==k.hp && std::fabs(row->physical*map_encounter::rates(k.key)->attack[0]-k.physical)<.01f &&
            hit.damage>=k.physical-.01f && (k.stamina==0 || std::fabs(hit.stamina_damage-k.stamina)<.01f);
        std::printf("%s %u: health %.0f, attack %u %.2f, stamina %.2f\n",k.map,k.key,n?n->hp:0,k.attack,hit.damage,hit.stamina_damage);
        CHECK(good);
    }
    if(name=="m14_00_00_00" && r->rate_count)CHECK(playerBombDamage(500,1400800)==0);      // no fire harms Quelaag (SpEffectParam 5150)
    map_encounter::unload();
}

uint32_t saveSize(const ProgressionState& p,AsylumSaveData* back) {
    AsylumSaveData d;d.progression=p.snapshot();
    std::vector<uint8_t> b(AsylumSaveCodec::kMaxEncodedBytes);
    const uint32_t n=AsylumSaveCodec::encode(d,b.data(),uint32_t(b.size()));
    return n && AsylumSaveCodec::decode(b.data(),n,back) ? n : 0;
}
// Every enemy that comes back, of one map after another, without a rest: each kill pays and is saved. The three
// neighbours with the most of them fit; past the limit the oldest gives way and nothing else is lost.
void killAll(ProgressionState& p,const std::string& maps,const char* name,unsigned* unpaid,unsigned* killed) {
    CHECK(map_encounter::load((maps+"/"+name+"/encounters.dse").c_str(),world_maps::id(name))==LoadError::None && p.enterMap(world_maps::id(name)));
    const auto* r=map_encounter::active();if(!r)return;
    for(uint32_t i=0;i<r->count;++i) {
        const auto& n=r->npcs[i];
        if(ProgressionState::oneTimeEnemy(n.key) || r->rows[i].flags&dsf::kEncounterFriendly || !n.souls)continue;
        const uint32_t souls=p.souls();
        ++*killed;*unpaid+=p.defeatEnemy(n.key)!=n.souls || p.souls()!=souls+n.souls || !p.enemyDefeated(n.key);
    }
}
void manyKills(const std::string& maps) {
    ProgressionState p;p.newGame(7);CHECK(p.initializeKnightEquipment());
    unsigned unpaid=0,killed=0;
    for(const char* name:{"m14_01_00_00","m14_00_00_00","m16_00_00_00"})killAll(p,maps,name,&unpaid,&killed);
    AsylumSaveData back;const uint32_t size=saveSize(p,&back);
    std::printf("three neighbours: %u kills, %u without souls or record, save %u bytes, %u recorded\n",killed,unpaid,size,unsigned(back.progression.defeated_count));
    // Every enemy of the three at once is 389 kills without a rest: just past the limit.
    constexpr unsigned kLimit=ProgressionState::kMaxDefeatedEnemies;
    CHECK(killed>128 && !unpaid && size && back.progression.defeated_count==std::min(killed,kLimit) && !p.takeForgottenDefeat()==(killed<=kLimit));
    const uint32_t first=back.progression.defeated[0],oldest=back.progression.defeated[1];
    // The oldest one's drop still lies there: its owner's record stays, the next one's goes.
    auto s=p.snapshot();s.loot[s.loot_count++]={first,33000000,240,1,Vec3(1,2,3)};CHECK(p.restore(s));
    for(const char* name:{"m13_00_00_00","m17_00_00_00"})killAll(p,maps,name,&unpaid,&killed);
    const uint32_t gone=p.takeForgottenDefeat();
    CHECK(killed>ProgressionState::kMaxDefeatedEnemies && !unpaid && gone && !p.enemyDefeated(gone) && !p.takeForgottenDefeat());
    CHECK(p.snapshot().defeated_count==ProgressionState::kMaxDefeatedEnemies && p.enemyDefeated(first) && !p.enemyDefeated(oldest));
    CHECK(saveSize(p,&back) && back.progression.loot_count==1);
    std::printf("five maps: %u kills, %u without souls or record, %u recorded, the last to give way %u\n",killed,unpaid,unsigned(p.snapshot().defeated_count),unsigned(gone));
    map_encounter::unload();
    // Out of a hand-written map with half of its enemies dead, on until the list is full, and back: what gives way to the
    // other half is another map's kill, not the first half, the oldest of all.
    for(const uint16_t home:{world_maps::Burg,world_maps::Firelink,world_maps::Asylum}) {
        ProgressionState q;q.newGame(9);CHECK(q.enterMap(home));
        std::vector<uint32_t> own;
        for(unsigned i=0;i<sourceLootRowCount();++i) {
            const uint32_t key=sourceLootRow(i).entity;
            if(sourceEnemyLootMap(key)==home && !ProgressionState::oneTimeEnemy(key) && q.enemySoulReward(key) &&
               (own.empty() || own.back()!=key))own.push_back(key);
        }
        const size_t half=own.size()/2;
        for(size_t i=0;i<half;++i)CHECK(q.defeatEnemy(own[i])>0 || q.enemyDefeated(own[i]));
        for(const char* name:{"m14_01_00_00","m14_00_00_00","m16_00_00_00","m13_00_00_00","m17_00_00_00"}) {
            CHECK(map_encounter::load((maps+"/"+name+"/encounters.dse").c_str(),world_maps::id(name))==LoadError::None && q.enterMap(world_maps::id(name)));
            for(uint32_t i=0;map_encounter::active() && i<map_encounter::active()->count && q.snapshot().defeated_count<ProgressionState::kMaxDefeatedEnemies;++i)
                q.defeatEnemy(map_encounter::active()->npcs[i].key);
        }
        map_encounter::unload();CHECK(q.enterMap(home) && q.snapshot().defeated_count==ProgressionState::kMaxDefeatedEnemies && !q.takeForgottenDefeat());
        for(size_t i=half;i<own.size();++i)CHECK(q.defeatEnemy(own[i])>0 || q.enemyDefeated(own[i]));
        unsigned risen=0;for(const uint32_t key:own)risen+=!q.enemyDefeated(key);
        std::printf("back on %u with a full list: %zu of its enemies dead, %u of them stand again\n",unsigned(home),own.size(),risen);
        CHECK(!risen && own.size()>1);
    }
    // A record that gives way is reported only when its enemy stands again: 6750 (m12_01) never does.
    ProgressionState q;q.newGame(9);CHECK(q.enterMap(world_maps::Burg) && q.setFlag(6750));
    auto full=q.snapshot();full.defeated[full.defeated_count++]=6750;
    for(uint32_t key=0x40000001;full.defeated_count<ProgressionState::kMaxDefeatedEnemies;++key)full.defeated[full.defeated_count++]=key;
    CHECK(q.restore(full));
    std::vector<uint32_t> two;
    for(unsigned i=0;i<sourceLootRowCount() && two.size()<2;++i)if(const uint32_t key=sourceLootRow(i).entity;
        sourceEnemyLootMap(key)==world_maps::Burg && !ProgressionState::oneTimeEnemy(key) && q.enemySoulReward(key) && (two.empty() || two[0]!=key))two.push_back(key);
    CHECK(q.defeatEnemy(two[0])>0 && !q.takeForgottenDefeat() && q.flag(6750));
    CHECK(q.defeatEnemy(two[1])>0 && q.takeForgottenDefeat()==0x40000001);
}
// Every fallen of every roster, one at a time: whatever fell is picked up, the game saves before and after, and a load
// without the map (the roster belongs to it alone) changes nothing. The save of the oldest build with a pack of drops
// under one flag, one of them taken, opens too, and the rest can be taken.
std::vector<uint8_t> bytesOf(const ProgressionState::Snapshot& s) {
    AsylumSaveData d;d.progression=s;
    std::vector<uint8_t> b(AsylumSaveCodec::kMaxEncodedBytes);b.resize(AsylumSaveCodec::encode(d,b.data(),uint32_t(b.size())));
    return b;
}
// The event flag that says the lot (or this item of it) was taken, 0: none.
uint32_t takenFlag(const ProgressionState::EnemyLoot& drop) {
    for(unsigned i=0;i<sourceLootRowCount();++i) {
        const auto& row=sourceLootRow(i);if(row.entity!=drop.entity || row.lot!=drop.lot)continue;
        if(row.flag)return row.flag;
        for(unsigned k=0;k<row.count;++k)if(const auto& slot=sourceLootSlot(row,k);inventoryKey(ItemKind(uint8_t(slot.category)),slot.item)==drop.key)return slot.flag;
    }
    return 0;
}
bool sameItems(const ProgressionState& p,const std::map<uint32_t,uint32_t>& before,const ProgressionState::Snapshot& lying) {
    std::map<uint32_t,uint32_t> want=before;
    for(unsigned i=0;i<lying.loot_count;++i)want[lying.loot[i].key]+=lying.loot[i].count;
    for(const auto& [key,count]:want)if(p.quantity(key)!=count)return false;
    return true;
}
void everyRow(const std::string& dir) {
    const std::string name=dir.substr(dir.rfind('/')+1);const uint16_t map=world_maps::id(name.c_str());
    if(!map || map_encounter::load((dir+"/encounters.dse").c_str(),map)!=LoadError::None)return;
    const auto* r=map_encounter::loaded();const Vec3 ground(1,2,3);
    unsigned fallen=0,packs=0,drops=0,unsaved=0,stuck=0,lost=0,unread=0;
    for(uint32_t i=0;i<r->count;++i) {
        const uint32_t key=r->npcs[i].key;
        CHECK(key!=6001);                                       // the drops of 6001 are the Parish knight's
        for(unsigned seed=1;seed<9;++seed) {
            ProgressionState p;p.newGame(seed*7919+key);CHECK(p.enterMap(map));
            const bool pays=p.defeatEnemy(key,&ground)>0;
            if(key==optional_encounter::kHollowOscar)CHECK(pays);   // the first visit's rules are not the roster's
            if(!pays){p.recordScriptedDeath(key);p.dropMandatoryLoot(key,ground);}
            if(!pays && !p.enemyLootCount())break;
            fallen+=seed==1;drops+=p.enemyLootCount();
            const auto lying=p.snapshot();const auto wire=bytesOf(lying);unsaved+=wire.empty();
            std::map<uint32_t,uint32_t> before;for(unsigned k=0;k<lying.loot_count;++k)before[lying.loot[k].key]=p.quantity(lying.loot[k].key);
            // Without the map's roster the save thread and the title screen see the same bytes.
            {
                const auto* keep=map_encounter::g_active;map_encounter::g_active=nullptr;
                AsylumSaveData d;const auto away=bytesOf(lying);
                unread+=away!=wire || (!wire.empty() && !AsylumSaveCodec::decode(wire.data(),uint32_t(wire.size()),&d));
                ProgressionState q;unread+=!q.restore(lying);
                map_encounter::g_active=keep;
            }
            // What the builds before this one left behind: the first drop taken and its flag set, the rest under that flag.
            auto torn=lying;
            if(torn.loot_count>1) {
                const uint32_t flag=takenFlag(torn.loot[0]);
                if(flag) {
                    ++packs;const auto first=torn.loot[0];
                    ProgressionState one;CHECK(one.restore(lying) && one.setFlag(flag) && one.add(first.key,first.count));
                    auto left=one.snapshot();std::memmove(left.loot,left.loot+1,(--left.loot_count)*sizeof(*left.loot));
                    ProgressionState q;const bool opens=q.restore(left) && !bytesOf(left).empty();unread+=!opens;
                    while(opens && q.enemyLootCount() && q.collectEnemyLoot(0)){}
                    lost+=!opens || !sameItems(q,before,lying);
                }
            }
            for(unsigned guard=0;p.enemyLootCount() && guard<ProgressionState::kMaxEnemyLoot;++guard)if(!p.collectEnemyLoot(0))break;
            stuck+=p.enemyLootCount()>0;lost+=!sameItems(p,before,lying);
            unsaved+=bytesOf(p.snapshot()).empty();
        }
    }
    std::printf("%s: %u enemies fell and dropped %u items in 8 games; %u left lying, %u lost, %u saves refused, %u not read back; %u old packs\n",
                name.c_str(),fallen,drops,stuck,lost,unsaved,unread,packs);
    CHECK(!stuck && !lost && !unsaved && !unread);
    map_encounter::unload();
}
bool on(const std::string& maps,const char* name) {
    return map_encounter::load((maps+"/"+name+"/encounters.dse").c_str(),world_maps::id(name))==LoadError::None;
}
// Event 11210541 of m12_01 kills 6750 without souls, and 11210538 then drops the treasure of the body.
void scriptedDeath(const std::string& maps) {
    if(!on(maps,"m12_01_00_00"))return;
    const Vec3 ground(1,2,3);
    ProgressionState p;p.newGame(5);CHECK(p.enterMap(1201));
    const uint32_t souls=p.souls();
    CHECK(p.recordScriptedDeath(6750) && p.enemyDefeated(6750) && p.souls()==souls && !p.recordScriptedDeath(6750));
    CHECK(p.dropMandatoryLoot(6750,ground) && p.enemyLootCount()>0 && !bytesOf(p.snapshot()).empty());
    // Dead for good; the event drops the treasure again at each load until it is taken.
    p.resetEnemyDefeats();CHECK(p.enemyDefeated(6750) && !p.defeatEnemy(6750,&ground));
    const unsigned lying=p.enemyLootCount();p.dropMandatoryLoot(6750,ground);CHECK(p.enemyLootCount()==lying);
    while(p.enemyLootCount())if(!p.collectEnemyLoot(0)){CHECK(!"stuck");break;}
    CHECK(!p.dropMandatoryLoot(6750,ground) && !bytesOf(p.snapshot()).empty());
    // One that comes back leaves no record of a death nobody is paid for.
    const auto* r=map_encounter::loaded();
    for(uint32_t i=0;i<r->count;++i)if(!ProgressionState::oneTimeEnemy(r->npcs[i].key)){CHECK(!p.recordScriptedDeath(r->npcs[i].key));break;}
    // The treasure alone, without a word of the death (a save of an earlier build): the game still saves.
    ProgressionState q;q.newGame(5);CHECK(q.enterMap(1201) && q.dropMandatoryLoot(6750,ground) && !bytesOf(q.snapshot()).empty());
    map_encounter::unload();
}
// 6010 is a soldier of the Parish and the woman of Anor Londo's cathedral.
void sameNumber(const std::string& maps) {
    const Vec3 ground(1,2,3);
    ProgressionState p;p.newGame(3);CHECK(p.enterMap(world_maps::Burg) && !map_encounter::loaded());
    CHECK(p.defeatEnemy(6010,&ground)>0 && p.enemyDefeated(6010));
    CHECK(!bytesOf(p.snapshot()).empty());
    if(!on(maps,"m15_01_00_00"))return;
    CHECK(map_encounter::byKey(6010) && p.enterMap(1501) && !p.enemyDefeated(6010));
    const unsigned before=p.enemyLootCount();const uint32_t souls=p.souls();
    CHECK(p.defeatEnemy(6010,&ground)==1000 && p.souls()==souls+1000 && p.enemyDefeated(6010) && p.enemyLootCount()>before);
    for(unsigned i=before;i<p.enemyLootCount();++i)CHECK(p.enemyLootOnCurrentMap(uint8_t(i)));
    for(unsigned i=0;i<before;++i)CHECK(!p.enemyLootOnCurrentMap(uint8_t(i)) && !p.collectEnemyLoot(uint8_t(i)));
    const auto wire=bytesOf(p.snapshot());AsylumSaveData d;
    CHECK(!wire.empty() && AsylumSaveCodec::decode(wire.data(),uint32_t(wire.size()),&d));
    ProgressionState q;CHECK(q.restore(d.progression) && q.enemyDefeated(6010) && !q.defeatEnemy(6010,&ground));
    q.resetEnemyDefeats();CHECK(q.enemyDefeated(6010));
    for(unsigned i=q.enemyLootCount();i--;)if(q.enemyLootOnCurrentMap(uint8_t(i)))CHECK(q.collectEnemyLoot(uint8_t(i)));
    CHECK(q.enemyLootCount()==before && !bytesOf(q.snapshot()).empty());
    // The other way round: her death is not the soldier's.
    ProgressionState r;r.newGame(3);CHECK(r.enterMap(1501) && r.defeatEnemy(6010,&ground)==1000);
    map_encounter::unload();
    CHECK(r.enterMap(world_maps::Burg) && !r.enemyDefeated(6010) && r.defeatEnemy(6010,&ground)>0 && !bytesOf(r.snapshot()).empty());
}
// The ground holds 32 drops: the oldest of an enemy that comes back gives way, one that is there once never does.
void fullGround(const std::string& maps) {
    if(!on(maps,"m14_01_00_00"))return;
    const Vec3 ground(1,2,3);const auto* r=map_encounter::loaded();
    ProgressionState p;p.newGame(11);CHECK(p.enterMap(1401));
    uint32_t unique=0;
    for(uint32_t i=0;i<r->count && !unique;++i)if(ProgressionState::oneTimeEnemy(r->npcs[i].key)) {
        p.defeatEnemy(r->npcs[i].key,&ground);if(p.enemyLootCount())unique=r->npcs[i].key;
    }
    CHECK(unique);const auto kept=p.snapshot();
    unsigned rolls=0,lost=0,last=0;
    for(unsigned round=0;round<60 && lost<40;++round) {
        for(uint32_t i=0;i<r->count;++i) {
            const uint32_t key=r->npcs[i].key;if(ProgressionState::oneTimeEnemy(key) || !r->npcs[i].souls || p.enemyDefeated(key))continue;
            const auto lying=p.snapshot();CHECK(p.defeatEnemy(key,&ground)>0);++rolls;
            const auto gone=p.takeLostDrop();
            if(gone.entity){++lost;CHECK(lying.loot_count==ProgressionState::kMaxEnemyLoot && !ProgressionState::oneTimeEnemy(gone.entity) && !p.takeLostDrop().entity);}
            else CHECK(p.enemyLootCount()>=lying.loot_count);
            last=p.enemyLootCount();
        }
        // The next round's drops are new ones: only the records of the deaths go, as after a rest far from the drops.
        auto s=p.snapshot();
        std::vector<uint32_t> owners;for(unsigned i=0;i<s.loot_count;++i)owners.push_back(s.loot[i].entity);
        s.defeated_count=0;
        for(uint32_t o:owners){bool twice=false;for(unsigned i=0;i<s.defeated_count;++i)twice|=s.defeated[i]==o;if(!twice && !ProgressionState::oneTimeEnemy(o))s.defeated[s.defeated_count++]=o;}
        CHECK(p.restore(s));
    }
    std::printf("full ground: %u kills, %u drops lie there, %u gave way\n",rolls,last,lost);
    CHECK(lost && last==ProgressionState::kMaxEnemyLoot && !bytesOf(p.snapshot()).empty());
    const auto now=p.snapshot();
    for(unsigned i=0;i<kept.loot_count;++i){bool there=false;for(unsigned k=0;k<now.loot_count;++k)there|=!std::memcmp(&now.loot[k],&kept.loot[i],sizeof(kept.loot[i]));CHECK(there);}
    map_encounter::unload();
}
// The save thread checks and writes a state of its own while the main thread frees one map's roster and loads the next.
void savedDuringATravel(const std::string& maps) {
    if(!on(maps,"m14_01_00_00"))return;
    const Vec3 ground(1,2,3);
    ProgressionState p;p.newGame(3);CHECK(p.enterMap(1401));
    for(uint32_t i=0;i<map_encounter::loaded()->count;++i)p.defeatEnemy(map_encounter::loaded()->npcs[i].key,&ground);
    const auto state=p.snapshot();const auto want=bytesOf(state);CHECK(!want.empty() && state.loot_count);
    std::atomic<bool> stop{false};unsigned written=0,refused=0;
    std::thread worker([&]{do{const auto b=bytesOf(state);++written;refused+=b!=want;}while(!stop);});
    for(int i=0;i<60;++i){on(maps,i&1?"m14_01_00_00":"m10_02_00_00");map_encounter::unload();}
    stop=true;worker.join();
    std::printf("saved during a travel: %u writes, %u refused or different\n",written,refused);
    CHECK(!refused);
}
// Everything a whole game can turn on that has no bit of its own fits the flag list. Of the scripts' flags only ids below
// 10000 enter it (ScriptedMap::setFlag); the counters of m12_01's arenas, which nothing starts offline, are left out.
constexpr unsigned kModuleFlags=70;                          // the hand-written maps' own, counted in their sources
void scriptFlags(const events::EventData& d,std::set<uint32_t>* ids) {
    const auto put=[&](uint32_t first,uint32_t last){
        for(uint32_t id=first;id<=last && id-first<4096;++id)
            if(id && id<10000 && !(id>=6980 && id<=6990) && !(id>=7000 && id<=7749))ids->insert(id);
    };
    for(const auto& s:d.starts) {
        const auto& e=d.events[s.row];if(s.slot>=0)put(e.id+uint32_t(s.slot),e.id+uint32_t(s.slot));
        for(uint32_t k=0;k<e.count;++k) {
            const auto& in=d.instructions[e.first+k];uint8_t a[256]{};
            for(uint32_t b=0;b<in.size;++b)a[b]=d.arguments[in.arguments+b];
            for(uint32_t n=0;n<in.parameters;++n) {
                const auto& w=d.parameters[in.first_parameter+n];
                for(uint32_t b=0;b<w.size;++b)a[w.write+b]=w.read+b<s.size?d.arguments[s.arguments+w.read+b]:0;
            }
            const auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,a+at,4);return v;};
            const unsigned kind=in.category*100u+in.index;   // the indices of these categories are below 100
            if(kind==200302 && a[4])put(word(0),word(0));
            else if((kind==200317 || kind==200322) && a[8])put(word(0),word(4));
            else if(kind==200900){put(word(0),word(0));put(word(4),word(4));}
            else if(kind==200331)put(word(0),word(0)+a[4]-1);
        }
    }
}
void flagDemand(int count,char** dirs) {
    std::set<uint32_t> ids;unsigned stock=0;
    std::map<uint32_t,uint32_t> pieces;                      // ledger id -> shop row
    for(int i=0;i<count;++i) {
        const std::string dir=dirs[i],name=dir.substr(dir.rfind('/')+1);
        if(map_encounter::load((dir+"/encounters.dse").c_str(),1000)==LoadError::None)
            for(uint32_t k=0;k<map_encounter::loaded()->count;++k)if(ProgressionState::oneTimeEnemy(map_encounter::loaded()->npcs[k].key))ids.insert(map_encounter::loaded()->npcs[k].key);
        map_encounter::unload();
        events::TalkData talk;
        if(talk.load((dir+"/talk.dtk").c_str())==LoadError::None) {
            for(uint32_t k=0;k<talk.stock.count;++k) {
                const auto& row=talk.stock[k];CHECK(row.quantity<=MerchantTransaction::kMaxStock);
                for(int n=0;n<row.quantity;++n) {
                    const uint32_t id=MerchantTransaction::stockLedger(row.row,unsigned(n));
                    const auto [it,fresh]=pieces.emplace(id,row.row);CHECK(fresh || it->second==row.row);ids.insert(id);
                }
                if(row.quantity<=8)continue;
                ++stock;
                struct { uint32_t row,item,price,flag;int quantity;uint8_t category; } goods{row.row,row.key&0x0FFFFFFFu,1,row.flag,row.quantity,uint8_t(row.key>>28?(row.key>>28)-1:3)};
                ProgressionState p;p.newGame(1);p.addSouls(1000);int bought=0;
                while(bought<100 && MerchantTransaction::buy(goods,p,1,99)==MerchantTransaction::Result::Bought)++bought;
                std::printf("shop row %u: %d in stock, %d bought\n",unsigned(row.row),int(row.quantity),bought);
                CHECK(bought==row.quantity);
            }
            for(const auto& c:talk.commands)if(c.op==dsf::kTalkSetFlag && c.arguments==2 && talk.arguments[c.first+1])
                if(const auto id=uint32_t(talk.arguments[c.first]);id && id<10000)ids.insert(id);
        }
        events::EventData script;
        if(world_maps::id(name.c_str()) && script.load((dir+"/events.dsq").c_str(),world_maps::id(name.c_str()))==LoadError::None)
            scriptFlags(script,&ids);
    }
    for(const auto& b:world_maps::bonfires)ids.insert(b.flag);
    // All of them on: none is refused, and the save holds it. Those with a bit in the table take no room.
    ProgressionState p;p.newGame(1);bool all=true;for(uint32_t id:ids)all&=p.setFlag(id);
    const unsigned listed=p.snapshot().flags_count;
    std::printf("flag list: %u ids of the data and %u of the modules, room for %u; %zu pieces of limited stock (%u rows of more than 8)\n",
                listed,kModuleFlags,unsigned(ProgressionState::kMaxFlags),pieces.size(),stock);
    CHECK(all && !bytesOf(p.snapshot()).empty() && listed+kModuleFlags<=ProgressionState::kMaxFlags);
}
// What a spawner brings back drops again: one drop of an enemy and a lot lies there at a time, and the game still saves.
// Every enemy of the map that pays and may come back, sixty lives long.
void rebornDrops(const std::string& dir) {
    const char* name=dir.c_str()+dir.rfind('/')+1;
    if(!world_maps::id(name) || map_encounter::load((dir+"/encounters.dse").c_str(),world_maps::id(name))!=LoadError::None)return;
    const auto* r=map_encounter::active();if(!r)return;   // the people of a hand-written map only
    unsigned enemies=0,drops=0,unsaved=0,vanished=0;
    for(uint32_t i=0;i<r->count;++i) {
        const uint32_t key=r->npcs[i].key;const Vec3 ground(1,2,3);
        if(ProgressionState::oneTimeEnemy(key) || r->rows[i].flags&dsf::kEncounterFriendly || !r->npcs[i].souls)continue;
        ProgressionState p;p.newGame(key);CHECK(p.enterMap(world_maps::id(name)));
        ++enemies;CHECK(p.defeatEnemy(key,&ground)>0);
        for(unsigned life=1;life<60;++life) {
            const auto before=p.snapshot();
            p.beginLife(key);CHECK(p.defeatEnemy(key,&ground)>0);
            for(unsigned n=0;n<before.loot_count;++n)
                vanished+=n>=p.enemyLootCount() || std::memcmp(p.enemyLoot(uint8_t(n)),&before.loot[n],sizeof(before.loot[n]));
        }
        AsylumSaveData back;drops+=p.enemyLootCount();unsaved+=!saveSize(p,&back);
    }
    std::printf("%s: %u enemies killed 60 times each, %u drops on the ground, %u saves refused\n",name,enemies,drops,unsaved);
    CHECK(!unsaved && !vanished);
    map_encounter::unload();
}

// A clip of the attack list without an attack: a call, a stance, an effect on itself or on its friends.
bool strikes(const CharacterData& c,int clip) {
    const dsf::TaeEvent* e=characterClipEvents(c,uint32_t(clip));
    for(uint32_t i=0;e && i<c.anims[clip].event_count;++i)if(e[i].type==1 || e[i].type==2)return true;
    return false;
}
// Attack clips that hurt nobody in the game's own tables: their BehaviorParam rows name AtkParam_Npc rows the game does not
// have (292008-292012, 524020, 524024-524026, 523030-523043) or nothing (228600200-220), or there is no row (226500170). The one of c2870
// carries an effect (SpEffectParam 5466) and the one of c4160 a cloud of poison without a blow (Bullet 41610 -> 41611): the
// port plays the clips and does neither.
bool emptyInTheGame(const char* model,uint32_t clip) {
    const auto of=[&](const char* name,uint32_t first,uint32_t last){return !std::strcmp(model,name) && clip>=first && clip<=last;};
    return of("c2920",13000,13004) || of("c5240",33002,33002) || of("c5240",33004,33004) || of("c2860",3010,3012) ||
           of("c5230",3010,3016) || of("c2650",3001,3001) || of("c2870",3011,3011) || of("c4160",3004,3004);
}
// Every placed enemy of a converted map against its model file, by the runtime's own binding functions.
void convertedMap(const std::string& dir) {
    const LoadError e=map_encounter::load((dir+"/encounters.dse").c_str(),1000);
    if(e!=LoadError::None){std::printf("FAIL %s: %s\n",dir.c_str(),loadErrorString(e));++failures;return;}
    const auto& r=*map_encounter::active();
    CharacterData player; // the people's shared clips lie in the player's file
    for(const char* file:{"/chars/c0000/c0000.dsa","/../../chars/c0000/c0000.dsa"})if(!player.info)loadCharacter((dir+file).c_str(),&player);
    std::map<std::string,CharacterData> models;
    CombatWorld combat;ProjectilePool pool;CHECK(combat.init());const int shooter=combat.add({1,2,1},{});
    unsigned placed=0,harmless=0,melee=0,shots=0,bullets=0,calls=0;std::map<std::string,unsigned> missing;
    for(uint32_t i=0;i<r.count;++i) {
        const auto& n=r.npcs[i];
        if(r.rows[i].flags&dsf::kEncounterHidden)continue;
        ++placed;
        if(!models.count(n.model)) {
            const std::string path=dir+"/chars/"+n.model+"/"+n.model+".dsa";
            const LoadError me=n.model[0]=='n'?loadPersonFile(path.c_str(),player,&models[n.model]):loadCharacter(path.c_str(),&models[n.model]);
            if(me!=LoadError::None){std::printf("FAIL %s: %s\n",path.c_str(),loadErrorString(me));++failures;}
        }
        const CharacterData& c=models[n.model];
        if(!c.info)continue;
        bool instance=false;
        for(uint32_t k=0;k<c.instance_count;++k)
            instance|=!std::strcmp(c.instances[k].name,n.part) && c.instances[k].entity_id==n.entity && c.instances[k].reserved==(n.mask|0x80000000u);
        if(!instance){std::printf("FAIL %s: no instance in its model\n",n.part);++failures;}
        auto clip=[&](uint32_t id){const int own=n.profile.offset?animationIndex(c,n.profile.offset+id):-1;return own>=0?own:animationIndex(c,id);};
        if(clip(0)<0){std::printf("FAIL %s: %s has no clip 0 (offset %lu)\n",n.part,n.model,(unsigned long)n.profile.offset);++failures;}
        for(uint32_t id:{200u,500u,2000u,2004u,2200u})if(clip(id)<0)++missing[std::string(n.model)+":"+std::to_string(id)];
        harmless+=!n.count;
        for(unsigned k=0;k<n.count;++k) {
            const int index=animationIndex(c,n.clips[k]);NpcProjectileEvent shot;float w0,w1;
            if(npcProjectileWindow(c,index,&shot)) {
                ++shots;bool flows;
                for(uint32_t cursor=0;nextNpcProjectile(c,index,-1,1e9f,&cursor,&shot,&flows);) {
                    // Every volley of it leaves whole: the pool takes the row and has room for all it holds.
                    const auto spec=npcProjectileSpec(shot.bullet);
                    const unsigned out=pool.spawn(combat,shooter,{},{0,0,1},spec);
                    if(out!=(spec.interval>0?1u:spec.count)){std::printf("FAIL %s: bullet %u of clip %u of %s: %u of %u leave\n",n.part,shot.bullet,n.clips[k],n.model,out,spec.count);++failures;}
                    bullets+=out;pool.reset(combat);
                }
            } else if(attackWindow(c,index,&w0,&w1) && hasMappedAttackWindow(c,index))++melee;
            else if(!strikes(c,index) || emptyInTheGame(n.model,n.clips[k]))++calls;
            else {std::printf("FAIL %s: attack clip %u of %s binds no volume or bullet\n",n.part,n.clips[k],n.model);++failures;}
        }
    }
    std::printf("%s: %u enemies, %u placed, %zu models, %u melee and %u bullet attacks (%u bullets), %u clips that harm nobody, %u without attacks; missing clips:",
                dir.c_str()+dir.rfind('/')+1,r.count,placed,models.size(),melee,shots,bullets,calls,harmless);
    for(const auto& m:missing)std::printf(" %s x%u",m.first.c_str(),m.second);
    std::printf("\n");
    for(auto& m:models)freeCharacter(&m.second);freeCharacter(&player);
    map_encounter::unload();
}
}
int main(int argc,char** argv) {
    char path[]="/tmp/ds_encounters_XXXXXX";const int fd=mkstemp(path);if(fd<0)return 2;
    roster(path);strength(path);
    for(int i=1;i<argc;++i)convertedMap(argv[i]);
    for(int i=1;i<argc;++i)knownStrengths(argv[i]);
    for(int i=1;i<argc;++i)rebornDrops(argv[i]);
    for(int i=1;i<argc;++i)everyRow(argv[i]);
    if(argc>1) {
        const std::string maps=std::string(argv[1]).substr(0,std::string(argv[1]).rfind('/'));
        manyKills(maps);scriptedDeath(maps);sameNumber(maps);fullGround(maps);savedDuringATravel(maps);
    }
    flagDemand(argc-1,argv+1);
    std::printf("map_encounter_tests: %d failures\n",failures);
    return failures?1:0;
}
