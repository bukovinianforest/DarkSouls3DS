#include "runtime/map_manager.h"
#include "runtime/map_lifecycle.h"
#include "runtime/map_paths.h"
#include "runtime/crow_return_state.h"
#include "runtime/homeward_return.h"
#include "gameplay/progression/progression_state.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <limits>
#include <vector>

static unsigned checks=0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); std::abort(); } } while(0)
struct MinimalSession {
    ds::runtime::MapLifecycle life;
    bool npc=false, lua=false, reader=false, gpu=false;
    std::vector<int>& calls;
    explicit MinimalSession(std::vector<int>& log):calls(log){CHECK(life.begin());}
    ~MinimalSession(){life.shutdown(*this);}
    void waitForGpu(){calls.push_back(10);gpu=false;}
    void releaseSurfaces(){CHECK(!gpu);}
    void closeMusic(){}
    void closeAmbience(){}
    void closeSound(){}
    void releaseCinematics(){}
    void releaseActors(){calls.push_back(11);npc=lua=false;}
    void releaseLighting(){}
    void releaseFrameDiagnostics(){}
    void closeScene(){calls.push_back(12);reader=false;}
    void stopReader(){CHECK(!reader);calls.push_back(13);}
    void detachSpatial(){}
    void releaseCollision(){}
    void unbindRenderer(){calls.push_back(14);}
};
struct Host final:ds::runtime::MapHost {
    ds::gameplay::ProgressionState persistent;
    std::unique_ptr<MinimalSession> session;
    std::vector<int> calls;
    bool missing=false, fail_load=false, fail_spawn=false;
    unsigned fail_loads=0,fail_spawns=0;ds::runtime::MapRequest activated{};
    uint32_t spawn=0;unsigned generations=0;
    bool available(const ds::runtime::MapRequest& r)override {
        calls.push_back(1);CHECK(r.id[12]==0);return !missing;
    }
    void suspend()override {calls.push_back(2);CHECK(session!=nullptr);session->life.quiesce(*session);}
    void unload()override {
        calls.push_back(3);if(session)session->life.shutdown(*session);session.reset();
    }
    bool load(const ds::runtime::MapRequest&)override {
        calls.push_back(4);CHECK(!session);session.reset(new MinimalSession(calls));++generations;
        session->reader=true;
        if(fail_load || (fail_loads && fail_loads--))return false;
        session->npc=session->lua=session->gpu=true;return true;
    }
    bool activate(const ds::runtime::MapRequest& r)override {
        calls.push_back(5);spawn=r.spawn_entity;activated=r;return !fail_spawn && !(fail_spawns && fail_spawns--);
    }
};
static void mapPaths() {
    char path[96];CHECK(ds::runtime::mapLogDirectory("sdmc:/test",0,path,sizeof(path)));
    CHECK(!std::strcmp(path,"sdmc:/test"));
    CHECK(ds::runtime::mapLogDirectory("sdmc:/test",1,path,sizeof(path)));
    CHECK(!std::strcmp(path,"sdmc:/test/s1"));
    CHECK(ds::runtime::mapLogDirectory("sdmc:/test",2,path,sizeof(path)));
    CHECK(!std::strcmp(path,"sdmc:/test/s2"));
    CHECK(!ds::runtime::mapLogDirectory("sdmc:/too-long",1,path,3));CHECK(path[0]==0);
    CHECK(!ds::runtime::mapLogDirectory(nullptr,0,path,sizeof(path)));
    ds::SceneData data;dsf::Entity entities[2]{};
    data.entities=entities;data.entity_count=2;
    entities[0].kind=dsf::kEntCharacter;entities[0].entity_id=123;
    entities[1].kind=dsf::kEntSpawnPoint;entities[1].entity_id=123;
    entities[1].pos[0]=4;entities[1].pos[1]=2;entities[1].pos[2]=-5;entities[1].yaw=1.5f;
    ds::Vec3 spawn;float yaw=0;
    CHECK(ds::runtime::findMapSpawn(data,123,&spawn,&yaw));
    CHECK(spawn.x==4 && spawn.y==2 && spawn.z==-5 && std::fabs(yaw+1.6415927f)<1e-5f); // the player looks where the data's model would
    CHECK(!ds::runtime::findMapSpawn(data,999,&spawn,&yaw));
    CHECK(!ds::runtime::findMapSpawn(data,123,nullptr,&yaw));
}
static void homewardReturns() {
    using namespace ds::runtime;
    using namespace ds::gameplay;
    for(bool same:{false,true})for(unsigned failure=0;failure<4;++failure) {
        Host host;MapManager maps;
        const auto start=same?world_maps::Asylum:world_maps::Burg;
        host.persistent.newGame(17);CHECK(host.persistent.initializeKnightEquipment());
        CHECK(homewardDestination(host.persistent)==homeward_source::kFallbackSpawn);
        CHECK(BonfireController().interact(1811960,host.persistent)==BonfireController::Result::Rested);
        CHECK(host.persistent.enterMap(start));CHECK(host.persistent.add(330,2));
        CHECK(host.persistent.assignQuickSlot(4,330));CHECK(host.persistent.selectQuickSlot(4));
        CHECK(host.persistent.addSouls(1234)==1234);
        const uint32_t target=homewardDestination(host.persistent);CHECK(target==1812960);
        CHECK(!maps.returnAvailable(world_maps::name(1801),target));
        CHECK(maps.request(world_maps::name(start)));CHECK(maps.process(host)==MapChange::Ready);
        host.missing=true;CHECK(!maps.returnAvailable(world_maps::name(1801),target));
        CHECK(!maps.requestReturn(world_maps::name(1801),target,{},0));
        CHECK(host.persistent.quantity(330)==2 && !maps.pending());host.missing=false;
        CHECK(!maps.returnAvailable(nullptr,target));CHECK(!maps.returnAvailable(world_maps::name(1801),0));
        CHECK(maps.returnAvailable(world_maps::name(1801),target));
        const ds::Vec3 departure(4,6,8);
        CHECK(maps.requestReturn(world_maps::name(1801),target,departure,.7f));
        CHECK(!maps.requestReturn(world_maps::name(1801),target,departure,.7f));
        CHECK(host.persistent.consume(330));const auto committed=host.persistent;
        if(failure==1)host.missing=true;
        if(failure==2)host.fail_loads=1;
        if(failure==3)host.fail_spawns=1;
        CHECK(maps.process(host)==(failure==0?MapChange::Ready:failure==1?MapChange::Unavailable:
                                  failure==2?MapChange::LoadFailed:MapChange::SpawnFailed));
        CHECK(maps.active());
        if(failure!=1) {
            CHECK(homewardArrival(target,host.activated)==(failure==0));
            CHECK(stageHomewardMap(host.persistent,committed,target,host.activated));
        }
        CHECK(host.persistent.currentMap()==(failure==0?1801:start));
        CHECK(host.persistent.restedBonfire()==1811960 && host.persistent.quantity(330)==1);
        CHECK(host.persistent.quickItem(4)==330 && host.persistent.activeQuickSlot()==4);
        CHECK(host.persistent.souls()==1234 && host.persistent.snapshot().loot_rng==committed.snapshot().loot_rng);
        if(failure)CHECK(host.persistent.revision()==committed.revision());
        MapRequest invalid{};std::strcpy(invalid.id,"m10_02_00_00");invalid.spawn_entity=1022960;
        CHECK(!stageHomewardMap(host.persistent,committed,target,invalid));
        CHECK(!stageHomewardMap(host.persistent,committed,0,invalid));
        maps.shutdown(host);CHECK(!maps.returnAvailable(world_maps::name(1801),target));
    }
    ds::SceneData scene;dsf::MapInfo info{};scene.info=&info;ds::Vec3 point;float yaw=0;
    std::strcpy(info.map_id,world_maps::name(world_maps::Firelink));
    CHECK(findMapSpawn(scene,homeward_source::kFallbackSpawn,&point,&yaw));
    CHECK(std::fabs(point.x+47.41f)<.001f && std::fabs(point.z+53.3f)<.001f);
    std::strcpy(info.map_id,world_maps::name(world_maps::Asylum));
    CHECK(!findMapSpawn(scene,homeward_source::kFallbackSpawn,&point,&yaw));
}
int main(){
    mapPaths();
    homewardReturns();
    using namespace ds::runtime;
    MapManager maps;Host host;host.persistent.newGame(7);CHECK(host.persistent.add(2012,1));
    const auto revision=host.persistent.revision();
    CHECK(!maps.request(nullptr));CHECK(!maps.request("../escape"));CHECK(!maps.request("m18_01_00_00/"));
    CHECK(!maps.request("m18/01_00_00"));CHECK(!maps.request("mAA_01_00_00"));
    CHECK(maps.process(host)==MapChange::None);CHECK(host.calls.empty());
    CHECK(maps.request("m00_00_00_00",123));CHECK(!maps.request("m01_00_00_00"));
    CHECK(maps.process(host)==MapChange::Ready);CHECK(maps.active());
    CHECK(host.calls==std::vector<int>({1,4,5}));CHECK(host.spawn==123);
    CHECK(!std::strcmp(maps.current(),"m00_00_00_00"));
    // Recreating the same map is a real unload/load, not a no-op that retains NPC/Lua state.
    host.calls.clear();const auto generation=host.generations;
    CHECK(maps.request("m00_00_00_00",321));CHECK(maps.process(host)==MapChange::Ready);
    CHECK(host.generations==generation+1 && host.spawn==321);
    CHECK(host.calls==std::vector<int>({1,2,10,3,11,12,13,14,4,5}));
    host.missing=true;host.calls.clear();CHECK(maps.request("m01_00_00_00"));
    CHECK(maps.process(host)==MapChange::Unavailable);CHECK(maps.active());CHECK(host.session && host.session->npc);
    CHECK(host.calls==std::vector<int>({1}));CHECK(!std::strcmp(maps.current(),"m00_00_00_00"));
    host.missing=false;
    for(unsigned i=0;i<40;++i) {
        host.calls.clear();CHECK(maps.request(i%2?"m00_00_00_00":"m01_00_00_00",i));
        CHECK(maps.process(host)==MapChange::Ready);CHECK(host.spawn==i);
        CHECK(host.calls==std::vector<int>({1,2,10,3,11,12,13,14,4,5}));
        CHECK(host.persistent.quantity(2012)==1 && host.persistent.revision()==revision);
    }
    host.fail_load=true;host.calls.clear();CHECK(maps.request("m01_00_00_00"));
    CHECK(maps.process(host)==MapChange::LoadFailed);CHECK(!maps.active() && !host.session && !maps.current()[0]);
    CHECK(host.calls==std::vector<int>({1,2,10,3,11,12,13,14,4,3,10,11,12,13,14}));
    host.fail_load=false;host.fail_spawn=true;host.calls.clear();CHECK(maps.request("m00_00_00_00",999));
    CHECK(maps.process(host)==MapChange::SpawnFailed);CHECK(!maps.active() && !host.session);
    CHECK(host.calls==std::vector<int>({1,4,5,2,10,3,11,12,13,14}));
    host.fail_spawn=false;CHECK(maps.request("m00_00_00_00"));CHECK(maps.process(host)==MapChange::Ready);
    CHECK(!maps.requestAdjacent("m10_01_00_00",{},0,{std::numeric_limits<float>::quiet_NaN(),0,0}));
    const ds::Vec3 departure{1,2,3},arrival{1.1f,2,3};
    for(bool spawn_failure:{false,true}) {
        host.fail_loads=spawn_failure?0:1;host.fail_spawns=spawn_failure?1:0;
        CHECK(maps.requestAdjacent("m10_01_00_00",arrival,.5f,departure));
        CHECK(maps.process(host)==(spawn_failure?MapChange::SpawnFailed:MapChange::LoadFailed));
        CHECK(maps.active() && host.session && host.session->npc);
        CHECK(!std::strcmp(maps.current(),"m00_00_00_00"));
        CHECK(host.activated.has_position && host.activated.position.x==departure.x && host.activated.yaw==.5f);
    }
    CHECK(maps.requestAdjacent("m10_01_00_00",arrival,.5f,departure));
    CHECK(maps.process(host)==MapChange::Ready);
    CHECK(host.activated.has_position && host.activated.position.x==arrival.x);
    CHECK(!host.activated.end_action);
    CHECK(maps.requestAdjacent("m00_00_00_00",arrival,.5f,departure,true));
    CHECK(maps.process(host)==MapChange::Ready);CHECK(host.activated.end_action && host.activated.has_position);
    CHECK(maps.requestAdjacent("m10_01_00_00",arrival,.5f,departure));
    CHECK(maps.process(host)==MapChange::Ready);CHECK(!host.activated.end_action);
    // A lift hand-off leaves current_.end_action set; later rollbacks must not inherit it.
    CHECK(maps.requestAdjacent("m00_00_00_00",arrival,.5f,departure,true));
    CHECK(maps.process(host)==MapChange::Ready);CHECK(host.activated.end_action);
    host.fail_loads=1;
    CHECK(maps.requestTransition("m10_01_00_00",7,arrival,.5f));
    CHECK(maps.process(host)==MapChange::LoadFailed);
    CHECK(host.activated.has_position && !host.activated.end_action);
    CHECK(maps.requestAdjacent("m10_01_00_00",arrival,.5f,departure,true));
    CHECK(maps.process(host)==MapChange::Ready);CHECK(host.activated.end_action);
    host.fail_loads=1;
    CHECK(maps.requestReturn("m00_00_00_00",7,arrival,.5f));
    CHECK(maps.process(host)==MapChange::LoadFailed);CHECK(!host.activated.end_action);
    CHECK(maps.active());host.fail_loads=0;
    CHECK(!maps.requestAdjacent("m10_01_00_00",arrival,.5f,departure));
    maps.shutdown(host);const auto calls=host.calls;maps.shutdown(host);CHECK(host.calls==calls);
    CHECK(!maps.active() && !maps.pending() && !host.session);
    CHECK(host.persistent.quantity(2012)==1 && host.persistent.revision()==revision);
    for(bool fail_spawn:{false,true}) {
        MapManager transport;Host owner;
        CHECK(transport.request("m10_02_00_00",1022960));CHECK(transport.process(owner)==MapChange::Ready);
        owner.fail_loads=fail_spawn?0:1;owner.fail_spawns=fail_spawn?1:0;
        CHECK(transport.requestTransition("m18_01_00_00",1812110,departure,.7f));
        CHECK(transport.process(owner)==(fail_spawn?MapChange::SpawnFailed:MapChange::LoadFailed));
        CHECK(transport.active() && !std::strcmp(transport.current(),"m10_02_00_00"));
        CHECK(owner.activated.has_position && owner.activated.position.x==departure.x && owner.activated.yaw==.7f);
        CHECK(transport.requestTransition("m18_01_00_00",1812110,departure,.7f));
        CHECK(transport.process(owner)==MapChange::Ready);
        CHECK(owner.activated.spawn_entity==1812110 && !owner.activated.has_position);
        transport.shutdown(owner);CHECK(!owner.session);
    }
    // The first Asylum journey needs the same bounded rollback as a return
    // journey. Its provisional Firelink state must never overwrite the saved
    // source state if destination loading or activation fails.
    for(unsigned failure=0;failure<3;++failure) {
        MapManager first;Host owner;
        owner.persistent.newGame(17);
        for(uint32_t flag:{16u,11810001u,11810000u})CHECK(owner.persistent.setFlag(flag));
        CHECK(owner.persistent.addSouls(2000));
        const auto departure_state=owner.persistent;
        CHECK(first.request("m18_01_00_00",1812961));CHECK(first.process(owner)==MapChange::Ready);
        CHECK(first.requestTransition("m10_02_00_00",1022960,departure,.7f));
        if(failure==0)owner.missing=true;
        if(failure==1)owner.fail_loads=1;
        if(failure==2)owner.fail_spawns=1;
        CHECK(first.process(owner)==(failure==0?MapChange::Unavailable:
              failure==1?MapChange::LoadFailed:MapChange::SpawnFailed));
        CHECK(first.active() && !std::strcmp(first.current(),"m18_01_00_00"));
        CHECK(owner.session && owner.session->npc && owner.session->reader && owner.session->gpu);
        if(failure)CHECK(owner.activated.has_position && owner.activated.position.x==departure.x);
        CHECK(ds::runtime::stageCrowReturnMap(owner.persistent,departure_state,100225,1002));
        CHECK(owner.persistent.currentMap()==1002 && owner.persistent.souls()==2000);
        CHECK(ds::runtime::stageCrowReturnMap(owner.persistent,departure_state,100225,1801));
        CHECK(owner.persistent.currentMap()==1801 && owner.persistent.flag(16) && owner.persistent.flag(11810001));
        CHECK(owner.persistent.revision()==departure_state.revision());
        ds::gameplay::AsylumSaveData saved{};saved.progression=owner.persistent.snapshot();
        saved.checkpoint_valid=true;saved.checkpoint_entity=1812961;
        saved.checkpoint_position=departure;saved.checkpoint_yaw=.7f;
        uint8_t bytes[ds::gameplay::AsylumSaveCodec::kMaxEncodedBytes];
        const size_t count=ds::gameplay::AsylumSaveCodec::encode(saved,bytes,sizeof(bytes));CHECK(count>0);
        ds::gameplay::AsylumSaveData restored{};
        CHECK(ds::gameplay::AsylumSaveCodec::decode(bytes,count,&restored));
        CHECK(restored.progression.current_map==1801 && restored.progression.souls==2000);
        owner.missing=false;
        CHECK(first.requestTransition("m10_02_00_00",1022960,departure,.7f));
        CHECK(first.process(owner)==MapChange::Ready);
        CHECK(owner.activated.spawn_entity==1022960 && !owner.activated.has_position);
        first.shutdown(owner);CHECK(!owner.session);
    }
    {
        ds::SceneData scene;dsf::MapInfo info{};scene.info=&info;ds::Vec3 point;float angle=0;
        std::strcpy(info.map_id,"m18_01_00_00");
        CHECK(ds::runtime::findMapSpawn(scene,1812110,&point,&angle));
        CHECK(std::fabs(point.x-3.27f)<.001f && std::fabs(point.y-209.84f)<.001f);
        CHECK(!ds::runtime::findMapSpawn(scene,1022121,&point,&angle));
        std::strcpy(info.map_id,"m10_02_00_00");CHECK(ds::runtime::findMapSpawn(scene,1022121,&point,&angle));
        CHECK(!ds::runtime::findMapSpawn(scene,1812110,&point,&angle));
    }
    std::printf("map manager: %u checks, 0 failures\n",checks);
}
