#pragma once
#include "../fake_3ds/3ds.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <vector>
using u8 = uint8_t;
using u16 = uint16_t;
#define R_FAILED(x) ((x) < 0)
#define U64_MAX UINT64_MAX
struct ndspAdpcmData { u16 index; int16_t history0, history1; };
struct ndspWaveBuf { u8* data_adpcm; u32 nsamples; ndspAdpcmData* adpcm_data; u32 offset; bool looping; u8 status; };
enum { NDSP_WBUF_FREE, NDSP_WBUF_QUEUED, NDSP_WBUF_PLAYING, NDSP_WBUF_DONE };
enum { NDSP_OUTPUT_STEREO, NDSP_INTERP_LINEAR, NDSP_FORMAT_MONO_ADPCM };
namespace fakeaudio {
inline int refs = 0;
inline size_t bytes = 0;
inline int touched[24] = {};
struct Played { int channel; uint32_t samples; uint8_t first; };
inline std::vector<Played> queued;
inline bool auto_complete=true, playing=true;
inline std::atomic<bool> fail_flush{false};
struct Pending { int channel; ndspWaveBuf* wave; uint32_t progress=0; };
inline std::vector<Pending> pending;
inline bool clocked=false;
inline u32 frames=0;  // ndspGetFrameCount(): advanced by advance() or by a test
// timed_frames: ndspGetFrameCount() also advances with wall time, one sound frame per ~4.9 ms.
inline bool timed_frames=false;
inline std::chrono::steady_clock::time_point frame_epoch=std::chrono::steady_clock::now();
inline u32 frameNow() {
 if(!timed_frames)return frames;
 const auto elapsed=std::chrono::steady_clock::now()-frame_epoch;
 const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
 return frames+u32(ns/4888000);
}
// libctru's ndspChnWaveBufClear only queues the clear (and reports the channel idle at once); the DSP
// keeps decoding the cleared buffer until it applies the clear in a later sound frame. Each cleared
// queued buffer is "read" until frameNow() reaches `until`; linearFree of a block still being read
// counts read_after_free.
struct Reading { const u8* data=nullptr; u32 until=0; };
inline Reading dsp_reading[24];
inline u32 clear_latency_frames=2, read_after_free=0;
inline void advance(uint32_t samples) {
 ++frames;
 for(int ch=0;ch<24;++ch) {
  auto left=samples;
  while(left) {
   auto i=pending.begin();while(i!=pending.end() && i->channel!=ch)++i;
   if(i==pending.end())break;
   const auto remaining=i->wave->nsamples-i->progress;
   if(left<remaining){i->progress+=left;break;}
   left-=remaining;i->wave->status=NDSP_WBUF_DONE;pending.erase(i);
  }
 }
}
inline void completeAll() { for(auto p:pending)p.wave->status=NDSP_WBUF_DONE; pending.clear(); }
inline void touch(int c) { assert(c >= 0 && c < 24); ++touched[c]; }
}
inline Result ndspInit() { ++fakeaudio::refs; return 0; }
inline void ndspExit() { --fakeaudio::refs; }
inline void ndspSetOutputMode(int) {}
inline void ndspChnReset(int c) { fakeaudio::touch(c); }
inline void ndspChnSetInterp(int c, int) { fakeaudio::touch(c); }
inline void ndspChnSetFormat(int c, int) { fakeaudio::touch(c); }
inline void ndspChnSetRate(int c, float) { fakeaudio::touch(c); }
inline void ndspChnSetAdpcmCoefs(int c, u16*) { fakeaudio::touch(c); }
inline float fake_channel_mix[24][12] = {};
inline void ndspChnSetMix(int c, const float* mix) {
    fakeaudio::touch(c); std::memcpy(fake_channel_mix[c], mix, sizeof(fake_channel_mix[c]));
}
inline void ndspChnWaveBufClear(int c) {
 fakeaudio::touch(c);
 auto& p=fakeaudio::pending;
 for(auto i=p.begin();i!=p.end();) {
  if(i->channel==c) {
   fakeaudio::dsp_reading[c]={i->wave->data_adpcm,fakeaudio::frameNow()+fakeaudio::clear_latency_frames};
   i->wave->status=NDSP_WBUF_DONE;i=p.erase(i);
  } else ++i;
 }
}
inline void ndspChnWaveBufAdd(int c, ndspWaveBuf* b) {
 fakeaudio::touch(c); fakeaudio::queued.push_back({c, b->nsamples, *b->data_adpcm});
 b->status=fakeaudio::auto_complete?NDSP_WBUF_DONE:NDSP_WBUF_QUEUED;
 if(!fakeaudio::auto_complete)fakeaudio::pending.push_back({c,b});
}
inline u32 ndspChnGetSamplePos(int) { return 0; }
inline u32 ndspGetFrameCount() { return fakeaudio::frameNow(); }
inline bool ndspChnIsPlaying(int c) {
 if(fakeaudio::clocked){for(auto p:fakeaudio::pending)if(p.channel==c)return true;return false;}
 return fakeaudio::playing;
}
inline void* linearAlloc(size_t n) { auto p=static_cast<size_t*>(malloc(n+sizeof(size_t))); if(!p)return nullptr; *p=n; fakeaudio::bytes+=n; return p+1; }
inline void linearFree(void* p) {
 if(!p)return;
 auto q=static_cast<size_t*>(p)-1;
 const u8* lo=static_cast<const u8*>(p);const u8* hi=lo+*q;
 for(auto& r:fakeaudio::dsp_reading)
  if(r.data && r.data>=lo && r.data<hi) {
   if(fakeaudio::frameNow()<r.until)++fakeaudio::read_after_free;
   r=fakeaudio::Reading();
  }
 fakeaudio::bytes-=*q;free(q);
}
// No test of these suites opens a streamed bank: alignment is not kept.
inline void* linearMemAlign(size_t n, size_t) { return linearAlloc(n); }
inline Result GSPGPU_FlushDataCache(const void*, size_t) { return 0; }
inline Result DSP_FlushDataCache(const void*, size_t) { return fakeaudio::fail_flush.exchange(false)?-1:0; }
