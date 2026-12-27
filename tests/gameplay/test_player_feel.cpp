// What the player's body does between its actions: falls and landings by height, and the blend from clip to clip.
#include "gameplay/character/animation_state.h"
#include "gameplay/character/blend.h"
#include "gameplay/character/fall_landing.h"
#include <cmath>
#include <cstdio>
using namespace ds;
using namespace ds::gameplay;
static int g_failures=0,g_checks=0;
#define CHECK(x) do { ++g_checks;if(!(x)){++g_failures;std::printf("%s:%d %s\n",__FILE__,__LINE__,#x);} } while(0)
namespace {
constexpr float kDt=1.f/30;
bool close(float a,float b,float e=1e-3f){return std::fabs(a-b)<=e;}
struct Floor final : WorldCollision {        // an endless floor at y = 0
    bool valid()const override{return true;}
    bool raycast(const Vec3& from,const Vec3& way,float reach,SurfaceHit* hit)const override {
        if(way.y>=0 || from.y<0 || from.y>reach*-way.y)return false;
        if(hit){*hit=SurfaceHit();hit->point=Vec3(from.x,0,from.z);hit->normal=Vec3(0,1,0);hit->distance=from.y/-way.y;}
        return true;
    }
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
} g_floor;

void step(CharacterController& p,const PlayerInput& in={}) {  // a frame at 30 FPS: two of the runtime's fixed steps
    for(int i=0;i<2;++i)p.update(in,0,kDt/2,&g_floor);
}

void heights() {
    // c0000.esd, states 14 and 15: at most half of the load, up to all of it, overburdened.
    struct Row { float height,load; uint32_t clip; };
    for(const Row& r:{Row{1.9f,30,0},{2,30,1750},{5.9f,50,1750},{6,30,1755},{12,30,1760},{1.9f,60,0},{2,50.1f,1750},{4,60,1755},{8,100,1760},
                      {.9f,120,0},{1,120,1750},{3,100.5f,1755},{6,120,1760}})
        CHECK(landingClip(r.height,r.load)==r.clip);
    CHECK(!landingClip(NAN,30) && !landingClip(-1,30));
}
void falling() {
    CharacterController p;p.setStart(Vec3(),0,&g_floor);
    AnimationState a;AnimationClips clips;a.setClips(clips);
    a.update(p,kDt);CHECK(a.request().id==clips.idle);
    p.carry(Vec3(0,10,0));
    int began=-1,loops=0;float last=-1;
    for(int i=0;i<60;++i) {
        step(p);a.setFall(kFallStart,kFallLoop,.2f);a.update(p,kDt);
        if(p.grounded())break;
        if(a.request().id==kFallStart){if(began<0)began=i;CHECK(a.request().normalized && a.request().time>last);last=a.request().time;}
        if(a.request().id==kFallLoop){++loops;CHECK(!a.request().normalized);}
    }
    CHECK(began>=2 && began<=4 && loops>5);              // a step down of a stair is no fall
    // The landing holds the player until its own flags let him go.
    CharacterController::ActionClip land;land.clip_id=kLandHard;land.duration=1.6f;land.source_windows=true;land.window_count=1;
    land.windows[0]={1.f,1.6f,CharacterController::ActionClip::Move};
    CHECK(close(p.takeLandedHeight(),10,.01f) && p.land(land) && p.actionClipId()==kLandHard);
    PlayerInput walk;walk.move_z=1;
    for(int i=0;i<28;++i)step(p,walk);
    a.update(p,kDt);CHECK(p.state()==CharacterState::Acting && a.request().id==kLandHard && close(p.position().z,0));
    for(int i=0;i<4;++i)step(p,walk);
    CHECK(p.state()!=CharacterState::Acting);
    CHECK(!p.land({}));                                 // an unusable clip
    p.kill();CHECK(!p.land(land));
    CharacterController q;q.setStart(Vec3(),0,&g_floor);q.carry(Vec3(0,3,0));step(q);
    CHECK(!q.grounded() && !q.land(land));               // still in the air
    // Without the clips (older data) the pose stays what it was.
    AnimationState old;old.setClips(clips);
    for(int i=0;i<8;++i){step(q);old.update(q,kDt);}
    CHECK(!q.grounded() && old.request().id==clips.idle);
}
void blends() {
    CHECK(blendSeconds(700)==2/30.f && blendSeconds(1500)==5/30.f && blendSeconds(1750)==.2f && blendSeconds(99999999)==.2f);
    CharacterController p;p.setStart(Vec3(),0,&g_floor);
    AnimationState a;AnimationClips clips;a.setClips(clips);
    a.update(p,kDt);const auto first=a.request();
    CHECK(first.age>1);                                 // nothing to blend from
    PlayerInput walk;walk.move_z=1;
    for(int i=0;i<3;++i){step(p,walk);a.update(p,kDt);}
    const auto moved=a.request();
    CHECK(moved.id!=first.id && moved.serial!=first.serial && moved.age<.1f);
    step(p,walk);a.update(p,kDt);
    CHECK(a.request().serial==moved.serial && close(a.request().age,moved.age+kDt));
    // The same action again is a new clip to blend to.
    CharacterController::ActionClip act;act.clip_id=233000;act.duration=1;act.source_windows=true;act.window_count=1;
    act.windows[0]={.2f,1,CharacterController::ActionClip::Attack};
    CHECK(p.startAction(act,p.position(),0));a.update(p,kDt);const auto one=a.request();
    for(int i=0;i<9;++i){step(p);a.update(p,kDt);}
    CHECK(a.request().serial==one.serial);
    CHECK(p.startAction(act,p.position(),0));a.update(p,kDt);
    CHECK(a.request().id==one.id && a.request().serial!=one.serial && a.request().age==0);
    a.reset();p.setStart(Vec3(),0,&g_floor);a.update(p,kDt);CHECK(a.request().age>1);
}
}
int main() {
    heights();falling();blends();
    std::printf("player_feel_tests: %d checks, %d failures\n",g_checks,g_failures);return g_failures!=0;
}
