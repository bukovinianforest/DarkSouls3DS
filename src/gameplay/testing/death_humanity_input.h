#pragma once
#include "humanity_input.h"
#include "firelink_input_test.h"
#include "burg_combat_test.h"
namespace ds::gameplay {
// Test-only composition of the existing source-ground routes. All state below
// is observational driver bookkeeping, never player/progression state.
class DeathHumanityInput {
public:
 struct View {BurgCombatTest::View world{};uint32_t humanity=0,recovery_humanity=0,hard=0;bool human=false,recover_ready=false;};
 struct Input {Vec3 direction{};HumanityInput::Key key=HumanityInput::None;bool exit=false;};
 Input tick(unsigned mode,float dt,const View& v){
  Input o;if(!std::isfinite(dt)||dt<=0)return o;time_+=dt;phase_time_+=dt;tap_-=dt;
  if(time_>600||phase_time_>180)fail("bounded-death-route-timeout");
  if(failed_){o.exit=true;return o;}const auto& a=v.world;
  if(phase_==0&&time_>.7f&&a.alive&&a.grounded){
   if(mode==76){if(a.recovery_map!=1001||!a.recovery_souls)fail("missing-cross-map-reload-stain");else enter(10);}
   else if(mode==77){if(a.recovery_map!=1002||!a.recovery_souls)fail("missing-first-death-reload-stain");else enter(8);}
   else if(a.souls!=2500||v.humanity!=3||!v.human||a.recovery_souls||v.recovery_humanity)fail("initial-resource-fixture-mismatch");
   else enter(1);return o;
  }
  if(phase_==1){
   if(!a.alive){enter(3);return o;}
   if(mode==74){if(waypoint_<BurgCombatTest::kDeathRouteCount){if(walk(a.feet,BurgCombatTest::kDeathRoute[waypoint_],o))++waypoint_;}else enter(2);}
   else if(walk(a.feet,FirelinkInputTest::deathLedge(),o))enter(2);
   return o;
  }
  if(phase_==2){if(!a.alive)enter(3);else if(mode!=74)walk(a.feet,{-28,0,-45.26f},o);return o;}
  if(phase_==3){
   if(!a.alive||!a.grounded)return o;
   if(a.map!=1002||a.checkpoint!=1022960||a.souls||v.humanity||v.human||a.recovery_souls!=2500||v.recovery_humanity!=3)fail("first-death-transaction-or-checkpoint");
   else if(mode==74||mode==75)enter(11);else enter(4);return o;
  }
  if(phase_==4){if(v.humanity==1&&a.souls==0)enter(5);else if(v.humanity>1||!v.hard)fail("second-life-resource-accounting");else if(tap_<=0){o.key=HumanityInput::Down;tap_=4;}return o;}
  if(phase_==5){if(walk(a.feet,FirelinkInputTest::deathLedge(),o))enter(6);return o;}
  if(phase_==6){if(!a.alive)enter(7);else walk(a.feet,{-28,0,-45.26f},o);return o;}
  if(phase_==7){
   if(!a.alive||!a.grounded)return o;
   if(a.souls||v.humanity||v.human||a.recovery_souls||v.recovery_humanity!=1||a.recovery_map!=1002)fail("old-stain-not-replaced");
   else {expected_souls_=0;expected_humanity_=1;enter(8);}return o;
  }
  if(phase_==8){
   if(mode==77&&!expected_souls_){expected_souls_=a.recovery_souls;expected_humanity_=v.recovery_humanity;}
   unsigned count=0;const Vec3* route=FirelinkInputTest::recoveryRoute(count);
   if(waypoint_<count){if(walk(a.feet,route[waypoint_],o))++waypoint_;}
   else if(v.recover_ready){if(tap_<=0){o.key=HumanityInput::A;tap_=.5f;enter(9);}}
   else walk(a.feet,a.recovery,o);return o;
  }
  if(phase_==9){
   if(a.recovery_souls||v.recovery_humanity){if(tap_<=0){o.key=HumanityInput::A;tap_=.5f;}return o;}
   if(a.souls!=expected_souls_||v.humanity!=expected_humanity_||v.human)fail("recovery-resource-or-form-mismatch");
   else if(phase_time_>3)enter(11);else if(tap_<=0){o.key=HumanityInput::A;tap_=.5f;}return o;
  }
  if(phase_==10){const auto r=return_.tick(dt,a,9);o.direction=r.direction;if(r.a)o.key=HumanityInput::A;if(r.b)o.key=HumanityInput::B;
   if(r.exit){if(return_.phase()!=BurgCombatTest::Phase::Done||v.humanity!=3||v.recovery_humanity||v.human)fail("cross-map-return-or-Humanity-recovery");else enter(11);}return o;
  }
  if(phase_==11&&phase_time_>2){complete_=true;o.exit=true;}return o;
 }
 unsigned phase()const{return phase_;}bool complete()const{return complete_;}bool failed()const{return failed_;}const char* reason()const{return reason_;}
private:
 static bool walk(Vec3 from,Vec3 target,Input& o){Vec3 d=target-from;d.y=0;const float n=length(d);if(n<.24f)return true;o.direction=d*(std::fmin(1.f,n*2.f)/n);return false;}
 void enter(unsigned p){phase_=p;phase_time_=0;waypoint_=0;}
 void fail(const char* reason){failed_=true;reason_=reason;}
 BurgCombatTest return_{};unsigned phase_=0,waypoint_=0;float time_=0,phase_time_=0,tap_=0;
 uint32_t expected_souls_=0,expected_humanity_=0;bool complete_=false,failed_=false;const char* reason_="ordinary-death-HID";
};
}
