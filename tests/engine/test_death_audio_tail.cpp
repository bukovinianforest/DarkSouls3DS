#include "runtime/finite_audio.h"
#include "runtime/player_death.h"
#include <cassert>
#include <cstdio>
#include <unistd.h>
using namespace ds;
static void ready(runtime::FiniteAudio& a) {
    for(int i=0;i<3000;++i){a.update();if(fakeaudio::pending.size()>=2)return;usleep(1000);}
    assert(false);
}
int main(int argc,char**argv) {
    assert(argc==3);fakeaudio::auto_complete=false;fakeaudio::clocked=true;
    runtime::FiniteAudio a;runtime::DeathPresentation banner;
    assert(!a.bind("/absent/death.dsb"));assert(!a.initialized());
    assert(a.bind(argv[1]));const auto bytes=fakeaudio::bytes;assert(bytes==49152);
    banner.begin(false);assert(banner.requestSound(0));assert(a.playDeath());
    for(int i=0;i<100;++i)assert(!banner.requestSound(.1f*i));
    ready(a);unsigned samples=0;
    // Real mono DSE death stream: 84096 samples at 22050Hz. Respawn clears
    // the overlay at 3.1s. Its dialogue cleanup must leave the channel alive.
    while(samples<69000){a.update();fakeaudio::advance(700);samples+=700;usleep(1000);}
    banner.clear();a.stop();assert(!banner.active && a.deathPlaying());
    assert(a.starts()==1 && a.stops()==0 && fakeaudio::bytes==bytes);
    // Old map can be destroyed now. Rebind retains its self-owned metadata
    // until the last DSP sample; a queued new-map line can also be cancelled.
    a.detachMap();assert(a.deathPlaying());assert(a.bind(argv[2]));
    assert(a.play(34000000));a.stop();assert(a.deathPlaying());
    for(int i=0;i<4000 && a.deathPlaying();++i){a.update();fakeaudio::advance(700);usleep(1000);}
    assert(!a.deathPlaying() && a.initialized() && !a.voice());
    unsigned total=0;for(const auto& q:fakeaudio::queued)total+=q.samples;
    assert(total==84096);assert(fakeaudio::bytes==bytes && !a.streamer.readFailures() && !a.streamer.cacheFailures());
    // Merchant skip/close/map unload still cancel immediately. No queued line
    // survives close. New deaths replace a single stream, never add channels.
    assert(a.play(34000000));ready(a);a.stop();assert(!a.voice() && fakeaudio::pending.empty());
    assert(a.playDeath());ready(a);assert(a.playDeath());assert(fakeaudio::bytes==bytes);
    ready(a);a.shutdown();a.shutdown();assert(!a.initialized() && !a.deathPlaying());
    assert(fakeaudio::bytes==0 && fakeaudio::refs==0 && fakeaudio::pending.empty());
    assert(a.bind(argv[1]));assert(a.playDeath());fakeaudio::fail_flush=true;
    for(int i=0;i<3000 && a.deathPlaying();++i){a.update();fakeaudio::advance(700);usleep(1000);}
    assert(!a.deathPlaying() && a.streamer.cacheFailures()>0);a.shutdown();
    assert(fakeaudio::bytes==0 && fakeaudio::refs==0);
    puts("death tail PASS: request receipt, respawn, full84096samples, map rebind, merchant close, replacement, EOF/error/shutdown ownership");
}
