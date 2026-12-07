#pragma once
#include "engine/core/finite.h"
#include "engine/math3d.h"

namespace ds {
// Presentation policy, independent of source gameplay/camera parameters.
// Parallel eyes converge at 3 m; slider zero preserves the mono projection.
constexpr float kStereoConvergence=3.0f;
struct StereoShift {float translation,shear;};
inline StereoShift stereoShift(float eye,float horizontal_scale) {
    const float translation=horizontal_scale*eye;
    return {translation,translation/kStereoConvergence};
}
inline float stereoHalfSeparation(float slider) {
    if(!isFinite(slider) || slider<=0)return 0;
    return .020f*(slider<1?slider:1);
}
inline void expandStereoFrustum(Frustum& frustum,float half,float near,float far) {
    if(half<=0)return;
    // At depth z, either off-axis eye extends the central horizontal bounds
    // by half*abs(1-z/convergence). Normals are unit length, so this conservative
    // world-space offset includes both eyes without rebuilding streaming state.
    const float a=std::fabs(1-near/kStereoConvergence);
    const float b=std::fabs(1-far/kStereoConvergence);
    const float margin=half*(a>b?a:b);
    frustum.p[2][3]+=margin;frustum.p[3][3]+=margin;
}
}
