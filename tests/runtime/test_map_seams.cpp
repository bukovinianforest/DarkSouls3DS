// Walking between neighbouring maps (seams.dsw): the reader and the handover rule on synthetic floors, then, for a
// converted bundle, the real player controller over the real collision of both maps at every border, there and back.
//   map_seam_tests <scratch dir> [<data>/maps]
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/world_maps.h"
#include "runtime/burg_transition.h"
#include "runtime/map_seams.h"
#include "runtime/player_session.h"
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;using namespace ds::runtime;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)

static std::vector<uint8_t> file(const std::vector<dsf::MapSeam>& seams,const std::vector<dsf::SeamTriangle>& tris) {
    const uint32_t table=2*sizeof(dsf::SectionEntry),a=uint32_t(seams.size()*sizeof(dsf::MapSeam)),b=uint32_t(tris.size()*sizeof(dsf::SeamTriangle));
    std::vector<uint8_t> out(sizeof(dsf::FileHeader)+table+a+b);
    dsf::SectionEntry s[2]{};
    s[0].type=dsf::kSecSeams;s[0].offset=uint32_t(sizeof(dsf::FileHeader))+table;s[0].size=a;s[0].count=uint32_t(seams.size());
    s[1].type=dsf::kSecSeamTriangles;s[1].offset=s[0].offset+a;s[1].size=b;s[1].count=uint32_t(tris.size());
    std::memcpy(out.data()+sizeof(dsf::FileHeader),s,sizeof(s));
    if(a)std::memcpy(out.data()+s[0].offset,seams.data(),a);
    if(b)std::memcpy(out.data()+s[1].offset,tris.data(),b);
    dsf::FileHeader h{};
    h.magic=dsf::kSeamMagic;h.version=dsf::kSeamVersion;h.header_size=sizeof(h);h.file_size=h.meta_end=uint32_t(out.size());
    h.section_table_offset=sizeof(h);h.section_count=2;h.meta_crc32=crc32(out.data()+sizeof(h),out.size()-sizeof(h));
    std::memcpy(out.data(),&h,sizeof(h));
    return out;
}
static std::string store(const std::string& dir,const std::vector<uint8_t>& bytes) {
    const std::string path=dir+"/seams.dsw";FILE* f=std::fopen(path.c_str(),"wb");
    CHECK(f && std::fwrite(bytes.data(),1,bytes.size(),f)==bytes.size());if(f)std::fclose(f);
    return path;
}
// This map's floor: x<=0 at height 0.
struct HalfFloor final : WorldCollision {
    bool valid()const override{return true;}
    bool raycast(const Vec3& o,const Vec3& d,float n,SurfaceHit* h)const override {
        if(d.y>=0 || o.x>0 || o.y<0 || o.y+d.y*n>0)return false;
        *h=SurfaceHit();h->point=Vec3(o.x,0,o.z);h->normal=Vec3(0,1,0);return true;
    }
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
};
static void synthetic(const std::string& dir) {
    dsf::MapSeam s{};s.map=1000;s.lo[0]=-3;s.hi[0]=3;s.lo[1]=-3;s.hi[1]=3;s.lo[2]=-3;s.hi[2]=3;s.count=1;
    dsf::SeamTriangle t{};t.a[0]=-1;t.a[1]=.1f;t.a[2]=-9;t.b[0]=9;t.b[1]=.1f;t.b[2]=0;t.c[0]=-1;t.c[1]=.1f;t.c[2]=9;
    const auto good=file({s},{t});HalfFloor floor;MapSeams seams;
    CHECK(seams.load((dir+"/absent").c_str())==LoadError::FileNotFound);CHECK(!seams.update({1,0,0},floor));
    CHECK(seams.load(store(dir,good).c_str())==LoadError::None);CHECK(seams.count()==1 && seams.triangleCount()==1);
    CHECK(!seams.update({-20,0,0},floor) && !seams.near() && !seams.anchored());
    CHECK(!seams.update({-.5f,0,0},floor) && seams.near() && seams.anchored()); // shared floor: this map keeps the player
    const auto* hit=seams.update({.4f,0,0},floor);CHECK(hit && hit->map==1000);CHECK(seams.anchor().x==-.5f);
    CHECK(!seams.update({-.1f,0,0},floor) && !seams.update({.2f,0,0},floor) && seams.update({.8f,0,0},floor)); // a step beyond the last own floor
    CHECK(!seams.update({.2f,1,0},floor));                                      // airborne: after landing
    CHECK(!seams.update({.2f,-1,0},floor));                                     // under that floor
    CHECK(!seams.update({3.1f,0,0},floor) && !seams.near());                    // outside the border's box
    // A map the data does not hold: no neighbour, and the first step beyond the own floor is taken back.
    CHECK(!seams.stopped());seams.close(gameplay::world_maps::bit(1000));
    CHECK(!seams.update({-.1f,0,0},floor) && !seams.stopped());
    CHECK(!seams.update({.05f,0,0},floor) && seams.stopped() && seams.anchor().x==-.1f);
    CHECK(!seams.update({.8f,0,0},floor) && seams.stopped());CHECK(!seams.update({.2f,1,0},floor) && !seams.stopped());
    seams.close(gameplay::world_maps::bit(1200));CHECK(seams.update({.8f,0,0},floor) && !seams.stopped());seams.close(0);
    // The borrowed floor carries the player, and does not count as this map's own.
    dsf::CollPart parts[2]{};parts[0].flags=parts[1].flags=dsf::kCollPartSourceFilter|8u<<dsf::kCollPartFilterShift;
    parts[1].flags|=dsf::kCollPartNeighbour;
    dsf::CollTriangle tris[2]{};tris[1].part=1;uint8_t blob=0;
    CollisionData d{};d.data=&blob;d.parts=parts;d.part_count=2;d.triangles=tris;d.triangle_count=2;
    PlayerCollisionLayers layers;CHECK(layers.bindSourceFilters(&d));CHECK(layers.accepts(0) && layers.accepts(1));
    layers.setNeighbours(false);CHECK(layers.accepts(0) && !layers.accepts(1));
    struct Union final : WorldCollision { // own floor x<=0, the neighbour's beyond
        PlayerCollisionLayers& l;explicit Union(PlayerCollisionLayers& v):l(v){}
        bool valid()const override{return true;}
        bool raycast(const Vec3& o,const Vec3& v,float n,SurfaceHit* h)const override {
            if(v.y>=0 || !l.accepts(o.x>0) || o.y<0 || o.y+v.y*n>0)return false;
            *h=SurfaceHit();h->point=Vec3(o.x,0,o.z);h->normal=Vec3(0,1,0);return true;
        }
        int resolveCapsule(Vec3*,float,float)const override{return 0;}
    } both(layers);
    layers.setNeighbours(true);
    CHECK(!seams.update({-.1f,0,0},both,&layers) && !seams.update({.5f,0,0},both,&layers) && seams.update({.8f,0,0},both,&layers));
    CHECK(layers.accepts(1));
    // Refused files leave no borders behind.
    auto refuse=[&](std::vector<uint8_t> b,LoadError e,bool crc=true){
        if(crc && b.size()>sizeof(dsf::FileHeader)){auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());h->meta_crc32=crc32(b.data()+sizeof(*h),b.size()-sizeof(*h));}
        CHECK(seams.load(store(dir,b).c_str())==e);CHECK(!seams.count() && !seams.update({.2f,0,0},floor));
    };
    auto b=good;b[0]^=1;refuse(b,LoadError::BadMagic);
    b=good;b.back()^=1;refuse(b,LoadError::CrcMismatch,false);
    b=good;b.pop_back();refuse(b,LoadError::Truncated);
    b=good;b.resize(20);refuse(b,LoadError::Truncated,false);
    auto bad=s;bad.count=2;refuse(file({bad},{t}),LoadError::BadReference);
    bad=s;bad.first=0xffffffffu;refuse(file({bad},{t}),LoadError::BadReference);
    auto inf=t;inf.c[1]=INFINITY;refuse(file({s},{inf}),LoadError::BadReference);
}

