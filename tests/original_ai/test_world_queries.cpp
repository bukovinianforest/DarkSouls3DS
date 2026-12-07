#include "gameplay/ai/original_ai_world.h"
#include "engine/assets/scene_file.h"
#include <cmath>
#include <cstdio>
using namespace ds;using namespace ds::gameplay;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main() {
    const float vertices[]={0,0,0, 10,0,0, 10,0,10, 0,0,10};
    dsf::NavTriangle triangles[2]{};triangles[0].v[0]=0;triangles[0].v[1]=1;triangles[0].v[2]=2;
    triangles[1].v[0]=0;triangles[1].v[1]=2;triangles[1].v[2]=3;
    for(auto& t:triangles)for(auto& a:t.adjacent)a=-1;
    triangles[0].adjacent[2]=1;triangles[1].adjacent[0]=0;
    CollisionData data;data.nav_vertices=vertices;data.nav_vertex_count=4;data.nav_triangles=triangles;data.nav_triangle_count=2;
    NavMesh nav;CHECK(nav.init(&data));OriginalAiWorld world;world.nav=&nav;world.feet=Vec3(2,0,2);world.player=Vec3(8,0,8);
    OriginalAiCall call;call.method="IsOnNearMeshByPos";call.count=3;
    for(auto& v:call.args)v.type=OriginalAiValue::Type::Number;
    call.args[0].number=-1;call.args[1].number=1;call.args[2].number=3;
    CHECK(OriginalAiWorld::query(&world,call)&&call.result.type==OriginalAiValue::Type::Boolean&&call.result.number==1);
    call.args[1].number=2;call.args[2].number=5;CHECK(OriginalAiWorld::query(&world,call)&&call.result.number==0);
    world.yaw=1.57079632679f;call.args[1].number=1;call.args[2].number=3;CHECK(OriginalAiWorld::query(&world,call)&&call.result.number==1);
    nav.setFlags(0,kNavFlagClosedDoor);nav.setFlags(1,kNavFlagClosedDoor);
    CHECK(OriginalAiWorld::query(&world,call)&&call.result.number==0);
    nav.setFlags(0,0);nav.setFlags(1,0);world.feet.y=10;
    CHECK(OriginalAiWorld::query(&world,call)&&call.result.number==0); // no floor/level snap fallback
    call.args[2].number=NAN;CHECK(!OriginalAiWorld::query(&world,call));
    call.method="UnknownNative";CHECK(!OriginalAiWorld::query(&world,call));
    std::puts("Native walk-only spatial queries: direction, boundaries, closed doors, level ambiguity and invalid inputs passed");
}
