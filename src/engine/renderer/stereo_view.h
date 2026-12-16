#pragma once
#include <cstdint>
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
// Renderer::beginRightEye: the right eye repeats the left eye's draws with another projection, so
// its command words fit behind the left eye's in citro3d's command buffer when the free part holds
// the left eye's words, an eighth more and kStereoSlackWords (lower screen, frame end). A command
// buffer overflow is a svcBreak in GPUCMD_AddInternal, so a frame that does not fit waits instead.
constexpr uint32_t kStereoSlackWords=8192;  // 32 KiB
inline bool stereoRightEyeFits(uint32_t left_words,uint32_t free_words) {
    return uint64_t(left_words)+left_words/8+kStereoSlackWords<=free_words;
}
}
