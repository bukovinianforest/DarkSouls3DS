#include "app/input_devices.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <initializer_list>
#include <limits>
using namespace ds::app;
int main(){
 CppCalibration c;uint8_t cal[261]={0x11,0,0,0,1};
 // invalid first replicated record, valid second with non-default center/scales.
 auto* d=cal+21;d[1]=0xd0;d[2]=0x47;d[3]=0x83;float x=8,y=4;
 std::memcpy(d+4,&x,4);std::memcpy(d+8,&y,4);d[15]=cppCrc(d,15);
 assert(cppCalibration(cal,sizeof(cal),0,&c));assert(c.x==2000&&c.y==2100);
 assert(!cppCalibration(cal,260,0,&c));assert(!cppCalibration(cal,sizeof(cal),16,&c));
 CppSample s;uint8_t raw[6]={0x10,0xd0,0x47,0x83,0xff,0};
 assert(cppSample(raw,6,&s)&&s.buttons==0);auto stick=calibratedCpp(s,c);assert(stick.x==0&&stick.y==0);
 raw[4]=0x1f;assert(cppSample(raw,6,&s)&&s.buttons==7);assert(!cppSample(raw,5,&s));
 auto full=cameraStick(156,0);assert(full.x==1&&full.y==0);assert(cameraStick(0,-156).y==-1);
 assert(cameraStick(12,0).x==0);auto diag=cameraStick(156,156);assert(std::fabs(diag.x*diag.x+diag.y*diag.y-1)<1e-5);
 assert(cameraStick(std::numeric_limits<float>::quiet_NaN(),0).x==0);
 // Movement: radial deadzone 20, full tilt from 140 in every direction (diagonals and worn pads).
 assert(moveStick(20,0).x==0&&moveStick(-14,14).y==0);
 assert(moveStick(140,0).x==1&&moveStick(0,-150).y==-1);
 {auto d=moveStick(100,100);assert(std::fabs(d.x*d.x+d.y*d.y-1)<1e-5f&&std::fabs(d.x-d.y)<1e-6f);}
 {auto d=moveStick(70,0);assert(std::fabs(d.x-.5f)<1e-6f&&d.y==0);}
 {auto d=moveStick(-98,98);assert(std::sqrt(d.x*d.x+d.y*d.y)>.98f);} // radius 138.6: dash threshold reached
 // Remastered layout: X locks on, Y uses the item, the D-pad changes what the hands hold, ZR is the heavy attack.
 {
  constexpr uint32_t A=1,B=2,DR=16,DL=32,DU=64,DD=128,R=256,L=512,X=1024,Y=2048,ZL=1<<14,ZR=1<<15;
  assert(remasteredButtons(X)==DU&&remasteredButtons(Y)==DD&&remasteredButtons(DD)==X);
  assert(remasteredButtons(DU)==kActSpell&&remasteredButtons(DL)==kActLeftHand&&remasteredButtons(DR)==kActRightHand);
  assert(remasteredButtons(A)==B&&remasteredButtons(B)==A);
  for(uint32_t same:{R,L,ZL,ZR,4u,8u,1u<<20})assert(remasteredButtons(same)==same);
  assert(remasteredButtons(X|ZR|DL)==(DU|ZR|kActLeftHand));
  using C=ControlLayout;
  assert(remasteredControls(C::Auto,true)&&!remasteredControls(C::Auto,false));
  assert(remasteredControls(C::Remastered,false)&&!remasteredControls(C::Classic,true));
 }
 auto axes=orbitAxes({.5f,-.25f},1,false);assert(axes.x==-.5f&&axes.y==-.25f);
 assert(orbitAxes({},1,false).x==1);assert(orbitAxes({1,1},1,true).x==0);
 // Same calibrated input is integrated once per frame, never per IR packet.
 for(unsigned hz:{30u,60u}){float yaw=0;for(unsigned i=0;i<hz;++i)yaw+=axes.x*2*(1.f/hz);assert(std::fabs(yaw+1)<.00001f);}
 // Wire: magic/network/length/CRC and wrapped data, no invented wire sequence.
 uint8_t packet[10]={0xa5,9,6,0x10,0,0,0,0xff,0,0};packet[9]=cppCrc(packet,9);
 uint8_t ring[20]={},out[261];size_t n=77;
 for(unsigned i=0;i<10;++i)ring[(17+i)%20]=packet[i];
 assert(cppPacket(ring,20,17,10,9,out,sizeof(out),&n)&&n==6);assert(cppSample(out,n,&s)&&s.x==0&&s.y==0);
 assert(!cppPacket(ring,20,20,10,9,out,sizeof(out),&n));assert(!cppPacket(ring,20,17,21,9,out,sizeof(out),&n));
 assert(!cppPacket(ring,20,17,10,8,out,sizeof(out),&n));ring[17]^=1;assert(!cppPacket(ring,20,17,10,9,out,sizeof(out),&n));ring[17]^=1;
 for(unsigned offset=0;offset<20;++offset)for(unsigned length=0;length<24;++length){size_t z=0;cppPacket(ring,20,offset,length,9,out,sizeof(out),&z);}
 CppInputState state;state.connected(100);assert(state.calibration(cal,sizeof(cal)));
 raw[4]=0xff;assert(state.sample(raw,6,110)&&state.active());assert(!state.expire(360));assert(state.expire(361)&&!state.active());
 state.connected(400);assert(!state.sample(raw,6,410));assert(state.calibration(cal,sizeof(cal)));
 raw[4]=0x7f;assert(state.sample(raw,6,420)&&!state.buttons());raw[4]=0xff;state.sample(raw,6,430);raw[4]=0x7f;state.sample(raw,6,440);assert(state.buttons()==4);
 InputEdges edge;edge.update(0,0,{});constexpr uint32_t R=1<<8,B=1<<1;
 assert(edge.update(R,0,{}).down==R);assert(edge.update(R,R,{}).down==0);
 auto e=edge.update(0,R,{});assert(e.held==R&&!e.up&&!e.down);e=edge.update(0,0,{});assert(e.up==R);
 edge.update(R,R,{});e=edge.update(R,0,{});assert(e.held==R&&!e.up);edge.update(0,0,{});
 edge.update(B,0,{});edge.barrier();e=edge.update(B,R,{1,0});assert(!e.held&&!e.down&&!e.up&&!e.camera.x);
 e=edge.update(0,0,{1,0});assert(!e.up&&!e.camera.x);edge.update(0,0,{});assert(edge.update(0,0,{1,0}).camera.x==1);
 assert(edge.update(B,0,{}).down==B);assert(!edge.update(B,0,{}).down);
 std::puts("input parser/policy: PASS; synthetic packets are not physical CPP evidence");
}
