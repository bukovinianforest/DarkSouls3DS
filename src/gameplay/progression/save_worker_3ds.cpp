#include "save_worker_3ds.h"
#include <new>
#include "engine/platform/io_trace.h"
namespace ds::gameplay {
ProgressionSaveWorker::~ProgressionSaveWorker() {
    // Retaining State alone is insufficient: libctru exit frees the entire heap.
    // A stuck filesystem call cannot be cancelled safely. Let the kernel stop
    // all threads together rather than returning into heap/service teardown.
    if(!stop())svcExitProcess();
    delete state_;
}
// A save holds its encoded bytes twice and three snapshots at once (encode, read-back, decode, validation).
constexpr size_t kStackBytes=76*1024;
static_assert(2*AsylumSaveCodec::kMaxEncodedBytes+3*sizeof(AsylumSaveData)+6*1024<=kStackBytes,"save worker stack");
bool ProgressionSaveWorker::start(const char* path) {
    if(state_)return false;
    state_=new(std::nothrow)State;
    if(!state_)return false;
    if(!state_->queue.init(path)){delete state_;state_=nullptr;return false;}
    LightEvent_Init(&state_->wake,RESET_ONESHOT);
    s32 priority=0x30;svcGetThreadPriority(&priority,CUR_THREAD_HANDLE);
    state_->thread=threadCreate(entry,state_,kStackBytes,priority+2>0x3F?0x3F:priority+2,-2,false);
    if(!state_->thread){delete state_;state_=nullptr;return false;}
    return true;
}
void ProgressionSaveWorker::entry(void* opaque) {
    State* s=static_cast<State*>(opaque);
    const AsylumSaveCodec::FileTrace trace{
        []() -> uint64_t { return uint64_t(double(svcGetSystemTick())*1e6/double(SYSCLOCK_ARM11)); },
        [](AsylumSaveCodec::FileTrace::Operation operation,uint64_t start,uint64_t end,uint32_t requested,uint32_t completed,bool ok) {
            constexpr IoOp ops[]={kIoOpen,kIoRead,kIoWrite,kIoClose,kIoRemove,kIoRename};
            IoTrace::record(kIoSave,ops[unsigned(operation)],start,end,requested,completed,ok);
        }
    };
    const auto service=[&](bool final) {
        const uint32_t failures=s->queue.failures();
        const auto mark=IoActivity::mark();
        const uint64_t start=uint64_t(double(svcGetSystemTick())*1e6/double(SYSCLOCK_ARM11));
        IoActivity::begin(kIoSave);
        const bool stored=final ? s->queue.commit(s->final_snapshot,s->final_revision,&trace) : s->queue.serviceOne(&trace);
        IoActivity::end(kIoSave);
        const uint64_t end=uint64_t(double(svcGetSystemTick())*1e6/double(SYSCLOCK_ARM11));
        IoTrace::record(kIoSave,kIoCommit,start,end,0,0,s->queue.failures()==failures,IoActivity::overlap(mark));
        return stored;
    };
    for(;;){
        const bool quit=s->quit.load(std::memory_order_acquire);
        if(quit && s->final_requested) {
            s->queue.discardPending();
            // Retry the immutable bytes once, never a gameplay transaction.
            const bool stored=service(true) || service(true);
            s->final_stored.store(stored,std::memory_order_release);
            break;
        }
        if(s->queue.pending()){service(false);continue;}
        if(quit)break;
        LightEvent_WaitTimeout(&s->wake,1000000000LL);
    }
}
bool ProgressionSaveWorker::seal(const AsylumSaveData& data,uint32_t revision) {
    if(!state_ || !state_->thread || state_->quit.load(std::memory_order_acquire))return false;
    state_->final_snapshot=data;state_->final_revision=revision;state_->final_requested=true;
    state_->quit.store(true,std::memory_order_release);LightEvent_Signal(&state_->wake);return true;
}
bool ProgressionSaveWorker::finalStored()const {
    return state_ && state_->final_stored.load(std::memory_order_acquire);
}

bool ProgressionSaveWorker::submit(const AsylumSaveData& data,uint32_t revision) {
    if(!state_||!state_->thread||state_->quit.load()||!state_->queue.submit(data,revision))return false;
    LightEvent_Signal(&state_->wake);return true;
}
uint32_t ProgressionSaveWorker::writtenRevision()const{return state_?state_->queue.writtenRevision():0;}
uint32_t ProgressionSaveWorker::failures()const{return state_?state_->queue.failures():0;}
int ProgressionSaveWorker::lastError()const{return state_?state_->queue.lastError():0;}
AsylumSaveCodec::SaveStage ProgressionSaveWorker::lastStage()const{return state_?state_->queue.lastStage():AsylumSaveCodec::SaveStage::None;}
bool ProgressionSaveWorker::stop(uint64_t timeout) {
    if(!state_||!state_->thread)return true;
    state_->quit.store(true,std::memory_order_release);LightEvent_Signal(&state_->wake);
    // libctru's timeout is a positive Result, so R_FAILED would incorrectly free a live thread.
    if(threadJoin(state_->thread,timeout)!=0)return false;
    threadFree(state_->thread);state_->thread=nullptr;return true;
}
} // namespace ds::gameplay
