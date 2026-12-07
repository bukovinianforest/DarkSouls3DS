// Real-map regression for the low ceiling at Anastacia's approach. No renderer,
// progression or actor mutation: only the production camera and collision API.
#include "gameplay/camera/third_person_camera.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "engine/collision/collision_query.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}} while(0)
static bool clear(const WorldCollision& world,Vec3 a,Vec3 b) {
 const Vec3 d=b-a;const float n=length(d);SurfaceHit hit;
 return n<1e-4f || !world.raycast(a,d*(1/n),n,&hit) || hit.distance>=n-.02f;
}
int main(int argc,char**argv) {
 if(argc!=2)return 2;char path[1024];std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);
 CollisionData data;CHECK(loadCollision(path,&data)==LoadError::None);if(!data.data)return 1;
 CollisionWorld world;CHECK(world.init(&data));CollisionQuery query;CHECK(query.init(&world));
 EngineWorldCollision collision;CHECK(collision.bind(&query));MapFallTriggers falls;CHECK(falls.bind(world,firelink_source::kFallParts));
 for(float dt:{1.f/60,1.f/30,1.f/20}) {
  ThirdPersonCamera camera;CameraSubject s;s.feet={-53.050f,-64.615f,-50.632f};s.yaw=0;
  camera.reset(s.feet,-1.231f,&collision);float last=camera.collisionDistance(),max_step=0,last_yaw=camera.orbitYaw(),max_turn=0;
  bool sight_clear=true;unsigned max_rays=0;
  for(unsigned i=0;i<unsigned(6/dt);++i) {
   camera.update(s,{},dt,&collision);
   // The dialogue lasts about a second. Recovery several seconds after the
   // conversation has ended does not make that interaction readable.
   if(i==unsigned(1.5f/dt)) {
    std::printf("Anastacia at 1.5 s: dt=%.6f distance=%.3f\n",dt,camera.collisionDistance());
    CHECK(camera.collisionDistance()>1.2f);
   }
   sight_clear &= clear(collision,s.feet+Vec3(0,camera.settings().height,0),camera.focus()) && clear(collision,camera.focus(),camera.position());
   max_rays=std::max(max_rays,camera.raysLastUpdate());max_step=std::fmax(max_step,camera.collisionDistance()-last);last=camera.collisionDistance();
   max_turn=std::fmax(max_turn,std::fabs(std::remainder(camera.orbitYaw()-last_yaw,6.2831853f)));last_yaw=camera.orbitYaw();
  }
  CHECK(sight_clear);CHECK(camera.collisionDistance()>2.5f);CHECK(camera.position().y<s.feet.y+2.0f);
  CHECK(max_rays<=6);CHECK(max_step<camera.settings().distance*(1-std::exp(-dt/camera.settings().return_time))+.001f);
  CHECK(camera.mode()==CameraMode::Follow);
  CHECK(max_turn<=camera.settings().max_turn_rate*dt+1e-5f);
  std::printf("Anastacia ceiling dt=%.6f distance=%.3f pitch=%.3f rays=%u clear=%u\n",dt,camera.collisionDistance(),camera.orbitPitch(),max_rays,unsigned(sight_clear));
  // Occlusion recovery must not override committed-action hold or manual orbit.
  camera.reset(s.feet,-1.231f,&collision);s.hold=true;const float held=camera.orbitYaw();
  for(unsigned i=0;i<unsigned(1/dt);++i)camera.update(s,{},dt,&collision);
  CHECK(camera.orbitYaw()==held);s.hold=false;
  camera.update(s,{1,0},dt,&collision);const float manual=camera.orbitYaw();
  for(unsigned i=0;i<unsigned(1/dt);++i)camera.update(s,{},dt,&collision);
  CHECK(camera.orbitYaw()==manual);
 }
 query.shutdown();world.shutdown();freeCollision(&data);
 std::printf("Firelink camera: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
