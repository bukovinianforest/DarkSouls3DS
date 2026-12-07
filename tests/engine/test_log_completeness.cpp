// Actual AppLog / AsyncWriterThread stop contract. FIFO backpressure is a
// deterministic host-only stand-in for a filesystem call that outlives stop().
#include "app/app_log.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"line%d %s\n",__LINE__,#x);}}while(0)
static ds::app::AppLog app_log;
static ds::AsyncWriterThread slow,failed;
static std::string readFile(const std::string& p){std::ifstream f(p);return std::string(std::istreambuf_iterator<char>(f),{});}
static void report(const char* name,const ds::WriterStopStatus& s){
    std::printf("LOGGER_STOP case=%s attempted=%u joined=%u complete=%u result=%ld elapsed_ms=%.3f timeout_ms=%u shed_after_ms=%u timeouts=%u shed=%u queue=%u input_closed=%u drained=%u trailer_submitted=%u streams_closed=%u fs_op=%d fs_age_ms=%.3f dropped=%u rejected=%u discarded=%u critical_dropped=%u write_failures=%u\n",
        name,unsigned(s.attempted),unsigned(s.joined),unsigned(s.complete),long(s.join_result),s.elapsed_ms,s.timeout_ms,s.shed_after_ms,s.timeouts,unsigned(s.shed),s.counters.queued_bytes,unsigned(s.close.input_closed),unsigned(s.close.queue_drained),unsigned(s.close.trailer_submitted),unsigned(s.close.streams_closed),s.fs_operation,s.fs_call_age_ms,s.counters.records_dropped,s.counters.records_rejected,s.counters.records_discarded,s.counters.critical_dropped,s.counters.write_failures);
}
int main(int argc,char** argv){
    if(argc!=2)return 2;const std::string root=argv[1],normal=root+"/normal.log",fifo=root+"/stalled.pipe";
    app_log.start(normal.c_str());CHECK(app_log.open());
    for(unsigned i=0;i<215;++i)ds::app::logf("geometry lifecycle retained serial=%u",i+1);
    ds::app::logf("producer shutdown boundary: all runtime owners joined");app_log.stop();
    auto st=app_log.stopStatus();report("app-normal",st);CHECK(st.attempted && st.joined && st.complete);
    CHECK(st.timeout_ms==12000 && st.shed_after_ms==8000);CHECK(st.close.finished());
    CHECK(st.counters.records_dropped==0 && st.counters.records_discarded==0 && st.counters.queued_bytes==0);
    const auto text=readFile(normal);CHECK(text.find("serial=215\n")!=std::string::npos);CHECK(text.find("async writer: stopped:")!=std::string::npos);
    app_log.stop();CHECK(app_log.stopStatus().complete); // idempotent, same evidence

    unlink(fifo.c_str());CHECK(mkfifo(fifo.c_str(),0600)==0);
    std::atomic<bool> release{false},reader_open{false};std::string received;
    std::thread reader([&]{const int fd=open(fifo.c_str(),O_RDONLY);reader_open=true;while(!release.load())std::this_thread::yield();char b[4096];ssize_t n;while(fd>=0 && (n=read(fd,b,sizeof(b)))>0)received.append(b,size_t(n));if(fd>=0)close(fd);});
    CHECK(slow.start(256*1024,512,10));auto& w=slow.writer();const int log=w.open(fifo.c_str(),0,ds::StreamClass::Critical);CHECK(log>=0);w.setNoticeStream(log);
    const std::string payload(180,'x');
    for(unsigned i=0;i<700;++i)CHECK(w.printLine(log,"critical %u %s",i,payload.c_str()));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while((!reader_open.load() || slow.fsCallAgeMs()<1) && std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    CHECK(reader_open.load() && slow.fsCallAgeMs()>0);
    CHECK(!slow.stop(40,20));st=slow.stopStatus();report("blocked-write",st);
    CHECK(st.attempted && !st.joined && !st.complete && st.join_result!=0);
    CHECK(st.close.input_closed && !st.close.queue_drained && !st.close.trailer_submitted && !st.close.streams_closed);
    CHECK(st.counters.queued_bytes>0 && st.fs_operation==ds::kFsWrite && st.timeouts==1 && st.shed);
    CHECK(st.elapsed_ms>=35 && st.elapsed_ms<1000 && w.initialized());
    CHECK(!w.printLine(log,"late producer rejected"));CHECK(w.stats().records_rejected==1);
    release=true;CHECK(slow.stop(5000));reader.join();st=slow.stopStatus();report("resumed-drain",st);
    CHECK(st.joined && st.finalized && !st.complete && st.close.finished() && !w.initialized());
    CHECK(st.counters.records_rejected==1 && st.counters.critical_dropped==0 && st.counters.records_discarded==0);
    for(unsigned i=0;i<700;++i)CHECK(received.find("critical "+std::to_string(i)+" ")!=std::string::npos);
    CHECK(received.find("async writer: stopped:")!=std::string::npos);
    {std::ofstream f(root+"/resumed.log");f<<received;}unlink(fifo.c_str());
    // A joined worker is not a complete log when the sink failed.
    CHECK(failed.start(4096,512,10));auto& bad=failed.writer();const int full=bad.open("/dev/full",0,ds::StreamClass::Critical);bad.setNoticeStream(full);CHECK(bad.printLine(full,"tail"));
    CHECK(failed.stop(1000));st=failed.stopStatus();report("write-failure",st);
    CHECK(st.joined && !st.complete && st.counters.write_failures>0);
    CHECK(!st.close.trailer_submitted || st.counters.write_failures>0);
    CHECK(failed.stop(1) && !failed.stopStatus().complete);
    std::printf("Logger completeness: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
