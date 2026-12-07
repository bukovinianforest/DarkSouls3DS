// Actual AppLog, AsyncWriterThread and FileSink. Only POSIX/libctru services
// are fault-injected; no model writer, fake counters or direct service() calls.
#include "app/app_log.h"
#include "engine/platform/writer_stop_report.h"
#include "engine/platform/writer_exit_3ds.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>

namespace {
unsigned checks=0, failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);}}while(0)
using Clock=std::chrono::steady_clock;
std::string root;
std::atomic<bool> tracked[1024]{};
std::atomic<bool> hold{false}, entered{false}, fail_write{false}, fail_close{false}, fail_open{false};
std::atomic<bool> hold_close{false}, close_entered{false}, bulk_close_only{false};
std::atomic<bool> bulk_fd[1024]{};
std::atomic<unsigned> delay_ms{0}, partial{0}, interrupts{0}, writes{0}, closes{0}, caller_io{0};
std::thread::id caller;
const ds::FileSink* observed_sink=nullptr;
std::atomic<bool> flush_only{false};
static ds::AsyncWriterThread writers[16];
static ds::app::AppLog app_log;
static ds::AsyncWriter* retired_raii_writer=nullptr; // State intentionally outlives FILE adapters/owner
bool target(int fd){return fd>=0 && fd<1024 && tracked[fd].load();}
bool targetPath(const char* p) {
    const std::string path(p);
    return path.compare(0,root.size(),root)==0 &&
        (path.size()>=4 && (path.substr(path.size()-4)==".log" || path.substr(path.size()-4)==".csv"));
}
void operation() {if(std::this_thread::get_id()==caller)++caller_io;}
void waitWrite() {
    if(flush_only && (!observed_sink || !observed_sink->flushing()))return;
    entered=true;
    while(hold.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms.load()));
}
template<class F> bool until(F pred) {
    const auto limit=Clock::now()+std::chrono::seconds(5);
    while(!pred() && Clock::now()<limit)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return pred();
}
void reset() {
    hold=false;entered=false;fail_write=false;fail_close=false;fail_open=false;
    delay_ms=0;partial=0;interrupts=0;writes=0;closes=0;caller_io=0;flush_only=false;observed_sink=nullptr;
    hold_close=false;close_entered=false;bulk_close_only=false;
    for(auto& fd:tracked)CHECK(!fd.load());
}
std::string readFile(const std::string& path){std::ifstream f(path);return {std::istreambuf_iterator<char>(f),{}};}
void report(const char* name,const ds::WriterStopStatus& s,const char* path) {
    uint8_t packet[ds::kWriterStopReportBytes];CHECK(ds::writerStopReport(s,path,packet,sizeof(packet)));
    std::ofstream f(root+"/"+name+".bin",std::ios::binary);f.write(reinterpret_cast<char*>(packet),sizeof(packet));
    std::printf("FINALIZATION case=%s status=%s attempted=%u joined=%u finalized=%u complete=%u retained=%u "
        "drained=%u trailer=%u closed=%u queue=%u buffered=%u fs_op=%d flush=%u elapsed_ms=%.3f "
        "dropped=%u critical_dropped=%u rejected=%u discarded=%u shed=%u io_errors=%u "
        "known_lost=%llu lost_exact=%u caller_fs_calls=%u\n",name,s.completionName(),s.attempted,s.joined,s.finalized,s.complete,
        s.storage_retained,s.close.queue_drained,s.close.trailer_submitted,s.close.streams_closed,
        s.counters.queued_bytes,s.buffered_bytes,s.fs_operation,s.flush_in_progress,s.elapsed_ms,
        s.counters.records_dropped,s.counters.critical_dropped,s.counters.records_rejected,
        s.counters.records_discarded,s.counters.records_shed,s.counters.write_failures+s.counters.open_failures,
        (unsigned long long)s.knownLostRecords(),s.lostRecordsExact(),caller_io.load());
}
int openLog(ds::AsyncWriterThread& thread,const std::string& path,unsigned buffer=0,unsigned ring=262144) {
    CHECK(thread.start(ring,buffer,10));observed_sink=&thread.sink();
    const int log=thread.writer().open(path.c_str(),0,ds::StreamClass::Critical);
    CHECK(log>=0);thread.writer().setNoticeStream(log);return log;
}

