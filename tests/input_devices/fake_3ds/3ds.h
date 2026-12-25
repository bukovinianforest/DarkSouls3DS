#pragma once
#include <cstdint>
#include <cstddef>
using u32=uint32_t;using u64=uint64_t;using vu32=volatile uint32_t;using Handle=uint32_t;using Result=int32_t;
constexpr uint64_t SYSCLOCK_ARM11=1000000;
#define R_FAILED(r) ((r)<0)
#define R_SUCCEEDED(r) ((r)>=0)
constexpr int MEMPERM_READ=1,MEMPERM_READWRITE=3;
constexpr uint32_t KEY_A=1<<0,KEY_B=1<<1,KEY_R=1<<8,KEY_ZL=1<<14,KEY_ZR=1<<15,KEY_CSTICK_UP=1<<26,KEY_CSTICK_DOWN=1<<27,KEY_CSTICK_LEFT=1<<25,KEY_CSTICK_RIGHT=1<<24;
struct circlePosition{int16_t dx=0,dy=0;};
enum APT_HookType{APTHOOK_ONSUSPEND,APTHOOK_ONRESTORE,APTHOOK_ONSLEEP,APTHOOK_ONWAKEUP,APTHOOK_ONEXIT};
struct aptHookCookie{void(*callback)(APT_HookType,void*)=nullptr;void* param=nullptr;};
extern vu32* irrstSharedMem;extern Handle irrstEvent;
u32* getThreadCommandBuffer();
inline u32 IPC_MakeHeader(u32 id,u32 n,u32 t){return id<<16|n<<6|t;}
inline u32 IPC_Desc_SharedHandles(u32 n){return (n-1)<<26;}
inline u32 IPC_Desc_StaticBuffer(size_t n,int id){return uint32_t(n<<14)|(id<<10)|2;}
Result svcSendSyncRequest(Handle);Result svcCreateMemoryBlock(Handle*,u32,u32,int,int);Result svcCloseHandle(Handle);
Result srvGetServiceHandle(Handle*,const char*);Result svcWaitSynchronization(Handle,uint64_t);Result svcClearEvent(Handle);
uint64_t svcGetSystemTick();[[noreturn]] void svcExitProcess();Result APT_CheckNew3DS(bool*);Result cfguInit();void cfguExit();Result CFGU_GetSystemModel(uint8_t*);
void aptHook(aptHookCookie*,void(*)(APT_HookType,void*),void*);void aptUnhook(aptHookCookie*);
void hidScanInput();u32 hidKeysHeld();void hidCstickRead(circlePosition*);
