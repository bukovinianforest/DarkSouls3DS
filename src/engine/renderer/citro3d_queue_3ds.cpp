// Records citro3d's GX command queue for Renderer's opt-in early GPU start (submit_split).
// C3D_Init binds the queue through libctru's GX_BindQueue, which this executable wraps
// (-Wl,--wrap=GX_BindQueue). The hook only stores the pointer and forwards the call, so
// citro3d and libctru behave exactly as before.
#include "citro3d_queue_3ds.h"

extern "C" void __real_GX_BindQueue(gxCmdQueue_s* queue);
extern "C" void __wrap_GX_BindQueue(gxCmdQueue_s* queue) {
    ds::g_citro3d_queue = queue;
    __real_GX_BindQueue(queue);
}
