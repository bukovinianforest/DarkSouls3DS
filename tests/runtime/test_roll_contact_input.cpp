#include "gameplay/testing/player_moveset_input.h"
#include "gameplay/testing/burg_input_test.h"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace ds::gameplay;
int main() {
    using Driver=PlayerMovesetInput;
    for(int mode=83;mode<=88;++mode) {
        assert(BurgInputTest::supported(mode) && BurgInputTest::rollContactFixture(mode));
        Driver d;Driver::View v;v.hp=100;v.sp=100;v.target_alive=true;v.target_hp=75;
        v.target={0,0,1};v.grounded=true;v.enemy_clip=3000;v.enemy_hit_start=.7f;
        unsigned requests=0;bool admitted=false;
        for(unsigned tick=0;tick<240 && !d.complete() && !d.failed();++tick) {
            v.enemy_time=std::fmod(tick/60.f,1.5f);
            const auto in=d.tick(mode,1.f/60,v);
            assert(!in.r && !in.y && !in.chord && !in.item);
            if(in.roll) {++requests;admitted=true;v.state=CharacterState::Rolling;}
            if(admitted && tick>100)v.state=CharacterState::Idle;
            if(mode==87 && tick>80)v.hp=99;
        }
        assert(d.complete() && !d.failed());
        assert(requests==(mode==87?0u:1u));
    }
    assert(!BurgInputTest::rollContactFixture(89));
    Driver invalid;Driver::View v;v.hp=100;
    assert(!invalid.tick(83,0,v).roll && invalid.seconds()==0);
    assert(!invalid.tick(83,.1f,v).roll && invalid.seconds()==0);
    for(int i=0;i<5500;++i)invalid.tick(83,1.f/60,v);
    assert(invalid.failed());
    Driver dead;v.hp=0;const auto in=dead.tick(83,1.f/60,v);assert(in.exit && dead.failed());
    std::puts("roll contact HID producer: bounded modes83..88, one edge, no attack/state writes, recovery/death/timeout PASS; no contact acceptance claim");
}
