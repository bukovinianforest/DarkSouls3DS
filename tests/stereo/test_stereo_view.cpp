#include "engine/renderer/stereo_view.h"
#include <cassert>
#include <cstring>
#include <limits>
#include <cstdio>
#include <initializer_list>
int main() {
    using namespace ds;
    assert(stereoHalfSeparation(0)==0 && stereoHalfSeparation(-1)==0);
    assert(stereoHalfSeparation(std::numeric_limits<float>::quiet_NaN())==0);
    assert(stereoHalfSeparation(2)==stereoHalfSeparation(1));
    const float half=stereoHalfSeparation(1),fov=.96f,aspect=400.f/240;
    const float scale=1/(std::tan(fov/2)*aspect);
    const auto left=stereoShift(-half,scale),right=stereoShift(half,scale);
    auto disparity=[&](float z){return (right.translation-left.translation)/z-(right.shear-left.shear);};
    assert(std::fabs(disparity(kStereoConvergence))<1e-7f);
    assert(disparity(.5f)>0 && disparity(10)<0);
    assert(left.translation==-right.translation && left.shear==-right.shear);
    for(float yaw:{0.f,1.f,3.f}) {
        const Vec3 eye{2,4,6},f=forwardFromAngles(yaw,.2f);
        const Vec3 r=normalize(cross(f,Vec3(0,1,0))),u=cross(r,f);
        Frustum mono;mono.buildBasis(eye,f,r,u,fov,aspect,.15f,160);
        Frustum expanded=mono;expandStereoFrustum(expanded,0,.15f,160);
        assert(std::memcmp(&mono,&expanded,sizeof(mono))==0);
        expandStereoFrustum(expanded,half,.15f,160);
        // Every horizontal edge of both eye frusta must survive central culling,
        // including near/far depths and non-axis-aligned cameras.
        for(float z:{.151f,.5f,3.f,20.f,159.f})for(float sign:{-1.f,1.f})for(float side:{-1.f,1.f}) {
            const float x=side*z/scale+sign*half*(1-z/kStereoConvergence);
            const Vec3 p=eye+f*z+r*x;
            float lo[3]={p.x-.001f,p.y-.001f,p.z-.001f};
            float hi[3]={p.x+.001f,p.y+.001f,p.z+.001f};
            assert(expanded.intersectsAabb(lo,hi));
        }
    }
    std::puts("PASS: zero-slider identity, convergence/sign, both-eye culling");
}
