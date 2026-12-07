#include "gameplay/testing/taurus_tower_input.h"
#include "runtime/taurus_diagnostics.h"
#include <cstdio>
#include <cstdlib>
using namespace ds;using namespace ds::gameplay;using namespace ds::runtime;
static unsigned checks=0;
static void check(bool b,const char* what){++checks;if(!b){std::fprintf(stderr,"FAIL %s\n",what);std::abort();}}
int main(){
    constexpr float dt=1.f/60;
    TaurusTowerInput driver;TaurusTowerInput::View v;
    v.actor.hp=100;v.actor.boss_hp=1215;v.actor.stamina=91;v.actor.active=true;
    v.actor.player=BurgTaurusWorldInput::kRoute[75];v.actor.grounded=true;v.fog_prompt=true;
    check(driver.tick(dt,v).a,"ordinary source pre-fog A request");
    v.player_action=7410;driver.tick(dt,v);v.player_action=0;
    for(unsigned n=76;n<BurgTaurusWorldInput::kCount;++n){v.actor.player=BurgTaurusWorldInput::kRoute[n];driver.tick(dt,v);}
    v.activated=true;v.battle_started=true;v.decisions=1;driver.tick(dt,v);
    check(driver.phase()==TaurusTowerInput::Phase::Up,"actual source entry observations precede pursuit");
    v.actor.player={48.75f,15.85f,117.15f};v.actor.climbing=true;
    check(driver.tick(dt,v).ladder==1,"ordinary stick up while climbing");
    v.actor.climbing=false;v.actor.grounded=true;v.player_upper=true;v.actor.player.y=23.7f;
    driver.tick(dt,v);check(driver.phase()==TaurusTowerInput::Phase::AwaitJump,"upper player observation waits for actual boss jump");
    {
        auto late=driver;auto observation=v;
        for(unsigned n=0;n<64*60;++n)late.tick(dt,observation);
        check(!late.failed(),"source wait remains within original65s budget");
        observation.actor.clip=3009;
        for(unsigned n=0;n<8*60;++n)late.tick(dt,observation);
        check(!late.failed()&&!late.captureReady(),"late source7.833s jump is not preempted by wait deadline");
        observation.actor.clip=0;observation.boss_upper=observation.boss_grounded=true;
        late.tick(dt,observation);check(late.phase()==TaurusTowerInput::Phase::UpperCombat,"late jump still requires actual completed landing/support");
        auto stalled=driver;observation=v;observation.actor.clip=3009;
        for(unsigned n=0;n<70*60 && !stalled.failed();++n)stalled.tick(dt,observation);
        check(stalled.failed(),"observing the same clip cannot repeatedly reset its budget");
    }
    v.actor.clip=3009;driver.tick(dt,v);check(!driver.captureReady(),"animation start alone is not landing");
    v.actor.clip=0;v.boss_upper=true;driver.tick(dt,v);check(!driver.captureReady(),"upper position alone is not support");
    v.boss_grounded=true;v.decisions=2;driver.tick(dt,v);check(driver.captureReady(),"supported completed jump captures near tower");
    check(driver.phase()==TaurusTowerInput::Phase::UpperCombat,"landed boss waits for source combat");
    for(unsigned n=0;n<90;++n)driver.tick(dt,v);
    check(driver.phase()==TaurusTowerInput::Phase::UpperCombat,"no source attack cannot produce accepted upper combat");
    v.actor.clip=3004;check(driver.tick(dt,v).guard,"ordinary guard during source attack");
    v.decisions=3;driver.tick(dt,v);
    check(driver.phase()==TaurusTowerInput::Phase::Down,"fresh Lua continuation allows descent");
    v.actor.locked=true;check(driver.tick(dt,v).lock,"ordinary unlock precedes ladder facing");
    check(!driver.tick(dt,v).lock,"queued unlock is not toggled repeatedly");v.actor.locked=false;
    v.actor.climbing=true;check(driver.tick(dt,v).ladder==-1,"ordinary stick down, independent of camera");
    check(driver.downClimbed(),"ladder descent observed; knockback/fall is not substituted");
    v.actor.climbing=false;v.actor.player.y=15.8f;driver.tick(dt,v);
    {
        auto late=driver;auto observation=v;observation.actor.clip=0;
        for(unsigned n=0;n<64*60;++n)late.tick(dt,observation);
        observation.actor.clip=3008;
        for(unsigned n=0;n<4*60;++n)late.tick(dt,observation);
        check(!late.failed(),"late source3.833s return receives one completion budget");
        observation.actor.clip=0;observation.boss_bridge=true;observation.decisions=5;
        late.tick(dt,observation);check(!late.complete(),"late return landing still requires a fresh Lua decision");
        observation.decisions=6;late.tick(dt,observation);check(late.complete(),"late return completes only through source landing/AI observations");
    }
    v.actor.clip=3008;v.boss_upper=false;driver.tick(dt,v);
    v.actor.clip=0;v.boss_bridge=true;v.decisions=5;driver.tick(dt,v);
    check(!driver.complete(),"bridge landing alone still waits for fresh Lua decision");
    v.decisions=6;driver.tick(dt,v);check(driver.complete(),"up/combat/down/continuation observed");
    check(driver.tick(dt,v).exit,"bounded normal exit request");
    TaurusTowerInput failed;v.lua_error=true;check(failed.tick(dt,v).exit && failed.failed(),"AI error stops without retries");
    TaurusTowerInput died;v.lua_error=false;v.actor.hp=0;check(died.tick(dt,v).exit && died.failed(),"ordinary player death is recorded, not bypassed");
    TaurusTowerInput bounded;v.actor.hp=100;v.actor.climbing=false;v.player_upper=false;
    for(unsigned n=0;n<4000 && !bounded.failed();++n)bounded.tick(dt,v);
    check(bounded.failed(),"stuck phase stops within fixed-step budget");
    TaurusMovementTrace trace;TaurusMovementSample s;s.dt=dt;s.decisions=1;
    s.clip=3009;s.after={1,1,0};trace.add(s);check(trace.milestone(0),"up start pinned");
    s.clip=0;s.boss_regions=8;s.boss_grounded=true;s.decisions=2;trace.add(s);
    ++s.decisions;trace.add(s);s.clip=3008;s.boss_grounded=false;s.after.y=2;trace.add(s);
    s.clip=0;s.boss_regions=4;s.boss_grounded=true;++s.decisions;trace.add(s);++s.decisions;trace.add(s);
    for(unsigned n=0;n<300;++n){s.frame=n;s.clip=500+n;trace.add(s);}
    for(unsigned n=0;n<8;++n)check(trace.milestone(n),"first jump lifecycle survives rolling-tail overflow");
    check(trace.overwritten()==trace.events()-trace.count() && trace.overwritten()>0,"lost rolling evidence explicitly counted");
    trace.clear();check(!trace.count()&&!trace.events()&&!trace.overwritten()&&!trace.milestone(0),"map lifecycle clears owned observations");
    std::printf("Taurus tower input/trace: %u checks PASS; sizeof(driver)=%zu sizeof(trace)=%zu; synthetic observations only\n",checks,sizeof(driver),sizeof(trace));
}
