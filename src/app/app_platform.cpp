#include "app_platform.h"
#include "app_log.h"
#include "engine/renderer/renderer.h"
#include <malloc.h>
#include <cstddef>
#include <sys/stat.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace ds::app {
// current bundle), stream metadata and gameplay setup; use the otherwise free linear
// pool for the excess. Every buffer records its allocator and is released at handoff.
struct alignas(std::max_align_t) RemoAllocation { bool linear; };
void* allocateRemoBytes(size_t bytes) {
    if (bytes > SIZE_MAX - sizeof(RemoAllocation)) return nullptr;
    const size_t total = bytes + sizeof(RemoAllocation);
    const size_t used = size_t(mallinfo().uordblks);
    const size_t capacity = envGetHeapSize() > 256u * 1024u ? envGetHeapSize() - 256u * 1024u : 0;
    constexpr size_t reserve = 4u * 1024u * 1024u;
    const bool room = capacity > used && capacity - used > reserve && total <= capacity - used - reserve;
    auto* allocation = room ? static_cast<RemoAllocation*>(malloc(total)) : nullptr;
    const bool linear = allocation == nullptr;
    if (linear) allocation = static_cast<RemoAllocation*>(linearAlloc(total));
    logf("REMO memory: request %lu B, normal used %lu/%lu KiB, %s -> %s; linear free %lu KiB",
         (unsigned long)bytes, (unsigned long)(used / 1024), (unsigned long)(capacity / 1024),
         room ? "normal allocation attempted" : "normal reserve retained",
         allocation ? (linear ? "linear" : "normal") : "out of memory",
         (unsigned long)(linearSpaceFree() / 1024));
    if (!allocation) return nullptr;
    allocation->linear = linear;
    return allocation + 1;
}
void releaseRemoBytes(void* bytes) {
    if (!bytes) return;
    auto* allocation = static_cast<RemoAllocation*>(bytes) - 1;
    if (allocation->linear) linearFree(allocation);
    else free(allocation);
}

// The writer thread (256 KiB queue, a 32 KiB buffer per file, a status report every 10 s) with
void makeDirs(const char* path) {
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char* p = tmp + 6; *p; p++) {  // skip "sdmc:/"
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}
// Copy the already-presented libctru back buffers in memory only. File output is deferred until
// after the gameplay loop so diagnostics never block an active frame on SD-card I/O.
void releaseSnapshotScreens(ScreenSnapshot* shot) {
    if(!shot)return;
    if(shot->top_linear)linearFree(shot->top);else free(shot->top);
    if(shot->bottom_linear)linearFree(shot->bottom);else free(shot->bottom);
    *shot=ScreenSnapshot();
}
bool snapshotScreens(ScreenSnapshot* shot) {
    if (!shot) return false;
    releaseSnapshotScreens(shot);
    u16 tw = 0, th = 0, bw = 0, bh = 0;
    const u8* top = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &tw, &th);
    const u8* bottom = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &bw, &bh);
    const auto tf = gfxGetScreenFormat(GFX_TOP), bf = gfxGetScreenFormat(GFX_BOTTOM);
    const unsigned tbpp = tf == GSP_RGB565_OES ? 2 : tf == GSP_BGR8_OES ? 3 : 0;
    const unsigned bbpp = bf == GSP_RGB565_OES ? 2 : bf == GSP_BGR8_OES ? 3 : 0;
    if (!top || !bottom || tw != 240 || th != 400 || bw != 240 || bh != 320 || !tbpp || !bbpp) return false;
    shot->top = static_cast<u8*>(malloc(size_t(tw) * th * tbpp));
    shot->bottom = static_cast<u8*>(malloc(size_t(bw) * bh * bbpp));
    // The ten-NPC scene leaves less normal-heap space than the two display
    // copies (518400 B). Capture is explicit diagnostics only, disabled in the
    // standard CIA. Record each allocator; no change to render targets/budgets.
    if(!shot->top){shot->top=static_cast<u8*>(linearAlloc(size_t(tw)*th*tbpp));shot->top_linear=shot->top!=nullptr;}
    if(!shot->bottom){shot->bottom=static_cast<u8*>(linearAlloc(size_t(bw)*bh*bbpp));shot->bottom_linear=shot->bottom!=nullptr;}
    if (!shot->top || !shot->bottom) {
        releaseSnapshotScreens(shot);
        return false;
    }
    memcpy(shot->top, top, size_t(tw) * th * tbpp);
    memcpy(shot->bottom, bottom, size_t(bw) * bh * bbpp);
    shot->top_width = tw; shot->top_height = th;
    shot->bottom_width = bw; shot->bottom_height = bh;
    shot->top_format = tf; shot->bottom_format = bf;
    return true;
}

bool writeSnapshotPpm(const char* path, const u8* fb, u16 width, u16 height,
                      GSPGPU_FramebufferFormat format) {
    const unsigned bpp = format == GSP_RGB565_OES ? 2 : format == GSP_BGR8_OES ? 3 : 0;
    if (!path || !fb || !bpp || width != 240 || (height != 400 && height != 320)) return false;
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const unsigned out_width = height, out_height = width;
    bool ok = fprintf(f, "P6\n%u %u\n255\n", out_width, out_height) > 0;
    u8 row[400 * 3];
    for (unsigned y = 0; ok && y < out_height; ++y) {
        for (unsigned x = 0; x < out_width; ++x) {
            const size_t src = (size_t(x) * width + (width - 1 - y)) * bpp;
            if (format == GSP_RGB565_OES) {
                const uint16_t p = uint16_t(fb[src]) | (uint16_t(fb[src + 1]) << 8);
                row[x * 3 + 0] = uint8_t(((p >> 11) & 31) * 255 / 31);
                row[x * 3 + 1] = uint8_t(((p >> 5) & 63) * 255 / 63);
                row[x * 3 + 2] = uint8_t((p & 31) * 255 / 31);
            } else {
                row[x * 3 + 0] = fb[src + 2];
                row[x * 3 + 1] = fb[src + 1];
                row[x * 3 + 2] = fb[src + 0];
            }
        }
        ok = fwrite(row, 3, out_width, f) == out_width;
    }
    if (fclose(f) != 0) ok = false;
    if (!ok) remove(path);
    return ok;
}

// Shows an error on the bottom screen and keeps the top screen cleared until START is pressed.
void fatalScreen(Renderer* r, bool gpu_ready, const Config& cfg, const char* what, const char* detail) {
    logf("FATAL: %s | %s", what, detail);
    consoleClear();
    printf("\x1b[1;1H\x1b[31mDarkSouls3DS: cannot continue\x1b[0m\n\n%s\n\n%s\n\n", what, detail);
    printf("Expected files:\n %s/maps/%s/\n   scene.dsm, collision.dsc, textures/\n\n", cfg.data_root, cfg.map);
    printf("Run scripts/convert_assets.sh on the PC\nand scripts/install_sd.sh to copy the\ndata to the SD card.\n\n");
    printf("Press START to exit.\n");
    uint64_t t0 = ticks();
    while (aptMainLoop()) {
        hidScanInput();
        if ((hidKeysDown() & KEY_START) || aptCheckHomePressRejected()) break;
        if (cfg.autoexit > 0 && msSince(t0) > 5000.0f) break;  // unattended runs: give up after 5 s
        if (gpu_ready) {
            r->beginFrame();
            r->endFrame();
        } else {
            gspWaitForVBlank();
        }
    }
}


} // namespace ds::app
