#include "gameplay/camera/adjacent_camera_collision.h"
#include "gameplay/camera/third_person_camera.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "runtime/maps/merchant_camera_source.h"
#include "runtime/burg_transition.h"
#include "runtime/map_manager.h"
#include "engine/collision/collision_query.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
using namespace ds;using namespace ds::gameplay;using namespace ds::runtime;
static unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#x);std::abort();}}while(0)
static size_t fail_malloc=0,fail_calloc=0;
extern "C" void* __real_malloc(size_t);
extern "C" void* __real_calloc(size_t,size_t);
extern "C" void* __wrap_malloc(size_t n){if(fail_malloc==n){fail_malloc=0;return nullptr;}return __real_malloc(n);}
extern "C" void* __wrap_calloc(size_t n,size_t z){if(fail_calloc==n*z){fail_calloc=0;return nullptr;}return __real_calloc(n,z);}
struct Map {
    CollisionData data;CollisionWorld world;CollisionQuery query;EngineWorldCollision active,reference;
    PlayerCollisionLayers layers;MapFallTriggers falls;const char* normal_part=nullptr;
    static bool normal(uint32_t t,void* user){auto& m=*static_cast<Map*>(user);return !std::strcmp(m.data.parts[m.data.triangles[t].part].name,m.normal_part);}
    void load(const char* file,uint32_t id){CHECK(loadCollision(file,&data)==LoadError::None);CHECK(world.init(&data));CHECK(query.init(&world));
        if(id==1002)CHECK(falls.bind(world,firelink_source::kFallParts));else CHECK(falls.bind(world,burg_source::kFallParts));
        CHECK(layers.bindSourceFilters(&data));CHECK(active.bind(&query));CHECK(active.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
        normal_part=id==1002?"h0031B2_0000":"h1127B1";CHECK(reference.bind(&query));CHECK(reference.setTriangleFilter(normal,this));}
    ~Map(){query.shutdown();world.shutdown();freeCollision(&data);}
};
// Full original neighbouring part, from full matching collision.dsc, is the
// oracle. Export provenance separately establishes these are ALL normal-solid
// parts intersecting the certified query volume; service surfaces are excluded.
struct Union final:WorldCollision {
    const WorldCollision& a;const WorldCollision& b;
    mutable unsigned offsets=0;
    Union(const WorldCollision& a_,const WorldCollision& b_):a(a_),b(b_){}
    bool valid()const override{return a.valid()&&b.valid();}
    bool raycast(const Vec3& o,const Vec3& d,float n,SurfaceHit* h)const override{
        SurfaceHit x,y;bool ax=a.raycast(o,d,n,&x),by=b.raycast(o,d,n,&y);
        if(by && (!ax||y.distance<x.distance)){if(h)*h=y;return true;}
        if(ax && h)*h=x;
        return ax;
    }
    int resolveCapsule(Vec3* p,float r,float h)const override{return a.resolveCapsule(p,r,h);}
};
static bool near(Vec3 a,Vec3 b){return length(a-b)<0.0003f;}
static void equalCamera(const ThirdPersonCamera& a,const ThirdPersonCamera& b){CHECK(near(a.position(),b.position()));CHECK(near(a.focus(),b.focus()));CHECK(std::fabs(a.collisionDistance()-b.collisionDistance())<.0003f);}
struct Host final:MapHost {
    const char* root;Map& fire;Map& burg;AdjacentCameraCollision patch;ThirdPersonCamera camera;unsigned loads=0,unloads=0;bool reject_burg=false;
    Host(const char* r,Map& f,Map& b):root(r),fire(f),burg(b){}
    bool available(const MapRequest&)override{return true;}
    bool load(const MapRequest& r)override{++loads;const bool isburg=world_maps::id(r.id)==1001;
        const auto& asset=merchant_camera_source::kAssets[isburg?0:1];
        return patch.load(reject_burg&&isburg?"/absent-camera":root,asset)==LoadError::None;}
    bool activate(const MapRequest& r)override {const auto& active=world_maps::id(r.id)==1001?burg.active:fire.active;
        camera.reset(r.has_position?r.position:Vec3(-104.49f,-33.70f,41.58f),1.064f,&patch.view(active));return true;}
    void suspend()override{} void unload()override{++unloads;patch.shutdown();CHECK(!patch.loaded()&&patch.residentBytes()==0&&!patch.valid());}
};
int main(int argc,char**argv){
    CHECK(argc==4);Map fire,burg;fire.load(argv[1],1002);burg.load(argv[2],1001);
    const char* root=argv[3];const Vec3 recorded(-104.4907f,-33.6055f,41.5827f);
    AdjacentCameraCollision patch;CHECK(patch.load(root,merchant_camera_source::kAssets[0])==LoadError::None);
    ThirdPersonCamera baseline,fixed,oracle;Union full(burg.active,fire.reference);
    baseline.reset(recorded,1.064f,&burg.active);fixed.reset(recorded,1.064f,&patch.view(burg.active));oracle.reset(recorded,1.064f,&full);
    std::printf("BASELINE distance=%.6f FIXED=%.6f FULL_SOURCE=%.6f adjacent_hits=%u\n",baseline.collisionDistance(),fixed.collisionDistance(),oracle.collisionDistance(),patch.contacts().adjacent_hits);
    CHECK(baseline.collisionDistance()>3.19f);CHECK(fixed.collisionDistance()>2.14f&&fixed.collisionDistance()<2.15f);equalCamera(fixed,oracle);CHECK(patch.contacts().queries==5&&patch.contacts().adjacent_hits>0);
    const Vec3 mid(-104.499115f,-33.700098f,41.620596f),n(-.52991823f,0,-.84804874f);
    const Vec3 feet[]={mid,mid+n*.3f,mid-n*.3f,mid+n*2.f,mid-n*2.f,mid+Vec3(2,.4f,0),mid+Vec3(-2,0,1),vec3(merchant_camera_source::kFeetMin),vec3(merchant_camera_source::kFeetMax)};
    unsigned ray_cases=0,lag_cases=0,adjacent_cases=0;
    for(unsigned side=0;side<2;++side){const auto& active=side?fire.active:burg.active;const auto& neighbour=side?burg.reference:fire.reference;Union expected(active,neighbour);
        CHECK(patch.load(root,merchant_camera_source::kAssets[side])==LoadError::None);
        std::printf("memory active=%u bytes=%u file=%u triangles=%u parts=%u linear=0\n",side?1002:1001,patch.residentBytes(),patch.data().size,patch.data().triangle_count,patch.data().part_count);
        for(const auto& p:feet)for(float pitch:{-.8f,-.12f,.55f})for(unsigned yaw=0;yaw<8;++yaw){
            const float y=float(yaw)*.785398163f;CameraSettings settings;settings.pitch=pitch;fixed.setSettings(settings);oracle.setSettings(settings);
            fixed.reset(p,y,&patch.view(active));oracle.reset(p,y,&expected);equalCamera(fixed,oracle);++ray_cases;
            adjacent_cases+=patch.contacts().adjacent_hits>0;
            // Actual place() focus-lag ray plus five offset probes, driven by a
            // changed subject, not by a single reconstructed central ray.
            fixed.update(p+n*.35f,{.3f,.2f},1.f/30,&patch.view(active));oracle.update(p+n*.35f,{.3f,.2f},1.f/30,&expected);
            CHECK(patch.contacts().queries==6);equalCamera(fixed,oracle);++lag_cases;
            fixed.setLockTarget(p+Vec3(1,1,2));oracle.setLockTarget(p+Vec3(1,1,2));
            CameraSubject subject{p,y,false,false};fixed.update(subject,{},1.f/30,&patch.view(active));oracle.update(subject,{},1.f/30,&expected);equalCamera(fixed,oracle);
            fixed.clearLockTarget();oracle.clearLockTarget();fixed.recenter();oracle.recenter();
            fixed.update(subject,{},1.f/30,&patch.view(active));oracle.update(subject,{},1.f/30,&expected);equalCamera(fixed,oracle);
        }
        // Nearby ordinary player support and collision adapter remain unchanged.
        SurfaceHit before,after;Vec3 supported=mid+n*(side?-.16f:.3f);
        bool a=active.ground(supported+Vec3(0,.4f,0),.8f,&before);patch.view(active);
        bool b=active.ground(supported+Vec3(0,.4f,0),.8f,&after);CHECK(a&&b&&near(before.point,after.point)&&before.part==after.part);
        const auto hash=crc32((side?fire:burg).data.data,(side?fire:burg).data.size);
        Vec3 ordinary=supported,through_view=supported;int contacts=active.resolveCapsule(&ordinary,.25f,1.7f);
        CHECK(patch.resolveCapsule(&through_view,.25f,1.7f)==contacts&&near(ordinary,through_view));
        patch.shutdown();CHECK(hash==crc32((side?fire:burg).data.data,(side?fire:burg).data.size));
    }
    CHECK(adjacent_cases>0);std::printf("solver reset/orbit/pitch=%u focus_lag=%u neighbouring_contact_cases=%u\n",ray_cases,lag_cases,adjacent_cases);
    // Repeated load/direct Continue attachment and release, including missing,
    // truncated, wrong-binding/corrupt data and both allocations failing.
    const auto asset=merchant_camera_source::kAssets[0];
    for(int i=0;i<8;++i){CHECK(patch.load(root,asset)==LoadError::None);patch.view(burg.active);patch.shutdown();patch.shutdown();CHECK(!patch.valid()&&!patch.loaded()&&patch.residentBytes()==0);}
    CHECK(patch.load("/missing",asset)==LoadError::FileNotFound);CHECK(!patch.loaded());
    fail_malloc=asset.bytes;CHECK(patch.load(root,asset)==LoadError::OutOfMemory);CHECK(!patch.loaded()&&!patch.residentBytes()&&!fail_malloc);
    fail_calloc=asset.triangles*4;CHECK(patch.load(root,asset)==LoadError::OutOfMemory);CHECK(!patch.loaded()&&!patch.residentBytes()&&!fail_calloc);
    auto invalid=asset;invalid.crc^=1;CHECK(patch.load(root,invalid)==LoadError::CrcMismatch);invalid=asset;invalid.bytes++;CHECK(patch.load(root,invalid)==LoadError::Truncated);
    invalid=asset;invalid.vertices++;CHECK(patch.load(root,invalid)==LoadError::BadReference);CHECK(!patch.loaded()&&!patch.residentBytes());
    invalid=asset;invalid.bytes=70000;CHECK(patch.load(root,invalid)==LoadError::BadReference);
    // Source aperture / receiving support remain the production predicates.
    CHECK(crossesMerchantSeam(1002,mid-n*.16f,mid+n*.3f));CHECK(crossesMerchantSeam(1001,mid+n*.3f,mid-n*.16f));
    Host host(root,fire,burg);MapManager manager;CHECK(manager.request("m10_02_00_00"));CHECK(manager.process(host)==MapChange::Ready);
    host.reject_burg=true;CHECK(manager.requestAdjacent("m10_01_00_00",mid+n*.3f,1.064f,mid-n*.16f));CHECK(manager.process(host)==MapChange::LoadFailed);
    CHECK(manager.active()&&!std::strcmp(manager.current(),"m10_02_00_00")&&host.patch.loaded());
    host.reject_burg=false;
    for(int i=0;i<3;++i){CHECK(manager.requestAdjacent("m10_01_00_00",mid+n*.3f,1.064f,mid-n*.16f));CHECK(manager.process(host)==MapChange::Ready);CHECK(host.camera.collisionDistance()<3.2f);
        CHECK(manager.requestAdjacent("m10_02_00_00",mid-n*.16f,1.064f,mid+n*.3f));CHECK(manager.process(host)==MapChange::Ready);}
    manager.shutdown(host);CHECK(!host.patch.loaded()&&!manager.active());
    std::printf("PASS checks=%u failure/rollback/direct load/attach/detach/cleanup; no gameplay/save mutations\n",checks);
}