void firstRaiiShutdown() {
    reset();const auto path=root+"/raii.log";
    {
        ds::app::AppLog local;local.start(path.c_str());CHECK(local.open());
        retired_raii_writer=ds::defaultWriter();
        for(unsigned i=0;i<20;++i)ds::app::logf("RAII serial=%u",i);
    }
    CHECK(retired_raii_writer && !retired_raii_writer->initialized());
    CHECK(retired_raii_writer->closeStatus().finished() && !retired_raii_writer->stats().queued_bytes);
    CHECK(readFile(path).find("RAII serial=19\n")!=std::string::npos);
    CHECK(readFile(path).find("async writer: stopped:")!=std::string::npos && caller_io==0);
}

void normalAndRepeated() {
    reset();CHECK(mkdir((root+"/normal").c_str(),0700)==0);
    const auto path=root+"/normal/ds3ds.log";app_log.start(path.c_str());CHECK(app_log.open());
    for(unsigned i=0;i<250;++i)ds::app::logf("critical serial=%u",i);
    const auto before=caller_io.load();app_log.stop();auto s=app_log.stopStatus();report("normal",s,path.c_str());
    CHECK(s.complete && s.joined && s.finalized && s.close.finished());CHECK(s.lostRecordsExact());
    ds::exitWithOutstandingWriter(s);CHECK(fake3ds::exit_order==0);
    CHECK(s.timeout_ms==12000 && s.shed_after_ms==8000 && s.fs_operation<0);
    CHECK(s.counters.records_written>=250 && s.knownLostRecords()==0 && !s.storage_retained);
    uint8_t guard[ds::kWriterStopReportBytes+8];std::memset(guard,0xa5,sizeof(guard));
    CHECK(!ds::writerStopReport(s,path.c_str(),guard,ds::kWriterStopReportBytes-1));
    for(auto byte:guard)CHECK(byte==0xa5);
    CHECK(!ds::writerStopReport(s,std::string(160,'p').c_str(),guard,sizeof(guard)));
    CHECK(caller_io==before);CHECK(readFile(path).find("critical serial=249\n")!=std::string::npos);
    const auto count=writes.load();app_log.stop();CHECK(app_log.stopStatus().complete && writes==count);
    for(unsigned i=0;i<12;++i) {
        app_log.start((root+"/repeated.log").c_str());ds::app::logf("cycle=%u",i);app_log.stop();
        CHECK(app_log.stopStatus().complete && !app_log.open());
    }
}

void backlogAndShed() {
    reset();hold=true;auto& t=writers[0];const auto path=root+"/backlog.log";const int log=openLog(t,path);
    CHECK(t.writer().printLine(log,"gate"));CHECK(until([]{return entered.load();}));
    const int csv=t.writer().open((root+"/backlog.csv").c_str(),0);CHECK(csv>=0);
    const std::string payload(190,'x');
    for(unsigned i=0;i<700;++i)CHECK(t.writer().printLine(csv,"%u,%s",i,payload.c_str()));
    for(unsigned i=0;i<12;++i)CHECK(t.writer().printLine(log,"critical-tail=%u",i));
    const auto queued=t.writer().queuedBytes();CHECK(queued>52192);
    delay_ms=2;
    std::atomic<bool> saw_shed{false};
    std::thread release([&]{saw_shed=until([&]{return t.threadStats().shed;});hold=false;});
    CHECK(t.stop(1000,20));release.join();CHECK(saw_shed);auto s=t.stopStatus();report("bulk-shed",s,path.c_str());
    CHECK(s.joined && s.finalized && !s.complete && s.counters.records_shed>0);
    CHECK(s.close.finished() && !s.counters.critical_dropped && s.fs_operation<0);
    CHECK(readFile(path).find("critical-tail=11\n")!=std::string::npos);CHECK(caller_io==0);
}

