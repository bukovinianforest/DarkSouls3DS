#include "visuals/contact_shadow.h"
#include "engine/collision/collision_world.h"
#include "../engine/collision_test_util.h"
#include "lighting/preview/lighting_views.h"
#include "plain_contact_shadow.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
using namespace ds;
using namespace ds::visuals;
static unsigned checks=0;
static ContactShadowScratch scratch;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
static void floor(coltest::TestWorld& w,float x0,float z0,float x1,float z1,float y) {
    w.quad({x0,y,z0},{x0,y,z1},{x1,y,z1},{x1,y,z0});
}
// The same shadow, byte for byte, as the plain way to work it out gives.
static void same(const ContactShadowInfo& r,const SurfaceVertex* v,const ShadowCaster& c,const Vec3& eye,const CollisionQuery& q,
                 const CollisionData& mesh) {
    static SurfaceVertex other[kContactShadowVertices];
    const auto p=plain::buildContactShadow(c,eye,q,mesh,other);
    CHECK(r.vertices==p.vertices && !std::memcmp(v,other,r.vertices*sizeof(SurfaceVertex)));
    CHECK(r.grounded==p.grounded && r.queries==p.queries && r.receiver_overflow==p.receiver_overflow);
    CHECK(r.clipped_rays==p.clipped_rays && r.rejected_sectors==p.rejected_sectors);
    CHECK(!std::memcmp(&r.alpha,&p.alpha,sizeof(float)) && !std::memcmp(&r.ground,&p.ground,sizeof(Vec3)));
}
static ContactShadowInfo make(coltest::TestWorld& w,const ShadowCaster& c,SurfaceVertex* out) {
    w.finish();CollisionWorld world;CHECK(world.init(&w.data));CollisionQuery q;CHECK(q.init(&world));
    const Vec3 eye=c.feet+Vec3(0,2,-3);
    const auto result=buildContactShadow(c,eye,q,w.data,scratch,out,kContactShadowVertices);
    same(result,out,c,eye,q,w.data);
    CHECK(result.queries<=2);CHECK(result.vertices<=kContactShadowVertices);
    CHECK(result.vertices%9==0);
    q.shutdown();world.shutdown();return result;
}
static void onPlane(const ContactShadowInfo& r,const SurfaceVertex* v,const Vec3& n) {
    for(unsigned i=0;i<r.vertices;++i) {
        const Vec3 p(v[i].position[0],v[i].position[1]-.018f,v[i].position[2]);
        CHECK(std::fabs(dot(p-r.ground,n))<.00002f);
        CHECK(v[i].color[0]==0 && v[i].color[1]==0 && v[i].color[2]==0);
    }
}
int main(int argc,char** argv) {
    SurfaceVertex v[kContactShadowVertices+1];
    {
        coltest::TestWorld w;floor(w,-5,-5,5,5,0);
        const auto r=make(w,{{0,0,0},.65f},v);CHECK(r.grounded && r.vertices==108 && r.clipped_rays==0);
        onPlane(r,v,{0,1,0});CHECK(v[0].color[3]==132 && v[4].color[3]==0);
        SurfaceVertex again[kContactShadowVertices];make(w,{{0,0,0},.65f},again);
        CHECK(!std::memcmp(v,again,sizeof(again)));
    }
    {
        coltest::TestWorld w;
        // Old code's 0.25 m step was accepted by its 0.3 m height tolerance, then interpolated
        // midpoints at y=.125 through empty space. Keep this shadow on the current tread.
        floor(w,-3,-3,3,.2f,0);floor(w,-3,.2f,3,3,.25f);
        w.quad({-3,0,.2f},{-3,.25f,.2f},{3,.25f,.2f},{3,0,.2f});
        auto r=make(w,{{0,0,0},.65f},v);CHECK(r.vertices>0 && r.clipped_rays>0);onPlane(r,v,{0,1,0});
        for(unsigned i=0;i<r.vertices;++i)CHECK(v[i].position[2]<.2f);
        r=make(w,{{0,.25f,.4f},.65f},v);CHECK(r.vertices>0 && r.clipped_rays>0);onPlane(r,v,{0,1,0});
        for(unsigned i=0;i<r.vertices;++i)CHECK(v[i].position[2]>=.2f-.00001f);
    }
    {
        coltest::TestWorld w;floor(w,-3,-3,3,3,0);
        // Same floor exists beyond a thin wall: a vertical-only projection must not cross it.
        w.quad({.2f,0,-3},{.2f,2,-3},{.2f,2,3},{.2f,0,3});
        const auto r=make(w,{{0,0,0},.65f},v);CHECK(r.clipped_rays>0);onPlane(r,v,{0,1,0});
        for(unsigned i=0;i<r.vertices;++i)CHECK(v[i].position[0]<.2f);
    }
    {
        coltest::TestWorld w;w.quad({-3,-1.5f,-3},{-3,1.5f,3},{3,1.5f,3},{3,-1.5f,-3});
        const auto r=make(w,{{0,0,0},.65f},v);CHECK(r.vertices==108 && !r.clipped_rays);
        onPlane(r,v,normalize(Vec3(0,1,-.5f)));
    }
    {
        coltest::TestWorld w;floor(w,-3,-3,.1f,3,0);floor(w,.15f,-3,3,3,0);
        const auto r=make(w,{{0,0,0},.65f},v);CHECK(r.vertices && r.clipped_rays);
        // The other side has the same height/normal: interval connectivity must stop at the gap.
        for(unsigned i=0;i<r.vertices;++i)CHECK(v[i].position[0]<.1f);
    }
    for(int angle=0;angle<24;++angle) {
        const float a=angle*6.28318530718f/24;const Vec3 n(std::cos(a),0,std::sin(a)),t(-n.z,0,n.x);
        coltest::TestWorld w;floor(w,-4,-4,4,4,0);
        const Vec3 c=n*.2f;
        w.quad(c-t*3,c-t*3+Vec3(0,2,0),c+t*3+Vec3(0,2,0),c+t*3);
        const auto r=make(w,{{0,0,0},.65f},v);CHECK(r.vertices && r.clipped_rays);
        for(unsigned i=0;i<r.vertices;++i)CHECK(dot(Vec3(v[i].position[0],0,v[i].position[2]),n)<.2f);
    }
    {
        coltest::TestWorld w;floor(w,-3,-3,3,3,0);
        w.quad({.2f,0,-3},{.2f,2,-3},{.2f,2,3},{.2f,0,3},1);
        w.part_flags={0,dsf::kCollPartObject|dsf::kCollPartDoor};w.finish();
        CollisionWorld world;CHECK(world.init(&w.data));CollisionQuery q;CHECK(q.init(&world));
        const ShadowCaster caster{{0,0,0},.65f};const Vec3 eye(0,2,-3);
        auto r=buildContactShadow(caster,eye,q,w.data,scratch,v,108);CHECK(r.vertices);
        for(unsigned i=0;i<r.vertices;++i)CHECK(v[i].position[0]<.2f);
        CHECK(world.setPartEnabled(1,false));
        r=buildContactShadow(caster,eye,q,w.data,scratch,v,108);CHECK(r.vertices==108 && !r.clipped_rays);
        CHECK(world.setPartEnabled(1,true));
        r=buildContactShadow(caster,eye,q,w.data,scratch,v,108);CHECK(r.vertices);
        for(unsigned i=0;i<r.vertices;++i)CHECK(v[i].position[0]<.2f);
        q.shutdown();world.shutdown();
    }
    {
        coltest::TestWorld w;
        // Dense receiver limit is bounded, explicit, and fails closed without writing a decal.
        for(unsigned i=0;i<kContactShadowReceivers/2+1;++i)floor(w,-3,-3,3,3,0);
        const auto r=make(w,{{0,0,0},.65f},v);
        CHECK(r.grounded && r.receiver_overflow && !r.vertices && r.queries==2);
    }
    {
        coltest::TestWorld w;floor(w,-3,-3,3,3,0);floor(w,-3,-3,3,3,-1);
        auto r=make(w,{{0,0,0},1.5f},v);CHECK(r.vertices==108 && r.ground.y==0);
        r=make(w,{{0,1.49f,0},.65f},v);CHECK(r.alpha>0 && r.alpha<.01f);
        r=make(w,{{0,2,0},.65f},v);CHECK(!r.grounded && r.vertices==0);
        w.finish();CollisionWorld world;CHECK(world.init(&w.data));CollisionQuery q;CHECK(q.init(&world));
        std::memset(v,0x5a,sizeof(v));SurfaceVertex before[109];std::memcpy(before,v,sizeof(v));
        CHECK(!buildContactShadow({{0,0,0},.65f},{0,2,-3},q,w.data,scratch,v,107).vertices);
        CHECK(!std::memcmp(before,v,sizeof(v)));
        for(float bad:{0.f,-1.f,4.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
            CHECK(!buildContactShadow({{0,0,0},bad},{0,2,-3},q,w.data,scratch,v,108).vertices);
        CHECK(!buildContactShadow({{0,0,0},.65f},{0,0,-18},q,w.data,scratch,v,108).vertices);
        q.shutdown();world.shutdown();
    }
    if(argc>1) {
        CollisionData data;CHECK(loadCollision(argv[1],&data)==LoadError::None);
        {CollisionWorld world;CHECK(world.init(&data));CollisionQuery q;CHECK(q.init(&world));
        CollisionBvh bvh;CollisionQuery accelerated;
        if(argc>2) {
            CHECK(loadCollisionBvh(argv[2],data,&bvh)==LoadError::None);
            CollisionQueryConfig cfg;cfg.bvh=&bvh;cfg.broad_phase=CollisionBroadPhase::Bvh;
            CHECK(accelerated.init(&world,cfg));
        }
        // Anywhere on walkable ground, at the feet or above, any size of caster, up to the fade distance.
        std::vector<uint32_t> walkable;
        for(uint32_t t=0;t<data.triangle_count;++t)if(data.triangles[t].flags&1)walkable.push_back(t);
        std::mt19937 random(7);std::uniform_real_distribution<float> unit(0,1);unsigned drawn=0,clipped=0;
        for(unsigned i=0;i<20000;++i) {
            const auto& t=data.triangles[walkable[random()%walkable.size()]];float a=unit(random),b=unit(random);if(a+b>1){a=1-a;b=1-b;}
            const Vec3 p0=vec3(data.vertices+3*t.v[0]),p1=vec3(data.vertices+3*t.v[1]),p2=vec3(data.vertices+3*t.v[2]);
            Vec3 feet=p0+(p1-p0)*a+(p2-p0)*b;if(i%3==0)feet.y+=unit(random)*1.6f-.1f;
            const ShadowCaster caster{feet,i%4==3 ? 1.5f : i%16==5 ? .1f+2.9f*unit(random) : .65f};
            const Vec3 eye=feet+Vec3(unit(random)*2-1,unit(random),unit(random)*2-1)*(i%5 ? 5.f : 18.f);
            const auto& query=accelerated.valid() ? accelerated : q;
            const auto r=buildContactShadow(caster,eye,query,data,scratch,v,108);same(r,v,caster,eye,query,data);
            drawn+=r.vertices!=0;clipped+=r.clipped_rays!=0;
        }
        CHECK(drawn>10000 && clipped>5000);
        unsigned grounded=0,maxq=0,overflows=0,maxreceivers=0;
        // Real triangle centroids across walkable map geometry, both humanoid and boss footprints.
        const unsigned stride=std::max(1u,data.triangle_count/300u);
        for(unsigned t=0;t<data.triangle_count;t+=stride)if(data.triangles[t].flags&1) {
            Vec3 feet;
            for(unsigned k=0;k<3;++k)feet=feet+vec3(data.vertices+3*data.triangles[t].v[k])*(1.f/3);
            const auto r=buildContactShadow({feet,.65f},feet+Vec3(0,2,-3),q,data,scratch,v,108);
            CHECK(r.queries<=2 && r.vertices<=108);maxq=std::max(maxq,r.queries);
            overflows+=r.receiver_overflow;maxreceivers=std::max(maxreceivers,r.receiver_triangles);
            if(accelerated.valid()) {
                SurfaceVertex fast[108];
                const auto other=buildContactShadow({feet,.65f},feet+Vec3(0,2,-3),accelerated,data,scratch,fast,108);
                CHECK(r.vertices==other.vertices && r.queries==other.queries);
                CHECK(!std::memcmp(v,fast,r.vertices*sizeof(SurfaceVertex)));
            }
            if(r.vertices){++grounded;GroundHit h;CHECK(q.groundQuery(feet,.15f,1.5f,0,&h));onPlane(r,v,h.normal);}
        }
        CHECK(grounded>80 && !overflows);
        std::printf("real map shadows: %u grounded footprints, maximum %u queries / %u receivers, %u overflows; workspace %zu bytes\n",
                    grounded,maxq,maxreceivers,overflows,sizeof(scratch));
        for(int i=0;i<preview::viewCount();++i) {
            const auto& view=preview::view(i);
            for(int k=0;k<view.char_count;++k) {
                const auto& c=view.chars[k];Vec3 feet(c.pos[0],c.pos[1],c.pos[2]);
                feet.y=preview::floorBelow(world,feet,2,feet.y);
                const auto r=buildContactShadow({feet,!std::strcmp(c.model,"c2232") ? 1.5f : .65f},vec3(view.eye),
                                               accelerated.valid() ? accelerated : q,data,scratch,v,108);
                CHECK(!r.receiver_overflow && r.queries<=2);
            }
        }
        q.shutdown();accelerated.shutdown();freeCollisionBvh(&bvh);world.shutdown();}
        freeCollision(&data);
    }
    std::printf("contact shadows: %u checks passed\n",checks);
}
