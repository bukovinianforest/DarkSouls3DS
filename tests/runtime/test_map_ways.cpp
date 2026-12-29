// Every border of a converted map as its own events leave it: the ground is walked with the player's controller from the
// line back into the map. test_map_seams.cpp measures the line itself with every door and object gone, so a wall that
// stands in a passage shows only here.
//   map_ways_tests <DarkSouls3DS dir> <map>[+<flag>]...
#include <array>
#include <map>
#include <vector>
#include "scripted_map_harness.inc"
namespace ds::runtime {
class RuntimeInputHarness {
#include "scripted_map_harness.inc"
public:
    struct Way { uint32_t map;Vec3 lo,hi; };
    static std::vector<Way> waysOf(const char* root,const char* map) {
        std::vector<Way> out;std::vector<uint8_t> b(1<<18);
        FILE* f=std::fopen((std::string(root)+"/maps/"+map+"/seams.dsw").c_str(),"rb");
        if(!f)return out;
        b.resize(std::fread(b.data(),1,b.size(),f));std::fclose(f);
        const auto& h=*reinterpret_cast<const dsf::FileHeader*>(b.data());const auto* t=reinterpret_cast<const dsf::SectionEntry*>(b.data()+h.section_table_offset);
        for(unsigned i=0;i<h.section_count;++i)if(t[i].type==dsf::kSecSeams) {
            const auto* s=reinterpret_cast<const dsf::MapSeam*>(b.data()+t[i].offset);
            for(unsigned k=0;k<t[i].count;++k)out.push_back({s[k].map,Vec3(s[k].lo[0],s[k].lo[1],s[k].lo[2]),Vec3(s[k].hi[0],s[k].hi[1],s[k].hi[2])});
        }
        return out;
    }
    static bool ownFloor(GameRuntime& r,const Vec3& feet) {   // not the neighbour's, borrowed for the last steps
        auto& layers=r.map_.player_collision_layers;gameplay::SurfaceHit g;
        layers.setNeighbours(false);const bool own=r.gameplayCollision().ground(feet+Vec3(0,.5f,0),1,&g);layers.setNeighbours(true);
        return own;
    }
    // Places on the map's own floor from where a straight run crosses the border.
    static std::vector<Vec3> waySeeds(GameRuntime& r,const Way& w) {
        auto& m=r.map_;const auto& hall=r.gameplayCollision();std::vector<Vec3> out;
        const float spacing=std::max(.75f,std::max(w.hi.x-w.lo.x,w.hi.z-w.lo.z)/12);
        for(float x=w.lo.x;x<=w.hi.x;x+=spacing)for(float z=w.lo.z;z<=w.hi.z;z+=spacing) {
            gameplay::SurfaceHit g;Vec3 from(x,w.hi.y,z);
            for(;from.y>w.lo.y && hall.ground(from,from.y-w.lo.y,&g);from.y=g.point.y-.05f) {
                if(g.normal.y<.65f)continue;
                const bool mine=ownFloor(r,g.point);bool over=false;
                for(int d=0;mine && d<8 && !over;++d) {
                    PlayerSession player;auto& c=player.controller();
                    if(!player.place(g.point,0,hall))break;
                    PlayerInput in;in.move_x=std::sin(d*.7853982f);in.move_z=std::cos(d*.7853982f);in.run=true;
                    for(int k=0;k<45 && !over;++k){c.update(in,0,1.f/30,&hall);const auto* s=m.seams.update(c.position(),hall,&m.player_collision_layers);over=s && s->map==w.map;}
                }
                if(over)out.push_back(g.point);
            }
        }
        return out;
    }
    // Whether the map's floor walked from one of these places leads `far` metres away from it.
    static bool wayLeads(GameRuntime& r,const std::vector<Vec3>& seeds,float far) {
        const auto& hall=r.gameplayCollision();std::set<std::array<int,3>> seen;
        const auto key=[](const Vec3& p){return std::array<int,3>{int(std::floor(p.x*2)),int(std::floor(p.y)),int(std::floor(p.z*2))};};
        std::vector<std::pair<Vec3,Vec3>> open;   // a place, the seed it was reached from
        for(const auto& s:seeds)if(seen.insert(key(s)).second)open.push_back({s,s});
        for(size_t at=0;at<open.size() && at<12000;++at) {
            const auto [here,seed]=open[at];
            for(int d=0;d<8;++d) {
                PlayerSession player;auto& c=player.controller();
                if(!player.place(here,0,hall))break;
                PlayerInput in;in.move_x=std::sin(d*.7853982f);in.move_z=std::cos(d*.7853982f);in.run=true;
                for(int k=0;k<12 && std::hypot(c.position().x-here.x,c.position().z-here.z)<.6f;++k)c.update(in,0,1.f/30,&hall);
                if(!c.grounded() || !ownFloor(r,c.position()) || !seen.insert(key(c.position())).second)continue;
                if(std::hypot(c.position().x-seed.x,c.position().z-seed.z)>=far)return true;
                open.push_back({c.position(),seed});
            }
        }
        return false;
    }
    static bool wayOpen(GameRuntime& r,const Way& w) { return wayLeads(r,waySeeds(r,w),9); }
    // The passages a new game finds shut, and by what: the doors, gates and fogs of the original.
    static const char* shutBy(const std::string& map,uint32_t other) {
        struct Row { const char* map;uint32_t other;const char* part; };
        static constexpr Row kShut[]={
            {"m10_00_00_00",1400,"o1309"},        // to Blighttown: the key of the Gaping Dragon, no Master Key (goods 2007)
            {"m10_01_00_00",1003,"o1314_0000"},   // a door of the lower town that opens from below
            {"m10_01_00_00",1200,"o1305_02"},     // Havel's tower: goods 2019 or the Master Key
            {"m10_03_00_00",1000,"o1306"},        // to the Depths: goods 2014
            {"m13_02_00_00",1400,"o3450_0000"},   // the wall of the Great Hollow that a blow breaks
            {"m15_01_00_00",1700,"~o7907_0000"},  // the golden fog, until the Lordvessel is set down
            {"m17_00_00_00",1501,"o7907_0000"}};
        for(const auto& row:kShut)if(map==row.map && other==row.other)return row.part;
        return nullptr;
    }
    static void ways(const char* root,const char* name) {   // "<map>", or "<map>+<flag>": everything is open then
        const std::string map_name(name,std::strcspn(name,"+"));const char* map=map_name.c_str();
        const uint32_t flag=std::strchr(name,'+')?uint32_t(std::strtoul(std::strchr(name,'+')+1,nullptr,10)):0;
        const auto list=waysOf(root,map);
        auto b=boot(root,map,nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());if(flag)REQUIRE(p.setFlag(flag));});
        auto& r=*b->r;auto& m=r.map_;auto& world=m.world;
        noEnemies(r);frames(r,2);
        std::vector<uint32_t> walls;
        for(uint32_t k=0;k<world.partCount();++k) {
            const uint32_t f=world.partFlags(k);
            if(!world.partEnabled(k) || !(f&(dsf::kCollPartDoor|dsf::kCollPartObject)))continue;
            if(std::getenv("WAY_TRACE"))std::printf("   solid %.*s\n",int(sizeof(m.coll.parts[k].name)),m.coll.parts[k].name);
            if(f&dsf::kCollPartBreakable)world.setPartEnabled(k,false);   // the player runs through it
            else walls.push_back(k);
        }
        unsigned wrong=0;std::map<uint32_t,bool> passable;
        for(const auto& w:list) {
            const char* state="open";std::string by;
            if(std::getenv("WAY_TRACE"))for(const auto& p:waySeeds(r,w))std::printf("   from (%.2f %.2f %.2f)\n",p.x,p.y,p.z);
            const char* expected=flag?nullptr:shutBy(map,w.map);
            bool& any=passable[w.map];
            if(wayOpen(r,w))any=true;
            else {
                for(const auto k:walls)world.setPartEnabled(k,false);
                const bool bare=wayOpen(r,w);
                // Which of them it takes: one after another comes back, and stays unless it shuts the way again.
                for(const auto k:walls) {
                    world.setPartEnabled(k,true);
                    const auto& p=m.coll.parts[k];
                    if(!bare || p.aabb_max[0]<w.lo.x-12 || p.aabb_min[0]>w.hi.x+12 || p.aabb_max[2]<w.lo.z-12 || p.aabb_min[2]>w.hi.z+12 || p.aabb_max[1]<w.lo.y-12 || p.aabb_min[1]>w.hi.y+12)continue;
                    if(!wayOpen(r,w)){world.setPartEnabled(k,false);by+=' ';by+=std::string(p.name,strnlen(p.name,sizeof(p.name)));}
                }
                for(const auto k:walls)world.setPartEnabled(k,true);
                state=bare?"SHUT by":"no way in";
                if(bare && (!expected || by.substr(1)!=expected))++wrong;
                any=any || (bare && expected);
            }
            std::printf("way %.6s -> %u (%.0f,%.0f,%.0f): %s%s\n",map,w.map,(w.lo.x+w.hi.x)/2,(w.lo.y+w.hi.y)/2,(w.lo.z+w.hi.z)/2,state,by.c_str());
        }
        // New Londo's shaft to Firelink has no floor but its lift: test_scripted_map.cpp, "lift Firelink - New Londo".
        for(const auto& [other,any]:passable)if(!any && !(other==world_maps::Firelink && !std::strcmp(map,"m16_00_00_00"))){std::printf("way %s -> %u: none\n",map,other);++wrong;}
        std::printf("ways %s: %zu borders, %u wrong\n",name,list.size(),wrong);
        REQUIRE(!wrong);
    }
};
} // namespace ds::runtime
int main(int argc,char** argv) {
    if(argc<3){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> <map>...\n",argv[0]);return 2;}
    if(ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())!=ds::LoadError::None){std::fprintf(stderr,"no item catalogue\n");return 2;}
    for(int i=2;i<argc;++i)ds::runtime::RuntimeInputHarness::ways(argv[1],argv[i]);
    return 0;
}
