#include "gameplay/combat/critical_actions.h"
#include <cstdio>
#include <limits>
using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0,failed=0;
#define CHECK(x) do {++checks;if(!(x)){++failed;std::printf("FAIL %d: %s\n",__LINE__,#x);}}while(0)
int main() {
    const auto* hollow=backstabSource(2500);CHECK(hollow && hollow->id==12500);
    CHECK(backstabSource(2550)->id==12550);CHECK(backstabSource(2792)->id==12792);
    CHECK(backstabSource(0)->victim==9000);CHECK(!backstabSource(2250));
    CHECK(backstabMotion(203000)->attack==2300500);CHECK(backstabMotion(202000)->behavior==102301500);
    CHECK(!backstabMotion(1200000));
    auto admit=[&](Vec3 a,float ay,Vec3 b,float by,bool available=true) {
        return backstabAdmission(hollow,a,ay,b,by,available);
    };
    CHECK(admit({},0,{0,0,1},0)==CriticalAdmission::Accepted);
    CHECK(admit({},0,{0,0,1.51f},0)==CriticalAdmission::Distance);
    CHECK(admit({},0,{0,.51f,1},0)==CriticalAdmission::Height);
    CHECK(admit({},0,{0,-.66f,1},0)==CriticalAdmission::Height);
    CHECK(admit({},0,{0,0,1},3.14159265f)==CriticalAdmission::Facing);
    CHECK(admit({},0,{0,0,-1},0)==CriticalAdmission::Direction);
    CHECK(admit({},0,{0,0,1},0,false)==CriticalAdmission::Unavailable);
    CHECK(admit({},std::numeric_limits<float>::quiet_NaN(),{0,0,1},0)==CriticalAdmission::Unavailable);
    CHECK(admit({},0,{0,0,0},0)==CriticalAdmission::Distance);
    for(const float dt:{1.f/60,1.f/30,1.f/20,.1f}) {
        CriticalTimeline clock;clock.attacker_end=4.2666667f;clock.victim_end=5.9f;
        unsigned contacts=0;
        while(!clock.complete()) {
            CHECK(clock.advance(dt));
            if(clock.contactDue(*backstabMotion(203000))){++contacts;clock.hit=true;}
        }
        CHECK(contacts==1);CHECK(!clock.advance(.2f));CHECK(!clock.advance(-1));
        CHECK(!clock.advance(std::numeric_limits<float>::infinity()));
    }
    CHECK(riposteSource(2540) && riposteSource(2792) && riposteSource(0));
    CHECK(!riposteSource(2250) && riposteMotion(209008)==riposteMotion(209000) && riposteMotion(209000) && !riposteMotion(1200000));
    CHECK(riposteMotion(202000)->clip==233201 && riposteMotion(202000)->physical_correction==250);
    CHECK(backstabAdmission(riposteSource(2540),{},0,{0,0,1},3.14159265f,true)==CriticalAdmission::Accepted);
    CHECK(backstabAdmission(riposteSource(2540),{},0,{0,0,1},0,true)==CriticalAdmission::Facing);
    CombatWorld world;CHECK(world.init(8,4));
    const int a=world.add({.32f,1.65f,0},{}),b=world.add({.35f,1.7f,1},{0,0,1}),other=world.add({.35f,1.7f,1},{0,0,2});
    const int swing=world.beginSwing(a);CHECK(swing>=0);CHECK(world.reservePair(swing,b));
    CHECK(world.reserved(a)&&world.reserved(b));CHECK(world.beginSwing(a)<0);CHECK(!world.reservePair(swing,other));
    CHECK(world.sweep(swing,{0,1,0},{0,1,2},{0,1,0},{0,1,2},.2f)==0);
    const int incoming=world.beginSwing(other);CHECK(incoming>=0);
    CHECK(world.sweep(incoming,{0,1,0},{0,1,2},{0,1,0},{0,1,2},.2f)==0);
    CHECK(!world.pairContact(swing,other,{}));CHECK(world.pairContact(swing,b,{0,1,1}));
    CHECK(!world.pairContact(swing,b,{0,1,1}));HitEvent events[4];CHECK(world.takeHits(events,4)==1);
    CHECK(events[0].attacker==a && events[0].target==b && events[0].swing==swing);
    world.releasePair(swing,b,true,false);CHECK(!world.reserved(a)&&world.reserved(b));
    world.endSwing(swing);const int next=world.beginSwing(a);CHECK(next>=0 && next!=swing);
    world.releasePair(next,b);CHECK(world.reserved(b));world.releasePair(swing,b);CHECK(!world.reserved(b));
    world.endSwing(next);const int removed=world.beginSwing(a);CHECK(world.reservePair(removed,b));
    world.remove(b);CHECK(!world.reserved(a));CHECK(!world.swingActive(removed));
    const int replacement=world.add({.35f,1.7f,1},{});CHECK(replacement==b);
    CHECK(!world.pairContact(removed,b,{}));CHECK(!world.reserved(b));
    const int again=world.beginSwing(a);CHECK(world.reservePair(again,b));world.remove(a);CHECK(!world.reserved(b));
    world.shutdown();CHECK(!world.reserved(b));
    CHECK(world.init(8,8));
    const int caster=world.add({.3f,1.7f,0},{}),eligible=world.add({.3f,1.7f,1},{0,0,1}),ineligible=world.add({.3f,1.7f,1},{0,0,1});
    const int filtered=world.beginSwing(caster);
    CHECK(world.sweepTarget(filtered,-1,{0,1,0},{0,1,1},{0,1,0},{0,1,1},.5f)==0);
    CHECK(world.sweepTarget(filtered,eligible,{0,1,0},{0,1,1},{0,1,0},{0,1,1},.5f)==1);
    CHECK(world.sweepTarget(filtered,eligible,{0,1,0},{0,1,1},{0,1,0},{0,1,1},.5f)==0);
    CHECK(world.takeHits(events,4)==1 && events[0].target==eligible);
    CHECK(world.sweepTarget(filtered,ineligible,{0,1,0},{0,1,1},{0,1,0},{0,1,1},.5f)==1);
    CHECK(world.takeHits(events,4)==1 && events[0].target==ineligible);
    world.shutdown();
    // twoHitBackstabAppliesBothHits (task 10b), timeline and pair part: a two-hit critical (TAE304
    // judges 500 then 501, e.g. a33_3400 at 0.9 s and 2.4 s) submits each hit once, at its own event,
    // through the one pair reservation; the second contact needs rearmPairContact. 30 FPS steps.
    {
        CHECK(!criticalSecondHit(backstabMotion(202000)) && !criticalSecondHit(riposteMotion(202000)) && !criticalSecondHit(nullptr));
        critical_source::Motion first=*backstabMotion(202000),second=first;
        second.hit=1;second.hit_start=2.4f;second.hit_end=2.4666667f;second.physical_correction=191;
        CriticalTimeline clock;clock.attacker_end=3.6666667f;clock.victim_end=5.2333333f;
        unsigned c0=0,c1=0;float t0=-1,t1=-1;
        CHECK(!clock.secondContactDue(second));
        while(!clock.complete()) {
            CHECK(clock.advance(1.f/30));
            if(clock.secondContactDue(second)){++c1;clock.second_hit=true;t1=clock.time;}
            if(clock.contactDue(first)){++c0;clock.hit=true;t0=clock.time;}
        }
        CHECK(c0==1 && c1==1);
        CHECK(t0>=first.hit_start && t0<first.hit_end+1.f/30 && t1>=second.hit_start && t1<second.hit_end+1.f/30);
        CHECK(world.init(8,8));
        const int p=world.add({.32f,1.65f,0},{}),v=world.add({.35f,1.7f,1},{0,0,1}),bystander=world.add({.35f,1.7f,1},{0,0,2});
        const int s=world.beginSwing(p);CHECK(s>=0 && world.reservePair(s,v));
        CHECK(!world.rearmPairContact(s,bystander));CHECK(!world.rearmPairContact(-1,v));
        CHECK(world.pairContact(s,v,{0,1,1}));CHECK(!world.pairContact(s,v,{0,1,1}));
        CHECK(world.rearmPairContact(s,v));CHECK(world.pairContact(s,v,{0,1,1}));CHECK(!world.pairContact(s,v,{0,1,1}));
        HitEvent two[4];CHECK(world.takeHits(two,4)==2);
        CHECK(two[0].swing==s && two[1].swing==s && two[0].target==v && two[1].target==v);
        world.releasePair(s,v,true,false);CHECK(!world.rearmPairContact(s,v));CHECK(!world.pairContact(s,v,{0,1,1}));
        world.releasePair(s,v);world.endSwing(s);CHECK(!world.rearmPairContact(s,v));
        world.shutdown();
        std::printf("twoHitBackstabAppliesBothHits timeline: hit 0 at %.4f s, hit 1 at %.4f s, two pair contacts\n",t0,t1);
    }
    std::printf("critical actions: %u checks, %u failures\n",checks,failed);return failed?1:0;
}
