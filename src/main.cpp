#include "app/game_app.h"
#include "engine/platform/linear_memory_observer.h"

// Keep the accepted libctru stack reservation; ARM frame measurements are in the runtime report.
extern "C" {
    u32 __stacksize__ = 320 * 1024;
    // libctru gives the normal heap whatever this leaves (default split: 32 MiB linear). The
    // 45 m draw distance holds better near detail in a 2 MiB smaller Burg geometry budget than
    // 80 m did (streaming_capacity_tests --radius), so the normal heap takes those 2 MiB.
    // DS_LINEAR_HEAP_MB: only the Azahar pre-render build (96 MB app mode, tools/prerender).
#ifndef DS_LINEAR_HEAP_MB
#define DS_LINEAR_HEAP_MB 30
#endif
    u32 __ctru_linear_heap_size = u32(DS_LINEAR_HEAP_MB) << 20;
}

int main() {
    // New 3DS: 804 MHz and the L2 cache. No effect on an Old 3DS; memory and budgets are unchanged.
    osSetSpeedupEnable(true);
    ds::paintMainStack();  // read-only stack watermark for the memory phase ledger
    ds::app::GameApp app;
    return app.run();
}
