#include "visuals/fog_gate.h"
#include <cassert>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <fstream>
#include <vector>
using namespace ds;using namespace ds::visuals;
int main(int argc,char** argv) {
    assert(argc==3);FogGateData d;assert(loadFogGates(argv[1],&d)==LoadError::None);
    assert(d.gates[0].fxr==81802&&d.gates[1].fxr==81805);
    assert(d.gates[0].sheet_y==3&&d.gates[0].smoke_y==0);
    assert(d.gates[0].width==4&&d.gates[1].width==2);
    SurfaceVertex v[kFogGateQuads*6+1]{};v[kFogGateQuads*6].position[0]=999;
    for(unsigned gi=0;gi<d.count;++gi) {
        const auto& g=d.gates[gi];const auto& profile=*d.profile(g.profile);
        unsigned a=fogGateVertices(g,5,false,{1,0,0},{0,1,0},v,kFogGateQuads*6);
        unsigned b=fogGateVertices(g,5,true,{1,0,0},{0,1,0},v+a,kFogGateQuads*6-a);
        assert(a==6&&b==360&&v[kFogGateQuads*6].position[0]==999);
        for(unsigned i=0;i<a+b;++i){for(float x:v[i].position)assert(std::isfinite(x));for(float x:v[i].uv)assert(x>=0&&x<=1);}
        const auto original=v[12];fogGateVertices(g,5.5f,true,{1,0,0},{0,1,0},v,kFogGateQuads*6);
        assert(memcmp(&original,&v[6],sizeof(original))); // animated atlas/position, not an opaque panel
        float flow[4];
        const unsigned n=fogVeilVertices(g,profile,3,0,v,6,flow);
        assert(n==6&&v[0].color[0]==200&&v[0].color[3]==255);
        assert(std::fabs(flow[1]-.12f)<1e-6f&&std::fabs(flow[3]-.18f)<1e-6f);
        const float dx=v[1].position[0]-v[0].position[0],dz=v[1].position[2]-v[0].position[2];
        assert(std::fabs(std::hypot(dx,dz)-g.width)<1e-5f); // CP1 has its own source yaw.
        assert(!fogVeilVertices(g,profile,0,1,v,6,flow)&&!fogVeilVertices(g,profile,10,5,v,6,flow));
        assert(!fogVeilVertices(g,profile,3,0,v,5,flow)&&!fogVeilVertices(g,profile,NAN,0,v,6,flow));
        fogGateVertices(g,.5f,false,{1,0,0},{0,1,0},v,6);assert(v[0].color[3]==127);
        fogGateVertices(g,5,false,{1,0,0},{0,1,0},v,6);assert(v[0].color[3]==255);
        assert(!fogGateVertices(g,-1,true,{1,0,0},{0,1,0},v,kFogGateQuads*6));
        assert(fogGateVertices(g,5,true,{1,0,0},{0,1,0},v,5)==0);
        assert(fogGateVertices(g,0,true,{1,0,0},{0,1,0},v,kFogGateQuads*6)==6&&v[0].color[3]==0); // reset fades in
        // Source timeline is 0..63 over five seconds, not 64 frames/period.
        // Check UVs produced by the real vertex builder at interior key times.
        for(float t:{2.5f,4.99f}) {
            assert(fogGateVertices(g,t,true,{1,0,0},{0,1,0},v,6)==6);
            const unsigned frame=t<3?31:62;
            assert(std::fabs(v[0].uv[0]-(float(frame%8)*32+.5f)/256)<1e-6f);
            assert(std::fabs(v[0].uv[1]-(1-(float(frame/8)*32+31.5f)/256))<1e-6f);
        }
    }
    std::ifstream in(argv[1],std::ios::binary);std::vector<char> bytes((std::istreambuf_iterator<char>(in)),{});
    bytes.back()^=1;{std::ofstream f(argv[2],std::ios::binary);f.write(bytes.data(),bytes.size());}
    assert(loadFogGates(argv[2],&d)==LoadError::CrcMismatch&&d.gates[0].entity==0);
    bytes.resize(18);{std::ofstream f(argv[2],std::ios::binary);f.write(bytes.data(),bytes.size());}
    assert(loadFogGates(argv[2],&d)!=LoadError::None&&d.gates[0].entity==0);
    assert(loadFogGates(argv[1],&d)==LoadError::None);
    std::puts("PASS source fog placement/timing/atlas/fixed capacity/reset/truncation/CRC/reload; GPU blend/depth require native observation");
}
