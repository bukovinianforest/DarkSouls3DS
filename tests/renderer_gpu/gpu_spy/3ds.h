#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <map>
#include <vector>
using u8=uint8_t;using u16=uint16_t;using u32=uint32_t;using u64=uint64_t;
constexpr u64 SYSCLOCK_ARM11=268123480;
enum {GFX_TOP,GFX_LEFT,GFX_RIGHT};
inline void gfxSet3D(bool){}
enum {GSP_SCREEN_TOP,GSP_SCREEN_BOTTOM};
inline bool gspIsPresentPending(unsigned){return false;} // no screens: nothing waits for a refresh
inline void gspWaitForVBlank(){}
namespace spy {inline std::map<void*,size_t> linear;inline unsigned frames=0,linear_calls=0,linear_fail_at=0;}
namespace spy {
// C3D_SyncTextureCopy as citro3d runs it: inside a frame (C3D_FrameBegin..C3D_FrameEnd) the copy is
// only queued and runs at C3D_FrameEnd; between frames it runs before the call returns. A queued
// copy whose source was linearFree'd before it ran counts in copies_after_free.
struct Copy {const void* src;bool freed;};
inline bool in_frame=false;
inline std::vector<Copy> copies;
inline unsigned copies_done=0,copies_after_free=0,copies_in_frame=0;
inline u32 vram_space=0;  // vramSpaceFree(); 0 keeps every import in linear memory
inline void syncTextureCopy(const void* src){if(in_frame){copies.push_back({src,false});++copies_in_frame;}else ++copies_done;}
inline void runCopies(){for(const auto& c:copies)++(c.freed?copies_after_free:copies_done);copies.clear();}
}
inline u64 svcGetSystemTick(){static u64 t=0;return ++t;}
inline void* linearMemAlign(size_t n,size_t alignment){if(++spy::linear_calls==spy::linear_fail_at)return nullptr;void* p=nullptr;if(posix_memalign(&p,alignment,n))return nullptr;spy::linear[p]=n;return p;}
inline void* linearAlloc(size_t n){return linearMemAlign(n,16);}
inline void linearFree(void* p){for(auto& c:spy::copies)if(c.src==p)c.freed=true;spy::linear.erase(p);std::free(p);}
inline size_t linearGetSize(void* p){return spy::linear.at(p);}
inline u32 linearSpaceFree(){return 0;} // not a measurement of hardware
inline u32 vramSpaceFree(){return spy::vram_space;} // not a measurement of hardware
// Calls only. The linear heap bounds are defined by the test (libctru defines them on hardware).
extern "C" {extern u32 __ctru_linear_heap,__ctru_linear_heap_size;}
namespace spy {
// F full linear flush, S split(flags), R queue run, W queue wait(timeout), P queue stop, E frame end(flags)
struct Event {char kind;int value;};
inline std::vector<Event> events;
inline bool queue_busy=false; // the spy GPU is still drawing this frame's split lists
inline unsigned range_flushes=0; // flushes of anything but the whole linear heap (not recorded as events)
}
inline void GSPGPU_FlushDataCache(const void* p,size_t n){
    if(p==reinterpret_cast<const void*>(uintptr_t(__ctru_linear_heap)) && n==__ctru_linear_heap_size)spy::events.push_back({'F',0});
    else ++spy::range_flushes;
}
struct gxCmdQueue_s {};
#define GX_CMDLIST_FLUSH (1<<1)
inline void gxCmdQueueRun(gxCmdQueue_s*){spy::events.push_back({'R',0});}
inline void gxCmdQueueStop(gxCmdQueue_s*){spy::events.push_back({'P',0});}
inline bool gxCmdQueueWait(gxCmdQueue_s*,long long timeout){spy::events.push_back({'W',int(timeout)});return !spy::queue_busy;}
#define GX_TRANSFER_FLIP_VERT(x) 0
#define GX_TRANSFER_OUT_TILED(x) 0
#define GX_TRANSFER_RAW_COPY(x) 0
#define GX_TRANSFER_IN_FORMAT(x) 0
#define GX_TRANSFER_OUT_FORMAT(x) 0
#define GX_TRANSFER_SCALING(x) 0
enum {GX_TRANSFER_FMT_RGB565,GX_TRANSFER_FMT_RGB5A1,GX_TRANSFER_FMT_RGB8,GX_TRANSFER_FMT_RGBA8,GX_TRANSFER_SCALE_NO};
