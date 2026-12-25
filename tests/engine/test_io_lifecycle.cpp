#include "engine/platform/audio_3ds.h"
#include "engine/platform/blob_reader_3ds.h"
#include "engine/platform/async_writer_3ds.h"
#include "engine/platform/io_trace.h"
#include "gameplay/progression/save_worker_3ds.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <mutex>
#include <vector>
#include <fcntl.h>
#include <unistd.h>
using namespace ds;
namespace {
int checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);}}while(0)
std::atomic<bool> fail_read{false},hold_read{false},read_entered{false},hold_write{false},write_entered{false};
std::atomic<int> write_fault{0};
// Explicit synthetic storage model. This mutex is NOT an application runtime lock.
std::mutex model_bus;
std::atomic<bool> model_enabled{false};
std::atomic<int> model_write_ms{0};
template<class F> void until(F f) {
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
 while(!f()) {if(std::chrono::steady_clock::now()>deadline)throw std::runtime_error("bounded test wait expired");
  std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
uint64_t micros(){return uint64_t(double(svcGetSystemTick())*1e6/double(SYSCLOCK_ARM11));}
struct Fixture {
 std::string path;dsf::AmbienceInfo info{};dsf::AmbientStream stream{};dsf::AmbientContext context{};AmbienceData data;
 Fixture(){char name[]="/tmp/ds-io-XXXXXX";const int fd=mkstemp(name);if(fd<0)throw std::runtime_error("mkstemp");path=name;
  const uint8_t bytes[8]={0x11};if(::write(fd,bytes,8)!=8)throw std::runtime_error("fixture write");close(fd);
  info.block_frames=1;stream.samples=14;stream.block_count=1;stream.channels=1;stream.rate=22050;
  data.info=&info;data.streams=&stream;data.stream_count=1;data.contexts=&context;data.context_count=1;
  std::strcpy(data.path,path.c_str());}
 ~Fixture(){unlink(path.c_str());}
};
void regressionInitialReadFailure(Fixture& f) {
 fakeaudio::auto_complete=false;Ndsp3dsStreamer a;CHECK(a.init(&f.data,22,1));CHECK(a.start(0,0,0));
 fail_read=true;a.pump();until([&]{a.pump();return a.readFailures()>0;});
 CHECK(a.underruns()==0); // no successful DSP submission means no playback underrun
 a.stop(0);a.shutdown();CHECK(fakeaudio::bytes==0 && fakeaudio::refs==0);
}
void regressionReaderRestart(Fixture& f) {
 ThreadedBlobReader reader;CHECK(reader.start(f.path.c_str()));reader.stop();CHECK(reader.start(f.path.c_str()));
 SceneData scene{};dsf::Cell cell{};cell.blob_size[0]=8;scene.cells=&cell;uint8_t dst[8]{};
 CHECK(reader.submit(&scene,0,0,dst,false));int result=0;
 for(int i=0;i<200 && !result;++i){std::this_thread::sleep_for(std::chrono::milliseconds(1));result=reader.poll();}
 CHECK(result!=0); // invalid synthetic blob must complete with failure, never remain Busy
 reader.stop();
}
void readerFileJobs(Fixture& f) {
 ThreadedBlobReader reader;CHECK(reader.start(f.path.c_str()));
 const auto finish=[&]{int result=0;until([&]{result=reader.poll();return result!=0;});return result;};
 uint8_t dst[16]{};TextureRead read;read.path=f.path.c_str();read.buffer=dst;read.capacity=sizeof(dst);
 CHECK(reader.submitFile(read));CHECK(!reader.submitFile(read));CHECK(finish()==1); // one job at a time
 CHECK(reader.fileBytes()==8 && !reader.fileUsedFallback() && dst[0]==0x11);
 // Missing first path: the fallback is read and reported.
 std::memset(dst,0,sizeof(dst));read.path="/nonexistent/ds-io-variant";read.fallback=f.path.c_str();
 CHECK(reader.submitFile(read));CHECK(finish()==1);CHECK(reader.fileBytes()==8 && reader.fileUsedFallback() && dst[0]==0x11);
 // Neither path, a file larger than the buffer, and a failed read all fail without writing past it.
 read.fallback="/nonexistent/ds-io-base";CHECK(reader.submitFile(read));CHECK(finish()==-1);CHECK(reader.fileBytes()==0);
 uint8_t small[9]={};small[4]=0x5a;read.path=f.path.c_str();read.fallback=nullptr;read.buffer=small;read.capacity=4;
 CHECK(reader.submitFile(read));CHECK(finish()==-1);CHECK(reader.fileBytes()==0 && small[4]==0x5a);
 read.buffer=dst;read.capacity=sizeof(dst);fail_read=true;CHECK(reader.submitFile(read));CHECK(finish()==-1);
 // A blob job after a file job is a blob job again; wait() covers a file job too.
 SceneData scene{};dsf::Cell cell{};cell.blob_size[0]=8;scene.cells=&cell;
 CHECK(reader.submit(&scene,0,0,dst,false));CHECK(finish()!=0);
 CHECK(reader.submitFile(read));reader.wait();CHECK(reader.poll()==1);
 const auto stats=reader.fileStats();CHECK(stats.reads==6 && stats.failed==3);
 reader.stop();
}
#ifndef DS_M62_BASELINE
void audioLifecycle(Fixture& f) {
 Ndsp3dsStreamer a;CHECK(a.init(&f.data,22,1));CHECK(a.start(0,0,0));
 read_entered=false;hold_read=true;a.pump();until([]{return read_entered.load();});
 const size_t owned=fakeaudio::bytes;CHECK(owned>0);
 CHECK(!a.stopWorker(1000000));CHECK(!a.workerJoined());CHECK(a.lastJoinResult()!=0);
 CHECK(fakeaudio::bytes==owned); // timed-out join cannot free a worker-owned buffer
 hold_read=false;CHECK(a.stopWorker(1000000000));CHECK(a.workerJoined());a.shutdown();a.shutdown();
 CHECK(fakeaudio::bytes==0 && fakeaudio::refs==0);
 fake3ds::fail_thread_create=true;CHECK(!a.init(&f.data,22,1));fake3ds::fail_thread_create=false;
 CHECK(fakeaudio::bytes==0 && fakeaudio::refs==0);
 for(int i=0;i<12;++i){CHECK(a.init(&f.data,22,1));CHECK(a.start(0,0,0));a.pump();a.stop(0);a.shutdown();CHECK(a.workerJoined());}
 CHECK(fakeaudio::bytes==0 && fakeaudio::refs==0);
 // An actual queued buffer is required before a depletion observation.
 CHECK(a.init(&f.data,22,1));CHECK(a.start(0,0,0));
 until([&]{a.pump();return a.playbackStats().submitted>=3;});
 read_entered=false;hold_read=true;fakeaudio::completeAll();fakeaudio::playing=false;a.pump();
 CHECK(a.underruns()==1);CHECK(a.playbackStats().depleted_not_playing==1);
 until([]{return read_entered.load();});std::this_thread::sleep_for(std::chrono::milliseconds(12));
 const float starved=a.starvedMs();CHECK(starved>=10);a.stop(0);const float stopped=a.starvedMs();
 Ndsp3dsStreamer::DepletionEvent event;CHECK(a.depletionEvent(0,&event));
 CHECK(event.serial==1 && event.end_reason==2 && event.end_ms-event.start_ms>=10 && !event.dsp_playing);
 std::this_thread::sleep_for(std::chrono::milliseconds(12));CHECK(a.starvedMs()==stopped);
 hold_read=false;a.shutdown();fakeaudio::playing=true;
 CHECK(fakeaudio::bytes==0 && fakeaudio::refs==0);
 // Refills close intervals; bounded playback tails explicitly overwrite old samples.
 CHECK(a.init(&f.data,22,1));CHECK(a.start(0,0,0));
 until([&]{a.pump();return a.playbackStats().submitted>=3;});
 for(unsigned k=0;k<9;++k) {
  fakeaudio::completeAll();a.pump();
  until([&]{a.pump();return a.playbackStats().submitted>=3*(k+2);});
 }
 CHECK(a.underruns()==9);
 for(unsigned j=0;j<a.kDepletionEvents;++j) {
  CHECK(a.depletionEvent(j,&event));CHECK(event.serial>=2 && event.serial<=9 && event.end_reason==1);
 }
 a.shutdown();
 // EOF/short read is a failure, not a decoder crash, and never submits incomplete ADPCM.
 auto samples=f.stream.samples;auto blocks=f.info.block_frames;
 f.info.block_frames=2;f.stream.samples=28;
 CHECK(a.init(&f.data,22,1));CHECK(a.start(0,0,0));until([&]{a.pump();return a.readFailures()>0;});
 CHECK(a.playbackStats().submitted==0 && a.underruns()==0);a.shutdown();
 f.stream.samples=samples;f.info.block_frames=blocks;
 // A successful SD read with a failed cache service must never queue stale ADPCM.
 CHECK(a.init(&f.data,22,1));CHECK(a.start(0,0,0));fakeaudio::fail_flush=true;
 until([&]{a.pump();return a.cacheFailures()>0;});
 CHECK(a.readFailures()==0 && a.lastCacheError()==-1);
 CHECK(a.playbackStats().submitted==0 && a.underruns()==0);a.shutdown();
 Ndsp3dsBackend sfx;CHECK(sfx.init());SoundBankData bank{};uint8_t sample[8]{};
 bank.adpcm=sample;bank.adpcm_size=sizeof(sample);fakeaudio::fail_flush=true;
 CHECK(!sfx.upload(bank));CHECK(sfx.uploadedBytes()==0);sfx.shutdown();
 CHECK(fakeaudio::bytes==0 && fakeaudio::refs==0);
}
void readerLifecycle(Fixture& f) {
 ThreadedBlobReader r;CHECK(r.start(f.path.c_str()));CHECK(!r.start(f.path.c_str()));
 SceneData scene{};dsf::Cell cell{};cell.blob_size[0]=8;scene.cells=&cell;uint8_t dst[8]{};
 read_entered=false;hold_read=true;CHECK(r.submit(&scene,0,0,dst,false));until([]{return read_entered.load();});
 CHECK(!r.stopWorker(1000000));CHECK(!r.workerJoined());hold_read=false;
 CHECK(r.stopWorker(1000000000));r.stop();r.stop();CHECK(r.workerJoined());
 for(int i=0;i<12;++i){CHECK(r.start(f.path.c_str()));r.stop();CHECK(r.workerJoined());}
}
void saveLifecycle(Fixture& f) {
 using namespace ds::gameplay;const std::string path=f.path+"-save";
 AsylumSaveData data;ProgressionState state;state.newGame();state.addSouls(1234);data.progression=state.snapshot();
 ProgressionSaveWorker s;CHECK(s.start(path.c_str()));
 write_entered=false;hold_write=true;CHECK(s.submit(data,1));until([]{return write_entered.load();});
 CHECK(!s.stop(1000000));CHECK(s.writtenRevision()==0);hold_write=false;CHECK(s.stop(1000000000));
 AsylumSaveData stored;CHECK(AsylumSaveCodec::loadPrimaryFile(path.c_str(),&stored));CHECK(stored.progression.souls==1234);
 CHECK(s.failures()==0 && s.writtenRevision()==1);CHECK(s.stop());
 CHECK(IoTrace::stats(kIoSave,kIoWrite).count>0 && IoTrace::stats(kIoSave,kIoWrite).completed>0);
 CHECK(IoTrace::stats(kIoSave,kIoRead).count>0 && IoTrace::stats(kIoSave,kIoRename).count>0);
 // Partial writes and EINTR: promotion still contains a complete codec-validated save.
 for(int mode:{1,2,3}) {
  write_fault=mode;state.addSouls(1);data.progression=state.snapshot();
  const bool ok=AsylumSaveCodec::saveFile(path.c_str(),data);
  CHECK(ok==(mode!=3));CHECK(AsylumSaveCodec::loadPrimaryFile(path.c_str(),&stored));
  CHECK(stored.progression.souls==(mode==3?1236u:1234u+unsigned(mode)));
 }
 write_fault=0;unlink(path.c_str());unlink((path+".bak").c_str());unlink((path+".tmp").c_str());
}
void timingAttribution(Fixture& f) {
 class SlowSink:public FileSink {ssize_t rawWrite(int fd,const void* d,size_t n)override {
  std::this_thread::sleep_for(std::chrono::milliseconds(22));return FileSink::rawWrite(fd,d,n);
 }} sink;
 CHECK(sink.init(0));sink.setClock(micros);CHECK(sink.open(0,(f.path+"-log").c_str()));
 const auto before=IoTrace::stats(kIoWriter,kIoWrite);CHECK(sink.write(0,"hello",5));const auto after=IoTrace::stats(kIoWriter,kIoWrite);
 CHECK(after.count==before.count+1);CHECK(after.completed==before.completed+5);CHECK(after.max_us>=20000);
 sink.close(0);sink.shutdown();unlink((f.path+"-log").c_str());
 // Slow event ring wraps, remains bounded, records partial/failing operation sizes accurately.
 for(unsigned i=0;i<20;++i)IoTrace::record(kIoSave,kIoCommit,1000000+i*200000,1100000+i*200000,10,5,false,1u<<kIoWriter);
 CHECK(IoTrace::events(kIoSave)>=20);unsigned events=0;
 for(unsigned i=0;i<IoTrace::kEvents;++i){IoTrace::Event e;if(IoTrace::event(kIoSave,i,&e)){++events;CHECK(e.completed==5 && !e.ok && e.elapsed_us==100000);}}
 CHECK(events==IoTrace::kEvents);CHECK(IoTrace::bucket(999)==0 && IoTrace::bucket(1000000)==5);
}
int matchedModel(const char* mode) {
 using namespace ds::gameplay;
 Fixture f;f.info.block_frames=256;f.stream.samples=3584;
 const int fd=open(f.path.c_str(),O_WRONLY|O_TRUNC);std::vector<uint8_t> bytes(2048,0x11);
 if(fd<0 || ::write(fd,bytes.data(),bytes.size())!=ssize_t(bytes.size()))return 2;
 close(fd);
 Ndsp3dsStreamer ambience,music;fakeaudio::auto_complete=false;fakeaudio::clocked=true;
 CHECK(ambience.init(&f.data));CHECK(music.init(&f.data,22,1));CHECK(ambience.start(0,0,0));CHECK(music.start(0,0,0));
 until([&]{ambience.pump();music.pump();return ambience.playbackStats().submitted>=3 && music.playbackStats().submitted>=3;});
 // Match AppLog's process-lifetime writer owner. Its adapter-safe State is deliberately
 // retained after stop(); the buffers and descriptors must nevertheless be released.
 static AsyncWriterThread writer;const bool audio_only=std::strcmp(mode,"audio-only")==0;
 CHECK(audio_only || writer.start(262144,32768,20));int log=-1,bulk=-1;
 if(!audio_only){writer.writer().setCriticalReserve(65536);log=writer.writer().open((f.path+".log").c_str(),200,StreamClass::Critical);
  writer.writer().setNoticeStream(log);bulk=writer.writer().open((f.path+".csv").c_str(),0);CHECK(log>=0 && bulk>=0);}
 const bool saving=std::strcmp(mode,"save")==0;ProgressionSaveWorker saver;ProgressionState state;state.newGame();
 CHECK(!saving || saver.start((f.path+".save").c_str()));
 model_write_ms=saving?220:40;model_enabled=true;
 if(!audio_only) {
  std::string row(500,'x');row+='\n';
  const unsigned count=std::strcmp(mode,"baseline")==0?320:8;
  for(unsigned i=0;i<count;++i)CHECK(writer.writer().write(bulk,row.data(),uint32_t(row.size())));
 }
 const auto begin=std::chrono::steady_clock::now();unsigned steps=0,saves=0;bool save_ok=true;
 while(std::chrono::steady_clock::now()-begin<std::chrono::milliseconds(1600)) {
  fakeaudio::advance(220);ambience.pump();music.pump();
  if(steps%10==0 && !audio_only)CHECK(writer.writer().printLine(log,"critical step %u",steps));
  if(saving && steps%40==0){AsylumSaveData data;state.addSouls(1);data.progression=state.snapshot();++saves;save_ok=save_ok && saver.submit(data,saves);}
  ++steps;std::this_thread::sleep_for(std::chrono::milliseconds(10));
 }
 ambience.stop(0);music.stop(0);CHECK(!saving || saver.stop(3000000000));
 CHECK(audio_only || writer.stop(5000));model_enabled=false;
 const auto ws=audio_only?AsyncWriterStats{}:writer.writer().stats();
 const auto ts=audio_only?WriterThreadStats{}:writer.threadStats();
 CHECK(ws.critical_dropped==0 && ws.records_dropped==0 && ws.write_failures==0);
 CHECK(!saving || (save_ok && saver.failures()==0 && saver.writtenRevision()==saves));
 const auto a=ambience.underruns(),m=music.underruns();const float starved=ambience.starvedMs()+music.starvedMs();
 ambience.shutdown();music.shutdown();CHECK(fakeaudio::refs==0 && fakeaudio::bytes==0);
 std::printf("MODEL {\"mode\":\"%s\",\"physical\":false,\"synthetic_shared_lock\":true,\"steps\":%u,"
  "\"ambience_underruns\":%u,\"music_underruns\":%u,\"starved_ms\":%.3f,\"queue_peak\":%u,"
  "\"critical_dropped\":%u,\"writer_busy_ms\":%.3f,\"service_max_ms\":%.3f,\"saves\":%u,\"failures\":%d}\n",
  mode,steps,a,m,starved,ws.queue_high_water,ws.critical_dropped,ts.longest_busy_ms,ts.longest_pass_ms,saves,failures);
 for(const char* suffix:{".log",".csv",".save",".save.bak",".save.tmp"})unlink((f.path+suffix).c_str());
 return failures?1:0;
}
#endif
}
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" ssize_t __wrap_write(int fd,const void* data,size_t n) {
 std::unique_lock<std::mutex> bus(model_bus,std::defer_lock);
 if(model_enabled.load()){bus.lock();std::this_thread::sleep_for(std::chrono::milliseconds(model_write_ms.load()+int(n/256)));}
 if(hold_write.load()){write_entered=true;while(hold_write.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));}
 const int mode=write_fault.exchange(0);
 if(mode==1){errno=EINTR;return -1;}if(mode==2 && n>1)return __real_write(fd,data,n/2);
 if(mode==3){errno=ENOSPC;return -1;}return __real_write(fd,data,n);
}
extern "C" size_t __real_fread(void*,size_t,size_t,FILE*);
extern "C" size_t __wrap_fread(void* dst,size_t size,size_t n,FILE* file) {
 std::unique_lock<std::mutex> bus(model_bus,std::defer_lock);
 if(model_enabled.load()){bus.lock();std::this_thread::sleep_for(std::chrono::milliseconds(2));}
 if(hold_read.load()){read_entered=true;while(hold_read.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));}
 if(fail_read.exchange(false))return 0;
 return __real_fread(dst,size,n,file);
}
extern "C" size_t __real___fread_chk(void*,size_t,size_t,size_t,FILE*);
extern "C" size_t __wrap___fread_chk(void* dst,size_t capacity,size_t size,size_t n,FILE* file) {
 std::unique_lock<std::mutex> bus(model_bus,std::defer_lock);
 if(model_enabled.load()){bus.lock();std::this_thread::sleep_for(std::chrono::milliseconds(2));}
 if(hold_read.load()){read_entered=true;while(hold_read.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));}
 if(fail_read.exchange(false))return 0;
 return __real___fread_chk(dst,capacity,size,n,file);
}
int main(int argc,char** argv) {
 setvbuf(stdout,nullptr,_IONBF,0);
#ifndef DS_M62_BASELINE
 if(argc==2)return matchedModel(argv[1]);
#else
 (void)argc;(void)argv;
#endif
 try {Fixture f;puts("stage initial read failure");regressionInitialReadFailure(f);
  puts("stage reader restart");regressionReaderRestart(f);
  puts("stage reader file jobs");readerFileJobs(f);
#ifndef DS_M62_BASELINE
  puts("stage audio lifecycle");audioLifecycle(f);puts("stage reader lifecycle");readerLifecycle(f);
  puts("stage save lifecycle");saveLifecycle(f);puts("stage timing attribution");timingAttribution(f);
#endif
 } catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 2;}
 std::printf("I/O lifecycle: %d checks, %d failures (host synthetic DSP/SD, not hardware audio)\n",checks,failures);
 return failures?1:0;
}
