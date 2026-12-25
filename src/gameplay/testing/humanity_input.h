#pragma once
#include "gameplay/progression/bonfire_menu.h"
namespace ds::gameplay {
// Fixed-step, bounded HID intentions only. No gameplay setter/action API is
// available to this driver; production UI and animations perform transactions.
class HumanityInput {
public:
 enum Key:uint8_t {None,A,B,Up,Down};
 struct View {
  BonfireMenu::Stage menu=BonfireMenu::Stage::Closed;
  BonfireController::ActionResult result=BonfireController::ActionResult::Ready;
  uint8_t selected=0,level=0;uint32_t humanity=0,hard=0,estus=0,bonfire=0;
  Vec3 feet{},bonfire_position{};
  bool alive=false,grounded=false,acting=false,human=false,rite=false,bonfire_hint=false;
 };
 struct Input {Key key=None;bool exit=false;Vec3 direction{};};
 Input tick(unsigned mode,float dt,const View& v) {
  Input o;if(!std::isfinite(dt)||dt<=0)return o;
  elapsed_+=dt;phase_time_+=dt;tap_-=dt;
  if(!v.alive || elapsed_>160 || phase_time_>35)fail("life-or-bounded-menu-timeout");
  if(failed_){o.exit=true;return o;}
  if(phase_==0){if(phase_time_>.6f&&v.grounded){start_humanity_=v.humanity;start_estus_=v.estus;enter(mode==71||mode==72?2:1);}return o;}
  if(phase_==1){const unsigned target=mode==70?5:3;if(v.humanity>=target&&!v.acting)enter(2);else if(!v.acting&&tap_<=0){if(!v.hard)fail("missing-initial-hard-Humanity");else press(o,Down);}return o;}
  if(phase_==2){
   if(v.menu==BonfireMenu::Stage::Actions){after_rest_estus_=v.estus;if(v.estus<start_estus_)fail("rest-discarded-excess-Estus");if(mode==72)enter(12);else enter(3);}
   else if(v.menu==BonfireMenu::Stage::Closed){
    // A checkpoint anchor is not the bonfire interaction. Walk normally until
    // the existing collision/interaction owner actually offers that prompt.
    if(!v.bonfire_hint){Vec3 d=v.bonfire_position-v.feet;d.y=0;const float n=length(d);if(n>.1f)o.direction=d*(std::fmin(1.f,n*2.f)/n);}
    else if(tap_<=0)press(o,A);
   }return o;
  }
  if(phase_==3){if(action(o,v,1,BonfireController::ActionResult::Hollow,false))enter(4);return o;}
  if(phase_==4){if(mode==71){if(action(o,v,0,BonfireController::ActionResult::NoHumanity,false))enter(12);}else if(cancel(o,v,0))enter(5);return o;}
  if(phase_==5){if(action(o,v,0,BonfireController::ActionResult::Reversed,true)){if(!v.human)fail("reverse-did-not-produce-Human");else enter(6);}return o;}
  if(phase_==6){if(action(o,v,0,BonfireController::ActionResult::AlreadyHuman,false))enter(7);return o;}
  if(phase_==7){const unsigned target=mode==70?4:2;if(v.menu==BonfireMenu::Stage::Actions&&v.level>=target&&!ack_)enter(8);else if(action(o,v,1,BonfireController::ActionResult::Kindled,true))enter(7);return o;}
  if(phase_==8){if(action(o,v,1,mode==70?BonfireController::ActionResult::Maximum:BonfireController::ActionResult::NeedsRite,false))enter(12);return o;}
  if(phase_==12){if(v.menu==BonfireMenu::Stage::Actions&&tap_<=0)press(o,B);else if(v.menu==BonfireMenu::Stage::Closed&&!v.acting)enter(13);return o;}
  if(phase_==13){if(phase_time_>2){complete_=true;o.exit=true;}return o;}
  fail("unknown-driver-phase");o.exit=true;return o;
 }
 unsigned phase()const{return phase_;}bool complete()const{return complete_;}bool failed()const{return failed_;}
 const char* reason()const{return reason_;}float seconds()const{return elapsed_;}
private:
 void enter(unsigned phase){phase_=phase;phase_time_=0;request_=false;ack_=false;}
 void fail(const char* why){failed_=true;reason_=why;}
 void press(Input& o,Key k){o.key=k;tap_=.35f;}
 void select(Input& o,const View& v,unsigned target){if(tap_<=0)press(o,v.selected==target?A:v.menu!=BonfireMenu::Stage::Actions&&v.selected>target?Up:Down);} // the list wraps
 bool cancel(Input& o,const View& v,unsigned choice){
  if(v.menu==BonfireMenu::Stage::Actions){if(request_){if(v.humanity!=before_)fail("cancel-spent-Humanity");return true;}before_=v.humanity;select(o,v,choice);}
  else if(v.menu==BonfireMenu::Stage::Confirm){request_=true;select(o,v,1);}return false;
 }
 bool action(Input& o,const View& v,unsigned choice,BonfireController::ActionResult expected,bool spends){
  if(v.menu==BonfireMenu::Stage::Actions){
   if(ack_){if(spends ? before_!=v.humanity+1 : before_!=v.humanity)fail("Humanity-debit-mismatch");return true;}
   before_=v.humanity;select(o,v,choice);
  }else if(v.menu==BonfireMenu::Stage::Confirm)select(o,v,0);
  else if(v.menu==BonfireMenu::Stage::Notice){
   if(v.result!=expected){fail("unexpected-source-menu-result");return false;}
   ack_=true;if(tap_<=0)press(o,B);
  }return false;
 }
 unsigned phase_=0;uint32_t before_=0,start_humanity_=0,start_estus_=0,after_rest_estus_=0;
 float elapsed_=0,phase_time_=0,tap_=0;bool request_=false,ack_=false,complete_=false,failed_=false;
 const char* reason_="input-only-bonfire-flow";
};
}
