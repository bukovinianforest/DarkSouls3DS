#include "gameplay/progression/crow_nest.h"
#include "engine/anim/character.h"
#include "runtime/crow_return_state.h"
#include "gameplay/progression/optional_encounters.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"line%d %s\n",__LINE__,#x);std::abort();}}while(0)
struct Floor:WorldCollision {
    float y=0;bool valid()const override{return true;}
    bool raycast(const Vec3& o,const Vec3& d,float max,SurfaceHit* h)const override {
        if(d.y>=0 || o.y<y || o.y-y>max)return false;
        if(h){h->point={o.x,y,o.z};h->normal={0,1,0};h->distance=o.y-y;}return true;
    }
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
};
int main(int argc,char**argv) {
    CHECK(argc==2);CharacterData model{};const auto path=std::filesystem::path(argv[1])/"maps/m10_02_00_00/chars/c0000/c0000.dsa";
    CHECK(loadCharacter(path.c_str(),&model)==LoadError::None);CharacterController::ActionClip clips[3];
    for(unsigned i=0;i<3;++i) {bool found=false;for(unsigned j=0;j<model.anim_count;++j)if(model.anims[j].id==7815+i) {
        clips[i].clip_id=7815+i;clips[i].duration=model.anims[j].duration;found=true;
    }CHECK(found);}
    for(float dt:{1.f/60,1.f/30,1.f/20}) {
        CrowNest nest;CHECK(nest.configure(clips));ProgressionState state;CharacterController p;Floor floor;
        const auto& r=crow_return_source::kNests[0];floor.y=r.y+.5f;p.setStart({r.x,floor.y,r.z},0,&floor);
        CHECK(nest.available(1002,state,p));CHECK(nest.interact(1002,state,p));CHECK(p.actionClipId()==7815);
        float time=0;
        while(!nest.departureReady()) {p.update({},0,dt,&floor);nest.tick(dt,false,state,p);time+=dt;CHECK(time<25+clips[0].duration);}
        CHECK(time>=20+clips[0].duration-dt);CHECK(p.state()==CharacterState::Idle);
        CHECK(!nest.temporaryFlag() && !state.flag(11020000) && !state.flag(11025060));
        nest.abort(p);CHECK(nest.phase()==CrowNest::Phase::Failed);
        CHECK(nest.interact(1002,state,p));
        while(nest.phase()==CrowNest::Phase::Enter) {p.update({},0,dt,&floor);nest.tick(dt,false,state,p);}
        CHECK(nest.temporaryFlag());for(unsigned i=0;i<3;++i){p.update({},0,dt,&floor);nest.tick(dt,i==2,state,p);}
        CHECK(nest.phase()==CrowNest::Phase::Leave && p.actionClipId()==7817);
        for(unsigned i=0;i<500 && nest.busy();++i){p.update({},0,dt,&floor);nest.tick(dt,false,state,p);}
        CHECK(nest.phase()==CrowNest::Phase::Idle && !nest.temporaryFlag());
        CHECK(state.setFlag(11020000));CHECK(nest.interact(1002,state,p));
        for(unsigned i=0;i<500 && !nest.departureReady();++i){p.update({},0,dt,&floor);nest.tick(dt,false,state,p);}
        CHECK(nest.departureReady());nest.abort(p);
        const auto& a=crow_return_source::kNests[1];floor.y=a.y+.5f;p.setStart({a.x,floor.y,a.z},0,&floor);
        CHECK(!nest.available(1801,state,p));CHECK(state.setFlag(11810000));CHECK(nest.interact(1801,state,p));
        for(unsigned i=0;i<500 && !nest.departureReady();++i){p.update({},0,dt,&floor);nest.tick(dt,false,state,p);}
        CHECK(nest.departureReady() && nest.departureScene()==180126);nest.abort(p);
        p.setStart({r.x,r.y+.5f,r.z},0,&floor);CHECK(!nest.available(9999,state,p));
    }
    CrowNest bad;CHECK(!bad.configure(nullptr));CHECK(!CrowNest::inside(1002,{NAN,0,0}));
    {
        // Regression: actors used to load before activate() entered Asylum,
        // so source11810531 saw Firelink and omitted the live6024 resource.
        ProgressionState departure;departure.newGame();CHECK(departure.enterMap(1002));
        for(uint32_t flag:{11810000u,11020001u,1073u})CHECK(departure.setFlag(flag));
        auto loading=departure;CHECK(restoreOscarReturnState(loading));CHECK(!oscarActorEnabled(loading,6024));
        CHECK(ds::runtime::stageCrowReturnMap(loading,departure,180130,1801));
        CHECK(loading.currentMap()==1801);CHECK(restoreOscarReturnState(loading));
        CHECK(oscarActorEnabled(loading,6024) && !oscarActorEnabled(loading,6023));
        CHECK(loading.flag(1061) && !loading.flag(1073));
        AsylumSaveData resume;resume.checkpoint_valid=true;resume.checkpoint_entity=1022960;
        const auto before_resume=loading.revision();
        CHECK(ds::runtime::crowReturnResumeSpawn(loading,resume)==1812110);
        CHECK(loading.revision()==before_resume);CHECK(!loading.flag(11020000)); // interrupted arrival also has a valid entry
        resume.checkpoint_entity=1812960;CHECK(ds::runtime::crowReturnResumeSpawn(loading,resume)==0);
        resume.checkpoint_entity=1022960;resume.checkpoint_valid=false;CHECK(ds::runtime::crowReturnResumeSpawn(loading,resume)==0);
        resume.checkpoint_valid=true;CHECK(ds::runtime::crowReturnResumeSpawn(departure,resume)==0);
        auto first=loading;CHECK(first.setFlag(11020001,false));CHECK(ds::runtime::crowReturnResumeSpawn(first,resume)==0);
        CHECK(departure.currentMap()==1002 && departure.flag(1073) && !departure.flag(1061));
        CHECK(ds::runtime::stageCrowReturnMap(loading,departure,180130,1002));
        CHECK(loading.currentMap()==1002 && loading.flag(1073) && !loading.flag(1061));
        CHECK(!ds::runtime::stageCrowReturnMap(loading,departure,180130,1001));
        CHECK(!ds::runtime::stageCrowReturnMap(loading,departure,123456,1801));
        CHECK(departure.setFlag(1062));loading=departure;
        CHECK(ds::runtime::stageCrowReturnMap(loading,departure,180130,1801));
        CHECK(restoreOscarReturnState(loading));CHECK(!oscarActorEnabled(loading,6024) && loading.flag(1062));
        auto asylum=loading;
        CHECK(ds::runtime::stageCrowReturnMap(loading,asylum,100226,1002));CHECK(loading.currentMap()==1002 && loading.flag(1062));
        CHECK(ds::runtime::stageCrowReturnMap(loading,asylum,100226,1801));CHECK(loading.currentMap()==1801 && loading.flag(1062));
    }
    // The two nests and where each one's crow goes, both ways. A nest is keyed by the place (1801 for both visits of the
    // Asylum): the second visit's id 1802 has none, and the runtime passes world_maps::place(id) to it.
    {
        namespace wm=ds::gameplay::world_maps;namespace cr=crow_return_source;
        static_assert(sizeof(cr::kNests)/sizeof(cr::kNests[0])==2 && sizeof(cr::kDestinations)/sizeof(cr::kDestinations[0])==2,"two nests, two arrivals");
        CHECK(cr::kNests[0].map==1002 && cr::kNests[0].entity==1022120 && cr::kNests[1].map==1801 && cr::kNests[1].entity==1812001);
        CHECK(CrowNest::nest(1002)==&cr::kNests[0] && CrowNest::nest(1801)==&cr::kNests[1]);
        CHECK(!CrowNest::nest(1802) && CrowNest::nest(wm::place(1802))==CrowNest::nest(1801) && !CrowNest::nest(1003) && !CrowNest::nest(0));
        CHECK(CrowNest::inside(wm::place(1802),{cr::kNests[1].x,cr::kNests[1].y+.5f,cr::kNests[1].z}));
        CHECK(!CrowNest::inside(1802,{cr::kNests[1].x,cr::kNests[1].y+.5f,cr::kNests[1].z}));
        // The scene each nest plays, the arrival scene that follows it and the map that scene lands on.
        struct Leg { uint32_t from,departure,arrival,to,region; };
        const Leg legs[]={{1002,100230,180130,wm::Asylum,1812110},{1801,180126,100226,wm::Firelink,1022121}};
        const auto leave=[&](uint32_t map,ProgressionState& state,uint32_t asked) {
            CrowNest nest;CHECK(nest.configure(clips));CharacterController p;Floor floor;
            const auto* r=CrowNest::nest(map);CHECK(r);floor.y=r->y+.5f;p.setStart({r->x,floor.y,r->z},0,&floor);
            if(!nest.interact(asked,state,p)){CHECK(nest.phase()==CrowNest::Phase::Idle && !nest.busy());return 0u;}
            for(unsigned i=0;i<2000 && !nest.departureReady();++i){p.update({},0,1.f/30,&floor);nest.tick(1.f/30,false,state,p);}
            CHECK(nest.departureReady());const uint32_t scene=nest.departureScene();nest.abort(p);return scene;
        };
        for(const Leg& leg:legs) {
            ProgressionState state;state.newGame();CHECK(state.setFlag(11810000) && state.enterMap(leg.from));
            CHECK(leave(leg.from,state,leg.from)==leg.departure);
            CHECK(ds::runtime::crowArrivalMap(leg.arrival)==leg.to && ds::runtime::crowArrivalMap(leg.departure)==0);
            const cr::Region* arrival=nullptr;for(const auto& d:cr::kDestinations)if(d.entity==leg.region)arrival=&d;
            CHECK(arrival && arrival->map==leg.to && arrival->map!=leg.from);
            CHECK(CrowNest::nest(leg.from)->map==leg.from);
        }
        CHECK(legs[0].arrival==180130 && legs[1].arrival==100226 && ds::runtime::crowArrivalMap(100225)==wm::Firelink);
        CHECK(ds::runtime::crowArrivalMap(180125)==0 && ds::runtime::crowArrivalMap(180126)==0 && ds::runtime::crowArrivalMap(100230)==0);
        // The nest of the Asylum opens only once the crow has taken the player away (flag 11810000), on whichever visit.
        ProgressionState closed;closed.newGame();CHECK(closed.enterMap(1801));
        CHECK(leave(1801,closed,1801)==0 && leave(1801,closed,1802)==0);
        ProgressionState open=closed;CHECK(open.setFlag(11810000) && open.enterMap(wm::AsylumReturn));
        CHECK(leave(1801,open,1802)==0);                          // the id of the visit is not the nest's key
        CHECK(leave(1801,open,wm::place(open.currentMap()))==180126);
        CHECK(leave(1002,closed,1002)==100230);                    // Firelink's needs no flag
        // Round trip of the states: Firelink -> second visit -> Firelink -> second visit, the first visit never again.
        ProgressionState at_firelink=open;CHECK(at_firelink.setFlag(11020001) && at_firelink.enterMap(1002));
        ProgressionState loading=at_firelink;
        CHECK(ds::runtime::stageCrowReturnMap(loading,at_firelink,180130,wm::AsylumReturn) && loading.currentMap()==1802);
        CHECK(wm::place(loading.currentMap())==legs[0].to && loading.flag(11810000) && loading.flag(11020001));
        const auto at_asylum=loading;
        ProgressionState back=at_asylum;
        CHECK(ds::runtime::stageCrowReturnMap(back,at_asylum,100226,1002) && back.currentMap()==1002 && back.flag(11810000));
        CHECK(ds::runtime::stageCrowReturnMap(back,at_asylum,100226,wm::AsylumReturn) && back.currentMap()==1802);   // failed leg: rolled back
        CHECK(back.revision()==at_asylum.revision());
        CHECK(!ds::runtime::stageCrowReturnMap(back,at_asylum,100226,wm::Burg) && !ds::runtime::stageCrowReturnMap(back,at_asylum,100225,1801 /*not the map the visit is on*/));
        // A failed trip into the second visit leaves the state where it was, on any later attempt.
        ProgressionState failed=at_firelink;
        CHECK(ds::runtime::stageCrowReturnMap(failed,at_firelink,180130,wm::AsylumReturn) && failed.currentMap()==1802);
        CHECK(ds::runtime::stageCrowReturnMap(failed,at_firelink,180130,1002) && failed.currentMap()==1002 && failed.revision()==at_firelink.revision());
        CHECK(!ds::runtime::stageCrowReturnMap(failed,at_firelink,180130,wm::LowerBurg) && failed.currentMap()==1002);
        // The checkpoint of a revisited Asylum with a bonfire elsewhere resumes at the crow's arrival, whichever id the state has.
        AsylumSaveData resume;resume.checkpoint_valid=true;resume.checkpoint_entity=1022960;
        CHECK(ds::runtime::crowReturnResumeSpawn(at_asylum,resume)==1812110);
        auto on_first=at_asylum;CHECK(on_first.enterMap(1801) && ds::runtime::crowReturnResumeSpawn(on_first,resume)==1812110);
        resume.checkpoint_entity=1812960;CHECK(ds::runtime::crowReturnResumeSpawn(at_asylum,resume)==0);  // the Asylum's own bonfire
        resume.checkpoint_entity=1022960;CHECK(ds::runtime::crowReturnResumeSpawn(at_firelink,resume)==0);
    }
    // Interrupted actions must not survive their map/event owner, and an abort
    // must leave an unrelated action or a real hit/death reaction untouched.
    for(unsigned interruption=0;interruption<4;++interruption) {
        CrowNest nest;CHECK(nest.configure(clips));ProgressionState state;CharacterController p;Floor floor;
        const auto& r=crow_return_source::kNests[0];floor.y=r.y+.5f;p.setStart({r.x,floor.y,r.z},0,&floor);
        CHECK(nest.interact(1002,state,p));
        if(interruption==0) {
            nest.abort(p);CHECK(p.actionClipId()!=7815);CHECK(!nest.temporaryFlag());
        } else {
            for(unsigned i=0;i<500 && nest.phase()==CrowNest::Phase::Enter;++i) {
                p.update({},0,1.f/30,&floor);nest.tick(1.f/30,false,state,p);
            }
            CHECK(nest.phase()==CrowNest::Phase::Wait);
            if(interruption==1) {CHECK(p.damage(1));CHECK(p.health()==99);}
            if(interruption==2) {CHECK(p.damage(1000));CHECK(p.health()==0);}
            if(interruption==3) p.setStart({r.x+3,floor.y,r.z},0,&floor);
            nest.tick(1.f/30,false,state,p);
            CHECK(nest.phase()==CrowNest::Phase::Failed && !nest.temporaryFlag());
            CHECK(!state.flag(11020000) && !state.flag(11025060));
            if(interruption==1)CHECK(p.state()==CharacterState::Staggered);
            if(interruption==2)CHECK(p.state()==CharacterState::Dead);
        }
    }
    {
        CrowNest nest;CHECK(nest.configure(clips));CharacterController p;Floor floor;p.setStart({},0,&floor);
        CharacterController::ActionClip other;other.clip_id=12345;other.duration=2;
        CHECK(p.startAction(other,p.position(),p.yaw()));nest.abort(p);CHECK(p.actionClipId()==12345);
    }
    freeCharacter(&model);std::printf("Crow nest source lifecycle: %u checks, 0 failures\n",checks);
}
