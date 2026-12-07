#include "app/input_devices_3ds.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <set>
#include <unistd.h>
#include <sys/wait.h>
using namespace ds::app;
namespace {uint32_t cmd[16],irr[32];uint8_t* page=nullptr;aptHookCookie* hook=nullptr;
uint64_t now=100;uint32_t held=0;circlePosition right{};bool newer=false,fail_alloc=false,fail_service=false,fail_model=false;
int fail_command=-1,free_count=0;std::set<Handle> handles;unsigned sequence=0;uint16_t sample_x=2048,sample_y=2048;uint8_t sample_buttons=0xff;}
vu32* irrstSharedMem=nullptr;Handle irrstEvent=0;
extern "C" void* __real_memalign(size_t,size_t);extern "C" void __real_free(void*);
extern "C" void* __wrap_memalign(size_t a,size_t b){if(fail_alloc)return nullptr;assert(!page);page=static_cast<uint8_t*>(__real_memalign(a,b));return page;}
extern "C" void __wrap_free(void* p){if(p&&p==page){assert(handles.empty());page=nullptr;++free_count;}__real_free(p);}
namespace ds::app{void logf(const char*,...) {}}
u32* getThreadCommandBuffer(){return cmd;}uint64_t svcGetSystemTick(){return now*1000;}
Result APT_CheckNew3DS(bool* out){*out=newer;return fail_model?-9:0;}Result cfguInit(){return 0;}void cfguExit(){}Result CFGU_GetSystemModel(uint8_t* p){*p=newer?2:0;return 0;}
void hidScanInput(){}u32 hidKeysHeld(){return held;}void hidCstickRead(circlePosition* p){*p=right;}
void aptHook(aptHookCookie* c,void(*f)(APT_HookType,void*),void* p){assert(!hook);hook=c;c->callback=f;c->param=p;}
void aptUnhook(aptHookCookie* c){assert(hook==c);hook=nullptr;}
Result srvGetServiceHandle(Handle* p,const char* s){assert(!std::strcmp(s,"ir:USER"));if(fail_service)return -2;*p=10;assert(handles.insert(*p).second);return 0;}
Result svcCreateMemoryBlock(Handle* p,u32,u32 size,int mine,int theirs){assert(page&&size==4096&&mine==1&&theirs==3);*p=11;handles.insert(*p);return 0;}
Result svcCloseHandle(Handle h){assert(handles.erase(h)==1);return 0;}
Result svcWaitSynchronization(Handle h,uint64_t t){assert(h==12&&t==0);return page&&page[0x18]?0:-1;}Result svcClearEvent(Handle){return 0;}
[[noreturn]] void svcExitProcess(){_exit(77);}
void packet(const uint8_t* payload,size_t n){
 unsigned count=page[0x18];assert(count<8);unsigned offset=count*300;auto* dst=page+0x20+64+offset;
 const unsigned header=n>=64?4:3;dst[0]=0xa5;dst[1]=9;dst[2]=header==4?0x40|uint8_t(n>>8):uint8_t(n);if(header==4)dst[3]=n;
 std::memcpy(dst+header,payload,n);dst[header+n]=cppCrc(dst,header+n);
 uint32_t length=header+n+1;std::memcpy(page+0x20+count*8,&offset,4);std::memcpy(page+0x24+count*8,&length,4);page[0x18]=count+1;
}
Result svcSendSyncRequest(Handle h){
 assert(h==10);const unsigned id=cmd[0]>>16;++sequence;
 if(int(id)==fail_command){cmd[1]=uint32_t(-3);return 0;}
 if(id==0x18){assert(cmd[0]==0x180182&&cmd[1]==4096&&cmd[2]==1024&&cmd[3]==8&&cmd[6]==4&&cmd[8]==11);page[13]=9;}
 else if(id==0xA){cmd[3]=12;handles.insert(12);}
 else if(id==6){assert(cmd[1]==1);page[8]=2;}
 else if(id==9){page[8]=0;}
 else if(id==3){page[0x18]=0;page[0x10]=0;}
 else if(id==0x19){assert(cmd[1]==page[0x18]);page[0x18]=0;}
 else if(id==0xD){
  if(cmd[1]==6){uint8_t cal[261]={0x11,0,0,0,1};auto* d=cal+5;d[2]=8;d[3]=128;float scale=8;std::memcpy(d+4,&scale,4);std::memcpy(d+8,&scale,4);d[15]=cppCrc(d,15);packet(cal,sizeof(cal));}
  else{assert(cmd[1]==3);uint8_t p[]={0x10,uint8_t(sample_x),uint8_t((sample_x>>8)|((sample_y&15)<<4)),uint8_t(sample_y>>4),sample_buttons,0};packet(p,6);}
 }
 cmd[1]=0;return 0;
}
void next(InputDevices& dev,unsigned dt=33){now+=dt;dev.scan();}
int main(){
 for(int failure:{-1,0x18,0xA,6}){
  fail_command=failure;InputDevices d;d.initialize();d.scan();next(d);d.stop();d.shutdown();d.shutdown();assert(!page&&handles.empty()&&!hook);
 }
 fail_command=-1;
 for(bool allocation:{false,true}){fail_alloc=allocation;fail_service=!allocation;InputDevices d;d.initialize();d.scan();assert(d.status().mode==DeviceMode::Old);d.shutdown();assert(!page&&handles.empty());}
 fail_alloc=fail_service=false;
 InputDevices d;d.initialize();d.scan();next(d);assert(d.status().cpp==CppStatus::Active&&d.status().mode==DeviceMode::Cpp);
 sample_x=2204;sample_buttons=0x7f;now+=1001;auto in=d.scan();assert(in.camera.x==1&&in.down==KEY_R);
 held=KEY_R;next(d,300);assert(d.status().mode==DeviceMode::Old);in=d.scan();assert(in.held==KEY_R&&!in.up);
 held=0;sample_x=sample_y=2048;sample_buttons=0xff;next(d,2100);next(d);assert(d.status().mode==DeviceMode::Cpp);
 hook->callback(APTHOOK_ONSLEEP,hook->param);assert(!page&&handles.empty());
 hook->callback(APTHOOK_ONWAKEUP,hook->param);in=d.scan();assert(in.resumed&&!in.down&&!in.camera.x);next(d);d.shutdown();assert(!page&&handles.empty());
 newer=true;irrstSharedMem=irr;irrstEvent=1;right={156,-156};irr[0]=now*1000;
 InputDevices n;n.initialize();in=n.scan();assert(n.status().mode==DeviceMode::New&&n.status().cstick_fresh&&!page);right={};n.scan();right={156,0};in=n.scan();assert(in.camera.x==1);now+=251;in=n.scan();assert(!in.camera.x&&!n.status().cstick_fresh);n.shutdown();
 irrstSharedMem=nullptr;irrstEvent=0;InputDevices unavailable;unavailable.initialize();in=unavailable.scan();assert(!unavailable.status().cstick_service);unavailable.shutdown();
 newer=false;fail_model=true;InputDevices unknown;unknown.initialize();assert(!unknown.status().model_known);unknown.shutdown();fail_model=false;
 // Finalization failure: retain the page, no reconnect; stop still returns so
 // final save can run. Only final application shutdown selects process exit.
 pid_t pid=fork();assert(pid>=0);if(!pid){InputDevices q;q.initialize();q.scan();fail_command=2;q.stop();assert(page&&!handles.empty());q.scan();q.shutdown();_exit(99);}
 int status=0;waitpid(pid,&status,0);assert(WIFEXITED(status)&&WEXITSTATUS(status)==77);
 assert(!page&&handles.empty()&&!hook);std::printf("transport lifecycle PASS; %u IPC calls, %d page frees; mocked SDK, no hardware\n",sequence,free_count);
}
