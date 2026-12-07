#include "gameplay/boss/taurus_passage_source.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;
int main() {
    auto s=taurus_fog_source::kEntry;
    const Vec3 approach(52.40999985f,17.16279411f,118.48999786f);
    assert(lineActionGeometry(s,approach,1.71523821f));
    assert(!lineActionGeometry(s,approach,-1.42635444f));
    assert(!lineActionGeometry(s,{50,17.16f,118.49f},1.71523821f));
    assert(!lineActionGeometry(s,{-3.94f,17.5f,111.91f},1.71523821f));
    assert(!lineActionGeometry(s,approach,std::numeric_limits<float>::quiet_NaN()));
    // Axis-aligned control gives representable exact box faces, avoiding an
    // assumption that float32 rotation/inverse makes a boundary bit-exact.
    for(float& v:s.origin)v=0;
    for(unsigned i=0;i<9;++i)s.basis[i]=(i%4==0)?1.f:0.f;
    for(unsigned i=0;i<3;++i){s.minimum[i]=-1;s.maximum[i]=1;}
    s.region_y=.25f;
    assert(lineActionRegion(s,{0,0,0}));
    for(unsigned axis=0;axis<3;++axis)for(float side:{-1.f,1.f}) {
        float p[3]={0,-.25f,0};p[axis]=side-(axis==1?.25f:0);
        assert(!lineActionRegion(s,vec3(p)));
        p[axis]-=side*.0001f;assert(lineActionRegion(s,vec3(p)));
        p[axis]+=side*.0002f;assert(!lineActionRegion(s,vec3(p)));
    }
    s.line_a[0]=s.line_b[0]=0;s.line_a[2]=-.5f;s.line_b[2]=.5f;
    assert(lineActionIntersection(s,{1.5f,0,0},{-1,0,0}));
    assert(!lineActionIntersection(s,{1.50001f,0,0},{-1,0,0}));
    assert(!lineActionIntersection(s,{0,0,0},{-1,0,0})); // strict forward ray
    assert(!lineActionIntersection(s,{1,0,0},{1,0,0}));
    assert(!lineActionIntersection(s,{1,0,0},{0,0,1}));
    assert(!lineActionIntersection(s,{1,0,0},{-s.parallel_epsilon,0,1}));
    assert(lineActionIntersection(s,{1,0,1},{-1,0,0})); // outside endpoint, source cone
    assert(!lineActionIntersection(s,{1,0,1.1f},{-1,0,0}));
    assert(!lineActionIntersection(s,{1,0,0},{0,0,0}));
    s.line_b[2]=s.line_a[2];assert(!lineActionIntersection(s,{1,0,0},{-1,0,0}));
    std::puts("PASS source line/region controls, strict boundaries, facing, endpoint cone, degeneracy");
}
