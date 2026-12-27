#pragma once
#include <cstddef>
#include <cstdint>

namespace ds::app {
// Session capabilities, never serialized into character saves.
enum class DeviceMode : uint8_t { Old, New, Cpp };
enum class CppStatus : uint8_t { Unavailable, Searching, Calibrating, Active, Lost, Suspended };
struct DeviceStatus {
    DeviceMode mode=DeviceMode::Old;
    CppStatus cpp=CppStatus::Unavailable;
    bool model_known=false, new_model=false, cstick_service=false, cstick_fresh=false;
    uint8_t model=0xff;
    int32_t error=0;
};
struct Stick { float x=0,y=0; };
struct DeviceInput { uint32_t held=0,down=0,up=0; Stick camera; bool resumed=false; };
struct CppCalibration { uint16_t x=0,y=0; float scale_x=0,scale_y=0; bool valid=false; };
struct CppSample { uint16_t x=0,y=0; uint8_t buttons=0,battery=0; };
// SDK independent wire decoder. All lengths/indices are checked before reading.
uint8_t cppCrc(const uint8_t*,size_t);
bool cppPacket(const uint8_t* ring,size_t capacity,uint32_t offset,uint32_t length,
               uint8_t network,uint8_t* payload,size_t capacity_out,size_t* length_out);
bool cppCalibration(const uint8_t*,size_t,uint16_t expected_offset,CppCalibration*);
bool cppSample(const uint8_t*,size_t,CppSample*);
Stick cameraStick(float x,float y); // calibrated HID units, +/-156; radial deadzone 12
// Circle Pad movement: radial deadzone 20, full tilt from radius 140. Real pads, worn ones and
// diagonals stop short of 156, so a per-axis 1/155 scale left them under the 0.98 dash threshold.
Stick moveStick(int dx,int dy);
// World button layout. The 3DS A button sits where the original pad's roll/run button does (Xbox B,
// PS circle) and B where its interact button does, so in the world the two swap: A = roll/run,
// B = interact. Menus, dialogue and pause keep A = confirm, B = back. HID bits: A = bit 0, B = bit 1.
constexpr uint32_t kHidA=1u<<0,kHidB=1u<<1;
inline uint32_t worldButtons(uint32_t keys){
    return (keys&~(kHidA|kHidB))|((keys&kHidA)?kHidB:0u)|((keys&kHidB)?kHidA:0u);
}
// The Remastered layout, for a console with a second stick and ZL/ZR: X locks on (the pad's stick click), Y uses the
// item, D-pad down / up change the item / the spell, left / right the weapon of that hand; ZR is the heavy attack.
// The keys come out as those of the classic layout; the three acts it has no key for take bits libctru leaves free.
enum class ControlLayout : uint8_t { Auto, Classic, Remastered };
constexpr uint32_t kActSpell=1u<<16,kActLeftHand=1u<<17,kActRightHand=1u<<18;
inline bool remasteredControls(ControlLayout layout,bool new_model){
    return layout==ControlLayout::Remastered || (layout==ControlLayout::Auto && new_model);
}
inline uint32_t remasteredButtons(uint32_t keys){
    constexpr uint32_t kRight=1u<<4,kLeft=1u<<5,kUp=1u<<6,kDown=1u<<7,kX=1u<<10,kY=1u<<11;
    const auto to=[&](uint32_t from,uint32_t act){return (keys&from)?act:0u;};
    return worldButtons(keys&~(kRight|kLeft|kUp|kDown|kX|kY))|to(kX,kUp)|to(kY,kDown)|to(kDown,kX)|
           to(kUp,kActSpell)|to(kLeft,kActLeftHand)|to(kRight,kActRightHand);
}
Stick calibratedCpp(const CppSample&,const CppCalibration&);
Stick orbitAxes(Stick camera,float dpad_turn,bool precision);

// Aggregate held FIRST. Removing an accessory cannot release a console-held R.
class InputEdges {
public:
    DeviceInput update(uint32_t console,uint32_t extra,Stick camera);
    void barrier() { barrier_=true; neutral_=false; }
private:
    uint32_t previous_=0,blocked_=0;
    bool barrier_=true,neutral_=false;
};
// Transport packets have no documented sequence number. The IR receive ring is
// ordered/acknowledged by the transport; do not invent semantics for byte 5.
class CppInputState {
public:
    void reset();
    void connected(uint64_t now);
    bool calibration(const uint8_t*,size_t);
    bool sample(const uint8_t*,size_t,uint64_t now);
    bool expire(uint64_t now);
    bool active() const { return status_==CppStatus::Active; }
    CppStatus status() const { return status_; }
    Stick stick() const { return active()&&neutral_?stick_:Stick{}; }
    uint8_t buttons() const { return active()&&neutral_?buttons_:0; }
private:
    CppCalibration calibration_{};
    Stick stick_{};
    uint64_t last_=0;
    uint8_t buttons_=0;
    bool neutral_=false;
    CppStatus status_=CppStatus::Searching;
};
const char* deviceModeName(DeviceMode);
const char* cppStatusName(CppStatus);
} // namespace ds::app
