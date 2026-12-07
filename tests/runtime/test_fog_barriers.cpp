// Actual source-derived DSC/BVH and independent query geometry; failure injection is HOST only.
#include "gameplay/boss/taurus_fog_source.h"
#include "engine/collision/collision_query.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
static int fail_after=-1;
static unsigned allocations=0;
extern "C" void* __real_malloc(size_t);
extern "C" void* __real_calloc(size_t,size_t);
static bool rejectAllocation(){++allocations;if(fail_after<0)return false;if(fail_after==0)return true;--fail_after;return false;}
extern "C" void* __wrap_malloc(size_t n){return rejectAllocation()?nullptr:__real_malloc(n);}
extern "C" void* __wrap_calloc(size_t n,size_t s){return rejectAllocation()?nullptr:__real_calloc(n,s);}

static int part(const CollisionData& d,const char* name) {
    int result=-1;
    for(uint32_t i=0;i<d.part_count;++i)if(!std::strcmp(d.parts[i].name,name)){assert(result<0);result=int(i);}
    return result;
}
static void queryBarrier(const CollisionData& data,const CollisionWorld& world,CollisionQuery& query,unsigned gate,bool enabled) {
    // MSB object yaw and translation, not the VFX yaw (which differs by 180 degrees).
    const float yaw=(gate?-60.f:-100.f)*float(M_PI)/180;
    const Vec3 normal(std::sin(yaw),0,-std::cos(yaw));
    const Vec3 center=gate?Vec3(-3.940000057f,18.260000229f,111.910003662f):Vec3(51.409999847f,17.860000610f,118.690002441f);
    const int p=part(data,gate?"o1406_0000":"o1405_0000");assert(p>=0);
    for(float side:{-1.f,1.f}) {
        const Vec3 origin=center+normal*side;
        CollisionHit hit;RayHit direct;
        const bool q=query.raycast(origin,normal*-side,2,{},&hit);
        const bool w=world.raycast(origin,normal*-side,2,&direct);
        assert((q&&hit.surface.part==p)==enabled);
        assert((w&&direct.part==p)==enabled);
        const bool sweep=query.sweepCapsule(origin,origin+Vec3(0,.65f,0),.25f,normal*(-side*2),{},&hit);
        assert((sweep&&hit.surface.part==p)==enabled);
    }
}
int main(int argc,char** argv) {
    assert(argc==2);const std::string root=std::string(argv[1])+"/maps/m10_01_00_00/";
    CollisionData data;CollisionBvh bvh;CollisionWorld world;
    assert(loadCollision((root+"collision.dsc").c_str(),&data)==LoadError::None);
    assert(loadCollisionBvh((root+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
    const std::vector<float> original(data.vertices,data.vertices+3*data.vertex_count);
    const int entry=part(data,"o1405_0000"),exit=part(data,"o1406_0000");assert(entry>=0&&exit>=0);
    // Every reservation allocation fails independently: activation rejects without mutation.
    for(int failure=0;failure<7;++failure) {
        assert(world.init(&data));ObjectBarriers barriers;
        fail_after=failure;assert(!barriers.bind(world,taurus_fog_source::kBarriers,2));fail_after=-1;
        assert(barriers.count()==0&&barriers.errorEntity()!=0);
        assert(!std::memcmp(data.vertices,original.data(),original.size()*sizeof(float)));
        world.shutdown();
    }
    for(unsigned repeat=0;repeat<3;++repeat) {
        assert(world.init(&data));ObjectBarriers barriers;
        assert(barriers.bind(world,taurus_fog_source::kBarriers,2));assert(barriers.count()==2);
        assert(barriers.part(1011890)==entry&&barriers.part(1011892)==exit);
        CollisionQuery file,grid,tree;
        assert(file.init(&world));CollisionQueryConfig cfg;cfg.broad_phase=CollisionBroadPhase::Grid;
        assert(grid.init(&world,cfg));cfg.broad_phase=CollisionBroadPhase::Bvh;cfg.bvh=&bvh;assert(tree.init(&world,cfg));
        for(auto* q:{&file,&grid,&tree})for(unsigned i=0;i<2;++i)queryBarrier(data,world,*q,i,true);
        const auto before=allocations;fail_after=0;
        for(unsigned frame=0;frame<120;++frame)assert(barriers.apply(true));
        assert(barriers.apply(false)); // prepared at bind: succeeds even with every new allocation denied
        for(unsigned frame=0;frame<120;++frame)assert(barriers.apply(false));
        fail_after=-1;assert(before==allocations);
        for(auto* q:{&file,&grid,&tree})for(unsigned i=0;i<2;++i)queryBarrier(data,world,*q,i,false);
        // All unrelated vertices survive completion byte for byte.
        for(uint32_t t=0;t<data.triangle_count;++t)if(data.triangles[t].part!=entry&&data.triangles[t].part!=exit)
            for(auto v:data.triangles[t].v)assert(!std::memcmp(data.vertices+3*v,original.data()+3*v,3*sizeof(float)));
        assert(barriers.bind(world,taurus_fog_source::kBarriers,2));assert(barriers.apply(false));
        file.shutdown();grid.shutdown();tree.shutdown();barriers.clear();world.shutdown();
        assert(barriers.count()==0&&barriers.part(1011890)<0);
        assert(!std::memcmp(data.vertices,original.data(),original.size()*sizeof(float)));
    }
    auto* parts=const_cast<dsf::CollPart*>(data.parts);
    auto* triangles=const_cast<dsf::CollTriangle*>(data.triangles);
    // Resident table permutation does not affect identity or query behavior.
    std::swap(parts[entry],parts[exit]);
    for(uint32_t i=0;i<data.triangle_count;++i){auto& p=triangles[i].part;if(p==entry)p=exit;else if(p==exit)p=entry;}
    assert(world.init(&data));ObjectBarriers barriers;
    assert(barriers.bind(world,taurus_fog_source::kBarriers,2));assert(barriers.part(1011890)==exit);
    assert(barriers.apply(false));barriers.clear();world.shutdown();
    std::swap(parts[entry],parts[exit]);
    for(uint32_t i=0;i<data.triangle_count;++i){auto& p=triangles[i].part;if(p==entry)p=exit;else if(p==exit)p=entry;}
    // Missing, duplicate, mismatched bounds/role and shared vertex bindings reject.
    const auto saved=parts[entry];
    for(unsigned defect=0;defect<4;++defect) {
        parts[entry]=saved;
        if(defect==0)std::strcpy(parts[entry].name,"missing");
        if(defect==1)std::strcpy(parts[entry].name,parts[exit].name);
        if(defect==2)parts[entry].aabb_min[0]+=1;
        if(defect==3)parts[entry].flags|=dsf::kCollPartDoor;
        assert(world.init(&data));assert(!barriers.bind(world,taurus_fog_source::kBarriers,2));world.shutdown();
    }
    parts[entry]=saved;
    uint32_t et=0,ot=0;
    while(triangles[et].part!=entry)++et;
    while(triangles[ot].part==entry)++ot;
    const auto vertex=triangles[ot].v[0];triangles[ot].v[0]=triangles[et].v[0];
    assert(world.init(&data));assert(!barriers.bind(world,taurus_fog_source::kBarriers,2));world.shutdown();triangles[ot].v[0]=vertex;
    assert(!std::memcmp(data.vertices,original.data(),original.size()*sizeof(float)));
    std::printf("FOG_BARRIERS source_shape=2 real_triangles=24 allocation_failures=7 repeat_lifecycle=3 query_paths=direct,file,grid,bvh steady_allocations=0 sizeof_world=%zu sizeof_bindings=%zu\n",sizeof(world),sizeof(barriers));
    freeCollisionBvh(&bvh);freeCollision(&data);
}
