#include "engine/platform/audio_3ds.h"
#include "gameplay/progression/dialogue_voice.h"
#include <cassert>
#include <cstring>
#include <limits>
#include <unistd.h>

int main(int argc, char** argv) {
    using namespace ds;
    char path[]="/tmp/ds-voice-test-XXXXXX";
    const int fd=mkstemp(path);assert(fd>=0);
    const uint8_t bytes[24]={0x11,0,0,0,0,0,0,0,0x22,0,0,0,0,0,0,0,0x33,0,0,0,0,0,0,0};
    assert(write(fd,bytes,sizeof(bytes))==sizeof(bytes));close(fd);
    dsf::AmbienceInfo info{};info.block_frames=1;
    dsf::AmbientStream streams[2]{};
    streams[0].samples=19;streams[0].block_count=2;
    streams[1].samples=7;streams[1].block_count=1;streams[1].offset=16;streams[1].first_context=2;
    for(auto& s:streams) {s.channels=1;s.rate=22050;}
    dsf::AmbientContext contexts[3]{};
    dsf::AmbientEmitter emitters[2]{};
    emitters[0].sound_id=37000000;emitters[1].sound_id=17000000;emitters[1].stream=1;
    for(auto& e:emitters)e.volume=.582103f;
    AmbienceData data{};data.info=&info;data.streams=streams;data.stream_count=2;
    data.emitters=emitters;data.emitter_count=2;data.contexts=contexts;data.context_count=3;strcpy(data.path,path);
    Ndsp3dsStreamer backend;gameplay::DialogueVoice voice;
    assert(!backend.init(nullptr) && backend.initError()==Ndsp3dsStreamer::InitError::Contract);
    auto absent=data;strcpy(absent.path,"/missing-trade-audio/bank.dsb");
    assert(!backend.init(&absent,20,1) && backend.initError()==Ndsp3dsStreamer::InitError::File);
    assert(fakeaudio::refs==0 && fakeaudio::bytes==0);
    assert(!voice.init(nullptr,&data));assert(backend.init(&data,20,1));
    auto oversized=data;oversized.emitter_count=oversized.stream_count=gameplay::DialogueVoice::kMaxVoices+1;
    assert(!voice.init(&backend,&oversized));
    emitters[0].volume=std::numeric_limits<float>::quiet_NaN();assert(!voice.init(&backend,&data));
    emitters[0].volume=.582103f;
    emitters[1].sound_id=emitters[0].sound_id;assert(!voice.init(&backend,&data));emitters[1].sound_id=17000000;
    assert(voice.init(&backend,&data));assert(!voice.play(999) && voice.missing()==1);
    fakeaudio::auto_complete=false;fakeaudio::clocked=true;
    assert(voice.play(37000000));
    for(int i=0;i<2000 && fakeaudio::queued.size()<2;++i) {voice.update();usleep(1000);}
    assert(fakeaudio::queued.size()==2 && backend.active(0));
    assert(fakeaudio::queued[0].samples==14 && fakeaudio::queued[1].samples==5);
    assert(fakeaudio::queued[0].first==0x11 && fakeaudio::queued[1].first==0x22);
    fakeaudio::advance(18);voice.update();assert(voice.voice()==37000000); // final sample still DSP-owned
    fakeaudio::advance(1);voice.update();assert(voice.voice()==0 && !backend.active(0) && voice.finished()==1);
    for(int i=0;i<10;++i)voice.update();
    assert(fakeaudio::queued.size()==2 && backend.underruns()==0); // EOF cannot loop or starve
    assert(voice.play(17000000));
    for(int i=0;i<2000 && fakeaudio::queued.size()<3;++i) {voice.update();usleep(1000);}
    assert(fakeaudio::queued.back().samples==7 && fakeaudio::queued.back().first==0x33);
    assert(voice.play(0));assert(!backend.active(0) && fakeaudio::pending.empty()); // silent source prompt cancels
    // Rapid advance/cancel while a read may still own a buffer. Stale generations never replay.
    for(int i=0;i<40;++i) {assert(voice.play(37000000));voice.update();voice.stop();}
    assert(voice.play(17000000));
    const auto begin=fakeaudio::queued.size();
    for(int i=0;i<2000 && fakeaudio::queued.size()==begin;++i) {voice.update();usleep(1000);}
    assert(fakeaudio::queued.size()==begin+1 && fakeaudio::queued.back().first==0x33);
    fakeaudio::completeAll();voice.update();assert(!voice.voice());
    voice.shutdown();backend.shutdown();assert(backend.workerJoined());
    assert(fakeaudio::refs==0 && fakeaudio::bytes==0 && fakeaudio::pending.empty());
    for(int c=0;c<24;++c)if(c!=20 && c!=21)assert(fakeaudio::touched[c]==0);
    // Cache and read failures terminate finite playback without a loop, leak or fake submission.
    assert(backend.init(&data,20,1));assert(voice.init(&backend,&data));
    fakeaudio::fail_flush=true;assert(voice.play(17000000));
    for(int i=0;i<2000 && voice.voice();++i) {voice.update();usleep(1000);}
    assert(!voice.voice() && backend.cacheFailures()==1);
    // Reopen after truncation: an existing stdio read buffer legitimately retains old bytes.
    voice.shutdown();backend.shutdown();assert(truncate(path,0)==0);
    assert(backend.init(&data,20,1));assert(voice.init(&backend,&data));assert(voice.play(17000000));
    for(int i=0;i<2000 && voice.voice();++i) {voice.update();usleep(1000);}
    assert(!voice.voice() && backend.readFailures()==1);
    voice.shutdown();backend.shutdown();assert(fakeaudio::refs==0 && fakeaudio::bytes==0);
    unlink(path);
    if(argc>1) {
        AmbienceData real{};assert(loadAmbience(argv[1],&real)==LoadError::None);
        assert(real.emitter_count>0 && real.emitter_count<=gameplay::DialogueVoice::kMaxVoices && backend.init(&real,20,1) && voice.init(&backend,&real));
        fakeaudio::auto_complete=true;
        for(uint32_t i=0;i<real.emitter_count;++i) {
            assert(voice.play(real.emitters[i].sound_id));
            for(unsigned tick=0;tick<10000 && voice.voice();++tick){voice.update();usleep(1000);}
            assert(!voice.voice());
        }
        assert(voice.starts()==real.emitter_count && voice.finished()==real.emitter_count && !voice.failures() && !voice.missing());
        assert(!backend.readFailures() && !backend.cacheFailures());
        printf("real finite voice bank: %u lines finished, %u blocks, linear buffers %zu B, metadata %u B\n",
               voice.finished(),backend.readBlocks(),fakeaudio::bytes,real.meta_size);
        voice.shutdown();backend.shutdown();freeAmbience(&real);
        assert(fakeaudio::refs==0 && fakeaudio::bytes==0);
    }
    puts("dialogue voice PASS: finite DSP drain, partial blocks, EOF, cancel, stale generations, read/cache failure, ownership");
}
