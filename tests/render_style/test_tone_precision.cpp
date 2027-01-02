#include "tev_reference.h"
#include <cstdio>
#include <cstring>
#include <set>
using namespace tev_reference;
int main(int argc,char**argv){
 const bool strict=argc<2 || std::strcmp(argv[1],"--observe")!=0;
 unsigned failures=0,checks=0;auto check=[&](bool b){++checks;if(!b)++failures;};
 mock_gpu::reset();ds::ScreenDither pass;C3D_RenderTarget display;assert(pass.init());
 std::puts("case,input,output,ideal,abs_codes");
 for(int zone=0;zone<4;++zone){ds::SourceTone t;
  t.saturation=zone==0?1.2f:zone==1?.9f:1.f;
  for(int c=0;c<3;++c){t.brightness[c]=zone==1?1.05f:zone==3?1.001f:1.f;t.contrast[c]=1.15f;}
  mock_gpu::binds.clear();pass.begin(0);assert(pass.present(&display,&t));std::set<int> distinct;double max_dark=0;
  for(int n=0;n<=255;++n){RGB in{n/255.,n/255.,n/255.};auto out=evaluate(in);auto want=ideal(t,in);
   for(int c=0;c<3;++c){double error=std::abs(out[c]-want[c])*255;check(error<=1.001);if(n<=32)max_dark=std::max(max_dark,error);}
   if(n<=32){distinct.insert(int(std::lround(out[0]*255)));std::printf("%d,%d,%.0f,%.6f,%.6f\n",zone,n,out[0]*255,want[0]*255,std::abs(out[0]-want[0])*255);}
   if(n>0 && n<=32)check(out[0]>0);
   if(zone==2)check(out==in);
  }
  if(zone==1 || zone==2 || zone==3)check(distinct.size()==33); // no half-rate stair steps
  check(evaluate({0,0,0})==RGB{});
  std::fprintf(stderr,"zone%d dark levels=%zu/33 max_error=%.6f codes\n",zone,distinct.size(),max_dark);
 }

 // Coloured dark patches plus midtones/highlights and mixed channel gains.
 // Matrices and error bounds are independent of the submitted TEV program.
 for(float sat:{0.f,.9f,1.f,1.2f,2.f})for(bool mixed:{false,true}){
  ds::SourceTone t;t.saturation=sat;
  if(mixed){t.brightness[0]=.4f;t.brightness[1]=.8f;t.brightness[2]=1.f;}
  mock_gpu::binds.clear();pass.begin(0);assert(pass.present(&display,&t));
  for(int r:{0,1,2,4,8,16,32,128,255})for(int g:{0,1,3,8,32,128,255})for(int b:{0,2,5,16,32,128,255}){
   const RGB in{r/255.,g/255.,b/255.};const auto out=evaluate(in),want=ideal(t,in),bound=errorBound(t,in);
   for(int c=0;c<3;++c)check(std::abs(out[c]-want[c])<=bound[c]);
  }
 }
 // The player's contrast over the tones of the game's places: the combiners follow the reference, black stays black,
 // the order of greys stays, light gains and colours leave grey.
 for(unsigned grade=1;grade<ds::kToneGradeCount;++grade)for(float sat:{.8f,.9f,1.f,1.2f}){
  ds::SourceTone base;base.saturation=sat;for(float& b:base.brightness)b=1.05f;
  const auto t=ds::gradeTone(base,grade);check(t.supported() && !t.neutral());
  mock_gpu::binds.clear();pass.begin(0);assert(pass.present(&display,&t));
  double before=0;
  for(int n=0;n<=255;++n){const RGB in{n/255.,n/255.,n/255.};const auto out=evaluate(in),want=ideal(t,in),bound=errorBound(t,in);
   for(int c=0;c<3;++c)check(std::abs(out[c]-want[c])<=bound[c]);
   check(out[0]>=before);before=out[0];
   if(n==0)check(out==RGB{});
   if(n==24)check(out[0]>0);                 // a dark corner of 24/255 keeps something
   if(n==128)check(out[0]>1.1*ideal(base,in)[0]);
  }
  for(int r:{0,8,32,128,255})for(int g:{0,8,32,128,255})for(int b:{0,16,32,128,255}){
   const RGB in{r/255.,g/255.,b/255.};const auto out=evaluate(in),want=ideal(t,in),bound=errorBound(t,in);
   for(int c=0;c<3;++c)check(std::abs(out[c]-want[c])<=bound[c]);
  }
 }
 {const ds::SourceTone plain;check(ds::gradeTone(plain,0).neutral() && ds::gradeTone(plain,9).neutral());}
 pass.shutdown();check(!mock_gpu::live);std::fprintf(stderr,"precision: %u checks, %u failures\n",checks,failures);
 return strict && failures?1:0;
}