void slowReadiness(bool flush,unsigned index) {
    reset();hold=true;flush_only=flush;auto& t=writers[index];const auto path=root+(flush?"/slow-flush.log":"/slow-write.log");
    const int log=openLog(t,path,flush?32768:0);CHECK(t.writer().printLine(log,"preserved while blocked"));
    if(flush)t.writer().requestFlush(log);
    CHECK(until([]{return entered.load();}));
    std::thread release([]{std::this_thread::sleep_for(std::chrono::milliseconds(30));hold=false;});
    CHECK(t.stop(1000,500));release.join();auto s=t.stopStatus();report(flush?"slow-flush":"slow-write",s,path.c_str());
    CHECK(s.complete && s.joined && s.close.finished() && s.elapsed_ms>=25 && s.elapsed_ms<1000);
    CHECK(caller_io==0);
}

void timeoutOwnership(bool flush,unsigned index) {
    reset();hold=true;flush_only=flush;auto& t=writers[index];const auto path=root+(flush?"/timeout-flush.log":"/timeout-write.log");
    const int log=openLog(t,path,flush?32768:0);CHECK(t.writer().printLine(log,"in-flight payload remains owned"));
    if(flush)t.writer().requestFlush(log);
    for(unsigned i=0;i<50;++i)CHECK(t.writer().printLine(log,"critical after in-flight=%u",i));
    CHECK(until([]{return entered.load();}));const auto call_count=writes.load();
    CHECK(!t.stop(45,15));auto s=t.stopStatus();report(flush?"timeout-flush":"timeout-write",s,path.c_str());
    CHECK(!s.joined && !s.finalized && !s.complete && s.storage_retained && s.fs_operation==ds::kFsWrite);
    CHECK(s.flush_in_progress==flush);CHECK(s.counters.queued_bytes>0 && t.writer().initialized());
    CHECK(s.elapsed_ms>=40 && s.elapsed_ms<500 && !s.lostRecordsExact());
    fake3ds::exit_order=0;fake3ds::apt_exit_order=0;fake3ds::process_exit_order=0;
    bool process_exit=false;
    try { ds::exitWithOutstandingWriter(s); } catch(const fake3ds::ProcessExit&) { process_exit=true; }
    CHECK(process_exit && fake3ds::apt_exit_order==1 && fake3ds::process_exit_order>=2);
    CHECK(t.writer().initialized() && closes==0); // no app/SDK resource teardown before process exit
    // An indefinitely blocked APT handoff must also be bounded on the owner.
    fake3ds::hold_apt_exit=true;fake3ds::apt_exit_entered=false;
    const auto exit_start=Clock::now();process_exit=false;
    try { ds::exitWithOutstandingWriter(s); } catch(const fake3ds::ProcessExit&) { process_exit=true; }
    const auto exit_ms=std::chrono::duration<double,std::milli>(Clock::now()-exit_start).count();
    CHECK(process_exit && fake3ds::apt_exit_entered && exit_ms>=190 && exit_ms<600);
    auto handoff=static_cast<Thread>(fake3ds::last_created_thread.load());
    CHECK(handoff!=nullptr && t.writer().initialized() && closes==0);
    fake3ds::hold_apt_exit=false;
    if(handoff){CHECK(threadJoin(handoff,1000000000)==0);threadFree(handoff);}
    // If the exit helper cannot be created, terminate without starting APT.
    fake3ds::fail_thread_create=true;fake3ds::apt_exit_entered=false;process_exit=false;
    try { ds::exitWithOutstandingWriter(s); } catch(const fake3ds::ProcessExit&) { process_exit=true; }
    fake3ds::fail_thread_create=false;CHECK(process_exit && !fake3ds::apt_exit_entered);
    CHECK(!t.start(4096,128,10));CHECK(!t.stop(0,0));CHECK(writes==call_count && closes==0);
    CHECK(!t.writer().printLine(log,"late producer"));CHECK(t.stopStatus().counters.records_rejected==1);
    hold=false;CHECK(t.stop(3000));s=t.stopStatus();report(flush?"resumed-flush":"resumed-write",s,path.c_str());
    CHECK(s.joined && s.finalized && !s.complete && s.close.finished());CHECK(!t.writer().initialized());
    CHECK(s.counters.records_rejected==1 && !s.counters.records_discarded && s.lostRecordsExact());
    CHECK(readFile(path).find("critical after in-flight=49\n")!=std::string::npos);CHECK(caller_io==0);
}

