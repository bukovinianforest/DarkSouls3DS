#pragma once
#include "input_devices.h"
#include <3ds.h>
namespace ds::app {
// Application owner. Borrows SDK HID/IRRST; owns ONLY ir:USER and its shared page.
class InputDevices {
public:
    InputDevices()=default;
    InputDevices(const InputDevices&)=delete;
    InputDevices& operator=(const InputDevices&)=delete;
    void initialize();
    void shutdown();
    void stop(); // Quiesce before final save; cleanup failure never skips save.
    DeviceInput scan();
    void barrier(){edges_.barrier();}
    const DeviceStatus& status() const{return status_;}
private:
    static void hook(APT_HookType,void*);
    void identify();
    bool openCpp();
    void closeCpp();
    Result command(uint32_t id,uint32_t arg=0,bool argument=false);
    Result send(const uint8_t*,size_t);
    void pollCpp(uint64_t now);
    bool receive();
    Handle service_=0,memory_=0,event_=0;
    uint8_t* shared_=nullptr;
    aptHookCookie hook_{};
    DeviceStatus status_{};
    CppInputState cpp_;
    InputEdges edges_;
    uint64_t retry_=0,request_=0;
    bool retained_=false;
    bool initialized_=false,ir_ready_=false,connected_=false,suspended_=false,resumed_=false,exiting_=false;
};
} // namespace ds::app
