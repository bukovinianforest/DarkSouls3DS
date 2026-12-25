#pragma once
// gpu_spy's 3ds.h with the types the headers of the runtime's actors name (test_player_model_release.cpp). Nothing here is called.
#include "../gpu_spy/3ds.h"
#include <atomic>
#include <cstdio>
using s16=int16_t;using s32=int32_t;using s64=int64_t;using Result=int32_t;using Handle=u32;using vu32=volatile u32;
using Thread=void*;
enum GSPGPU_FramebufferFormat {GSP_BGR8_OES};
struct PrintConsole{};
struct circlePosition{s16 dx=0,dy=0;};
struct aptHookCookie{void* p[2];};enum APT_HookType{APTHOOK_ONSUSPEND};
struct touchPosition{u16 px=0,py=0;};
struct ndspWaveBuf{};struct ndspAdpcmData{};
struct LightLock{int v;};struct LightEvent{int v;};struct LightSemaphore{int v;};
