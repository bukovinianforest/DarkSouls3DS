#include "gameplay/character/character_controller.h"
#include "gameplay/combat/fall_damage.h"
#include "gameplay/core/fixed_step.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;

struct Terrain final:WorldCollision {
    enum Shape {Ledge,Flat,Stairs,Slope} shape=Ledge;
    float top=8;bool available=true;
    bool valid()const override{return available;}
    float height(float x)const {
        if(shape==Flat)return 0;
        if(shape==Stairs)return std::fmax(0.f,top-std::fmax(0.f,std::floor(x))*.2f);
        if(shape==Slope)return std::fmax(0.f,top-std::fmax(0.f,x)*.2f);
        return x<0?top:0;
    }
    bool raycast(const Vec3& o,const Vec3& d,float distance,SurfaceHit* hit)const override {
        if(!available || d.y>=0)return false;
        const float y=height(o.x),t=(y-o.y)/d.y;
        if(t<0 || t>distance)return false;
        hit->point=o+d*t;hit->normal=shape==Slope?normalize(Vec3(.2f,1,0)):Vec3(0,1,0);hit->distance=t;return true;
    }
    int resolveCapsule(Vec3* p,float,float)const override {
        const float y=height(p->x);if(p->y<y){p->y=y;return 1;}return 0;
    }
};
static float land(CharacterController& p,const Terrain& world,PlayerInput in={},float dt=1.f/60) {
    bool airborne=!p.grounded();float receipt=0;
    for(unsigned i=0;i<4000;++i) {
        p.update(in,0,dt,&world);airborne|=!p.grounded();
        receipt=p.takeLandedHeight();assert(p.takeLandedHeight()==0);
        if(airborne && p.grounded())return receipt;
    }
    assert(false);return 0;
}
static void formula() {
    const float weights[]={0,31,50,70,90,100,150};
    const unsigned expected[][4]={{28,73,115,416},{33,86,135,490},{37,94,148,535},
        {39,100,156,565},{41,105,164,594},{41,105,164,594},{41,105,164,594}};
    const float heights[]={5,8,10,19};
    for(unsigned i=0;i<7;++i) {
        for(unsigned j=0;j<4;++j)assert(sourceFallHpLoss(heights[j],weights[i],659)==expected[i][j]);
        assert(sourceFallHpLoss(std::nextafter(5.f,0.f),weights[i],659)==0);
        assert(sourceFallHpLoss(std::nextafter(5.f,10.f),weights[i],659)==expected[i][0]);
        assert(sourceFallHpLoss(std::nextafter(20.f,0.f),weights[i],659)<659);
        assert(sourceFallHpLoss(20,weights[i],659)==659 && sourceFallHpLoss(10000,weights[i],659)==659);
    }
    assert(std::fabs(sourceFallWeight(0)-.7f)<1e-7f);
    assert(std::fabs(sourceFallWeight(50)-.9f)<1e-7f);
    assert(std::fabs(sourceFallWeight(70)-.95f)<1e-7f && sourceFallWeight(90)==1);
    for(float bad:{-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        assert(sourceFallHpLoss(bad,31,659)==0);assert(sourceFallHpLoss(10,bad,659)==0);
    }
    assert(sourceFallHpLoss(10,31,0)==0);
    std::puts("PASS source boundaries, absolute weights, integer source HP before runtime scaling, malformed inputs");
}
static void histories() {
    PlayerInput walk;walk.move_x=1;
    for(float dt:{1.f/120,1.f/60})for(float height:{4.9999995f,5.f,5.0000005f,8.f,19.999998f,20.f,21.f}) {
        Terrain world;world.top=height;CharacterController p;p.setStart({-1,height,0},0,&world);
        const float receipt=land(p,world,walk,dt);assert(receipt==height);
        for(unsigned i=0;i<60;++i){p.update({},0,dt,&world);assert(p.takeLandedHeight()==0);}
    }
    for(unsigned mode=0;mode<3;++mode) {
        Terrain world;world.top=8;CharacterController p;p.setStart({-1,8,0},0,&world);
        while(p.grounded())p.update(walk,0,1.f/60,&world);
        if(mode==1)assert(p.damage(1)); // hit reaction retains the airborne origin
        if(mode==2) {
            CharacterController::ActionClip start,air,end;start.clip_id=233800;start.duration=.3f;
            air.clip_id=233801;air.duration=.5f;end.clip_id=233810;end.duration=.8f;
            assert(p.startFallingAction(start,air,end,0));
        }
        assert(land(p,world)==8);assert(p.health()==(mode==1?99:100));
    }
    {Terrain world;world.top=5;CharacterController p;p.setStart({-4,5,0},0,&world);
        PlayerInput run=walk;run.run=true;for(unsigned i=0;i<30;++i)p.update(run,0,1.f/60,&world);
        run.jump=true;p.update(run,0,1.f/60,&world);assert(p.state()==CharacterState::Jumping);
        assert(p.position().y>5);run.jump=false;assert(land(p,world,run)==5);
    }
    for(auto shape:{Terrain::Stairs,Terrain::Slope}) {
        Terrain world;world.shape=shape;world.top=20;CharacterController p;p.setStart({0,20,0},0,&world);
        for(unsigned i=0;i<3100;++i) {
            p.update(walk,0,1.f/60,&world);assert(p.grounded());assert(p.takeLandedHeight()<.201f);
        }
        assert(p.position().y==0);
    }
    std::puts("PASS support histories: two simulation dt, jump not apex, plunge, hit, no repeated landing, 20m stairs/slopes");
}
static void resets() {
    PlayerInput walk;walk.move_x=1;
    for(unsigned mode=0;mode<5;++mode) {
        Terrain world;CharacterController p;p.setStart({-1,8,0},0,&world);
        while(p.grounded())p.update(walk,0,1.f/60,&world);
        if(mode==0)p.setStart({4,0,0},0,&world);
        if(mode==1)assert(p.shortMove({4,0,0},0,&world));
        if(mode==2)assert(p.recoverSupportedPosition({4,0,0},&world));
        if(mode==3){p.kill();assert(p.takeLandedHeight()==0);p.setStart({4,0,0},0,&world);}
        if(mode==4){Terrain missing;missing.available=false;assert(!p.shortMove({4,0,0},0,&missing));assert(land(p,world)==8);}
        for(unsigned i=0;i<120;++i){p.update({},0,1.f/60,&world);assert(p.takeLandedHeight()==0);}
    }
    {Terrain world;world.shape=Terrain::Flat;CharacterController p;p.setStart({0,30,0},0,&world);
        assert(!p.grounded() && land(p,world)==0); // unsupported initial placement has no prior support
        p.setStart({},0,&world);assert(p.takeLandedHeight()==0);
    }
    {Terrain world;CharacterController p;p.setStart({-1,8,0},0,&world);
        while(p.grounded())p.update(walk,0,1.f/60,&world);
        const auto before=p.position();
        for(float dt:{0.f,-1.f,std::numeric_limits<float>::quiet_NaN()})p.update({},0,dt,&world);
        p.update({},0,1.f/60,nullptr);assert(length(p.position()-before)==0 && p.takeLandedHeight()==0);
        assert(land(p,world)==8);
    }
    std::puts("PASS placement/shortMove/recovery/death resets, failed placement retains history, invalid/pause dt do not advance");
}
int main(){formula();histories();resets();std::puts("fall damage component PASS");}
