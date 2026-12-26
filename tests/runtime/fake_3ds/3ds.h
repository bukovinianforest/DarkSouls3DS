// Host platform boundary only. The actual runtime input translation units are compiled unchanged.
#pragma once
#define svcGetSystemTick fakeWriterSystemTick
#include "../../engine/fake_3ds/3ds.h"
#undef svcGetSystemTick
using u8=uint8_t;using u16=uint16_t;using s16=int16_t;
struct circlePosition { s16 dx=0,dy=0; };
struct touchPosition { u16 px=0,py=0; };
struct PrintConsole {};
// The app owns input devices since Alpha Final; only their type layout is
// needed by runtime CPU fixtures (no APT lifecycle is executed here).
enum APT_HookType { APTHOOK_ONSUSPEND,APTHOOK_ONRESTORE,APTHOOK_ONSLEEP,APTHOOK_ONWAKEUP,APTHOOK_ONEXIT };
struct aptHookCookie { void(*callback)(APT_HookType,void*)=nullptr;void* param=nullptr; };
inline void gfxInitDefault(){}
inline void gfxExit(){}
inline void consoleInit(int,PrintConsole*){}
inline Result romfsInit(){return 0;}
inline void romfsExit(){}
#ifndef GFX_BOTTOM
#define GFX_BOTTOM 1
#endif
struct ndspWaveBuf {};
struct ndspAdpcmData {};
enum GSPGPU_FramebufferFormat { GSP_BGR8_OES };
// libctru services/hid.h key values.
enum { KEY_A=1<<0,KEY_B=1<<1,KEY_SELECT=1<<2,KEY_START=1<<3,
 KEY_DRIGHT=1<<4,KEY_DLEFT=1<<5,KEY_DUP=1<<6,KEY_DDOWN=1<<7,
 KEY_R=1<<8,KEY_L=1<<9,KEY_X=1<<10,KEY_Y=1<<11,KEY_ZL=1<<14,KEY_ZR=1<<15,KEY_TOUCH=1<<20 };
namespace runtime_hid_host {
inline std::atomic<u64> tick{0};
inline u32 down=0,held=0,up=0;
inline circlePosition circle;
inline void advance(double seconds){tick+=u64(seconds*SYSCLOCK_ARM11+.5);}
}
inline u64 svcGetSystemTick(){return runtime_hid_host::tick;}
inline void hidScanInput(){}
inline u32 hidKeysDown(){return runtime_hid_host::down;}
inline u32 hidKeysHeld(){return runtime_hid_host::held;}
inline u32 hidKeysUp(){return runtime_hid_host::up;}
inline void hidCircleRead(circlePosition* p){*p=runtime_hid_host::circle;}
inline void hidTouchRead(touchPosition* p){*p={};}
inline void consoleClear(){}
// A test may put a linear heap that can break up behind linearAlloc, linearFree, linearSpaceFree and the character
// vertices of runtime_burg_platform.cpp. Null (the default): no such heap, every allocation succeeds.
namespace runtime_host {
struct LinearHeap {
    virtual void* allocate(size_t bytes,size_t alignment)=0; // null: no hole is large enough
    virtual bool release(void* block)=0;                     // false: not one of its blocks
    virtual u32 freeBytes()const=0;
protected:
    ~LinearHeap()=default;
};
inline LinearHeap* linear_heap=nullptr;
}
inline u32 linearSpaceFree(){return runtime_host::linear_heap?runtime_host::linear_heap->freeBytes():0;} // Unknown without one; never a hardware metric.
inline bool aptCheckHomePressRejected(){return false;} // HOST fixtures have no HOME applet.
inline void aptSetHomeAllowed(bool){} // HOST fixtures have no HOME applet.
inline float osGet3DSliderState(){return 0.f;} // Monoscopic HOST view.
inline bool aptMainLoop(){std::abort();} // Actual app loop is not part of this host input test.
inline bool envIsHomebrew(){return true;}
inline void aptSetChainloaderToSelf(){std::abort();}
inline u32 vramSpaceFree(){return 0;}
// Hardware topology/heap sizes are unavailable in the CPU harness.
inline Result APT_CheckNew3DS(bool* value){*value=false;return 0;}
inline u32 envGetHeapSize(){return 0;}
inline u32 envGetLinearHeapSize(){return 0;}
enum {MEMREGION_APPLICATION=1};
inline u32 osGetMemRegionSize(int){return 0;}

// Virtual monotonic milliseconds for production save retry deadlines on HOST.
inline u64 osGetTime(){return runtime_hid_host::tick*1000/SYSCLOCK_ARM11;}

// Host ownership model only: not the 3DS linear pool or a memory budget measurement.
// Out-of-memory injection (off by default): while fail_linear_from is non-zero, a linearAlloc of at
// least that many bytes returns null and counts in linear_refusals.
namespace runtime_host { inline size_t fail_linear_from=0; inline unsigned linear_refusals=0; }
inline void* linearAlloc(size_t bytes){
    if(runtime_host::fail_linear_from && bytes>=runtime_host::fail_linear_from){++runtime_host::linear_refusals;return nullptr;}
    if(runtime_host::linear_heap)return runtime_host::linear_heap->allocate(bytes,128);
    void* p=nullptr;return posix_memalign(&p,128,bytes)?nullptr:p;}
inline void linearFree(void* pointer){if(!runtime_host::linear_heap || !runtime_host::linear_heap->release(pointer))std::free(pointer);}
