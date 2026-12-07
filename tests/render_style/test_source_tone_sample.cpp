#include "tev_reference.h"
#include <cstdio>
#include <cstdlib>
int main(int argc,char**argv){
 if(argc!=8)return 2;
 ds::SourceTone t;
 for(int c=0;c<3;++c)t.brightness[c]=float(atof(argv[c+1]));
 t.saturation=float(atof(argv[4]));
 tev_reference::RGB in;for(int c=0;c<3;++c)in[c]=tev_reference::byte(atof(argv[c+5]));
 mock_gpu::reset();ds::ScreenDither pass;C3D_RenderTarget display;assert(pass.init(false));pass.begin(0);assert(pass.present(&display,&t));
 const auto out=tev_reference::evaluate(in),want=tev_reference::ideal(t,in),bound=tev_reference::errorBound(t,in);
 for(int c=0;c<3;++c)assert(std::abs(out[c]-want[c])<=bound[c]);
 printf("{\"input_RGBA8\":[%.9g,%.9g,%.9g],\"actual\":[%.9g,%.9g,%.9g],\"ideal\":[%.9g,%.9g,%.9g],\"bound_codes\":[%.9g,%.9g,%.9g]}\n",in[0],in[1],in[2],out[0],out[1],out[2],want[0],want[1],want[2],bound[0]*255,bound[1]*255,bound[2]*255);
 pass.shutdown();assert(!mock_gpu::live);
}
