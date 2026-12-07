#include "save_queue.h"
#include <cerrno>
#include <cstring>
namespace ds::gameplay {
bool ProgressionSaveQueue::init(const char* path) {
    if(!path||!*path||std::strlen(path)>=sizeof(path_)||pending())return false;
    std::strcpy(path_,path);return true;
}
bool ProgressionSaveQueue::submit(const AsylumSaveData& data,uint32_t revision) {
    if(!path_[0])return false;
    const unsigned at=write_.load(std::memory_order_relaxed), next=(at+1)%3;
    if(next==read_.load(std::memory_order_acquire))return false;
    jobs_[at].data=data;jobs_[at].revision=revision;
    write_.store(next,std::memory_order_release);return true;
}
bool ProgressionSaveQueue::serviceOne() {
    return serviceOne(nullptr);
}
bool ProgressionSaveQueue::serviceOne(const AsylumSaveCodec::FileTrace* trace) {
    const unsigned at=read_.load(std::memory_order_relaxed);
    if(at==write_.load(std::memory_order_acquire))return false;
    commit(jobs_[at].data,jobs_[at].revision,trace);
    read_.store((at+1)%3,std::memory_order_release);return true;
}
void ProgressionSaveQueue::discardPending() {
    read_.store(write_.load(std::memory_order_acquire),std::memory_order_release);
}
bool ProgressionSaveQueue::commit(const AsylumSaveData& data,uint32_t revision,const AsylumSaveCodec::FileTrace* trace) {
    AsylumSaveCodec::SaveFailure failure;
    errno=0;
    const bool stored=AsylumSaveCodec::saveFile(path_,data,trace,&failure);
    if(stored)written_.store(revision,std::memory_order_release);
    else {error_.store(failure.error,std::memory_order_relaxed);stage_.store(uint8_t(failure.stage),std::memory_order_relaxed);failures_.fetch_add(1,std::memory_order_release);}
    return stored;
}
} // namespace ds::gameplay