struct Map {
    CollisionData data;CollisionBvh tree;CollisionWorld world;CollisionQuery query;EngineWorldCollision collision;
    PlayerCollisionLayers layers;MapSeams seams;std::string name;bool ok=false;
    Map(const std::string& root,const char* id):name(id) {
        const std::string dir=root+"/"+id;CollisionQueryConfig qc;qc.bvh=&tree;
        if(loadCollision((dir+"/collision.dsc").c_str(),&data)!=LoadError::None ||
           loadCollisionBvh((dir+"/collision.bvh").c_str(),data,&tree)!=LoadError::None)return;
        ok=world.init(&data) && query.init(&world,qc) && collision.bind(&query);
        const uint32_t number=world_maps::id(id);
        if(ok)ok=(world_maps::hasModule(number)?layers.bind(&data,number):layers.bindSourceFilters(&data)) &&
                 collision.setTriangleFilter(PlayerCollisionLayers::accept,&layers);
        // Doors open: the border itself is under test, not the lock of the event step.
        for(uint32_t p=0;p<data.part_count;++p)if(data.parts[p].flags&(dsf::kCollPartDoor|dsf::kCollPartObject))world.setPartEnabled(p,false);
        const auto e=seams.load((dir+"/seams.dsw").c_str());
        ok=ok && (e==LoadError::None || e==LoadError::FileNotFound);
    }
    ~Map(){collision.bind(nullptr);query.shutdown();layers.clear();freeCollisionBvh(&tree);world.shutdown();freeCollision(&data);}
};
struct Tally { unsigned walks=0,crossed=0,refused=0,back=0,fell=0,bounced=0;Vec3 start{};int heading=-1; };
static void borders(const std::string& root) {
    std::map<uint32_t,std::unique_ptr<Map>> maps;
    for(const auto& m:world_maps::kMaps) {
        auto p=std::make_unique<Map>(root,m.name);
        if(p->ok)maps[m.id]=std::move(p);else std::printf("%s: not in this bundle\n",m.name);
    }
    constexpr float dt=1.f/30;
    for(auto& [id,from]:maps) {
        // One tally per border, read from the file itself.
        std::vector<dsf::MapSeam> list;
        { const std::string path=root+"/"+from->name+"/seams.dsw";FILE* f=std::fopen(path.c_str(),"rb");
          if(f){std::vector<uint8_t> b(1<<18);b.resize(std::fread(b.data(),1,b.size(),f));std::fclose(f);
            const auto& h=*reinterpret_cast<const dsf::FileHeader*>(b.data());const auto* t=reinterpret_cast<const dsf::SectionEntry*>(b.data()+h.section_table_offset);
            for(unsigned i=0;i<h.section_count;++i)if(t[i].type==dsf::kSecSeams){const auto* r=reinterpret_cast<const dsf::MapSeam*>(b.data()+t[i].offset);list.assign(r,r+t[i].count);}} }
        std::map<uint32_t,Tally> pair; // a neighbour may also touch at ledges nobody can walk off
        for(const auto& s:list) {
            const auto found=maps.find(s.map);
            if(found==maps.end()){std::printf("%s -> %u: neighbour not in this bundle\n",from->name.c_str(),s.map);continue;}
            Map& to=*found->second;Tally n;
            const float spacing=std::max(.75f,std::max(s.hi[0]-s.lo[0],s.hi[2]-s.lo[2])/10);
            for(float x=s.lo[0];x<=s.hi[0];x+=spacing)for(float z=s.lo[2];z<=s.hi[2];z+=spacing) {
                // Every floor of the column: a passage may run inside a tunnel whose roof is the first hit.
                SurfaceHit g;Vec3 start(x,s.hi[1],z);
                for(;start.y>s.lo[1] && from->collision.ground(start,start.y-s.lo[1],&g);start.y=g.point.y-.05f) {
                    if(g.normal.y<.65f)continue;
                    for(int d=0;d<8;++d) {
                        PlayerSession player;auto& c=player.controller();
                        if(!player.place(g.point,0,from->collision))break;
                        PlayerInput in;in.move_x=std::sin(d*.7853982f);in.move_z=std::cos(d*.7853982f);in.run=d&1;
                        const dsf::MapSeam* hit=nullptr;++n.walks;
                        for(int f=0;f<75 && !hit;++f){c.update(in,0,dt,&from->collision);hit=from->seams.update(c.position(),from->collision,&from->layers);}
                        if(!hit || hit->map!=s.map || hit->first!=s.first)continue;
                        const Vec3 left=c.position();SurfaceHit floor;
                        // What the runtime checks on arrival (runtime_player_startup.cpp).
                        if(!to.collision.ground(left+Vec3(0,MapSeams::kAbove,0),MapSeams::kAbove+MapSeams::kBelow,&floor) || !player.arrive(left,c.yaw(),to.collision,!player.canTravel())){++n.refused;continue;}
                        ++n.crossed;n.bounced+=to.seams.update(c.position(),to.collision,&to.layers)!=nullptr;
                        CHECK(length(c.position()-left)<.75f);
                        const float y=c.position().y;
                        for(int f=0;f<10;++f)c.update(in,0,dt,&to.collision);
                        if(!to.seams.update(c.position(),to.collision,&to.layers) && c.position().y<y-3)++n.fell;
                        in.move_x=-in.move_x;in.move_z=-in.move_z;hit=nullptr;
                        // Firelink's module watches its end of the aqueduct itself (burg_module.cpp), without a seams.dsw row.
                        const bool aqueduct=id==world_maps::LowerBurg && s.map==world_maps::Firelink;
                        bool line=false;
                        for(int f=0;f<75 && !hit && !line;++f) {
                            const Vec3 before=c.position();c.update(in,0,dt,&to.collision);
                            hit=to.seams.update(c.position(),to.collision,&to.layers);
                            line=aqueduct && crossesMerchantSeam(s.map,before,c.position());
                        }
                        if(line || (hit && hit->map==id)){++n.back;if(n.heading<0){n.start=g.point;n.heading=d*45;}}
                    }
                }
            }
            std::printf("%.6s -> %.6s (%.0f,%.0f,%.0f)..(%.0f,%.0f,%.0f): walks %u crossed %u back %u refused %u fell %u bounced %u, e.g. from (%.1f,%.1f,%.1f) heading %d\n",from->name.c_str(),to.name.c_str(),
                s.lo[0],s.lo[1],s.lo[2],s.hi[0],s.hi[1],s.hi[2],n.walks,n.crossed,n.back,n.refused,n.fell,n.bounced,n.start.x,n.start.y,n.start.z,n.heading);
            auto& t=pair[s.map];t.crossed+=n.crossed;t.back+=n.back;t.refused+=n.refused;t.bounced+=n.bounced;
        }
        for(const auto& [other,t]:pair) {
            std::printf("  %.6s -> %u: crossed %u back %u refused %u bounced %u\n",from->name.c_str(),other,t.crossed,t.back,t.refused,t.bounced);
            // Firelink's shaft to New Londo has no floor but its lift, which this test does not run (test_scripted_map.cpp, "lift Firelink - New Londo").
            if(from->name.rfind("m10_02",0)==0 && other==1600){CHECK(t.refused>50 && !t.crossed);continue;}
            CHECK(t.crossed && t.back);
        }
    }
}
int main(int argc,char** argv) {
    if(argc<2){std::fprintf(stderr,"usage: %s <scratch dir> [<data>/maps]\n",argv[0]);return 2;}
    synthetic(argv[1]);
    if(argc>2)borders(argv[2]);
    std::printf("map seam tests: %u checks, %u failures\n",checks,failures);
    return failures!=0;
}
