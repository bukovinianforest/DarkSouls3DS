#pragma once
#include <cstdint>
#include "fog_curve.h"

namespace ds {
// Projection/streaming contract retained from Renderer, with identical defaults.
struct RenderSettings {
    float fovy_deg=55, znear=.15f, zfar=160, background_far=7000;
    float fog_near=25, fog_far=80;
    bool fog=true;
    FogDepthMode fog_depth=FogDepthMode::Perspective;
    bool distance_fog=false; // optional Full distance profile; defaults preserve accepted presentation
    bool fog_wall=false; // with distance_fog: opaque at fog_far (fogWallCurve), cleared to the world fog colour
    float fog_wall_clear=0; // > 0: the wall's ramp starts here (source cinematics, Renderer::setViewRange)
    float stereo_eye=0; // signed camera-space eye offset; presentation only, metres
};
} // namespace ds