void appTimeoutAndLateProducer() {
    reset();hold=true;const auto path=root+"/app-timeout.log";app_log.start(path.c_str());CHECK(app_log.open());
    auto* writer=ds::defaultWriter();CHECK(writer!=nullptr);
    for(unsigned i=0;i<500;++i)ds::app::logf("critical payload %u %s",i,std::string(190,'a').c_str());
    CHECK(until([]{return entered.load();}));
    std::atomic<bool> saw_closed{false};
    std::thread late([&]{
        saw_closed=until([&]{return writer->closeStatus().input_closed;});
        if(saw_closed)for(unsigned i=0;i<17;++i)ds::app::logf("late critical %u",i);
    });
    app_log.stop(45,15);late.join();CHECK(saw_closed);
    auto s=app_log.stopStatus();report("app-timeout",s,path.c_str());
    CHECK(!s.joined && !s.complete && s.storage_retained && writer->initialized());
    const auto count=closes.load();app_log.stop(0,0);CHECK(closes==count && writer->initialized());
    CHECK(writer->stats().records_rejected==17 && app_log.stopStatus().counters.records_rejected==17);
    hold=false;app_log.stop(3000,1000);s=app_log.stopStatus();report("app-resumed",s,path.c_str());
    CHECK(s.joined && s.finalized && !s.complete && !writer->initialized());
    ds::app::logf("after joined");CHECK(app_log.stopStatus().counters.records_rejected==18);
    CHECK(readFile(path).find("critical payload 499 ")!=std::string::npos);CHECK(caller_io==0);
}

void fullQueue() {
    reset();hold=true;auto& t=writers[5];const auto path=root+"/full-queue.log";const int log=openLog(t,path,0,4096);
    CHECK(t.writer().printLine(log,"gate"));CHECK(until([]{return entered.load();}));
    unsigned refused=0;for(unsigned i=0;i<160;++i)refused+=!t.writer().printLine(log,"critical full-queue %u",i);
    CHECK(refused>0);hold=false;CHECK(t.stop(3000));auto s=t.stopStatus();report("full-queue",s,path.c_str());
    CHECK(s.finalized && !s.complete && s.counters.records_dropped==refused && s.counters.critical_dropped==refused);
    CHECK(s.knownLostRecords()==refused && s.lostRecordsExact() && caller_io==0);
}

void fileErrors(bool closing,unsigned index) {
    reset();auto& t=writers[index];
    if(closing)CHECK(mkdir((root+"/close-error").c_str(),0700)==0);
    const auto path=root+(closing?"/close-error/ds3ds.log":"/write-error.log");
    const int log=openLog(t,path,32768);for(unsigned i=0;i<20;++i)CHECK(t.writer().printLine(log,"event=%u",i));
    if(closing)fail_close=true;else fail_write=true;
    CHECK(t.stop(3000));auto s=t.stopStatus();report(closing?"close-error":"write-error",s,path.c_str());
    CHECK(s.joined && !s.complete && s.counters.write_failures>0 && !s.lostRecordsExact());
    CHECK(!s.finalized && s.close.close_failed==closing && s.close.streams_closed==!closing);
    if(closing)CHECK(readFile(path).find("async writer: stopped:")!=std::string::npos);
    CHECK(caller_io==0);
}

