#include "runtime/player_session.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
struct Floor final:WorldCollision {
    bool ready=true;
    bool valid()const override{return ready;}
    bool raycast(const Vec3& origin,const Vec3& direction,float max,SurfaceHit* out)const override {
        if(!ready || direction.y>=0 || origin.y<0 || origin.y>max)return false;
        if(out){out->point={origin.x,0,origin.z};out->normal={0,1,0};out->distance=origin.y;}
        return true;
    }
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
};
int main(){
    ds::runtime::PlayerSession session;Floor mapA,mapB;
    CHECK(session.place({0,0,0},0,mapA));auto& p=session.controller();CHECK(p.grounded());
    CombatSettings settings=p.combatSettings();settings.source_poise=true;settings.poise_max=50;
    settings.native_stamina=true;p.setCombatSettings(settings);
    PlayerInput input;input.move_z=1;input.run=true;
    for(unsigned i=0;i<30;++i)p.update(input,0,1.f/60,&mapA);
    CHECK(p.stamina()<100);
    HitInfo hit;hit.damage=12;hit.poise_damage=5;
    p.hit(hit);CHECK(p.health()<100);
    const float hp=p.health(),sp=p.stamina(),carry=p.staminaCarry(),poise=p.poise();
    CHECK(session.canTravel());
    CHECK(session.place({5,0,5},1,mapB));CHECK(p.grounded());
    CHECK(p.health()==hp && p.stamina()==sp && p.staminaCarry()==carry && p.poise()==poise);
    CHECK(p.position().x==5 && p.position().z==5);
    mapA.ready=false; // The controller retains no old-map collision pointer.
    for(unsigned i=0;i<20;++i) {
        CHECK(session.place({float(i),0,4},0,mapB));
        CHECK(p.health()==hp && p.stamina()==sp && p.staminaCarry()==carry && p.poise()==poise);
    }
    const auto feet=p.position();mapB.ready=false;
    CHECK(!session.place({10,0,10},0,mapB));CHECK(p.position().x==feet.x && p.position().z==feet.z);
    CHECK(p.health()==hp && p.stamina()==sp);
    mapB.ready=true;
    // An uncancellable action and death cannot be turned into a fresh, healed character by a map request.
    CharacterController::ActionClip action;action.clip_id=123;action.duration=2;
    CHECK(p.startAction(action,p.position(),0));CHECK(!session.canTravel());
    CHECK(!session.place({8,0,8},0,mapB));CHECK(p.health()==hp && p.stamina()==sp);
    CHECK(!session.place({8,0,8},0,mapB,false) && p.state()==CharacterState::Acting);
    // end_action: the lift doorway seam hands over mid-action; the action ends, resources stay.
    CHECK(session.place({8,0,8},0,mapB,true));CHECK(p.state()==CharacterState::Idle && p.grounded());
    CHECK(p.position().x==8 && p.position().z==8);
    CHECK(p.health()==hp && p.stamina()==sp && p.staminaCarry()==carry && p.poise()==poise);
    CHECK(session.canTravel());
    p.damage(1000);CHECK(!session.canTravel());CHECK(!session.place({},0,mapB));CHECK(p.health()==0);
    session.requestRespawn();mapB.ready=false;
    CHECK(!session.place({},0,mapB));CHECK(p.health()==0);
    mapB.ready=true;CHECK(session.place({3,0,4},0,mapB));CHECK(p.grounded());
    CHECK(p.health()==p.maxHealth() && session.canTravel());
    std::printf("persistent player session: %u checks, 0 failures\n",checks);
}
