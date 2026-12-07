#include "engine/assets/scene_file.h"
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include "engine/nav/navmesh.h"
#include "engine/nav/nav_query.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "gameplay/progression/firelink_encounter_tables.h"
#include <cstdio>
#include <cmath>
using namespace ds;
int main(int argc,char** argv) {
    if(argc!=2)return 2;char path[1024];std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);
    unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
    for(int repeat=0;repeat<3;++repeat) {
        CollisionData data;CHECK(loadCollision(path,&data)==LoadError::None);
        CollisionWorld world;CHECK(world.init(&data));CollisionQuery collision;CHECK(collision.init(&world));
        NavMesh nav;CHECK(nav.init(&data));NavQuery query;CHECK(query.init(&nav,4096));
        const auto& p=ds::gameplay::firelink_source::kArrival;const Vec3 arrival(p.x,p.y,p.z);
        GroundHit ground;CHECK(collision.groundQuery(arrival,0.6f,1.5f,0,&ground));
        CHECK(std::fabs(ground.height-arrival.y)<1.0f);
        std::printf("Firelink arrival ground %.5f source %.5f part=%lu tri=%lu polys=%lu\n",ground.height,p.y,
                    (unsigned long)ground.surface.part,(unsigned long)ground.surface.triangle,(unsigned long)nav.polyCount());
        NavPoint projected;CHECK(nav.projectPoint(arrival,1.0f,2.0f,NavFilter(),&projected));
        for(const auto& n:ds::gameplay::firelink_source::kNpcs) {
            const Vec3 point(n.point.x,n.point.y,n.point.z);
            // Anastacia is a fixed actor behind the barred cell: the original collision
            // has no walkable floor at her origin. Validate the player's approach instead.
            if(n.entity==6060) {
                CHECK(!collision.groundQuery(point,0.6f,2.0f,0,&ground));
                CHECK(collision.groundQuery(Vec3(-53.07f,-64.6f,-50.8f),0.6f,2.0f,0,&ground));
                // Real-asset regression: the model is behind a wall, but its ESD
                // runs on c1000_0001 in front of the bars. Do not weaken LOS.
                const Vec3 feet(-53.065f,-64.620f,-50.801f);
                const Vec3 anchor(n.interaction.x,n.interaction.y,n.interaction.z);
                CHECK(length(anchor-Vec3(-53.17f,-64.63f,-50.15f))<0.001f);
                CHECK(length(anchor-feet)<1.5f);
                CollisionHit hit;
                const Vec3 blocked=point-feet,clear=anchor-feet;
                CHECK(collision.raycast(feet+Vec3(0,0.5f,0),blocked*(1.0f/length(blocked)),length(blocked),CollisionFilter(),&hit));
                CHECK(!collision.raycast(feet+Vec3(0,0.5f,0),clear*(1.0f/length(clear)),length(clear),CollisionFilter(),&hit));
            } else {
                CHECK(collision.groundQuery(point,0.6f,2.0f,0,&ground));
                CHECK(length(point-Vec3(n.interaction.x,n.interaction.y,n.interaction.z))<0.001f);
            }
            std::printf("NPC %lu support%s=%.3f\n",(unsigned long)n.entity,n.entity==6060?" (player approach)":"",ground.height);
        }
        // Source navmesh excludes the fire pit itself; walking targets its perimeter.
        CHECK(collision.groundQuery(Vec3(-51.8f,-60.1f,-55.7f),0.6f,2.0f,0,&ground));
        CHECK(!nav.projectPoint(Vec3(-51.8f,-60.1f,-55.7f),1.0f,2.0f,NavFilter(),&projected));
        NavPoint start,goal;
        CHECK(nav.projectPoint(arrival,1.0f,2.0f,NavFilter(),&start));
        CHECK(nav.projectPoint(Vec3(-51.8f,-60.1f,-54.45f),1.0f,2.0f,NavFilter(),&goal));
        NavPath path;CHECK(query.findPath(start,goal,NavFilter(),&path,4096)==NavStatus::Success);
        CHECK(query.pathValid(path,NavFilter()));
        const auto& merchant=ds::gameplay::firelink_encounter::kMerchant;
        const Vec3 approach=Vec3(merchant.x,merchant.y,merchant.z)+Vec3(std::sin(merchant.yaw),0,std::cos(merchant.yaw))*1.5f;
        // Use the actual source origin: the earlier arbitrary point 1.1 m to
        // its south is on solid collision but outside the narrow source NVM.
        const Vec3 rat(-16.723f,-33.949f,-11.753f);
        NavPoint rat_nav,merchant_nav;
        CHECK(collision.groundQuery(approach,0.8f,2.0f,0,&ground));
        std::printf("Merchant player support=%.5f at %.5f %.5f %.5f\n",ground.height,approach.x,approach.y,approach.z);
        CHECK(std::fabs(ground.height-approach.y)<.8f);
        CHECK(collision.groundQuery(rat,0.8f,2.0f,0,&ground));
        CHECK(nav.projectPoint(rat,1.0f,2.0f,NavFilter(),&rat_nav));
        CHECK(nav.projectPoint(approach,1.0f,2.0f,NavFilter(),&merchant_nav));
        NavPath tunnel;CHECK(query.findPath(rat_nav,merchant_nav,NavFilter(),&tunnel,4096)==NavStatus::Success);
        CHECK(query.pathValid(tunnel,NavFilter()));
        std::printf("Rat to merchant tunnel: points=%u\n",tunnel.point_count);
        query.shutdown();nav.shutdown();collision.shutdown();world.shutdown();freeCollision(&data);
    }
    std::printf("Firelink spatial: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
