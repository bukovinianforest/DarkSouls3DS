#include "gameplay/testing/burg_combat_test.h"
#include <cstdio>
#include <limits>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}} while(0)
static BurgCombatTest::View victory() {
    BurgCombatTest::View v;v.map=1801;v.alive=v.grounded=v.oscar_defeated=true;
    v.crest_count=1;v.checkpoint=1812960;v.feet={3.1f,195.972412109f,-5.75f};return v;
}
int main() {
    BurgCombatTest driver;auto v=victory();
    for(unsigned i=0;i<121;++i)CHECK(!driver.tick(1.f/60,v,39).exit);
    auto walk=driver.tick(1.f/60,v,39);CHECK(length(walk.direction)>.9f && !walk.a);
    const auto& b=asylum_source::kBonfires[0];v.feet={b.x,195.972412109f,b.z};v.bonfire_hint=b.object;
    auto rest=driver.tick(1.f/60,v,39);CHECK(rest.a && !rest.attack && !rest.item);
    v.menu=true;CHECK(!driver.tick(.1f,v,39).exit);CHECK(driver.phase()==BurgCombatTest::Phase::Done);
    auto leave=driver.tick(4,v,39);CHECK(leave.b && !leave.attack && !leave.item);
    v.menu=false;CHECK(driver.tick(3,v,39).exit);
    // Invalid save, wrong map/floor, alive Oscar and bad observations must fail
    // without an attack, grant, alternate-floor arrival or unbounded waiting.
    for(unsigned i=0;i<9;++i) {
        BurgCombatTest bad;v=victory();
        if(i==0)v.oscar_defeated=false;
        if(i==1)v.crest_count=0;
        if(i==2)v.crest_count=2;
        if(i==3)v.map=1001;
        if(i==4)v.alive=false;
        if(i==5)v.feet.y-=8;
        if(i==6){v.count=1;v.enemies[0].key=6024;v.enemies[0].alive=true;}
        if(i==7)v.feet.x=std::numeric_limits<float>::quiet_NaN();
        const auto out=bad.tick(i==8?41:3,v,39);CHECK(out.exit && !out.a && !out.attack && !out.item);
        CHECK(bad.phase()==BurgCombatTest::Phase::Failed);
    }
    BurgCombatTest invalid;v=victory();CHECK(!invalid.tick(-1,v,39).exit);CHECK(invalid.seconds()==0);
    CHECK(!BurgCombatTest::optionalFixtureSaves(39,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/test","sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m6-test"));
    // Actual physical near-bonfire pose: the source hint is already available,
    // although the capsule cannot reach the centre of the solid bonfire base.
    BurgCombatTest hinted;v=victory();v.feet={3.3560f,195.9268f,-6.8705f};v.bonfire_hint=b.object;
    auto use_hint=hinted.tick(3,v,39);CHECK(use_hint.a && length(use_hint.direction)==0);
    BurgCombatTest wrong_hint;v.bonfire_hint=asylum_source::kBonfires[1].object;
    CHECK(!wrong_hint.tick(3,v,39).a);
    // Replay only the read-only observations of the physical wall stall. An
    // unresponsive approach must emit an ordinary route back to the initial
    // floor, never mutate HP or keep resetting the phase on every frame.
    BurgCombatTest combat;v={};v.map=1801;v.alive=v.grounded=v.locked=true;
    v.hp=v.max_hp=100;v.stamina=91;v.feet={-5.6f,201.41f,-21.6f};
    v.count=1;v.enemies[0].key=6024;v.enemies[0].alive=true;v.enemies[0].hp=97.17f;
    v.enemies[0].feet={-3.64f,201.41f,-19.6f};const Vec3 initial=v.feet;
    for(unsigned i=0;i<121;++i)combat.tick(1.f/60,v,28);
    v.feet={-1.2211f,202.1696f,-21.1014f};bool repositioned=false;unsigned phase_changes=0;
    for(unsigned i=0;i<220;++i) {
        const auto previous=combat.phase();const auto out=combat.tick(1.f/60,v,28);
        phase_changes+=previous!=combat.phase();
        if(combat.phase()==BurgCombatTest::Phase::Walk) {
            repositioned=true;Vec3 direction=initial-v.feet;direction.y=0;
            CHECK(dot(out.direction,normalize(direction))>.9f);
            CHECK(!out.attack && !out.heavy && !out.item && !out.a);
        }
    }
    CHECK(repositioned && phase_changes<=2);CHECK(v.enemies[0].hp==97.17f);
    std::printf("Oscar ordinary rest input: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
