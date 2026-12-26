// Maps without a hand-written module take their fall surfaces and NPC-only barriers from the source
// hit filters stored in collision.dsc. Synthetic collision, then every converted map given as arguments.
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/burg_source_tables.h"
#include "gameplay/progression/firelink_source_tables.h"
#include "gameplay/progression/world_maps.h"
#include "visuals/fog_gate.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)

struct Load {
    CollisionData data;CollisionWorld world;bool ok=false;
    explicit Load(const char* dir) {
        const std::string path=std::string(dir)+"/collision.dsc";
        ok=loadCollision(path.c_str(),&data)==LoadError::None && world.init(&data);
    }
    ~Load(){world.shutdown();freeCollision(&data);}
};
static unsigned filterOf(const CollisionData& d,uint32_t p) {
    const uint32_t f=d.parts[p].flags;
    return f&dsf::kCollPartSourceFilter?(f&dsf::kCollPartFilterMask)>>dsf::kCollPartFilterShift:0;
}
static void identities() {
    unsigned count=0;
    for(const auto& m:world_maps::kMaps) {
        ++count;CHECK(world_maps::id(m.name)==m.id);CHECK(!std::strcmp(world_maps::name(m.id),m.name));
        for(const auto& o:world_maps::kMaps)CHECK(&o==&m || (o.id!=m.id && std::strcmp(o.name,m.name)));
    }
    CHECK(count==19);
    // The second visit to the Asylum is a visit of the first one's map: no module, the same scene, the same place.
    CHECK(!world_maps::hasModule(world_maps::AsylumReturn) && !std::strcmp(world_maps::sceneName(world_maps::AsylumReturn),"m18_01_00_00"));
    CHECK(world_maps::place(world_maps::AsylumReturn)==world_maps::Asylum && world_maps::place(world_maps::Burg)==world_maps::Burg);
    CHECK(!std::strcmp(world_maps::name(world_maps::AsylumReturn),"m18_02_00_00") && world_maps::id("m18_02_00_00")==1802);
    // The lower Burg is a zone of the Burg's map: the game's files know it by the name of the whole map.
    CHECK(!world_maps::hasModule(world_maps::LowerBurg) && !std::strcmp(world_maps::sceneName(world_maps::LowerBurg),"m10_01_00_00"));
    CHECK(world_maps::otherSide(world_maps::LowerBurg)==world_maps::Burg && world_maps::otherSide(world_maps::Burg)==world_maps::LowerBurg);
    CHECK(!world_maps::otherSide(1000) && world_maps::hasZone(world_maps::Burg) && !world_maps::hasZone(world_maps::LowerBurg));
    CHECK(!std::strcmp(world_maps::sceneName(1000),"m10_00_00_00") && !world_maps::sceneName(9999));
    CHECK(world_maps::id("m10_00_00_00")==1000);
    for(uint32_t id:{world_maps::Asylum,world_maps::Firelink,world_maps::Burg})CHECK(world_maps::hasModule(id));
    CHECK(!world_maps::hasModule(1000) && !world_maps::hasModule(0) && !world_maps::hasModule(1234));
    for(const auto& b:world_maps::bonfires)CHECK(world_maps::name(b.map));
    CHECK(!world_maps::id("m99_99_99_99"));
}
static void playerLayer() {
    // RVA 0x3E29A0 (filter -> layer) against row 1 of the matrix built at 0x29D990.
    constexpr uint64_t kPlayerRow=0x981e1807ull|0x40000000000000ull|0x100000000014ull;
    for(unsigned f=0;f<24;++f) {
        unsigned layer=27;
        if(f==9)layer=29;else if(f==11 || f==19)layer=30;else if(f==16)layer=34;else if(f==18)layer=39;else if(f==22)layer=31;
        else if((f>=12 && f<=15) || f==17 || f==20 || f==21 || f==23)layer=32;
        CHECK(PlayerCollisionLayers::solidForPlayer(f)==bool(kPlayerRow>>layer&1));
    }
}
// A fog wall the renderer skips has no corner between the eye and the far plane, from anywhere and at any time.
static void fogGateView(const visuals::FogGateData& data,const visuals::FogGateSource& gate) {
    constexpr float kFar=65;
    visuals::SurfaceVertex out[visuals::kFogGateQuads*6];
    unsigned skipped=0,seen=0,wrong=0;
    for(unsigned n=0;n<240;++n) {
        const float away=float(n%16)*6,angle=float(n)*2.399963f,yaw=float(n*n%64)*.0981748f,pitch=float(int(n%7)-3)*.2f,age=float(n%40)*.73f;
        const Vec3 eye=Vec3(gate.position[0],gate.position[1]+float(n%5)*2-4,gate.position[2])+Vec3(std::cos(angle),0,std::sin(angle))*away;
        const Mat4 view=viewMatrix(eye,yaw,pitch);
        const Vec3 right(view.m[0][0],view.m[0][1],view.m[0][2]),up(view.m[1][0],view.m[1][1],view.m[1][2]);
        if(visuals::fogGateInView(gate,view,kFar)){++seen;continue;}
        ++skipped;
        unsigned used=visuals::fogGateVertices(gate,age,false,right,{0,1,0},out,visuals::kFogGateQuads*6);
        used+=visuals::fogGateVertices(gate,age,true,right,up,out+used,visuals::kFogGateQuads*6-used);
        float flow[4];
        CHECK(data.profile(gate.profile)!=nullptr);
        for(unsigned v=0;v<used;++v) {
            const float* p=out[v].position;
            const float depth=-(view.m[2][0]*p[0]+view.m[2][1]*p[1]+view.m[2][2]*p[2]+view.m[2][3]);
            wrong+=depth>0 && depth<kFar;
        }
        used=visuals::fogVeilVertices(gate,*data.profile(gate.profile),30,0,out,6,flow);
        for(unsigned v=0;v<used;++v) {
            const float* p=out[v].position;
            const float depth=-(view.m[2][0]*p[0]+view.m[2][1]*p[1]+view.m[2][2]*p[2]+view.m[2][3]);
            wrong+=depth>0 && depth<kFar;
        }
    }
    CHECK(!wrong);CHECK(skipped>20 && seen>20);
}
static void sourceFilters(const char* dir) {
    Load map(dir);CHECK(map.ok);if(!map.ok)return;
    // A map whose fog walls the loader refuses does not start (runtime_lighting.cpp).
    visuals::FogGateData fog;
    CHECK(visuals::loadFogGates((std::string(dir)+"/fog_gates.fgx").c_str(),&fog)==LoadError::None);
    for(unsigned i=0;i<fog.count;++i)fogGateView(fog,fog.gates[i]);
    unsigned falls=0,armed=0,excluded=0;
    std::vector<uint32_t> off;
    for(uint32_t p=0;p<map.data.part_count;++p) {
        const unsigned f=filterOf(map.data,p);
        if(f>=13 && f<=15){++falls;off.push_back(p);}
        excluded+=!(f<=8 || f==10 || f==22);
        if(f!=14 && f!=15)continue;
        for(uint32_t t=0;t<map.data.triangle_count;++t)armed+=map.data.triangles[t].part==p;
    }
    PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&map.data));CHECK(layers.count()==excluded);
    for(uint32_t t=0;t<map.data.triangle_count;++t) {
        const unsigned f=filterOf(map.data,map.data.triangles[t].part);
        if(layers.accepts(t)!=(f<=8 || f==10 || f==22)){CHECK(!"player admission by hit filter");break;}
    }
    MapFallTriggers triggers;CHECK(triggers.bindSourceFilters(map.world));CHECK(triggers.triangleCount()==armed);
    for(uint32_t p:off)CHECK(!map.world.partEnabled(p));
    // The bounds of a surface only skip work: crossings equal a scan of every lethal triangle of the untouched file.
    Load whole(dir);CHECK(whole.ok);unsigned hits=0;
    for(uint32_t t=0;t<whole.data.triangle_count;++t) {
        const unsigned f=filterOf(whole.data,whole.data.triangles[t].part);if(f!=14 && f!=15)continue;
        const auto& tri=whole.data.triangles[t];Vec3 c{};
        for(unsigned v=0;v<3;++v)c=c+vec3(whole.data.vertices+3*tri.v[v])*(1/3.f);
        for(const Vec3 d:{Vec3(0,.4f,0),Vec3(.3f,.2f,0),Vec3(0,-.4f,.1f),Vec3(0,3,0)})for(const float end:{-1.f,.5f}) {
            const Vec3 from=c+d,to=c+d*end;int part=-1;float best=1;
            for(uint32_t u=0;u<whole.data.triangle_count;++u) {
                const auto& w=whole.data.triangles[u];const unsigned g=filterOf(whole.data,w.part);if(g!=14 && g!=15)continue;
                const auto vertex=[&](unsigned v){return vec3(whole.data.vertices+3*w.v[v]);};float fraction;
                if(geom::segmentTriangle(from,to,vertex(0),vertex(1),vertex(2),&fraction) && (part<0 || fraction<best)){part=w.part;best=fraction;}
            }
            const auto hit=triggers.crossing(from,to);hits+=hit.part>=0;
            if((hit.part<0)!=(part<0) || (part>=0 && hit.fraction!=best)){CHECK(!"crossing differs from the full scan");return;}
        }
    }
    CHECK(!armed || hits>=armed);
    std::printf("%s: %u fall parts, %u lethal triangles, %u parts the player passes\n",dir,falls,armed,excluded);
}
// The hand-written tables of Burg and Firelink name the same parts as the file: both binds agree.
template<class Part,unsigned N> static void sameAsTable(const char* dir,uint32_t map_id,const Part (&table)[N]) {
    Load a(dir),b(dir);CHECK(a.ok && b.ok);if(!a.ok || !b.ok)return;
    MapFallTriggers x,y;CHECK(x.bind(a.world,table));CHECK(y.bindSourceFilters(b.world));
    CHECK(x.triangleCount()==y.triangleCount());
    for(uint32_t p=0;p<a.data.part_count;++p)CHECK(a.world.partEnabled(p)==b.world.partEnabled(p));
    // The table names the NPC-only parts; the filter rule excludes those and more (water, exits, zones).
    PlayerCollisionLayers l,m;CHECK(l.bind(&a.data,map_id));CHECK(m.bindSourceFilters(&b.data));CHECK(l.count()<=m.count());
    for(uint32_t t=0;t<a.data.triangle_count;++t)if(!l.accepts(t) && m.accepts(t)){CHECK(!"layer mismatch");break;}
}
int main(int argc,char** argv) {
    identities();playerLayer();
    MapFallTriggers none;CollisionWorld invalid;CHECK(!none.bindSourceFilters(invalid));
    PlayerCollisionLayers empty;CHECK(!empty.bindSourceFilters(nullptr));
    for(int i=1;i<argc;++i) {
        sourceFilters(argv[i]);
        if(std::strstr(argv[i],"m10_01_00_00"))sameAsTable(argv[i],world_maps::Burg,burg_source::kFallParts);
        if(std::strstr(argv[i],"m10_02_00_00"))sameAsTable(argv[i],world_maps::Firelink,firelink_source::kFallParts);
    }
    std::printf("generic map tests: %u checks, %u failures\n",checks,failures);
    return failures!=0;
}
