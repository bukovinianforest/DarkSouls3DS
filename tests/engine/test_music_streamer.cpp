#include "engine/platform/audio_3ds.h"
#include "gameplay/boss/boss_music.h"
#include <cassert>
#include <cstring>
#include <limits>
#include <unistd.h>

int main() {
 using namespace ds;
 char path[]="/tmp/ds-music-test-XXXXXX";
 int fd=mkstemp(path); assert(fd>=0);
 const uint8_t bytes[48]={0x11,0,0,0,0,0,0,0,0x11,0,0,0,0,0,0,0,
                         0x22,0,0,0,0,0,0,0,0x22,0,0,0,0,0,0,0,
                         0x33,0,0,0,0,0,0,0,0x33,0,0,0,0,0,0,0};
 assert(write(fd,bytes,sizeof(bytes))==sizeof(bytes));close(fd);
 dsf::AmbienceInfo info{};info.block_frames=1;
 dsf::AmbientStream st[2]{};
 st[0].samples=7;st[0].block_count=1;
 st[1].samples=19;st[1].block_count=2;st[1].offset=16;st[1].first_context=2;
 for(auto& s:st) {s.channels=2;s.rate=22050;}
 dsf::AmbientContext cx[6]{};
 dsf::AmbientEmitter em{};em.sound_id=180100001;em.volume=.469894f;
 AmbienceData data;data.info=&info;data.streams=st;data.stream_count=2;
 data.emitters=&em;data.emitter_count=1;data.contexts=cx;data.context_count=6;
 strcpy(data.path,path);
 Ndsp3dsStreamer backend;
 assert(!backend.init(&data,15,1) && !backend.init(&data,23,1) && !backend.init(&data,22,2));
 assert(backend.init(&data,22,1));assert(backend.slotCount()==1);
 assert(!backend.start(1,0,0) && !backend.startIntroLoop(0,0,2));
 st[1].rate=44100;assert(!backend.startIntroLoop(0,0,1));st[1].rate=22050;
 st[1].coefs[0][0]=2;assert(!backend.startIntroLoop(0,0,1));st[1].coefs[0][0]=0;
 gameplay::BossMusic music;assert(music.init(&backend,data));
 music.update(false,true);assert(music.starts()==0);
 for(int i=0;i<2000 && fakeaudio::queued.size()<10;i++) {music.update(true,true);usleep(1000);}
 assert(music.starts()==1 && music.failures()==0 && fakeaudio::queued.size()>=10);
 // intro=7 samples once; loop=14+5 samples, repeated, stereo halves on 22/23.
 for(size_t i=0;i<10;++i) {
  auto& b=fakeaudio::queued[i];assert(b.channel==22+int(i%2));
  const int block=i/2;const int expect=block==0?7:(block%2==1?14:5);
  assert(b.samples==unsigned(expect));assert(b.first==(block==0?0x11:(block%2==1?0x22:0x33)));
 }
 // Source gain is preserved; dialogue attenuation changes only music mixing, not playback.
 const auto queued=fakeaudio::queued.size();
 assert(music.gainScale()==1 && fake_channel_mix[22][0]==em.volume && fake_channel_mix[23][1]==em.volume);
 for(float dt:{1.f/60,1.f/30,1.f/20}) {
  music.setDialogueActive(false,1);
  float elapsed=0;
  while(elapsed<.12f-1e-6f) {
   const float step=std::fmin(dt,.12f-elapsed);music.setDialogueActive(true,step);elapsed+=step;
  }
  assert(std::fabs(music.gainScale()-.35f)<1e-6f);
  assert(std::fabs(fake_channel_mix[22][0]-em.volume*.35f)<1e-6f);
  assert(std::fabs(fake_channel_mix[23][1]-em.volume*.35f)<1e-6f);
  elapsed=0;
  while(elapsed<.5f-1e-6f) {
   const float step=std::fmin(dt,.5f-elapsed);music.setDialogueActive(false,step);elapsed+=step;
  }
  assert(std::fabs(music.gainScale()-1)<1e-6f);
 }
 music.setDialogueActive(true,.06f);assert(std::fabs(music.gainScale()-.675f)<1e-6f);
 assert(!music.setDialogueActive(true,0) && !music.setDialogueActive(true,-1));
 assert(!music.setDialogueActive(true,std::numeric_limits<float>::quiet_NaN()));
 assert(!music.setDialogueActive(true,std::numeric_limits<float>::infinity()));
 assert(std::fabs(music.gainScale()-.675f)<1e-6f);
 music.setDialogueActive(true,10);assert(music.gainScale()==.35f); // Stall clamps, no overshoot.
 music.setDialogueActive(true,10);assert(music.gainScale()==.35f);
 assert(fakeaudio::queued.size()==queued && music.starts()==1); // No loop seek, read or restart.
 music.update(true,false);assert(!music.playing() && music.stops()==1);
 music.update(false,false);assert(music.stops()==1);
 music.update(true,true);assert(music.starts()==2);
 assert(std::fabs(fake_channel_mix[22][0]-em.volume*.35f)<1e-6f); // Restart retains current mix.
 music.setDialogueActive(false,.5f);assert(music.gainScale()==1);
 music.update(false,true);assert(music.stops()==2);
 music.shutdown();backend.shutdown();
 assert(music.gainScale()==1);
 assert(fakeaudio::refs==0 && fakeaudio::bytes==0);
 for(int c=0;c<22;c++)assert(fakeaudio::touched[c]==0);
 // Partial init/shutdown; generation cancellation on repeated start/stop; preserve ambient default.
 fake3ds::fail_thread_create=true;assert(!backend.init(&data,22,1));fake3ds::fail_thread_create=false;
 assert(fakeaudio::refs==0 && fakeaudio::bytes==0);
 assert(backend.init(&data));assert(backend.slotCount()==3);
 for(int i=0;i<20;++i) {assert(backend.startIntroLoop(0,0,1));backend.pump();backend.stop(0);}
 backend.shutdown();assert(fakeaudio::refs==0 && fakeaudio::bytes==0);
 unlink(path);
 puts("music streamer: source-length intro/loop, lifecycle, channel isolation PASS (host DSP recorder)");
}
