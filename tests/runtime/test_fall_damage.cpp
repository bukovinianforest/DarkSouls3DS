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
static void bottomless() {
    // A hole with no floor (the runtime safety net reads fallDepth): depth grows past the source
    // lethal height while airborne and never produces a landing receipt; on the ground it is 0.
    struct Hole final:WorldCollision {
        bool valid()const override{return true;}
        bool raycast(const Vec3& o,const Vec3& d,float distance,SurfaceHit* hit)const override {
            if(o.x>=0 || d.y>=0)return false;const float t=-o.y/d.y;if(t<0||t>distance)return false;
            hit->point=o+d*t;hit->normal=Vec3(0,1,0);hit->distance=t;return true;
        }
        int resolveCapsule(Vec3* p,float,float)const override{if(p->x<0&&p->y<0){p->y=0;return 1;}return 0;}
    } world;
    PlayerInput walk;walk.move_x=1;
    CharacterController p;p.setStart({-1,0,0},0,&world);
    for(unsigned i=0;i<30;++i){p.update({},0,1.f/60,&world);assert(p.fallDepth()==0);}
    while(p.grounded())p.update(walk,0,1.f/60,&world);
    float previous=0;unsigned steps=0;
    for(;steps<600 && p.fallDepth()<fall_source::kLethalHeight+10;++steps) {
        p.update({},0,1.f/60,&world);assert(!p.grounded() && p.fallDepth()>=previous && p.takeLandedHeight()==0);
        previous=p.fallDepth();
    }
    assert(p.fallDepth()>=fall_source::kLethalHeight+10 && steps<180); // under 3 s of free fall
}
static void surfaceSpeed() {
    // Port policy: on the ground the walk keeps its flat speed along the surface (slope grade 0.2,
    // stairs 0.2 m per 1 m tread); the flat walk is unchanged.
    auto walk=[](Terrain::Shape shape,float* horizontal,float* path){
        Terrain world;world.shape=shape;world.top=20;CharacterController p;p.setStart({0.05f,shape==Terrain::Flat?0.f:20.f,0},0,&world);
        PlayerInput in;in.move_x=1;
        for(unsigned i=0;i<30;++i)p.update(in,0,1.f/60,&world);   // grade warm-up
        const Vec3 a=p.position();*path=0;Vec3 last=a;
        for(unsigned i=0;i<120;++i){p.update(in,0,1.f/60,&world);assert(p.grounded());*path+=length(p.position()-last);last=p.position();}
        *horizontal=p.position().x-a.x;
        if(shape==Terrain::Stairs)*path=length(p.position()-a); // risers: the straight climb, not the step sum
    };
    float flat_h,flat_path,slope_h,slope_path,stairs_h,stairs_path;
    walk(Terrain::Flat,&flat_h,&flat_path);walk(Terrain::Slope,&slope_h,&slope_path);walk(Terrain::Stairs,&stairs_h,&stairs_path);
    std::fprintf(stderr,"surface speed: flat %.3f m, slope %.3f m horizontal / %.3f m path, stairs %.3f / %.3f\n",
                flat_h,slope_h,slope_path,stairs_h,stairs_path);
    assert(flat_h>1 && std::fabs(flat_path-flat_h)<1e-3f);
    assert(slope_h<flat_h*0.995f && std::fabs(slope_path-flat_h)<flat_h*0.02f);
    assert(stairs_h<flat_h*0.995f && std::fabs(stairs_path-flat_h)<flat_h*0.03f);
}
static void surfaceCadence() {
    // With source clips the slope slows the clip's clock, not only the distance: a planted foot stays on the spot.
    CharacterController::LocomotionClip clips[4];
    for(unsigned k=0;k<4;++k) {
        clips[k].id=200+k;clips[k].duration=1.5f;
        for(int i=0;i<CharacterController::LocomotionClip::kMaxSamples;++i)
            clips[k].distance[i]=2.4f*float(i)/float(CharacterController::LocomotionClip::kMaxSamples-1);
    }
    for(auto shape:{Terrain::Flat,Terrain::Slope}) {
        Terrain world;world.shape=shape;world.top=20;CharacterController p;
        assert(p.setLocomotionClips(clips,4,.98f,.96f,.1f));p.setStart({0.05f,shape==Terrain::Flat?0.f:20.f,0},0,&world);
        PlayerInput in;in.move_x=1;
        for(unsigned i=0;i<30;++i)p.update(in,0,1.f/60,&world);   // grade warm-up
        const float from=p.position().x;float clock=0,last=p.locomotionTime();
        for(unsigned i=0;i<120;++i) {
            p.update(in,0,1.f/60,&world);assert(p.grounded());
            clock+=p.locomotionTime()-last+(p.locomotionTime()<last?1.5f:0);last=p.locomotionTime();
        }
        const float walked=p.position().x-from;
        std::fprintf(stderr,"surface cadence: clip ran %.3f s of 2 s, walked %.3f m, the clip's feet %.3f m\n",clock,walked,clock*1.6f);
        assert(shape==Terrain::Flat?std::fabs(clock-2)<1e-3f:clock<1.97f);
        assert(std::fabs(walked-clock*1.6f)<2e-3f);
    }
}
int main(){formula();histories();resets();bottomless();surfaceSpeed();surfaceCadence();std::puts("fall damage component PASS");}
