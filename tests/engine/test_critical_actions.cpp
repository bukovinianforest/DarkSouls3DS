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
    CHECK(!riposteSource(2250) && !riposteMotion(209008));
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
    std::printf("critical actions: %u checks, %u failures\n",checks,failed);return failed?1:0;
}
