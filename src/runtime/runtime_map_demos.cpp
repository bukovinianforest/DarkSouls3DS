#include "game_runtime.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::initializeDemos() {
    if (cfg.demo_char && map_.actors.world.initialized()) {
        // Integration example (src/examples/character_demo.cpp): 4 m in front of the start position.
        // start_pos is an eye position: the floor of the start is 1.7 m lower; refine with collision.
        Vec3 center = vec3(map_.scene.data().info->start_pos) + forwardFromAngles(map_.scene.data().info->start_yaw, 0) * 4.0f - Vec3(0, 1.7f, 0);
        RayHit ground;
        bool grounded = cerr == LoadError::None && map_.world.raycastDown(center + Vec3(0, 1.0f, 0), 3.0f, &ground);
        if (grounded) center.y = ground.point.y;
        bool ok = map_.actors.demo.start(&map_.actors.world, &map_.actors.anim, "c2500", center);
        logf("demo character: %s at %.1f %.1f %.1f (%s)", ok ? "spawned through the public API" : "c2500 not loaded",
             center.x, center.y, center.z, grounded ? "on collision" : "start floor height");
    }
    if (cfg.demo_nav && map_.actors.world.initialized()) {
        // Integration example (src/examples/navigation_demo.cpp): paths around the start position.
        Vec3 home = vec3(map_.scene.data().info->start_pos) - Vec3(0, 1.7f, 0);
        bool ok = map_.actors.nav_demo.start(&map_.actors.world, &map_.actors.anim, "c2500", &map_.navmesh, &map_.nav_query, &map_.col_query, home, 12.0f);
        logf("navigation demo: %s", ok ? "walking navmesh paths through the public API" : "unavailable (no c2500 or navmesh)");
    }
    if (cfg.demo_api && map_.actors.world.initialized()) {
        // Integration example (src/examples/integration_demo.cpp): every public API, API camera active.
        examples::EngineApis apis;
        apis.world = &map_.actors.world;
        apis.anim = &map_.actors.anim;
        apis.collision = &map_.col_query;
        apis.nav = &map_.navmesh;
        apis.query = &map_.nav_query;
        apis.cameras = &map_.cameras;
        bool ok = map_.actors.api_demo.start(apis, "c2500", vec3(map_.scene.data().info->start_pos) - Vec3(0, 1.7f, 0));
        logf("api demo: %s (failed step %d)", ok ? "running" : "failed", map_.actors.api_demo.failedStep());
    }

}
}
