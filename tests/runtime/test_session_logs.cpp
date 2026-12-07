#include "app/session_logs.h"
#include "engine/platform/async_writer.h"
#include <filesystem>
#include <fstream>
#include <string>
#include <cstdlib>
#include <cstdio>
namespace fs=std::filesystem;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"CHECK %d: %s\n",__LINE__,#x);std::abort();}}while(0)
int main(){
    char temp[]="/tmp/ds3ds-session-XXXXXX";CHECK(mkdtemp(temp));
    const fs::path root(temp);char first[256],next[256];
    CHECK(ds::app::SessionLogs::begin(temp,7,first,sizeof(first)));
    std::ofstream(fs::path(first)/"ds3ds.log")<<"first diagnostic";
    CHECK(ds::app::SessionLogs::completeLog((std::string(first)+"/ds3ds.log").c_str()));
    CHECK(ds::app::SessionLogs::begin(temp,7,next,sizeof(next)));
    CHECK(std::string(first)!=next);
    std::string value;std::ifstream(fs::path(first)/"ds3ds.log")>>value;CHECK(value=="first");
    // An owned directory with unrelated data is not eligible for cleanup.
    std::ofstream(fs::path(first)/"owner-save.bin")<<"preserve";
    fs::create_symlink(root,fs::path(next)/"s0");
    CHECK(ds::app::SessionLogs::completeLog((std::string(next)+"/ds3ds.log").c_str()));
    for(unsigned i=0;i<40;++i){
        char path[256];CHECK(ds::app::SessionLogs::begin(temp,100+i,path,sizeof(path)));
        std::ofstream(fs::path(path)/"ds3ds.log")<<i;
        fs::create_directory(fs::path(path)/"s1");std::ofstream(fs::path(path)/"s1/profile_map.csv")<<"CSV";
        CHECK(ds::app::SessionLogs::completeLog((std::string(path)+"/ds3ds.log").c_str()));
    }
    unsigned count=0;for(const auto& entry:fs::directory_iterator(root))++count;
    CHECK(count==ds::app::SessionLogs::kRetained);
    CHECK(fs::exists(fs::path(first)/"owner-save.bin"));CHECK(fs::is_symlink(fs::path(next)/"s0"));
    // Cap writer-side bulk output while reserving independent text-log space.
    ds::FileSink sink;CHECK(sink.init(8));sink.setSessionByteLimit(64);
    const auto bulk=(root/"bulk.csv").string(),critical=(root/"ds3ds.log").string();
    CHECK(sink.open(0,bulk.c_str()));const char payload[64]{};
    CHECK(sink.write(0,payload,64));CHECK(!sink.write(0,payload,1));CHECK(sink.close(0));
    CHECK(fs::file_size(bulk)==64);
    CHECK(sink.open(1,critical.c_str()));CHECK(sink.write(1,payload,8));CHECK(!sink.write(1,payload,1));CHECK(sink.close(1));
    CHECK(fs::file_size(critical)==8);
    CHECK(!sink.open(1,critical.c_str()));CHECK(fs::file_size(critical)==8);
    char short_path[3];CHECK(!ds::app::SessionLogs::begin(temp,999,short_path,sizeof(short_path)));
    count=0;for(const auto& entry:fs::directory_iterator(root))if(entry.is_directory())++count;
    CHECK(count==ds::app::SessionLogs::kRetained); // failed admission must not prune a completed root
    const auto unfinished=root/"unfinished";fs::create_directory(unfinished);
    for(unsigned i=0;i<16;++i) {
        char path[256];CHECK(ds::app::SessionLogs::begin(unfinished.c_str(),i,path,sizeof(path)));
        std::ofstream(fs::path(path)/"ds3ds.log")<<"retained incomplete "<<i;
    }
    char rejected[256];CHECK(!ds::app::SessionLogs::begin(unfinished.c_str(),100,rejected,sizeof(rejected)));
    count=0;
    for(const auto& entry:fs::directory_iterator(unfinished)) {
        ++count;CHECK(!fs::exists(entry.path()/".complete"));
        std::ifstream f(entry.path()/"ds3ds.log");std::getline(f,value);CHECK(value.find("retained incomplete ")==0);
    }
    CHECK(count==16);
    const auto unavailable=root/"unavailable";fs::create_directory(unavailable);CHECK(chmod(unavailable.c_str(),0)==0);
    CHECK(!ds::app::SessionLogs::begin(unavailable.c_str(),1,rejected,sizeof(rejected)));
    CHECK(chmod(unavailable.c_str(),0700)==0);
    ds::setTextOutputFallback(false);bool queued=true;
    CHECK(!ds::openTextOutput(critical.c_str(),0,&queued) && !queued);CHECK(fs::file_size(critical)==8);
    const auto absent=(root/"never-created.csv").string();
    CHECK(!ds::openTextOutput(absent.c_str(),0,&queued) && !fs::exists(absent));
    ds::AsyncWriter closed;CHECK(closed.init(4096,&sink));closed.closeInput();ds::setDefaultWriter(&closed);
    CHECK(!ds::openTextOutput(critical.c_str(),0,&queued) && !queued);CHECK(fs::file_size(critical)==8);
    ds::setDefaultWriter(nullptr);closed.shutdown();ds::setTextOutputFallback(true);
    sink.shutdown();fs::remove_all(root);
    std::puts("session logs PASS unique roots, owned retention, 17th incomplete admission refused without file loss, inaccessible root, no-stdio fallback, bounded writer bytes");
}
