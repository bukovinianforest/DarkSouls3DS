// Narrow ir:USER adapter. Protocol provenance/license: docs/INPUT_DEVICES.md.
#include "input_devices_3ds.h"
// Logging declaration avoids exposing the async writer in this input owner.
namespace ds::app { void logf(const char*,...) __attribute__((format(printf,1,2))); }
#include <malloc.h>
#include <cstring>
#include <cstdlib>
namespace ds::app {
namespace {
constexpr size_t kPage=4096,kBuffer=1024,kPackets=8,kData=kBuffer-kPackets*8;
uint64_t milliseconds(){return svcGetSystemTick()/(SYSCLOCK_ARM11/1000);}
uint32_t read32(const volatile uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
}
Result InputDevices::command(uint32_t id,uint32_t arg,bool argument){
    auto* c=getThreadCommandBuffer();c[0]=IPC_MakeHeader(id,argument?1:0,0);if(argument)c[1]=arg;
    const Result r=svcSendSyncRequest(service_);return R_FAILED(r)?r:Result(c[1]);
}
Result InputDevices::send(const uint8_t* data,size_t n){
    auto* c=getThreadCommandBuffer();c[0]=IPC_MakeHeader(0xD,1,2);c[1]=n;
    c[2]=IPC_Desc_StaticBuffer(n,0);c[3]=uint32_t(reinterpret_cast<uintptr_t>(data));
    const Result r=svcSendSyncRequest(service_);return R_FAILED(r)?r:Result(c[1]);
}
void InputDevices::identify(){
    bool is_new=false;const Result a=APT_CheckNew3DS(&is_new);
    status_.model_known=R_SUCCEEDED(a);status_.new_model=status_.model_known&&is_new;
    status_.model=0xff;
    if(R_SUCCEEDED(cfguInit())){uint8_t model=0xff;if(R_SUCCEEDED(CFGU_GetSystemModel(&model)))status_.model=model;cfguExit();}
    status_.mode=status_.new_model?DeviceMode::New:DeviceMode::Old;
    status_.cstick_service=status_.new_model&&irrstSharedMem&&irrstEvent;
    status_.error=R_FAILED(a)?a:0;
    logf("input device: model=%u known=%u new=%u HID-owned IRRST=%u",unsigned(status_.model),
         unsigned(status_.model_known),unsigned(status_.new_model),unsigned(status_.cstick_service));
}
void InputDevices::initialize(){
    if(initialized_)return;
    initialized_=true;exiting_=false;identify();edges_.barrier();
    aptHook(&hook_,hook,this);retry_=0;
}
bool InputDevices::openCpp(){
    if(retained_)return false;
    // A single normal-heap shared page; no linear allocation or worker stack.
    Result r=srvGetServiceHandle(&service_,"ir:USER");
    if(R_FAILED(r)){status_.error=r;service_=0;return false;}
    shared_=static_cast<uint8_t*>(memalign(kPage,kPage));
    if(!shared_){status_.error=-1;closeCpp();return false;}
    std::memset(shared_,0,kPage);
    r=svcCreateMemoryBlock(&memory_,uint32_t(reinterpret_cast<uintptr_t>(shared_)),kPage,MEMPERM_READ,MEMPERM_READWRITE);
    if(R_FAILED(r)){status_.error=r;memory_=0;closeCpp();return false;}
    auto* c=getThreadCommandBuffer();c[0]=IPC_MakeHeader(0x18,6,2);
    c[1]=kPage;c[2]=kBuffer;c[3]=kPackets;c[4]=kBuffer;c[5]=kPackets;c[6]=4;
    c[7]=IPC_Desc_SharedHandles(1);c[8]=memory_;
    r=svcSendSyncRequest(service_);if(R_SUCCEEDED(r))r=c[1];
    if(R_FAILED(r)){status_.error=r;closeCpp();return false;}
    ir_ready_=true;
    r=command(0xA);if(R_SUCCEEDED(r))event_=getThreadCommandBuffer()[3];
    if(R_FAILED(r)||!event_){status_.error=r;closeCpp();return false;}
    status_.error=0;return true;
}
void InputDevices::closeCpp(){
    if(retained_)return;
    connected_=false;cpp_.reset();
    if(ir_ready_){
        command(9); // Disconnect then finalize before unmapping/freeing shared data.
        const Result r=command(2);
        if(R_FAILED(r)){
            // Quarantine one page, disable reconnect, continue base input and
            // allow final save to finish. App shutdown is the terminal guard.
            logf("ir:USER finalize failed=%08lx; retaining shared page until final exit",(unsigned long)r);
            retained_=true;status_.error=r;return;
        }
    }
    ir_ready_=false;
    if(event_){svcCloseHandle(event_);event_=0;}
    if(service_){svcCloseHandle(service_);service_=0;}
    if(memory_){svcCloseHandle(memory_);memory_=0;}
    if(shared_){std::free(shared_);shared_=nullptr;}
}
void InputDevices::stop(){
    if(!initialized_)return;
    exiting_=true;closeCpp();edges_.barrier();
}
void InputDevices::shutdown(){
    if(!initialized_)return;
    stop();aptUnhook(&hook_);initialized_=false;
    if(retained_){svcExitProcess();__builtin_unreachable();}
}
void InputDevices::hook(APT_HookType type,void* ptr){
    auto& self=*static_cast<InputDevices*>(ptr);
    if(type==APTHOOK_ONSUSPEND||type==APTHOOK_ONSLEEP||type==APTHOOK_ONEXIT){
        self.suspended_=true;self.exiting_|=type==APTHOOK_ONEXIT;self.closeCpp();self.edges_.barrier();
        self.status_.cpp=CppStatus::Suspended;self.status_.cstick_fresh=false;
    }else if(type==APTHOOK_ONRESTORE||type==APTHOOK_ONWAKEUP){
        self.suspended_=false;self.resumed_=true;self.retry_=0;self.edges_.barrier();self.identify();
    }
}
bool InputDevices::receive(){
    // Service owns writes. Snapshot metadata, validate every offset before copying;
    // entries remain owned by the consumer until ReleaseReceivedData.
    const volatile uint8_t* mem=shared_;
    const uint32_t start=read32(mem+0x10),count=read32(mem+0x18);
    if(start>=kPackets||count>kPackets)return false;
    uint8_t ring[kData]; // bounded staging, 960 bytes on caller stack
    for(size_t i=0;i<kData;++i)ring[i]=mem[0x20+kPackets*8+i];
    for(uint32_t i=0;i<count;++i){
        const size_t slot=(start+i)%kPackets,info=0x20+slot*8;
        const uint32_t offset=read32(mem+info),length=read32(mem+info+4);
        uint8_t payload[261];size_t n=0;
        if(cppPacket(ring,kData,offset,length,mem[13],payload,sizeof(payload),&n)){
            if(n&&payload[0]==0x11)cpp_.calibration(payload,n);
            else cpp_.sample(payload,n,milliseconds());
        }
    }
    if(count){const Result r=command(0x19,count,true);if(R_FAILED(r)){status_.error=r;return false;}}
    return true;
}
void InputDevices::pollCpp(uint64_t now){
    if(retained_){status_.cpp=CppStatus::Unavailable;return;}
    if(!service_){
        if(now<retry_)return;
        retry_=now+5000;
        if(!openCpp()){status_.cpp=CppStatus::Unavailable;return;}
        retry_=0;
    }
    const uint8_t connection=static_cast<volatile uint8_t*>(shared_)[8];
    if(connection!=2){
        if(connected_){connected_=false;cpp_.reset();status_.cpp=CppStatus::Lost;retry_=now+2000;}
        if(now>=retry_){
            // RequireConnection is asynchronous; never call WaitConnection.
            command(9);command(3);const Result r=command(6,1,true);
            status_.error=r;status_.cpp=R_SUCCEEDED(r)?CppStatus::Searching:CppStatus::Unavailable;retry_=now+2000;
        }
        return;
    }
    if(!connected_){connected_=true;cpp_.connected(now);request_=0;command(3);}
    if(now>=request_){
        // Read-only first 16 replicated calibration records (CRC validated).
        const uint8_t calibration[]={2,8,0,0,0,1};
        const uint8_t poll[]={1,8,(8+2)<<2};
        Result r=0;if(!cpp_.active())r=send(calibration,sizeof(calibration));
        if(R_SUCCEEDED(r))r=send(poll,sizeof(poll));
        if(R_FAILED(r)){status_.error=r;closeCpp();status_.cpp=CppStatus::Lost;retry_=now+2000;return;}
        request_=now+1000;
    }
    if(R_SUCCEEDED(svcWaitSynchronization(event_,0))){svcClearEvent(event_);if(!receive()){
        closeCpp();status_.cpp=CppStatus::Lost;retry_=now+2000;return;
    }}
    if(cpp_.expire(now)){command(9);command(3);connected_=false;retry_=now+2000;}
    status_.cpp=cpp_.status();
}
static_assert(kHidA==KEY_A && kHidB==KEY_B,"HID A/B bits");
DeviceInput InputDevices::scan(){
    const DeviceStatus before=status_;
    hidScanInput();
    const uint64_t now=milliseconds();Stick camera;uint32_t extra=0;
    status_.cstick_fresh=false;
    if(!suspended_&&!exiting_){
        if(status_.new_model){
            status_.cstick_service=irrstSharedMem&&irrstEvent;
            if(status_.cstick_service){
                // SDK-owned timestamp, not a nonzero-axis heuristic.
                const volatile uint32_t* p=irrstSharedMem;
                const uint64_t stamp=uint64_t(p[0])|uint64_t(p[1])<<32;
                const uint64_t tick=svcGetSystemTick();
                status_.cstick_fresh=stamp>0&&stamp<=tick&&tick-stamp<SYSCLOCK_ARM11/4;
                if(status_.cstick_fresh){circlePosition c{};hidCstickRead(&c);camera=cameraStick(c.dx,c.dy);}
            }
        }else{pollCpp(now);camera=cpp_.stick();const uint8_t b=cpp_.buttons();
            extra=(b&1?KEY_ZL:0)|(b&2?KEY_ZR:0)|(b&4?KEY_R:0);}
    }
    status_.mode=status_.new_model?DeviceMode::New:cpp_.active()?DeviceMode::Cpp:DeviceMode::Old;
    if(before.mode!=status_.mode || before.cpp!=status_.cpp || before.error!=status_.error ||
       before.cstick_service!=status_.cstick_service || before.cstick_fresh!=status_.cstick_fresh)
        logf("input status: mode=%u model=%u known=%u cpp=%u cstick_service=%u fresh=%u error=%08lx",
             unsigned(status_.mode),unsigned(status_.model),unsigned(status_.model_known),unsigned(status_.cpp),
             unsigned(status_.cstick_service),unsigned(status_.cstick_fresh),(unsigned long)status_.error);
    // Never turn synthetic CSTICK directions into UI/gameplay D-pad actions.
    uint32_t base=hidKeysHeld()&~(KEY_CSTICK_UP|KEY_CSTICK_DOWN|KEY_CSTICK_LEFT|KEY_CSTICK_RIGHT);
    if(!status_.cstick_fresh)base&=~(KEY_ZL|KEY_ZR);
    if(suspended_||exiting_)base=0;
    auto result=edges_.update(base,extra,camera);result.resumed=resumed_;resumed_=false;return result;
}
} // namespace ds::app
