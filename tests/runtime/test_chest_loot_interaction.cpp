#include "gameplay/progression/chest_loot_interaction.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/progression/firelink_source_tables.h"
#include <cstdio>
#include <string>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char**argv) {
    if(argc!=2)return 2;
    const std::string root=std::string(argv[1])+"/maps/m10_02_00_00/";
    CollisionData data;CHECK(loadCollision((root+"collision.dsc").c_str(),&data)==LoadError::None);
    if(!data.data)return 1;
    CollisionWorld world;CHECK(world.init(&data));MapFallTriggers falls;CHECK(falls.bind(world,firelink_source::kFallParts));
    CollisionQuery query;CHECK(query.init(&world));PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&data));
    EngineWorldCollision movement;CHECK(movement.bind(&query));CHECK(movement.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
    int owner=-1,foreign=-1;
    for(uint32_t i=0;i<data.part_count;++i) {
        if(!std::strcmp(data.parts[i].name,"o0110_0000"))owner=int(i);
        if(!std::strcmp(data.parts[i].name,"o0110_0001"))foreign=int(i);
    }
    CHECK(owner>=0 && foreign>=0);
    const auto* chest=ChestLifecycle::source(1002,1021650);CHECK(chest);
    CharacterController player;player.setStart({-31.099033356f,-53.691261292f,-119.608482361f},0,&movement);
    for(unsigned i=0;i<120;++i)player.update({},0,1.f/60,&movement);
    CHECK(player.grounded());const Vec3 anchor(-30.1f,-53.54f,-119.6f);
    const auto before=player.position();
    CHECK(!canInteractAt(player,movement,anchor)); // real retained chest body occludes itself
    if(chest) {
        CHECK(canCollectChestAt(player,query,data,layers,*chest,owner,anchor));
        CHECK(!canCollectChestAt(player,query,data,layers,*chest,foreign,anchor));
        CHECK(!canCollectChestAt(player,query,data,layers,*chest,-1,anchor));
        CHECK(!canCollectChestAt(player,query,data,layers,*chest,int(data.part_count),anchor));
        auto wrong=*chest;wrong.entity=1021651;
        CHECK(!canCollectChestAt(player,query,data,layers,wrong,owner,anchor));
        CHECK(!canCollectChestAt(player,query,data,layers,*chest,owner,anchor+Vec3(0,2,0)));
        CHECK(!canCollectChestAt(player,query,data,layers,*chest,owner,anchor+Vec3(5,0,0)));
        CHECK(world.partEnabled(uint32_t(owner)) && world.partEnabled(uint32_t(foreign)));
        CHECK(length(player.position()-before)==0); // no actor/geometry mutation
        CHECK(!canInteractAt(player,movement,anchor)); // ordinary movement query remains solid
        player.kill();CHECK(!canCollectChestAt(player,query,data,layers,*chest,owner,anchor));
    }
    query.shutdown();world.shutdown();freeCollision(&data);
    std::printf("Chest loot visibility: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