void blockedClose(bool bulk,unsigned index) {
    reset();hold_close=true;bulk_close_only=bulk;auto& t=writers[index];
    const auto path=root+(bulk?"/blocked-bulk-close.log":"/blocked-log-close.log");
    const int log=openLog(t,path,32768);CHECK(t.writer().printLine(log,"last producer"));
    if(bulk) {
        const int csv=t.writer().open((root+"/blocked-close.csv").c_str(),0);
        CHECK(csv>=0 && t.writer().printLine(csv,"frame,value"));
    }
    CHECK(!t.stop(45,15));CHECK(close_entered);auto s=t.stopStatus();
    report(bulk?"blocked-bulk-close":"blocked-log-close",s,path.c_str());
    CHECK(!s.joined && !s.complete && s.close.queue_drained && !s.close.streams_closed);
    CHECK(s.close.trailer_submitted==!bulk && s.fs_operation==ds::kFsClose && s.storage_retained);
    CHECK(t.writer().initialized() && !s.counters.queued_bytes && s.elapsed_ms<500);
    hold_close=false;CHECK(t.stop(3000));CHECK(t.stopStatus().complete && caller_io==0);
    report(bulk?"closed-bulk":"closed-log",t.stopStatus(),path.c_str());
}

void openFailure() {
    reset();fail_open=true;auto& t=writers[8];const auto path=root+"/open-error.log";const int log=openLog(t,path);
    CHECK(t.writer().printLine(log,"unwritable"));CHECK(t.stop(3000));auto s=t.stopStatus();report("open-error",s,path.c_str());
    CHECK(s.joined && !s.complete && !s.close.trailer_submitted && s.counters.open_failures==1);
    CHECK(s.counters.records_discarded==1 && !s.lostRecordsExact() && caller_io==0);
}

void queuedCloseFailure() {
    reset();auto& t=writers[13];const auto path=root+"/queued-close-error.log";const int log=openLog(t,path,32768);
    const int csv=t.writer().open((root+"/queued-close-error.csv").c_str(),0);CHECK(csv>=0);
    CHECK(t.writer().printLine(csv,"one row"));fail_close=true;t.writer().close(csv);
    CHECK(until([&]{return t.writer().stats().write_failures==1;}));fail_close=false;
    CHECK(t.writer().printLine(log,"after failed CSV close"));CHECK(t.stop(3000));auto s=t.stopStatus();
    report("queued-close-error",s,path.c_str());
    CHECK(s.joined && !s.complete && !s.finalized && s.close.close_failed && !s.close.streams_closed);
    CHECK(s.close.trailer_submitted && s.counters.write_failures==1 && caller_io==0);
}

void partialAndInterruptedWrites() {
    reset();partial=7;interrupts=3;auto& t=writers[9];const auto path=root+"/partial.log";const int log=openLog(t,path,1024);
    for(unsigned i=0;i<100;++i)CHECK(t.writer().printLine(log,"whole-record-%u",i));
    CHECK(t.stop(3000));auto s=t.stopStatus();report("partial-eintr",s,path.c_str());
    CHECK(s.complete && writes>100 && !s.counters.write_failures);
    const auto text=readFile(path);for(unsigned i=0;i<100;++i)CHECK(text.find("whole-record-"+std::to_string(i)+"\n")!=std::string::npos);
    CHECK(caller_io==0);
}

