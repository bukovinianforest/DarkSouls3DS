#include "input_devices.h"
#include "engine/core/finite.h"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace ds::app {
uint8_t cppCrc(const uint8_t* p,size_t n) {
    uint8_t crc=0;
    for(size_t i=0;i<n;++i){crc^=p[i];for(unsigned bit=0;bit<8;++bit)crc=uint8_t((crc<<1)^((crc&128)?7:0));}
    return crc;
}
bool cppPacket(const uint8_t* r,size_t cap,uint32_t offset,uint32_t len,uint8_t network,
               uint8_t* out,size_t out_cap,size_t* out_len) {
    if(!r||!out||!out_len||!cap||offset>=cap||len<4||len>cap)return false;
    auto at=[&](size_t i){return r[(size_t(offset)+i)%cap];};
    if(at(0)!=0xa5||at(1)!=network||(at(2)&0x80))return false;
    const size_t header=(at(2)&0x40)?4:3;
    const size_t n=header==4?size_t(at(2)&63)*256+at(3):at(2)&63;
    if(n>out_cap||n+header+1!=len)return false;
    uint8_t crc=0;
    for(size_t i=0;i<len-1;++i){crc^=at(i);for(int b=0;b<8;++b)crc=uint8_t((crc<<1)^((crc&128)?7:0));}
    if(crc!=at(len-1))return false;
    for(size_t i=0;i<n;++i)out[i]=at(header+i);
    *out_len=n;return true;
}
bool cppCalibration(const uint8_t* p,size_t n,uint16_t expected,CppCalibration* out) {
    if(!p||!out||n<21||p[0]!=0x11)return false;
    const unsigned offset=p[1]|unsigned(p[2])<<8,size=p[3]|unsigned(p[4])<<8;
    if(offset!=expected||size!=n-5||size%16||size>256)return false;
    for(unsigned i=5;i<n;i+=16){
        const auto* d=p+i;if(cppCrc(d,15)!=d[15])continue;
        CppCalibration c;
        c.x=d[1]|uint16_t(d[2]&15)<<8;c.y=(d[2]>>4)|uint16_t(d[3])<<4;
        std::memcpy(&c.scale_x,d+4,4);std::memcpy(&c.scale_y,d+8,4);
        // Reject corrupt calibration. Safety bounds are port validation, not tuning.
        if(!ds::isFinite(c.scale_x)||!ds::isFinite(c.scale_y)||
           c.scale_x<=0||c.scale_y<=0||c.scale_x>128||c.scale_y>128)continue;
        c.valid=true;*out=c;return true;
    }
    return false;
}
bool cppSample(const uint8_t* p,size_t n,CppSample* out) {
    if(!p||!out||n!=6||p[0]!=0x10)return false;
    CppSample s;s.x=p[1]|uint16_t(p[2]&15)<<8;s.y=(p[2]>>4)|uint16_t(p[3])<<4;
    s.buttons=(~p[4]>>5)&7;s.battery=p[4]&31;*out=s;return true;
}
Stick cameraStick(float x,float y) {
    if(!ds::isFinite(x)||!ds::isFinite(y)||std::fabs(x)>65536||std::fabs(y)>65536)return {};
    const float r=std::sqrt(x*x+y*y);if(r<=12)return {};
    const float gain=std::min(1.0f,(r-12)/144)/r;
    return {x*gain,y*gain};
}
Stick moveStick(int dx,int dy) {
    constexpr float kDeadzone=20,kFull=140;
    const float x=float(dx),y=float(dy),r=std::sqrt(x*x+y*y);
    if(!(r>kDeadzone))return {};
    const float scale=std::min(1.0f,r/kFull)/r;
    return {x*scale,y*scale};
}
Stick calibratedCpp(const CppSample& s,const CppCalibration& c) {
    if(!c.valid)return {};
    return cameraStick((float(s.x)-c.x)*c.scale_x/8,(float(s.y)-c.y)*c.scale_y/8);
}
Stick orbitAxes(Stick camera,float dpad_turn,bool precision) {
    return precision?Stick{}:Stick{camera.x!=0?-camera.x:dpad_turn,camera.y};
}
DeviceInput InputEdges::update(uint32_t base,uint32_t extra,Stick camera) {
    uint32_t held=base|extra;
    if(barrier_){blocked_=held;previous_=0;barrier_=false;}
    blocked_&=held;held&=~blocked_;
    if(!neutral_){if(camera.x==0&&camera.y==0)neutral_=true;camera={};}
    DeviceInput result{held,held&~previous_,previous_&~held,camera,false};previous_=held;return result;
}
void CppInputState::reset(){*this=CppInputState{};}
void CppInputState::connected(uint64_t now){reset();status_=CppStatus::Calibrating;last_=now;}
bool CppInputState::calibration(const uint8_t* p,size_t n){return cppCalibration(p,n,0,&calibration_);}
bool CppInputState::sample(const uint8_t* p,size_t n,uint64_t now){
    CppSample s;if(!calibration_.valid||!cppSample(p,n,&s))return false;
    stick_=calibratedCpp(s,calibration_);buttons_=s.buttons;last_=now;status_=CppStatus::Active;
    if(!neutral_&&stick_.x==0&&stick_.y==0&&!buttons_)neutral_=true;
    return true;
}
bool CppInputState::expire(uint64_t now){
    const uint64_t limit=status_==CppStatus::Calibrating?2000:250;
    if((status_==CppStatus::Active||status_==CppStatus::Calibrating)&&now-last_>limit){
        reset();status_=CppStatus::Lost;return true;
    }return false;
}
const char* deviceModeName(DeviceMode mode){return mode==DeviceMode::New?"New 3DS":mode==DeviceMode::Cpp?"Old 3DS + CPP":"Old 3DS";}
const char* cppStatusName(CppStatus s){
    switch(s){case CppStatus::Unavailable:return "CPP service unavailable";case CppStatus::Searching:return "CPP: searching";
    case CppStatus::Calibrating:return "CPP: reading calibration";case CppStatus::Active:return "CPP: active";
    case CppStatus::Lost:return "CPP: connection lost";case CppStatus::Suspended:return "Input suspended";}
    return "CPP: unknown";
}
} // namespace ds::app
