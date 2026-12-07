#pragma once
#include <citro3d.h>
#include "render_settings.h"
#include "stereo_view.h"

namespace ds {
inline void worldProjection(C3D_Mtx* out,const RenderSettings& settings,float near,float far) {
    Mtx_PerspTilt(out,settings.fovy_deg*float(M_PI)/180.0f,C3D_AspectRatioTop,near,far,false);
    if(settings.stereo_eye==0)return;
    // The 3DS tilted projection maps horizontal screen position to row 1.
    // Parallel view translation plus off-axis shear gives zero disparity at
    // convergence; depth mapping and the shared central view remain unchanged.
    const auto shift=stereoShift(settings.stereo_eye,-out->r[1].x);
    out->r[1].w=shift.translation;
    out->r[1].z=shift.shear;
}
}
