#pragma once
#include <3ds.h>
#include <cstdint>
#include "app_config.h"
namespace ds { class Renderer; }
namespace ds::app {
inline const double kTicksPerMs = double(SYSCLOCK_ARM11) / 1000.0;
inline uint64_t ticks() { return svcGetSystemTick(); }
inline float msSince(uint64_t t0) { return float(double(svcGetSystemTick() - t0) / kTicksPerMs); }
void* allocateRemoBytes(size_t bytes);
void releaseRemoBytes(void* ptr);
void makeDirs(const char* path);
struct ScreenSnapshot {
    u8* top = nullptr;
    u8* bottom = nullptr;
    bool top_linear=false,bottom_linear=false;
    u16 top_width = 0, top_height = 0, bottom_width = 0, bottom_height = 0;
    GSPGPU_FramebufferFormat top_format = GSP_BGR8_OES, bottom_format = GSP_BGR8_OES;
};

bool snapshotScreens(ScreenSnapshot* shot);
void releaseSnapshotScreens(ScreenSnapshot* shot);
bool writeSnapshotPpm(const char* path, const u8* fb, u16 width, u16 height, GSPGPU_FramebufferFormat format);
void fatalScreen(Renderer* renderer, bool ready, const Config& cfg, const char* message, const char* detail);
} // namespace ds::app