void createFailureAndRecovery() {
    reset();fake3ds::fail_thread_create=true;auto& t=writers[10];const auto start=Clock::now();
    CHECK(!t.start(4096,256,10));CHECK(!t.threaded() && !t.writer().initialized());
    CHECK(!t.writer().printLine(0,"no worker cannot accept records"));CHECK(t.stop(1));
    CHECK((std::chrono::duration<double,std::milli>(Clock::now()-start).count()<100));
    CHECK(writes==0 && closes==0 && caller_io==0 && !t.stopStatus().complete);
    report("create-failure",t.stopStatus(),(root+"/unavailable.log").c_str());
    fake3ds::fail_thread_create=false;const auto path=root+"/create-recovery.log";const int log=openLog(t,path);
    CHECK(t.writer().printLine(log,"worker restored"));CHECK(t.stop(3000) && t.stopStatus().complete);
    report("create-recovery",t.stopStatus(),path.c_str());
}

void destroyedOwner() {
    reset();hold=true;const auto path=root+"/destroy-owner.log";
    {
        ds::app::AppLog local;local.start(path.c_str());
        for(unsigned i=0;i<500;++i)ds::app::logf("owner destruction payload %u %s",i,std::string(190,'z').c_str());
        CHECK(until([]{return entered.load();}));local.stop(40,10);CHECK(!local.stopStatus().joined);
        report("destroy-owner",local.stopStatus(),path.c_str());
    } // zero-wait destructor. The State, queue, sink, descriptors and lock stay alive.
    auto* retained=ds::defaultWriter();CHECK(retained==nullptr);
    ds::app::logf("after owner destruction"); // ASan must not observe an AppLog lifetime access
    CHECK(closes==0);hold=false;CHECK(until([]{return closes.load()==1;}));
    // No owner exists to certify join. This scenario must remain INCOMPLETE even
    // when the worker subsequently finishes writing a trailer. Process owns the
    // deliberately retained State/handle until exit, not a freed AppLog.
    CHECK(until([&]{return readFile(path).find("async writer: stopped:")!=std::string::npos;}));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));CHECK(caller_io==0);
}
} // namespace

extern "C" int __real_open(const char*,int,...);
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" int __real_close(int);
extern "C" int __wrap_open(const char* path,int flags,...) {
    mode_t mode=0;if(flags&O_CREAT){va_list ap;va_start(ap,flags);mode=va_arg(ap,int);va_end(ap);}
    const bool selected=targetPath(path);
    if(selected){operation();if(fail_open){errno=EIO;return -1;}}
    const int fd=__real_open(path,flags,mode);
    if(selected && fd>=0 && fd<1024){tracked[fd]=true;bulk_fd[fd]=std::strstr(path,".csv")!=nullptr;}
    return fd;
}
extern "C" ssize_t __wrap_write(int fd,const void* data,size_t size) {
    if(target(fd)) {
        operation();++writes;waitWrite();
        if(interrupts.load()){--interrupts;errno=EINTR;return -1;}
        if(fail_write){errno=EIO;return -1;}
        if(partial.load() && size>partial.load())size=partial.load();
    }
    return __real_write(fd,data,size);
}
extern "C" int __wrap_close(int fd) {
    const bool selected=target(fd);
    if(selected){
        operation();++closes;
        if(hold_close && (!bulk_close_only || bulk_fd[fd])) {
            close_entered=true;
            while(hold_close.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        tracked[fd]=false;
    }
    const int result=__real_close(fd);
    if(selected && fail_close){errno=EIO;return -1;}return result;
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    root=argv[1];caller=std::this_thread::get_id();
    firstRaiiShutdown();normalAndRepeated();backlogAndShed();slowReadiness(false,1);slowReadiness(true,2);
    timeoutOwnership(false,3);timeoutOwnership(true,4);appTimeoutAndLateProducer();fullQueue();
    fileErrors(false,6);fileErrors(true,7);openFailure();queuedCloseFailure();partialAndInterruptedWrites();createFailureAndRecovery();
    blockedClose(true,11);blockedClose(false,12);
    destroyedOwner();
    std::printf("Logger finalization: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
