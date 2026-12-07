// Synthetic observations test only the HID driver. Native gameplay is separate.
#include "gameplay/testing/humanity_input.h"
#include "gameplay/core/fixed_step.h"
#include <cstdio>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"line%d %s\n",__LINE__,#x);}}while(0)
int main(){
 for(unsigned schedule=0;schedule<7;++schedule){
  HumanityInput driver;HumanityInput::View v;v.alive=v.grounded=true;v.estus=7;v.feet={.025f,-10,59.3f};v.bonfire_position={3.2f,-9.52f,61.2f};
  FixedStep clock;unsigned phase_ticks=0,a=0,b=0;bool moved=false,done=false;
  for(unsigned frame=0;frame<3000&&!done;++frame){
   const float mixed[]={1.f/60,1.f/30,1.f/20,.1f,1.f/60,.2f};
   const float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:schedule==3?mixed[frame%6]:schedule==4?(frame%20?.016666667f:.1f):schedule==5?(frame%20?.033333333f:.2f):(frame%30?.016666667f:.7f);
   for(int step=clock.advance(dt);step>0;--step){
    const auto in=driver.tick(72,FixedStep::kStep,v);++phase_ticks;
    if(!v.bonfire_hint&&driver.phase()==2){CHECK(in.key==HumanityInput::None);moved|=length(in.direction)>.1f;if(phase_ticks>100)v.bonfire_hint=true;}
    if(in.key==HumanityInput::A){++a;CHECK(v.bonfire_hint);v.menu=BonfireMenu::Stage::Entering;phase_ticks=0;}
    if(v.menu==BonfireMenu::Stage::Entering&&phase_ticks>30){v.menu=BonfireMenu::Stage::Actions;phase_ticks=0;}
    if(in.key==HumanityInput::B){++b;v.menu=BonfireMenu::Stage::Leaving;phase_ticks=0;}
    if(v.menu==BonfireMenu::Stage::Leaving&&phase_ticks>30)v.menu=BonfireMenu::Stage::Closed;
    if(in.exit){CHECK(driver.complete()&&!driver.failed());done=true;break;}
   }
  }
  CHECK(done&&moved&&a==1&&b==1);
 }
 HumanityInput lost;HumanityInput::View dead;auto end=lost.tick(72,1.f/60,dead);CHECK(end.exit&&lost.failed()&&!lost.complete());
 std::printf("Humanity input synthetic HOST: %u checks %u failures\n",checks,failures);return failures?1:0;
}
