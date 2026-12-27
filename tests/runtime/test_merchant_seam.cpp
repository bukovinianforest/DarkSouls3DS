#include "runtime/burg_transition.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "gameplay/character/character_controller.h"
#include "engine/collision/collision_query.h"
#include <cassert>
#include <cstdio>
using namespace ds;using namespace ds::gameplay;using namespace ds::runtime;
struct Map {
    CollisionData data;CollisionWorld world;CollisionQuery query;EngineWorldCollision collision;PlayerCollisionLayers layers;MapFallTriggers falls;
    void load(const char* file,uint32_t id){assert(loadCollision(file,&data)==LoadError::None);assert(world.init(&data));assert(query.init(&world));if(id==1002)assert(falls.bind(world,firelink_source::kFallParts));assert(layers.bindSourceFilters(&data));assert(collision.bind(&query));assert(collision.setTriangleFilter(PlayerCollisionLayers::accept,&layers));}
    ~Map(){query.shutdown();world.shutdown();freeCollision(&data);}
};
int main(int argc,char**argv) {
    assert(argc==3);Map fire,burg;fire.load(argv[1],1002);burg.load(argv[2],1001);
    CharacterController player;player.setStart({-101.2391205f,-33.7849007f,40.9637299f},1.697699f,&fire.collision);
    PlayerInput input;input.move_z=1;BurgDepartureAnchor anchor;bool crossed=false;
    for(unsigned i=0;i<360;++i){auto before=player.position();anchor.observe(before,fire.collision);player.update(input,1.697699f,1.f/60,&fire.collision);
        if(crossesMerchantSeam(1002,before,player.position())){crossed=true;break;}}
    assert(crossed && anchor.valid() && player.health()>0);SurfaceHit support;auto entry=player.position();
    assert(burg.collision.ground(entry+Vec3(0,.4f,0),.8f,&support));assert(support.normal.y>=.65f);
    printf("native-trajectory handoff at %.7f %.7f %.7f destination=%s Y=%.7f rollback=(%.7f %.7f %.7f)\n",entry.x,entry.y,entry.z,burg.data.parts[support.part].name,support.point.y,anchor.position().x,anchor.position().y,anchor.position().z);
    // Source aperture midpoints on both sides, destination support and no bounce.
    const Vec3 mid(-104.49911499f,-33.70009804f,41.62059593f),n(-.52991823f,0,-.84804874f);
    const auto inside=mid-n*.16f,outside=mid+n*.12f;
    assert(crossesMerchantSeam(1002,inside,outside));assert(crossesMerchantSeam(1001,outside,inside));
    assert(!crossesMerchantSeam(1001,inside,outside));assert(!crossesMerchantSeam(1002,outside,inside));
    assert(!crossesMerchantSeam(1002,inside+Vec3(0,3,0),outside+Vec3(0,3,0)));
    assert(!crossesMerchantSeam(1801,inside,outside));assert(!crossesMerchantSeam(1002,inside-n*4,outside));
    assert(!crossesMerchantSeam(1002,inside+Vec3(5,0,5),outside+Vec3(5,0,5)));
    assert(fire.collision.ground(inside+Vec3(0,.4f,0),.8f,&support));assert(support.normal.y>=.65f);
    assert(!crossesBurgSeam(1002,inside,outside));
    // Rollback is the pre-existing supported anchor, never an arbitrary teleport.
    assert(fire.collision.ground(anchor.position()+Vec3(0,.4f,0),.8f,&support));
    puts("merchant seam PASS: recorded departure, exact destination support, bidirectional aperture, exclusion, rollback anchor");
}
