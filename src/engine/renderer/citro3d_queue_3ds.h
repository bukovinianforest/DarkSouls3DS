#pragma once
#include <3ds.h>

namespace ds {
// citro3d's GX command queue while citro3d is initialised, else nullptr. citro3d keeps the
// queue in its private context; citro3d_queue_3ds.cpp records it when C3D_Init binds it.
// Executables that do not link that file with -Wl,--wrap=GX_BindQueue keep nullptr, and
// Renderer::setSubmitSplit then stays off. Defined in renderer.cpp.
extern gxCmdQueue_s* g_citro3d_queue;
}  // namespace ds
