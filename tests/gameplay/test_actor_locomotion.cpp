// Real source clip + clock + bridge collision. No long route driver.
#include "gameplay/character/actor_animation.h"
#include "engine/nav/agent_motion.h"
#include "engine/collision/collision_world.h"
#include <cstdio>
#include <vector>
using namespace ds;using namespace ds::gameplay;
static int failures=0;
#define CHECK(x) do{if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    char path[1024];std::snprintf(path,sizeof(path),"%s/chars/c2550/c2550.dsa",argv[1]);
    CharacterData data;if(loadCharacter(path,&data)!=LoadError::None)return 2;
    AnimationSystem animation;CHECK(animation.init());const int model=animation.registerModel(&data);
    const auto handle=animation.create(model);CHECK(animation.valid(handle));
    const int idle=animation.findClip(model,0),walk=animation.findClip(model,200);if(walk<0)return 2;
    std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);
    CollisionData collision;if(loadCollision(path,&collision)!=LoadError::None)return 2;
    CollisionWorld world;CHECK(world.init(&collision));CollisionQuery query;CHECK(query.init(&world));
    NavMesh nav;CHECK(nav.init(&collision));
    NavPath route;route.point_count=2;route.points[0]={12.42f,9.55f,42.78f};route.points[1]={3.85f,9.56f,51.56f};
    route.segments[0].type=NavTransition::Walk;Vec3 feet=route.points[0];float travel=0;
    CHECK(playActorLocomotion(animation,handle,walk,idle,0));const float dt=1.f/30;
    for(int i=0;i<44;++i) {
        CHECK(playActorLocomotion(animation,handle,walk,idle,.18f));CHECK(animation.speed(handle)==1);
        float distance=0;CHECK(actorLocomotionDistance(data,walk,animation.time(handle),dt,&distance));
        NavMoveOutput moved;
        CHECK(stepAlongPath(nav,query,route,1,feet,distance/dt,dt,NavFilter(),nullptr,0,NavAgentSettings(),&moved));
        CHECK(moved.result==NavMoveResult::Moved);CHECK(moved.on_ground);
        const Vec3 delta=moved.feet-feet;const float actual=std::sqrt(delta.x*delta.x+delta.z*delta.z);
        CHECK(std::fabs(actual-distance)<.00001f);feet=moved.feet;travel+=actual;animation.update(dt);
    }
    Vec3 root;CHECK(rootMotionDelta(data,walk,0,data.anims[walk].duration,&root));CHECK(std::fabs(travel-root.z)<.0001f);
    for(uint32_t id:{200u,201u,202u,203u,500u}) {
        const int clip=animation.findClip(model,id);CHECK(clip>=0);if(clip<0)continue;
        const float duration=data.anims[clip].duration;float a=0,b=0,head=0;
        CHECK(actorLocomotionDistance(data,clip,duration-.02f,.04f,&a));
        CHECK(actorLocomotionDistance(data,clip,duration-.02f,.02f,&b));
        CHECK(actorLocomotionDistance(data,clip,0,.02f,&head));CHECK(std::fabs(a-b-head)<.00001f);
        CHECK(actorLocomotionDistance(data,clip,0,2*duration,&a));
        CHECK(actorLocomotionDistance(data,clip,0,duration,&b));CHECK(std::fabs(a-2*b)<.00001f);
    }
    std::vector<Mat34> pose(data.bone_count),skin(data.bone_count);const int toe=animation.findBone(model,"L Toe0");if(toe<0)return 2;
    evaluatePose(data,walk,.4f,pose.data(),skin.data());const float z0=pose[toe].m[2][3],y0=pose[toe].m[1][3];
    evaluatePose(data,walk,.8f,pose.data(),skin.data());const float dz=pose[toe].m[2][3]-z0;
    float step=0;CHECK(actorLocomotionDistance(data,walk,.4f,.4f,&step));
    CHECK(std::fabs(y0)<.01f && std::fabs(pose[toe].m[1][3])<.01f);
    CHECK(.9f*.4f+dz>.12f);CHECK(std::fabs(step+dz)<.001f);
    std::printf("c2550/200 rate=1 cycle travel=%.8f source=%.8f; stance .4-.8s old drift=%.8f root drift=%.8f\n",travel,root.z,.9f*.4f+dz,step+dz);
    CharacterData missing=data;missing.root_motion=nullptr;
    CHECK(!actorLocomotionDistance(missing,walk,0,dt,&step));CHECK(step==0);
    CHECK(!actorLocomotionDistance(data,-1,0,dt,&step));CHECK(!actorLocomotionDistance(data,walk,0,-dt,&step));
    CHECK(nextPathWaypoint(route,0,route.points[0],.45f)==1);CHECK(nextPathWaypoint(route,1,route.points[1],.45f)==2);
    NavPath corners=route;corners.point_count=3;corners.points[2]=route.points[1];corners.points[1]=route.points[0];
    CHECK(nextPathWaypoint(corners,0,route.points[0],.45f)==2);
    nav.shutdown();query.shutdown();world.shutdown();freeCollision(&collision);animation.shutdown();freeCharacter(&data);
    std::printf("actor locomotion failures=%d\n",failures);return failures?1:0;
}
