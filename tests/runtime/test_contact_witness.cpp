#include "engine/combat/combat_world.h"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace ds;
struct Record {unsigned count=0;SweepContactWitness last;};
static void receive(const SweepContactWitness& w,void* p){auto& r=*static_cast<Record*>(p);++r.count;r.last=w;}
int main(){
    CombatWorld c;assert(c.init(4,1));Record r;c.setContactObserver(receive,&r);
    const int a=c.add({.3f,1.6f,1},{2,0,0}),b=c.add({.35f,1.7f,0},{});
    const Vec3 blade(.4f,.9f,0);int swing=c.beginSwing(a);
    assert(c.sweep(swing,blade,blade,blade,blade,.1f)==1 && r.count==1);
    const auto& w=r.last;assert(w.attacker==a && w.target==b && w.swing==swing && w.part==-1);
    assert(std::fabs(w.distance_squared-.16f)<1e-6f && w.distance_squared<(.45f*.45f));
    assert(w.blade_a.x==.4f && w.blade_b.y==.9f && w.target_a.y==.35f);
    assert(std::fabs(w.target_b.y-1.35f)<1e-6f && w.substep==1 && w.substeps==4);
    assert(c.sweep(swing,blade,blade,blade,blade,.1f)==0 && r.count==1);
    swing=c.beginSwing(a);assert(c.sweep(swing,{2,1,0},{2,1,0},{2,1,0},{2,1,0},.1f)==0 && r.count==1);
    swing=c.beginSwing(a);assert(c.sweep(swing,blade,blade,blade,blade,.1f)==0 && r.count==1 && c.dropped()==1);
    HitEvent events[2];assert(c.takeHits(events,2)==1);
    BodyPart p{{0,.5f,0},{0,1,0},.4f};assert(c.setBodyParts(b,&p,1));
    swing=c.beginSwing(a);assert(c.sweep(swing,blade,blade,blade,blade,.1f)==1 && r.count==2);
    assert(r.last.part==0 && r.last.target_a.y==.5f && r.last.target_radius==.4f);
    c.takeHits(events,2);c.setContactObserver(nullptr);swing=c.beginSwing(a);
    assert(c.sweep(swing,blade,blade,blade,blade,.1f)==1 && r.count==2);
    c.setContactObserver(receive,&r);c.shutdown();assert(c.init(4,2));
    const int aa=c.add({.3f,1.6f,1},{2,0,0});c.add({.35f,1.7f,0},{});swing=c.beginSwing(aa);
    assert(c.sweep(swing,blade,blade,blade,blade,.1f)==1 && r.count==2);
    std::puts("read-only contact witness: analytical overlap, actual capsule/part, dedup/miss/full queue, disabled observer, shutdown ownership PASS");
}
