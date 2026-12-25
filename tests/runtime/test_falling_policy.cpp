#include "gameplay/character/action_windows.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <initializer_list>
#include <string>
#include "gameplay/core/fixed_step.h"
using namespace ds;using namespace ds::gameplay;
struct Plane : WorldCollision {
    bool valid()const override{return true;}
    bool raycast(const Vec3& o,const Vec3& d,float length,SurfaceHit* h)const override{
        if(d.y>=0||o.y<0)return false;const float t=-o.y/d.y;if(t>length)return false;
        h->distance=t;h->point=o+d*t;h->normal={0,1,0};return true;
    }
    int resolveCapsule(Vec3* p,float,float)const override{if(p->y<0){p->y=0;return 1;}return 0;}
};
void controllerAdmission(){
    Plane world;CharacterController::ActionClip start,air,land;
    start.clip_id=233800;start.duration=.3f;air.clip_id=233801;air.duration=.5f;land.clip_id=233810;land.duration=.8f;land.stamina_cost=52;
    CharacterController p;p.setStart({0,0,0},0,&world);assert(p.grounded());assert(!p.startFallingAction(start,air,land,0));
    PlayerInput run;run.move_z=1;run.run=true;for(int n=0;n<30;++n)p.update(run,0,1.f/60,&world);
    run.jump=true;p.update(run,0,1.f/60,&world);assert(p.verticalVelocity()>0);assert(!p.startFallingAction(start,air,land,0));
    for(unsigned schedule=0;schedule<7;++schedule){
        CharacterController q;q.setStart({0,8,0},0,&world);assert(!q.grounded());q.update({},0,1.f/60,&world);
        assert(q.startFallingAction(start,air,land,0));bool loop=false,landing=false;FixedStep clock;
        for(unsigned f=0;f<1000 && q.fallingAction();++f){
            double dt=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20: f%3==0?1./60:f%3==1?1./30:1./20;
            if(schedule>=4 && f%31==30)dt=schedule==4?.1:schedule==5?.2:.8;
            const int steps=clock.advance(dt);
            for(int k=0;k<steps;++k){q.update({},0,FixedStep::kStep,&world);loop|=q.actionClipId()==233801;landing|=q.actionClipId()==233810;}
        }
        assert(loop&&landing&&q.grounded()&&!q.fallingAction()&&q.position().y>=0);
    }
    CharacterController dead;dead.setStart({0,8,0},0,&world);assert(dead.startFallingAction(start,air,land,0));dead.kill();assert(!dead.fallingAction()&&!dead.startFallingAction(start,air,land,0));
    CharacterController hit;hit.setStart({0,8,0},0,&world);HitInfo damage;damage.damage=1;damage.unblockable=true;hit.hit(damage);assert(!hit.startFallingAction(start,air,land,0));
    CharacterController cancel;cancel.setStart({0,8,0},0,&world);assert(cancel.startFallingAction(start,air,land,0));assert(cancel.cancelAction(233800));assert(!cancel.fallingAction());
    auto bad=air;bad.stamina_cost=1;assert(!cancel.startFallingAction(start,bad,land,0));
}
// The falling clips of every weapon class pack beside the given file, held in one hand and in both: the flag 50 windows of
// each one count, and nothing else does.
unsigned everyWeaponClass(const std::filesystem::path& dir){
    unsigned clips=0,classes=0,two_hands=0;
    for(const auto& file:std::filesystem::directory_iterator(dir)){
        const std::string name=file.path().filename().string();if(name.rfind("wp_a",0)!=0||file.path().extension()!=".dsa")continue;
        CharacterData c;assert(loadCharacter(file.path().c_str(),&c)==LoadError::None);const unsigned before=clips;
        for(uint32_t i=0;i<c.anim_count;++i){const auto& a=c.anims[i];const uint32_t action=a.id%10000;
            if(action!=3800&&action!=3801&&action!=3810&&action!=4800&&action!=4801&&action!=4810)continue;
            bool found=false;
            for(unsigned k=0;k<a.event_count;++k){const auto& e=c.events[a.first_event+k];int32_t flag=0;
                if(e.type!=0||e.param_size<4)continue;std::memcpy(&flag,e.params,4);if(flag!=50)continue;found=true;
                if(!sourceFallingBodySeparationDisabled(c,a.id,e.start)){std::printf("%s clip %u: the player is pushed\n",name.c_str(),unsigned(a.id));assert(false);}
                assert(sourceFallingBodySeparationDisabled(c,a.id,std::nextafter(e.end,e.start)));
            }
            assert(!sourceFallingBodySeparationDisabled(c,a.id,-1)&&!sourceFallingBodySeparationDisabled(c,a.id,a.duration+1));
            clips+=found;two_hands+=found&&action>=4000;
        }
        classes+=clips!=before;freeCharacter(&c);
    }
    std::printf("falling clips with flag 50: %u in %u weapon classes, %u of them in both hands\n",clips,classes,two_hands);
    assert(clips&&two_hands);return clips;
}
int main(int argc,char**argv){
    if(argc!=2)return 2;CharacterData c;assert(loadCharacter(argv[1],&c)==LoadError::None);
    for(uint32_t id:{233800u,233801u,233810u}){
        int ai=-1;for(uint32_t i=0;i<c.anim_count;++i)if(c.anims[i].id==id)ai=int(i);
        assert(ai>=0);const auto& a=c.anims[ai];bool found=false;
        for(unsigned i=0;i<a.event_count;++i){const auto& e=c.events[a.first_event+i];int32_t flag=0;
            if(e.type!=0||e.param_size<4)continue;std::memcpy(&flag,e.params,4);if(flag!=50)continue;found=true;
            assert(sourceFallingBodySeparationDisabled(c,id,e.start));
            assert(sourceFallingBodySeparationDisabled(c,id,std::nextafter(e.end,e.start)));
            assert(!sourceFallingBodySeparationDisabled(c,id,e.end));
        }assert(found);assert(!sourceFallingBodySeparationDisabled(c,id,-1));
        assert(!sourceFallingBodySeparationDisabled(c,id,std::numeric_limits<float>::quiet_NaN()));
    }
    for(uint32_t id:{233000u,233400u,233201u,485100u,690u,233900u,999999u})
        assert(!sourceFallingBodySeparationDisabled(c,id,0));
    CharacterData empty;assert(!sourceFallingBodySeparationDisabled(empty,233800,0));freeCharacter(&c);controllerAdmission();
    everyWeaponClass(std::filesystem::path(argv[1]).parent_path());
    std::puts("source falling body policy: half-open50 windows, every weapon class, unrelated attacks and missing resources PASS");
}
