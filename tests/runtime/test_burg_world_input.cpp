// Static collision diagnosis through the unchanged runtime HID/player path.
// This focused fixture is NOT full ordinary-world/NPC/Taurus acceptance.
#include "runtime/game_runtime.h"
#include "gameplay/progression/burg_source_tables.h"
#include <algorithm>
#include <memory>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static int run(const char* assets,const char* route,const char* output,bool expect_blocked) {
        ds::app::GameApp app;PersistentSession persistent;
        auto runtime=std::make_unique<GameRuntime>(app,persistent);auto& r=*runtime;auto& m=r.map_;
        auto require=[](bool ok,const char* what){if(!ok){std::fprintf(stderr,"fixture failure: %s\n",what);std::abort();}};
        const std::string root=std::string(assets)+"/maps/m10_01_00_00/";
        require(loadCollision((root+"collision.dsc").c_str(),&m.coll)==LoadError::None,"collision");
        require(loadCollisionBvh((root+"collision.bvh").c_str(),m.coll,&m.coll_bvh)==LoadError::None,"BVH");
        require(m.world.init(&m.coll),"collision world");CollisionQueryConfig qc;qc.bvh=&m.coll_bvh;
        require(m.col_query.init(&m.world,qc),"collision queries");require(m.navmesh.init(&m.coll),"NVM");
        require(m.player_collision_layers.bindSourceFilters(&m.coll),"player layers");require(r.api_collision.bind(&m.col_query),"API collision");
        require(r.api_collision.setTriangleFilter(PlayerCollisionLayers::accept,&m.player_collision_layers),"player filter");r.use_api_collision=true;
        persistent.progression.newGame();require(persistent.progression.initializeKnightEquipment(),"Knight equipment");
        CombatSettings combat;applyKnightResources(persistent.progression.weapon(),persistent.progression.shield(),&combat,persistent.progression.stats());
        require(r.player.setResourceMaximums(persistent.progression.stats().maxHealth(),float(persistent.progression.stats().maxStamina())),"Knight resources");r.player.setCombatSettings(combat);
        FILE* points=std::fopen(route,"r");require(points,"route file");std::vector<Vec3> path;Vec3 p;
        while(std::fscanf(points,"%f %f %f",&p.x,&p.y,&p.z)==3)path.push_back(p);std::fclose(points);require(path.size()>1,"route points");
        if(m.coll.triangle_count>138825) {
            const auto& t=m.coll.triangles[138825];
            std::printf("HISTORICAL_TRIANGLE id=138825 part=%s material=%u flags=%u vertices=",m.coll.parts[t.part].name,unsigned(t.material),unsigned(t.flags));
            for(unsigned k=0;k<3;++k){const auto v=vec3(m.coll.vertices+3*t.v[k]);std::printf("(%.8f %.8f %.8f)",v.x,v.y,v.z);}std::putchar('\n');
        }
        NavQuery navigation;require(navigation.init(&m.navmesh,8192),"diagnostic NavQuery");NavFilter nf;nf.allow_drop=nf.allow_ladder=false;
        NavPoint start,end;NavPath corridor;
        if(m.navmesh.nearestPoly(path.front(),2,nf,&start) && m.navmesh.nearestPoly(path.back(),2,nf,&end)) {
            navigation.findPath(start,end,nf,&corridor,8192);
            std::printf("DIAGNOSTIC_NVM status=%s polys=%u points=%u valid=%u\n",navStatusString(corridor.status),corridor.poly_count,corridor.point_count,unsigned(navigation.pathValid(corridor,nf)));
            for(unsigned i=0;i<corridor.poly_count;++i) {
                NavPolyInfo poly;m.navmesh.polyInfo(corridor.polys[i],&poly);
                std::printf("NVM_POLY sequence=%u id=%d source_part_index=%u flags=%u center=(%.8f %.8f %.8f)\n",i,corridor.polys[i],unsigned(poly.navmesh),unsigned(poly.flags),poly.centroid.x,poly.centroid.y,poly.centroid.z);
                if(i+1<corridor.poly_count){NavLink links[16];const auto count=m.navmesh.links(corridor.polys[i],links,16);for(unsigned k=0;k<std::min(count,16u);++k)if(links[k].to==corridor.polys[i+1])std::printf("NVM_PORTAL sequence=%u a=(%.8f %.8f %.8f) b=(%.8f %.8f %.8f)\n",i,links[k].a.x,links[k].a.y,links[k].a.z,links[k].b.x,links[k].b.y,links[k].b.z);}
            }
        }
        navigation.shutdown();
        // The only position write: explicitly identified initial diagnostic fixture.
        r.player.setStart(path.front(),0,&r.gameplayCollision());r.follow.reset(r.player.position(),0,&r.gameplayCollision());
        r.game_mode=r.avatar_ready=true;std::snprintf(app.config().map,sizeof(app.config().map),"m10_01_00_00");
        r.frame_start=svcGetSystemTick();r.active_respawn_entity=burg_source::kCheckpoint;
        FILE* trace=std::fopen(output,"w");require(trace,"trace file");
        std::fputs("frame,step_id,steps,frame_ms,target,x,y,z,dx,dy,dz,velocity_derived_x,velocity_derived_y,velocity_derived_z,yaw,state,grounded,SP,raw_down,raw_held,raw_up,stick_x,stick_y,ground_hit,ground_y,ground_triangle,ground_part,sweep_hit,sweep_triangle,sweep_part,normal_x,normal_y,normal_z,start_penetrating,nav_poly\n",trace);
        unsigned target=1;uint64_t step_id=0;std::string last_part;bool blocked=false;Vec3 window_start=r.player.position();
        for(unsigned frame=0;frame<18000 && target<path.size();++frame) {
            const Vec3 before=r.player.position();Vec3 gap=path[target]-before;gap.y=0;
            // Preserve the old walker's XZ arrival rule for the BEFORE diagnosis.
            if(length(gap)<.20f && (expect_blocked || (r.player.grounded() && std::fabs(before.y-path[target].y)<.45f))) {
                std::printf("HID_DIAGNOSTIC reached=%u feet=(%.7f %.7f %.7f)\n",target,before.x,before.y,before.z);++target;continue;
            }
            const Vec3 direction=normalize(gap),forward=forwardFromAngles(r.follow.orbitYaw(),0),right=cross(forward,Vec3(0,1,0));
            runtime_hid_host::down=runtime_hid_host::held=runtime_hid_host::up=0;
            runtime_hid_host::circle={s16(std::lround(150*dot(direction,right))),s16(std::lround(150*dot(direction,forward)))};
            runtime_hid_host::advance(1.0/60);GameRuntime::Frame f;require(r.pollInput(f),"pollInput");require(r.updatePlayer(f),"updatePlayer");
            step_id+=f.simulation_steps;const Vec3 after=r.player.position(),delta=after-before;
            CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&m.player_collision_layers;
            GroundHit ground;const bool supported=m.col_query.groundQuery(after,.4f,1,r.player.settings().radius,filter,&ground);
            filter.non_walkable_only=true;CollisionHit hit;const float radius=r.player.settings().radius;
            // Read-only next-displacement probe, not an internal controller contact.
            const bool swept=m.col_query.sweepCapsule(after+Vec3(0,radius,0),after+Vec3(0,r.player.settings().height-radius,0),radius,direction*.12f,filter,&hit);
            NavPoint nav;const bool found=m.navmesh.nearestPoly(after,2,NavFilter(),&nav);
            last_part=swept?m.coll.parts[hit.surface.part].name:"";
            std::fprintf(trace,"%u,%llu,%d,%.7f,%u,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%u,%u,%.5f,%u,%u,%u,%d,%d,%u,%.7f,%u,%s,%u,%u,%s,%.7f,%.7f,%.7f,%u,%d\n",
                frame,(unsigned long long)step_id,f.simulation_steps,f.frame_ms,target,after.x,after.y,after.z,delta.x,delta.y,delta.z,
                delta.x*60,delta.y*60,delta.z*60,r.follow.orbitYaw(),unsigned(r.player.state()),unsigned(r.player.grounded()),r.player.stamina(),
                f.raw_down,f.raw_held,f.raw_up,int(f.cp.dx),int(f.cp.dy),unsigned(supported),supported?ground.height:0,
                supported?ground.surface.triangle:0,supported?m.coll.parts[ground.surface.part].name:"",unsigned(swept),swept?hit.surface.triangle:0,last_part.c_str(),
                swept?hit.normal.x:0,swept?hit.normal.y:0,swept?hit.normal.z:0,unsigned(swept&&hit.start_penetrating),found?nav.poly:-1);
            // Read-only stall classification: tiny alternating contact motion
            // is not forward progress. This changes no collision tolerance.
            if(frame%120==119) {
                if(length(after-window_start)<.05f){blocked=true;break;}
                window_start=after;
            }
            ++r.frame;
        }
        const auto feet=r.player.position();const bool complete=target==path.size();
        std::printf("FOCUSED_STATIC_HID result=%s target=%u/%zu feet=(%.7f %.7f %.7f) grounded=%u SP=%.3f next_probe_part=%s actors=0 scope=diagnostic_not_world_acceptance\n",
            complete?"COMPLETE":blocked?"BLOCKED":"TIME_LIMIT",target,path.size(),feet.x,feet.y,feet.z,unsigned(r.player.grounded()),r.player.stamina(),last_part.c_str());
        const bool accepted=expect_blocked?(blocked&&last_part=="h1118B1"):complete;
        std::fclose(trace);r.api_collision.bind(nullptr);m.navmesh.shutdown();m.col_query.shutdown();m.world.shutdown();freeCollisionBvh(&m.coll_bvh);freeCollision(&m.coll);
        return accepted?0:1;
    }
};
}
int main(int argc,char** argv){if(argc!=5)return 2;setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1],argv[2],argv[3],std::string(argv[4])=="--expect-blocked");}
