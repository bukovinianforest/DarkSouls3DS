// Synthetic HOST transactions against the production codec/worker. Native HID
// acceptance is recorded separately; direct setup/death calls here are not it.
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/bonfire_source_tables.h"
#include "gameplay/progression/world_maps.h"
#include "gameplay/progression/save_queue.h"
#include "gameplay/progression/save_location.h"
#include "gameplay/progression/save_worker_3ds.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include <filesystem>
#include <thread>
#include <atomic>
#include <fstream>
#include <iterator>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"%s:%d %s\n",__FILE__,__LINE__,#x);}}while(0)
using A=BonfireController::Action;using R=BonfireController::ActionResult;
static void checksum(std::vector<uint8_t>& b){uint32_t crc=~0u;for(size_t i=12;i<b.size();++i){crc^=b[i];for(unsigned k=0;k<8;++k)crc=(crc>>1)^(0xEDB88320u&(0u-(crc&1u)));}crc=~crc;b[6]=uint8_t((b.size()-12)&255);b[7]=uint8_t((b.size()-12)>>8);for(unsigned i=0;i<4;++i)b[8+i]=uint8_t(crc>>(8*i));}
static std::vector<uint8_t> encoded(const AsylumSaveData& d){std::vector<uint8_t> b(AsylumSaveCodec::kMaxEncodedBytes);auto n=AsylumSaveCodec::encode(d,b.data(),unsigned(b.size()));CHECK(n>0);b.resize(n);return b;}
static ProgressionState prepared(){ProgressionState p;p.newGame(39183);CHECK(p.initializeKnightEquipment());CHECK(p.add(201,5));CHECK(p.setFlag(11810000));CHECK(p.add(500,40));for(unsigned i=0;i<30;++i)CHECK(p.consumeResourceItem(500).consumed);return p;}
static AsylumSaveData saved(const ProgressionState& p){AsylumSaveData d;d.progression=p.snapshot();d.checkpoint_valid=true;d.checkpoint_entity=1812960;d.checkpoint_position={3.1f,196.41f,-7.44f};return d;}
static void death_and_humanity(){
 ProgressionState p;p.newGame();CHECK(p.initializeKnightEquipment());CHECK(p.add(500,4));CHECK(p.add(501,1));CHECK(p.humanity()==0&&p.quantity(500)==4);CHECK(p.consumeResourceItem(500).humanity==1);CHECK(p.consumeResourceItem(501).humanity==2);CHECK(p.humanity()==3&&p.quantity(500)==3&&!p.has(501));CHECK(p.setFlag(11810000));CHECK(p.add(201,5));CHECK(BonfireController().interact(1811960,p)==BonfireController::Result::Rested);
 CHECK(BonfireController().perform(1811960,A::ReverseHollowing,p)==R::Reversed);CHECK(p.human()&&p.humanity()==2);CHECK(p.consumeResourceItem(500).consumed);CHECK(p.humanity()==3);
 CHECK(p.setFlag(16));const auto permanent=p.snapshot();p.addSouls(2500);CHECK(p.enterMap(world_maps::Burg));CHECK(p.loseSouls({1,2,3}));CHECK(p.souls()==0&&p.humanity()==0&&!p.human());CHECK(p.recovery().souls==2500&&p.recovery().humanity==3&&p.recoveryOnCurrentMap());CHECK(p.flag(16)&&p.restedBonfire()==1811960&&p.weapon()==permanent.weapon);
 CHECK(p.enterMap(world_maps::Firelink));CHECK(p.recoverSouls()==0&&p.hasRecovery());CHECK(p.addSouls(150)==150);CHECK(p.consumeResourceItem(500).consumed);CHECK(p.loseSouls({4,5,6}));CHECK(p.recovery().souls==150&&p.recovery().humanity==1&&p.recovery().position.x==4);CHECK(p.enterMap(world_maps::Burg));CHECK(!p.recoveryOnCurrentMap()&&p.recoverSouls()==0);CHECK(p.enterMap(world_maps::Firelink));CHECK(p.recoverSouls()==150&&p.humanity()==1&&!p.human());const auto rev=p.revision();CHECK(p.recoverSouls()==0&&p.revision()==rev&&p.souls()==150);
 CHECK(p.loseSouls({4,5,6}));CHECK(p.loseSouls({7,8,9}));CHECK(!p.hasRecovery()&&p.recovery().souls==0&&p.recovery().humanity==0);CHECK(p.flag(16));CHECK(!p.loseSouls({NAN,0,0}));
}
static void kindling_and_estus(){
 auto p=prepared();BonfireController b;CHECK(b.interact(1811960,p)==BonfireController::Result::Rested);CHECK(b.perform(1811960,A::Kindle,p)==R::Hollow);const auto before=p.humanity();CHECK(b.perform(1811960,A::ReverseHollowing,p)==R::Reversed);CHECK(p.humanity()==before-1);auto rev=p.revision();CHECK(b.perform(1811960,A::ReverseHollowing,p)==R::AlreadyHuman&&p.revision()==rev);
 CHECK(b.perform(1811960,A::Kindle,p)==R::Kindled);CHECK(p.bonfireLevel(1811960)==2&&p.quantity(201)==10);rev=p.revision();CHECK(b.perform(1811960,A::Kindle,p)==R::NeedsRite&&p.revision()==rev);CHECK(p.setFlag(bonfire_source::kRiteFlag));
 CHECK(b.perform(1811960,A::Kindle,p)==R::Kindled);CHECK(p.estusCapacity()==15&&p.quantity(201)==15);CHECK(b.perform(1811960,A::Kindle,p)==R::Kindled);CHECK(p.estusCapacity()==20&&p.quantity(201)==20);rev=p.revision();CHECK(b.perform(1811960,A::Kindle,p)==R::Maximum&&p.revision()==rev);
 CHECK(p.enterMap(world_maps::Burg));CHECK(b.interact(1011962,p)==BonfireController::Result::Rested);CHECK(p.bonfireLevel(1011962)==1&&p.estusCapacity()==5&&p.quantity(201)==20);CHECK(p.consume(201,3)&&p.quantity(201)==17);CHECK(p.refillEstus()&&p.quantity(201)==17);CHECK(b.perform(1011962,A::Kindle,p)==R::Kindled);CHECK(p.bonfireLevel(1011962)==2&&p.estusCapacity()==10&&p.quantity(201)==17);CHECK(p.refillEstus(true)&&p.quantity(201)==10);
 CHECK(p.bonfireLevel(1811960)==4&&p.bonfireLevel(1811961)==1&&p.bonfireLevel(1021960)==2);CHECK(b.perform(1011962,A::Kindle,p)==R::Kindled);CHECK(b.perform(1011962,A::Kindle,p)==R::Kindled);CHECK(p.bonfireLevel(1011962)==4&&p.quantity(201)==20);CHECK(p.enterMap(world_maps::Firelink));CHECK(b.interact(1021960,p)==BonfireController::Result::Rested);CHECK(p.estusCapacity()==10&&p.quantity(201)==20);CHECK(p.refillEstus(true)&&p.quantity(201)==10);
 const auto data=saved(p);const auto bytes=encoded(data);AsylumSaveData q;CHECK(AsylumSaveCodec::decode(bytes.data(),unsigned(bytes.size()),&q));ProgressionState loaded;CHECK(loaded.restore(q.progression));CHECK(loaded.bonfireLevel(1011962)==4&&loaded.bonfireLevel(1811960)==4&&loaded.bonfireLevel(1021960)==2&&loaded.humanity()==p.humanity()&&loaded.snapshot().loot_rng==p.snapshot().loot_rng);CHECK(encoded(q)==bytes);
 CHECK(p.loseSouls({1,0,0}));CHECK(b.perform(1021960,A::ReverseHollowing,p)==R::NoHumanity);CHECK(p.recoverSouls()==0&&p.humanity()>0&&!p.human());CHECK(p.setFlag(bonfire_source::kCurseFlag));rev=p.revision();CHECK(b.perform(1021960,A::ReverseHollowing,p)==R::Cursed&&p.revision()==rev);
}
// Undead Parish bonfire 1011964 (EMEVD 11010008 RegisterBonfire(11010960,1011964), SpawnPointEvent 1012964).
static void parish_bonfire(){
 CHECK(BonfireController::known(1011964)&&BonfireController::flagFor(1011964)==11010960&&BonfireController::spawnFor(1011964)==1012964);
 CHECK(world_maps::checkpointMap(1012964)==world_maps::Burg);
 auto p=prepared();CHECK(p.enterMap(world_maps::Burg));BonfireController b;
 CHECK(p.bonfireLevel(1011964)==1&&!p.flag(11010960));
 CHECK(b.interact(1011964,p)==BonfireController::Result::Rested);CHECK(p.flag(11010960)&&p.restedBonfire()==1011964&&!p.flag(11010976));
 CHECK(b.interact(1011964,p)==BonfireController::Result::AlreadyRested);
 CHECK(b.perform(1011964,A::ReverseHollowing,p)==R::Reversed);CHECK(b.perform(1011964,A::Kindle,p)==R::Kindled);
 CHECK(p.bonfireLevel(1011964)==2&&p.bonfireLevel(1011962)==1&&p.estusCapacity()==10);
 auto data=saved(p);data.checkpoint_entity=1012964;data.checkpoint_position={88.f,15.f,-106.f};
 const auto bytes=encoded(data);AsylumSaveData q;CHECK(AsylumSaveCodec::decode(bytes.data(),unsigned(bytes.size()),&q));
 CHECK(q.checkpoint_entity==1012964&&q.progression.version==ProgressionState::Snapshot{}.version);
 ProgressionState loaded;CHECK(loaded.restore(q.progression));CHECK(loaded.bonfireLevel(1011964)==2&&loaded.restedBonfire()==1011964&&loaded.flag(11010960));
 CHECK(encoded(q)==bytes);
}
static void invalid_saves(){
 auto p=prepared();CHECK(p.enterMap(world_maps::Burg));CHECK(BonfireController().interact(1011962,p)==BonfireController::Result::Rested);CHECK(BonfireController().perform(1011962,A::ReverseHollowing,p)==R::Reversed);CHECK(BonfireController().perform(1011962,A::Kindle,p)==R::Kindled);auto data=saved(p);auto good=encoded(data);AsylumSaveData out;out.checkpoint_entity=98765;
 // Bonfire tail: count, then Burg and Parish map/object/level. Locate it by the Burg record
 // instead of a fixed distance from the end (later envelopes keep appending fields).
 // Each corruption has a valid CRC.
 auto le=[](uint32_t v){return std::vector<uint8_t>{uint8_t(v),uint8_t(v>>8),uint8_t(v>>16),uint8_t(v>>24)};};
 std::vector<uint8_t> burg=le(world_maps::bonfires[3].map),object=le(world_maps::bonfires[3].object);burg.insert(burg.end(),object.begin(),object.end());
 const auto found=std::search(good.begin(),good.end(),burg.begin(),burg.end());CHECK(found!=good.end());
 const size_t tail=size_t(found-good.begin())-1;CHECK(std::search(found+1,good.end(),burg.begin(),burg.end())==good.end());
 for(unsigned kind=0;kind<10;++kind){auto bad=good;const auto at=tail;switch(kind){case 0:bad[at]=0;break;case 1:bad[at]=3;break;case 2:bad[at+1]^=1;break;case 3:bad[at+5]^=1;break;case 4:bad[at+9]=4;break;case 5:bad.pop_back();break;case 6:bad.push_back(0);break;
  case 7:bad[at+10]^=1;break;case 8:bad[at+18]=1;break;case 9:std::copy(bad.begin()+at+1,bad.begin()+at+10,bad.begin()+at+10);break;}checksum(bad);CHECK(!AsylumSaveCodec::decode(bad.data(),unsigned(bad.size()),&out));CHECK(out.checkpoint_entity==98765);}
 // The unlit Parish slot (1011964) is written with level 0 after the kindled Burg slot.
 CHECK(good[tail]==2&&good[tail+9]==1&&good[tail+18]==0);
 const auto parish=le(world_maps::bonfires[4].object);CHECK(std::equal(parish.begin(),parish.end(),good.begin()+tail+14));
 auto bad=good;bad.back()^=1;CHECK(!AsylumSaveCodec::decode(bad.data(),unsigned(bad.size()),&out));for(size_t n=0;n<good.size();++n)CHECK(!AsylumSaveCodec::decode(good.data(),unsigned(n),&out));
 auto snap=p.snapshot();snap.kindling[3]=4;CHECK(!p.restore(snap));snap.version=10;CHECK(p.restore(snap)&&p.bonfireLevel(1011962)==1);snap.version=13;CHECK(!p.restore(snap));
 // Parish slot: kindling an unlit bonfire is invalid in v16; a v15 snapshot never carried the slot.
 snap=p.snapshot();snap.kindling[4]=1;CHECK(!p.restore(snap));snap.version=15;CHECK(p.restore(snap)&&p.bonfireLevel(1011964)==1&&p.snapshot().kindling[4]==0);
 for(unsigned i=0;i<128;++i){CHECK(AsylumSaveCodec::decode(good.data(),unsigned(good.size()),&out));CHECK(encoded(out)==good);}
}
static void legacy(const char* path){AsylumSaveData d;CHECK(AsylumSaveCodec::loadFile(path,&d));ProgressionState p;CHECK(p.restore(d.progression));CHECK(p.souls()==91&&p.recovery().souls==2500&&p.humanity()==3);CHECK(p.stats().level==6&&p.bonfireLevel(1811960)==2&&p.bonfireLevel(1011962)==1&&p.quantity(500)==5&&p.flag(16));CHECK(p.weapon()==202000&&p.shield()==1452000);const auto b=encoded(d);CHECK(b[4]==AsylumSaveCodec::kVersion&&b[5]==0);AsylumSaveData n;CHECK(AsylumSaveCodec::decode(b.data(),unsigned(b.size()),&n));CHECK(encoded(n)==b);
 // Golden bytes were written by the preserved Phase 2.2/v8 encoder. Every field of them survives, once the load has
 // brought them to today's version; the list flags with a place in the table moved to bits.
 std::ifstream f(path,std::ios::binary);std::vector<uint8_t> old((std::istreambuf_iterator<char>(f)),{});CHECK(old.size()>39&&old[4]==8&&old[37]==10&&old[38]==0);
 AsylumSaveData e=d;e.progression=p.snapshot();AsylumSaveData m;const auto c=encoded(e);CHECK(AsylumSaveCodec::decode(c.data(),unsigned(c.size()),&m));
 ProgressionState r;CHECK(r.restore(m.progression));const auto& x=d.progression;const auto y=r.snapshot();
 CHECK(y.goods_count==x.goods_count);for(unsigned i=0;i<x.goods_count;++i)CHECK(r.quantity(x.goods[i])==x.quantities[i]);
 CHECK(x.flags_count>0);for(unsigned i=0;i<x.flags_count;++i)CHECK(r.flag(x.flags[i]));
 CHECK(y.souls==x.souls&&y.weapon==x.weapon&&y.shield==x.shield&&y.humanity==x.humanity&&y.human==x.human);
 CHECK(m.checkpoint_position.x==d.checkpoint_position.x&&m.checkpoint_position.y==d.checkpoint_position.y&&m.checkpoint_position.z==d.checkpoint_position.z&&m.checkpoint_yaw==d.checkpoint_yaw&&m.checkpoint_entity==d.checkpoint_entity);
}
static void workers(){
 char temp[]="/tmp/ds-phase23-XXXXXX";CHECK(mkdtemp(temp));const std::string file=std::string(temp)+"/save.bin";auto p=prepared();auto d=saved(p);CHECK(AsylumSaveCodec::saveFile(file.c_str(),d));d.progression.souls=99;CHECK(AsylumSaveCodec::saveFile(file.c_str(),d));FILE* f=std::fopen(file.c_str(),"wb");CHECK(f);if(f){std::fputs("corrupt",f);std::fclose(f);}AsylumSaveData backup;CHECK(AsylumSaveCodec::loadFile(file.c_str(),&backup)&&backup.progression.souls==0);
 // A read-only fallback does not authorize overwriting a corrupt primary.
 CHECK(!AsylumSaveCodec::saveFile(file.c_str(),d));
 CHECK(prepareAsylumSave(temp,file.c_str(),&backup,false)==SaveMigration::Recovered);
 CHECK(std::filesystem::exists(file+".corrupt-0"));
 ProgressionSaveWorker worker;CHECK(worker.start(file.c_str()));for(unsigned i=1;i<=64;++i){d.progression.souls=i;while(!worker.submit(d,i))std::this_thread::yield();}CHECK(worker.stop()&&worker.failures()==0&&worker.writtenRevision()==64);CHECK(AsylumSaveCodec::loadFile(file.c_str(),&backup)&&backup.progression.souls==64);CHECK(!worker.submit(d,65));
 ProgressionSaveQueue queue;CHECK(queue.init((std::string(temp)+"/missing/denied").c_str()));CHECK(queue.submit(d,1));CHECK(queue.serviceOne()&&queue.failures()==1&&queue.writtenRevision()==0);CHECK(AsylumSaveCodec::loadFile(file.c_str(),&backup)&&backup.progression.souls==64);std::filesystem::remove_all(temp);
}
int main(int argc,char**argv){death_and_humanity();kindling_and_estus();parish_bonfire();invalid_saves();workers();if(argc==2)legacy(argv[1]);else CHECK(false);std::printf("Humanity/death/kindling/save HOST: %u checks %u failures\n",checks,failures);return failures?1:0;}
