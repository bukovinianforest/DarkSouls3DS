#include "gameplay/camera/target_lock.h"
#include "gameplay/camera/lock_switch_input.h"
#include "engine/core/handle.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
using namespace ds;
using namespace ds::gameplay;

// An actual ray/plane intersection: the bounded wall hides right-side targets.
struct Wall final:WorldCollision {
    bool enabled=false,all=false;
    mutable unsigned rays=0;
    bool valid()const override{return true;}
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
    bool raycast(const Vec3& a,const Vec3& d,float length,SurfaceHit* hit)const override {
        ++rays;if(!enabled || d.z>=0)return false;
        const float t=(-3-a.z)/d.z;
        const Vec3 p=a+d*t;
        if(t<0 || t>length || (!all && (p.x<.1f || p.x>1.2f)))return false;
        if(hit){hit->distance=t;hit->point=p;hit->normal={0,0,1};}
        return true;
    }
};

int main() {
    Wall world;TargetLock lock;
    const Vec3 player{},eye{0,1.5f,2},view{0,0,-1};
    const uint32_t generation=handle_slots::makeId(1,1);
    LockCandidate candidates[]={{10,{0,0,-6},generation},{20,{2,0,-6},handle_slots::makeId(2,1)},
        {30,{-2,0,-6},handle_slots::makeId(3,1)},{40,{5,0,-7},handle_slots::makeId(4,1)},
        {50,{3,0,4},1},{60,{4,0,-15},1},{-1,{1,0,-5},1}};
    auto acquire=[&](){lock.release(LockLoss::Reset);assert(lock.acquire(candidates,7,player,eye,view,&world)==10);};
    auto step=[&](int direction){return lock.switchTarget(direction,candidates,7,player,eye,view,&world);};
    acquire();assert(lock.targetIdentity()==generation);
    assert(step(1)==20 && lock.locked());assert(step(-1)==10);assert(step(-1)==30);
    const auto kept=lock.target();assert(step(-1)==-1 && lock.target()==kept);
    assert(lock.switchTarget(0,candidates,7,player,eye,view,&world)==-1 && lock.raysLastCall()==0);
    assert(lock.switchTarget(1,nullptr,0,player,eye,view,&world)==-1 && lock.target()==kept);
    assert(lock.switchTarget(1,candidates,7,player,eye,{NAN,0,-1},&world)==-1);
    assert(lock.switchTarget(1,candidates,7,player,eye,{0,1,0},&world)==-1);
    // Reversing input candidate order cannot change a tied selection.
    LockCandidate ties[]={{12,{2,0,-6},12},{11,{2,0,-6},11}};
    acquire();assert(lock.switchTarget(1,ties,2,player,eye,view,&world)==11);
    std::reverse(ties,ties+2);acquire();assert(lock.switchTarget(1,ties,2,player,eye,view,&world)==11);
    // Screen side follows camera yaw, not world X.
    LockCandidate rotated[]={{1,{-6,0,0},1},{2,{-6,0,-2},2},{3,{-6,0,2},3}};
    lock.release(LockLoss::Reset);
    assert(lock.acquire(rotated,3,player,{2,1.5f,0},{-1,0,0},&world)==1);
    assert(lock.switchTarget(1,rotated,3,player,{2,1.5f,0},{-1,0,0},&world)==2);
    acquire();world.enabled=true;
    assert(step(1)==40); // nearest right candidate hidden; next visible wins
    assert(lock.raysLastCall()==2);
    world.enabled=false;acquire();world.enabled=world.all=true;
    LockCandidate hidden[10];for(unsigned i=0;i<10;++i)hidden[i]={int(i+100),{1.f+float(i)*.1f,0,-6},i+1};
    assert(lock.switchTarget(1,hidden,10,player,eye,view,&world)==-1);
    assert(lock.target()==10 && lock.targetIdentity()==generation);
    assert(lock.raysLastCall()==lock.settings().max_rays);
    world.enabled=false;
    // Actor slot reuse must lose lock even if the new actor is alive at the same position.
    assert(!lock.update(LockTargetState::Active,candidates[0].feet,player,.016f,&world,handle_slots::makeId(1,2)));
    assert(lock.lastLoss()==LockLoss::TargetInactive);
    acquire();assert(!lock.update(LockTargetState::Dead,candidates[0].feet,player,.016f,&world,generation));
    assert(lock.lastLoss()==LockLoss::TargetDead);
    acquire();assert(!lock.update(LockTargetState::Inactive,candidates[0].feet,player,.016f,&world,generation));
    acquire();assert(lock.update(LockTargetState::Active,candidates[0].feet,player,.016f,&world,generation));
    constexpr unsigned kTooMany=TargetLock::kMaxCandidates+1;
    LockCandidate bounded[kTooMany]{};for(auto& c:bounded)c.id=-1;
    bounded[kTooMany-1]={2,{2,0,-6},2};
    assert(lock.switchTarget(1,bounded,kTooMany,player,eye,view,&world)==-1 && lock.raysLastCall()==0);

    LockSwitchInput input;
    assert(input.sample(true,1,false,false)==0); // lock entered with stick held
    assert(input.sample(true,0,false,false)==0);
    assert(input.sample(true,.65f,false,false)==1);
    for(unsigned i=0;i<200;++i)assert(input.sample(true,i%2?.6f:.9f,false,false)==0);
    assert(input.sample(true,-1,false,false)==0); // reversal also needs neutral
    assert(input.sample(true,.25f,false,false)==0);
    assert(input.sample(true,-.65f,false,false)==-1);
    assert(input.sample(true,0,false,false)==0);
    assert(input.sample(true,1,true,false)==-1); // D-pad wins over analog
    assert(input.sample(true,1,false,false)==0);
    assert(input.sample(true,0,true,true)==0); // opposing digital presses
    assert(input.sample(true,1,true,true)==0);
    assert(input.sample(true,1,false,false)==0);
    assert(input.sample(false,0,false,false)==0); // menu, suspend, lost lock
    assert(input.sample(true,-1,false,false)==0);
    assert(input.sample(true,0,false,true)==1); // digital fallback remains immediate
    assert(input.sample(true,NAN,false,false)==0);
    assert(input.sample(true,1,false,false)==0);
    input.reset();assert(input.sample(true,1,false,false)==0);
    assert(input.sample(true,0,false,false)==0); // disconnected accessory supplies neutral
    assert(input.sample(true,1,false,false)==1);
    std::puts("PASS target switching: screen side, stable ties, LOS budget, retained lock, handle reuse, input latch/context");
}
