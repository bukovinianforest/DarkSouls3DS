#include "gameplay/testing/taurus_victory_input.h"
#include "gameplay/testing/world_interaction_input.h"
#include <cstdio>
#include <cstdlib>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0;
static void check(bool v,const char* why){++checks;if(!v){std::fprintf(stderr,"FAIL %s\n",why);std::abort();}}
static TaurusVictoryRun::View view() {
    TaurusVictoryRun::View v;v.actor.hp=100;v.actor.boss_hp=1215;v.actor.stamina=91;
    v.actor.grounded=true;v.actor.active=true;v.actor.player=BurgTaurusWorldInput::kRoute[75];
    v.fog_prompt=true;return v;
}
static void entry(TaurusVictoryRun& d,TaurusVictoryRun::View& v) {
    constexpr float dt=1.f/60;
    check(d.tick(dt,v).a,"ordinary fog A");
    v.player_action=7410;d.tick(dt,v);v.player_action=0;
    for(unsigned n=76;n<BurgTaurusWorldInput::kCount;++n){v.actor.player=BurgTaurusWorldInput::kRoute[n];d.tick(dt,v);}
    v.activated=true;v.battle_started=true;v.decisions=1;d.tick(dt,v);
    check(d.phase()==TaurusVictoryRun::Phase::Fight,"source entry before combat tactic");
}
int main() {
    constexpr float dt=1.f/60;
    check(BurgInputTest::supported(42) && BurgInputTest::supported(43) &&
          BurgInputTest::supported(44) && BurgInputTest::supported(51) && BurgInputTest::supported(52) && BurgInputTest::supported(53) && BurgInputTest::supported(54) && BurgInputTest::supported(55) && BurgInputTest::supported(68) && BurgInputTest::supported(69) && BurgInputTest::supported(77) && BurgInputTest::supported(78) && BurgInputTest::supported(82) && BurgInputTest::supported(83) && BurgInputTest::supported(88) && BurgInputTest::supported(89) && BurgInputTest::supported(95) && BurgInputTest::supported(96) && BurgInputTest::supported(103) && BurgInputTest::supported(104) && BurgInputTest::supported(105) && BurgInputTest::supported(106) && BurgInputTest::supported(107) && !BurgInputTest::supported(108),"bounded mode registry including moveset, death/retry, Humanity and world fixtures");
    { // Synthetic driver safety checks; actual damage, collision and UI are
      // verified separately by full GameApp and ordinary native HID cases.
        WorldInteractionInput rejected;WorldInteractionInput::View bad;bad.hp=100;bad.grounded=true;
        bool attempted=false;for(unsigned n=0;n<240 && !rejected.complete();++n)attempted|=rejected.tick(dt,bad,107).a;
        check(attempted && rejected.complete() && !rejected.failed(),"invalid interaction probes actual A without fabricating a prompt");
        WorldInteractionInput unexpected;for(unsigned n=0;n<50;++n)unexpected.tick(dt,bad,107);
        bad.door_open=true;unexpected.tick(dt,bad,107);
        check(unexpected.failed(),"unexpected admission cannot pass the negative interaction probe");
        WorldInteractionInput miss;WorldInteractionInput::View v;
        v.hp=100;v.npc_hp=793;v.npc_present=true;v.grounded=true;
        check(!miss.tick(0,v,104).heavy && miss.seconds()==0,"invalid timing cannot emit a swing");
        bool pressed=false;for(unsigned n=0;n<240 && !miss.complete();++n)pressed|=miss.tick(dt,v,104).heavy;
        check(pressed && miss.complete() && v.npc_hp==793,"miss driver observes unchanged HP; never mutates it");
        WorldInteractionInput contact;
        for(unsigned n=0;n<50;++n)contact.tick(dt,v,104);
        v.npc_hp=792;for(unsigned n=0;n<160 && !contact.failed();++n)contact.tick(dt,v,104);
        check(contact.failed(),"a damaging contact cannot be accepted as a miss");
        v.npc_hostile=true;v.npc_feet=v.feet;
        WorldInteractionInput talk;bool a=false;
        for(unsigned n=0;n<240 && !talk.complete();++n)a|=talk.tick(dt,v,106).a;
        check(a && talk.complete(),"hostile dialogue rejection requires ordinary A");
        WorldInteractionInput admitted;for(unsigned n=0;n<50;++n)admitted.tick(dt,v,106);
        v.talking=true;admitted.tick(dt,v,106);check(admitted.failed(),"actual hostile dialogue would reject the acceptance case");
    }
    auto world=TaurusVictoryRun::fromBonfire();auto start=view();start.actor.player=BurgTaurusWorldInput::kRoute[0];
    check(world.entryWaypoint()==0,"world victory begins at the source bonfire");
    check(!world.tick(dt,start).a && world.entryWaypoint()==1,"no pre-fog bypass from the bonfire");
    TaurusVictoryRun d;auto v=view();check(!d.tick(0,v).a && d.seconds()==0,"zero-step no feedback");
    entry(d,v);v.actor.player={20,15.8f,TaurusVictoryInput::bridgeCenterZ(20)};v.actor.boss=v.actor.player+Vec3(2,0,0);
    auto out=d.tick(dt,v);check(out.attack && out.lock,"ordinary R and lock intent only");
    v.actor.locked=true;v.actor.hp=40;v.items={false,true,false,5};out=d.tick(dt,v);
    check(out.item && !out.attack,"ordinary Estus request, no HP write");
    check(v.actor.hp==40 && v.actor.boss_hp==1215,"driver never owns HP");
    TaurusVictoryInput direct,queued;
    auto contact=v.actor;contact.hp=100;contact.stamina=91;contact.clip=3006;
    contact.clip_time=1.4f;contact.first_window=1.55f;contact.last_window=1.75f;
    check(!direct.tick(dt,contact,{}).roll,"old direct-HID timing remains unchanged");
    TaurusVictoryInput::Feedback delayed;delayed.poll_delay=.05f;
    check(queued.tick(dt,contact,delayed).roll,"native queued down/up needs one extra poll of lead");
    v.actor.hp=100;v.actor.boss_hp=0;d.tick(dt,v);check(!d.complete() && !d.captureReady(),"HP zero alone is not source victory");
    v.actor.defeated=true;for(unsigned n=0;n<245;++n)d.tick(dt,v);
    check(d.complete() && d.captureReady() && d.tick(dt,v).exit,"source death completion precedes normal exit");
    TaurusVictoryRun bad;v=view();v.lua_error=true;check(bad.tick(dt,v).exit && bad.failed(),"source Lua failure is rejected");
    TaurusVictoryRun dead;v=view();v.actor.hp=0;check(dead.tick(dt,v).exit && dead.failed(),"normal player death is failure without heal override");
    TaurusVictoryRun timeout;v=view();for(unsigned n=0;n<4000 && !timeout.failed();++n)timeout.tick(dt,v);
    check(timeout.failed(),"bounded entry timeout");
    std::printf("Taurus victory input: %u checks PASS; synthetic observations only; driver bytes=%zu\n",checks,sizeof(d));
}
