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
