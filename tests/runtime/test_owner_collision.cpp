// Reconstruction from supported owner CSV positions, not an exact HID replay.
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/character/character_controller.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);std::exit(1);}}while(0)
static void supportControls() {
    // Geometry fixtures isolate the new shape fallback: a wall/steep face is
    // not ground; the finite floor edge supports only within capsule reach.
    for(unsigned shape=0;shape<3;++shape) {
        float vertices[12]={-2,0,-2,-2,0,2,0,0,2,0,0,-2};
        if(shape==1)for(unsigned i=0;i<4;++i){vertices[i*3]=0;vertices[i*3+1]=(i==1||i==2)?3.f:0.f;vertices[i*3+2]=i<2?-2.f:2.f;}
        if(shape==2)for(unsigned i=0;i<4;++i)vertices[i*3+1]=vertices[i*3]*3.f;
        dsf::CollTriangle triangles[2]={{{0,1,2},0,0,uint8_t(shape==0)},{{0,2,3},0,0,uint8_t(shape==0)}};
        uint32_t indices[2]={0,1},offsets[2]={0,2};dsf::CollisionInfo info{};dsf::CollPart part{};CollisionData data;
        info.grid_origin[0]=info.grid_origin[1]=-10;info.grid_cell=20;info.grid_nx=info.grid_nz=1;
        data.info=&info;data.parts=&part;data.part_count=1;data.vertices=vertices;data.vertex_count=4;
        data.triangles=triangles;data.triangle_count=2;data.grid_indices=indices;data.grid_index_count=2;data.grid_offsets=offsets;
        CollisionWorld cw;CollisionQuery query;EngineWorldCollision world;
        CHECK(cw.init(&data));CHECK(query.init(&cw));CHECK(world.bind(&query));SurfaceHit hit;
        CHECK(!world.groundSupport({.4f,.1f,0},.4f,.32f,&hit)); // beyond edge, no invisible floor
        if(shape==0) {
            CHECK(world.groundSupport({.1f,.1f,0},.4f,.32f,&hit));CHECK(hit.normal.y>=.65f);
            CHECK(hit.point.y<=0 && hit.point.y>-.1f); // feet, not sphere tangent point
            CharacterController player;player.setStart({-.5f,0,0},0,&world);CHECK(player.grounded());
            PlayerInput input;input.move_x=1;
            for(unsigned tick=0;tick<120;++tick)player.update(input,0,1.f/60,&world);
            CHECK(!player.grounded() && player.position().y<-1); // ordinary edge still falls
        } else CHECK(!world.groundSupport({.1f,.1f,0},.4f,.32f,&hit));
        query.shutdown();cw.shutdown();
    }
}
// A walker rises one step (0.40 m) in a frame and no more. Flat faces across z: a floor at 0 that ends 5 cm before
// the first of 'tops' {from x, to x, height}, as floors in the game's maps do.
static float walkedRise(const float (*tops)[3],unsigned count,float from,float* most) {
    std::vector<float> v;std::vector<dsf::CollTriangle> tri;
    const auto face=[&](Vec3 a,Vec3 b,bool walk) { // x and y of an edge, drawn out along z
        const uint32_t k=uint32_t(v.size()/3);
        for(const Vec3& p:{Vec3(a.x,a.y,-3),Vec3(a.x,a.y,3),Vec3(b.x,b.y,3),Vec3(b.x,b.y,-3)}){v.push_back(p.x);v.push_back(p.y);v.push_back(p.z);}
        tri.push_back({{k,k+1,k+2},0,0,uint8_t(walk)});tri.push_back({{k,k+2,k+3},0,0,uint8_t(walk)});
    };
    float height=-1;face(Vec3(-3,0,0),Vec3(tops[0][0]-.05f,0,0),true);
    for(unsigned i=0;i<count;++i) {
        face(Vec3(tops[i][0],height,0),Vec3(tops[i][0],tops[i][2],0),false);
        face(Vec3(tops[i][0],tops[i][2],0),Vec3(tops[i][1],tops[i][2],0),true);height=tops[i][2];
    }
    std::vector<uint32_t> index;for(uint32_t i=0;i<tri.size();++i)index.push_back(i);
    uint32_t offsets[2]={0,uint32_t(tri.size())};dsf::CollisionInfo info{};dsf::CollPart part{};CollisionData data;
    info.grid_origin[0]=info.grid_origin[1]=-10;info.grid_cell=20;info.grid_nx=info.grid_nz=1;
    data.info=&info;data.parts=&part;data.part_count=1;data.vertices=v.data();data.vertex_count=uint32_t(v.size()/3);
    data.triangles=tri.data();data.triangle_count=uint32_t(tri.size());data.grid_indices=index.data();data.grid_index_count=uint32_t(index.size());data.grid_offsets=offsets;
    CollisionWorld cw;CollisionQuery query;EngineWorldCollision world;CHECK(cw.init(&data));CHECK(query.init(&cw));CHECK(world.bind(&query));
    CharacterController player;player.setStart({from,0,0},0,&world);CHECK(player.grounded());
    PlayerInput input;input.move_x=1;*most=0;
    for(unsigned tick=0;tick<60;++tick) {
        const float before=player.position().y;player.update(input,0,1.f/60,&world);*most=std::fmax(*most,player.position().y-before);
    }
    const float y=player.position().y;query.shutdown();cw.shutdown();return y;
}
static void liftControls() {
    float most=0;const float step[1][3]={{0,3,.38f}},stairs[2][3]={{0,.25f,.35f},{.25f,3,.7f}};
    CHECK(walkedRise(step,1,-.6f,&most)>.37f && most<=.411f);
    CHECK(walkedRise(stairs,2,-.6f,&most)>.68f && most<=.411f);
    // The support sphere starts a step above the feet, so inside a wall of 0.45..0.75 m, and reports that start.
    for(const float height:{.45f,.55f,.65f,.75f,1.2f}) {
        const float wall[1][3]={{0,3,height}};const float y=walkedRise(wall,1,-.6f,&most);
        CHECK(std::fabs(y)<.01f && most<.01f);
    }
}
int main(int argc,char** argv){
    supportControls();liftControls();
    CHECK(argc==2);const std::string root=std::string(argv[1])+"/maps/m10_01_00_00/";
    CollisionData data;CollisionBvh bvh;CollisionWorld cw;CollisionQuery query;
    CHECK(loadCollision((root+"collision.dsc").c_str(),&data)==LoadError::None);
    CHECK(loadCollisionBvh((root+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
    CHECK(cw.init(&data));CollisionQueryConfig config;config.bvh=&bvh;CHECK(query.init(&cw,config));
    PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&data));
    EngineWorldCollision world;CHECK(world.bind(&query));CHECK(world.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
    CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&layers;
    CharacterController player;
    player.setStart({-15.0191f,-29.6065f,82.9665f},0,&world);CHECK(player.grounded());
    const Vec3 target(-15.5253f,-30.2478f,81.5029f);
    unsigned ungrounded=0,max_ungrounded=0;bool previous=true;
    for(unsigned tick=0;tick<720;++tick){
        const auto before=player.position();Vec3 d=target-before;d.y=0;
        PlayerInput input;
        // Walk from the recorded supported anchor toward the reported contact;
        // release the stick after 3s to observe whether gravity can finish.
        if(tick<180 && length(d)>.005f){d=normalize(d);input.move_x=d.x;input.move_z=-d.z;}
        player.update(input,0,1.f/60,&world);const auto feet=player.position();
        ungrounded=player.grounded()?0:ungrounded+1;max_ungrounded=std::max(max_ungrounded,ungrounded);
        if(tick%30==0 || previous!=player.grounded()){
            std::printf("tick=%u feet=(%.9f %.9f %.9f) grounded=%u vy=%.6f\n",tick,feet.x,feet.y,feet.z,unsigned(player.grounded()),player.verticalVelocity());
            auto support_filter=filter;support_filter.walkable_only=true;
            support_filter.accept_sweep_contact=[](const Vec3&,const Vec3& normal,const Vec3&,void*){return normal.y>=.65f;};
            CollisionHit support;const bool supports=query.sweepSphere(feet+Vec3(0,.32f+.04f,0),.32f,{0,-.08f,0},support_filter,&support);
            std::printf(" support sphere=%u bottom=%.7f normal_y=%.7f tri=%u penetrating=%u\n",unsigned(supports),feet.y+.04f-support.distance,support.normal.y,support.surface.triangle,unsigned(support.start_penetrating));
            OverlapContact contacts[16];const auto count=query.overlapCapsule(feet+Vec3(0,.32f-.02f,0),feet+Vec3(0,1.65f-.32f-.02f,0),.32f,filter,contacts,16);
            for(uint32_t i=0;i<count;++i){const auto& c=contacts[i];std::printf(" contact part=%s tri=%u flags=%u normal=(%.6f %.6f %.6f) point=(%.6f %.6f %.6f) depth=%.6f\n",data.parts[c.surface.part].name,c.surface.triangle,c.surface.flags,c.normal.x,c.normal.y,c.normal.z,c.point.x,c.point.y,c.point.z,c.depth);}
        }
        previous=player.grounded();
    }
    std::printf("OWNER_COLLISION max_ungrounded=%u final_grounded=%u\n",max_ungrounded,unsigned(player.grounded()));
    CHECK(max_ungrounded<180 && player.grounded());
    // A settled capsule can leave the contact area under ordinary stick input.
    const Vec3 exit(-15.0191f,-29.6065f,82.9665f);
    for(unsigned tick=0;tick<300;++tick){Vec3 d=exit-player.position();d.y=0;if(length(d)<.05f)break;d=normalize(d);PlayerInput input;input.move_x=d.x;input.move_z=-d.z;player.update(input,0,1.f/60,&world);}
    std::printf("OWNER_COLLISION exit=(%.7f %.7f %.7f) grounded=%u\n",player.position().x,player.position().y,player.position().z,unsigned(player.grounded()));
    CHECK(length(Vec3(player.position().x-exit.x,0,player.position().z-exit.z))<.1f);
    // Real walls that lifted a walker 0.5-0.9 m in one frame: start x y z and the direction in degrees.
    const float lifts[][4]={{10.85f,75.49f,-141.14f,294},{10.40f,75.40f,-140.52f,309},{92.96f,-2.60f,-73.28f,30},
        {58.06f,-13.33f,119.24f,228},{5.33f,-10.02f,63.05f,48}};
    for(const auto& l:lifts) {
        CharacterController walker;walker.setStart({l[0],l[1],l[2]},0,&world);CHECK(walker.grounded());float most=0;
        PlayerInput input;input.move_x=std::sin(l[3]*.01745329f);input.move_z=std::cos(l[3]*.01745329f);
        for(unsigned tick=0;tick<90;++tick) {
            const float before=walker.position().y;walker.update(input,0,1.f/60,&world);most=std::fmax(most,walker.position().y-before);
        }
        std::printf("OWNER_COLLISION highest rise in a frame %.3f from (%.2f %.2f %.2f)\n",most,l[0],l[1],l[2]);
        CHECK(most<=.411f);
    }
    query.shutdown();cw.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);
    CHECK(max_ungrounded<180);std::puts("OWNER_COLLISION supported approach/settle PASS");
}
