#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/save_queue.h"
#include <cassert>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>

using namespace ds::gameplay;
namespace {
using Trace=AsylumSaveCodec::FileTrace;
using Op=Trace::Operation;
struct Event {Op op;uint64_t start,end;uint32_t requested,completed;bool ok;};
std::vector<Event> events;
int write_fault=0,read_fault=0;
bool rename_failure=false,delay_rename=false;
uint64_t nowUs() {
    errno=ERANGE; // Even a clock/observer that changes errno cannot alter save behavior.
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void observe(Op op,uint64_t begin,uint64_t end,uint32_t requested,uint32_t completed,bool ok) {
    events.push_back({op,begin,end,requested,completed,ok});errno=EACCES;
}
const Trace trace{nowUs,observe};
unsigned count(Op op,bool failed_only=false) {
    unsigned n=0;for(const auto& e:events)if(e.op==op && (!failed_only || !e.ok))++n;return n;
}
void verify(const std::string& path,uint32_t souls) {
    AsylumSaveData loaded;assert(AsylumSaveCodec::loadPrimaryFile(path.c_str(),&loaded));
    assert(loaded.progression.souls==souls);
}
}
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" ssize_t __wrap_write(int fd,const void* data,size_t size) {
    const int fault=write_fault;write_fault=0;
    if(fault==1){errno=EINTR;return -1;}
    if(fault==2 && size>1)return __real_write(fd,data,size/2);
    if(fault==3){errno=ENOSPC;return -1;}
    if(fault==4)return 0;
    return __real_write(fd,data,size);
}
extern "C" ssize_t __real_read(int,void*,size_t);
extern "C" ssize_t __real___read_chk(int,void*,size_t,size_t);
// read_fault=N fails the N-th read from now (1: the next one).
extern "C" ssize_t __wrap_read(int fd,void* data,size_t size) {
    if(read_fault && --read_fault==0){errno=EIO;return -1;}
    return __real_read(fd,data,size);
}
// Optimized glibc builds may route the bounded stack read through fortify.
extern "C" ssize_t __wrap___read_chk(int fd,void* data,size_t size,size_t capacity) {
    if(read_fault && --read_fault==0){errno=EIO;return -1;}
    return __real___read_chk(fd,data,size,capacity);
}
extern "C" int __real_rename(const char*,const char*);
extern "C" int __wrap_rename(const char* from,const char* to) {
    const bool promoting=std::string(from).find(".tmp")!=std::string::npos;
    if(promoting && delay_rename){usleep(25000);delay_rename=false;}
    if(promoting && rename_failure){rename_failure=false;errno=EIO;return -1;}
    return __real_rename(from,to);
}
int main() {
    char name[]="/tmp/ds-save-trace-XXXXXX";int fd=mkstemp(name);assert(fd>=0);close(fd);unlink(name);
    const std::string path=name;
    ProgressionState state;state.newGame();state.addSouls(1234);
    AsylumSaveData data;data.progression=state.snapshot();
    uint8_t encoded[AsylumSaveCodec::kMaxEncodedBytes];
    const auto bytes=AsylumSaveCodec::encode(data,encoded,sizeof(encoded));assert(bytes);
    assert(AsylumSaveCodec::saveFile(name,data,&trace));verify(path,1234);
    // Slot version guard (primary, .bak, .tmp: all absent), then .tmp, readback, absent primary.
    assert(count(Op::Open)==6 && count(Op::Open,true)==4);
    assert(count(Op::Write)==1 && count(Op::Read)==2 && count(Op::Close)==2 && count(Op::Rename)==1);
    assert(count(Op::Remove)==0);
    for(const auto& e:events)assert(e.end>=e.start);
    for(int fault:{1,2}) {
        events.clear();write_fault=fault;
        assert(AsylumSaveCodec::saveFile(name,data,&trace));verify(path,1234);
        assert(count(Op::Write)==2 && count(Op::Write,true)==unsigned(fault==1));
        unsigned completed=0;for(const auto& e:events)if(e.op==Op::Write)completed+=e.completed;
        assert(completed==bytes);
        // The guard reads a 6-byte prefix of each slot file present: the primary, and from the
        // second rotation on the .bak.
        const unsigned prefixes=1+(fault==2?1:0);
        unsigned seen=0;for(const auto& e:events)if(e.op==Op::Read && e.requested==6 && e.completed==6)++seen;
        assert(count(Op::Rename)==2 && count(Op::Read)==4+prefixes && seen==prefixes);
    }
    AsylumSaveCodec::SaveFailure failure;
    using Stage=AsylumSaveCodec::SaveStage;
    auto invalid=data;invalid.progression.goods_count=ProgressionState::kMaxGoods+1;
    assert(!AsylumSaveCodec::saveFile(name,invalid,&trace,&failure));
    assert(failure.stage==Stage::Encode && failure.error==EINVAL);verify(path,1234);
    assert(!AsylumSaveCodec::saveFile("/nonexistent-alpha-save-directory/save",data,&trace,&failure));
    assert(failure.stage==Stage::Open && failure.error==ENOENT);
    state.addSouls(1);data.progression=state.snapshot();
    for(int fault:{3,4}) {
        events.clear();write_fault=fault;
        assert(!AsylumSaveCodec::saveFile(name,data,&trace,&failure));
        assert(failure.stage==Stage::Write && failure.error==(fault==3?ENOSPC:EIO));verify(path,1234);
        assert(count(Op::Write,true)==1 && count(Op::Rename)==0 && count(Op::Remove)==1);
    }
    events.clear();read_fault=1; // the guard cannot read the primary's prefix: nothing is touched
    assert(!AsylumSaveCodec::saveFile(name,data,&trace,&failure));
    assert(failure.stage==Stage::VersionGuard && failure.error==EIO);verify(path,1234);
    assert(count(Op::Read,true)==1 && count(Op::Rename)==0 && count(Op::Write)==0 && count(Op::Remove)==0);
    events.clear();read_fault=3; // after the primary and .bak prefixes: the .tmp readback
    assert(!AsylumSaveCodec::saveFile(name,data,&trace,&failure));
    assert(failure.stage==Stage::Readback && failure.error==EIO);verify(path,1234);
    assert(count(Op::Read,true)==1 && count(Op::Rename)==0);
    events.clear();rename_failure=true;
    assert(!AsylumSaveCodec::saveFile(name,data,&trace,&failure));
    assert(failure.stage==Stage::Promote && failure.error==EIO && errno==EIO);verify(path,1234);
    assert(count(Op::Rename)==3 && count(Op::Rename,true)==1); // Backup, failed promotion, rollback.
    events.clear();delay_rename=true;
    assert(AsylumSaveCodec::saveFile(name,data,&trace));verify(path,1235);
    bool attributed=false;
    for(const auto& e:events)if(e.op==Op::Rename && e.end-e.start>=20000)attributed=true;
    assert(attributed);
    // Public legacy API and a partially configured observer retain ordinary behavior.
    events.clear();assert(AsylumSaveCodec::saveFile(name,data));assert(events.empty());
    Trace incomplete{nowUs,nullptr};assert(AsylumSaveCodec::saveFile(name,data,&incomplete));assert(events.empty());
    ProgressionSaveQueue queue;assert(queue.init(name));
    assert(queue.submit(data,1));write_fault=3;assert(queue.serviceOne(&trace));
    assert(queue.failures()==1 && queue.writtenRevision()==0);
    assert(queue.lastStage()==Stage::Write && queue.lastError()==ENOSPC);
    verify(path,1235);
    assert(queue.submit(data,2));assert(queue.serviceOne(&trace));
    assert(queue.writtenRevision()==2 && queue.failures()==1);
    unlink(name);unlink((path+".bak").c_str());unlink((path+".tmp").c_str());
    puts("save file trace: operations/bytes, partial write, EINTR, write/read failure, promotion rollback, slow rename, errno preservation PASS");
}
