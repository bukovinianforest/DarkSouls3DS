#pragma once
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ds::app {
// Startup/shutdown only. Never traverse symlinks or remove an unrecognized file.
// A stopped writer marks completion; unjoined/crashed sessions are retained and
// never recycled by a new process. Refuse diagnostic admission if all retained
// slots are incomplete; GameApp continues without diagnostic files.
class SessionLogs {
public:
    static constexpr unsigned kRetained=16;
    static constexpr const char* kOwner="DarkSouls3DS log session v1\n";
    static bool begin(const char* base,uint32_t seed,char* out,size_t capacity) {
        if(!base || !*base || !out || !capacity)return false;
        DIR* dir=opendir(base);if(!dir)return false;
        unsigned count=0;char oldest[256]{};time_t oldest_time=0;
        while(auto* e=readdir(dir))if(sessionName(e->d_name)) {
            char path[256];if(!join(base,e->d_name,path,sizeof(path)) || !owned(path))continue;
            ++count;char done[256];struct stat st{};
            if(join(path,".complete",done,sizeof(done)) && lstat(done,&st)==0 && S_ISREG(st.st_mode) &&
               safeTree(path,false) && (!oldest[0] || st.st_mtime<oldest_time)) {
                std::snprintf(oldest,sizeof(oldest),"%s",path);oldest_time=st.st_mtime;
            }
        }
        closedir(dir);
        if(count>=kRetained) {
            if(count>kRetained || !oldest[0])return false;
        }
        for(unsigned attempt=0;attempt<128;++attempt) {
            const int n=std::snprintf(out,capacity,"%s/r%08lx",base,(unsigned long)(seed+attempt));
            if(n<=0 || size_t(n)>=capacity){out[0]=0;return false;}
            if(mkdir(out,0777)!=0){if(errno==EEXIST)continue;return false;}
            char marker[256];if(!join(out,".owner",marker,sizeof(marker))){rmdir(out);return false;}
            FILE* f=std::fopen(marker,"wx");if(!f){rmdir(out);return false;}
            const bool written=std::fputs(kOwner,f)>=0;const bool closed=std::fclose(f)==0;
            if(!written || !closed){unlink(marker);rmdir(out);return false;}
            // Do not sacrifice a completed diagnostic until the new session is
            // actually admitted (short paths, mkdir and marker writes can fail).
            if(count>=kRetained && (!safeTree(oldest,true) || rmdir(oldest)!=0)) {
                unlink(marker);rmdir(out);return false;
            }
            return written&&closed;
        }
        out[0]=0;return false;
    }
    static bool completeLog(const char* log) {
        if(!log)return false;
        char root[256];
        if(std::strlen(log)>=sizeof(root))return false;
        std::strcpy(root,log);char* slash=std::strrchr(root,'/');if(!slash)return false;*slash=0;
        if(!owned(root))return false;
        char path[256];if(!join(root,".complete",path,sizeof(path)))return false;
        FILE* f=std::fopen(path,"wx");if(!f)return false;
        const bool written=std::fputs(kOwner,f)>=0;const bool closed=std::fclose(f)==0;
        return written&&closed;
    }
private:
    static bool join(const char* a,const char* b,char* out,size_t cap) {
        const int n=std::snprintf(out,cap,"%s/%s",a,b);return n>0 && size_t(n)<cap;
    }
    static bool sessionName(const char* name) {
        if(std::strlen(name)!=9 || name[0]!='r')return false;
        for(unsigned i=1;i<9;++i)if(!((name[i]>='0'&&name[i]<='9') || (name[i]>='a'&&name[i]<='f')))return false;
        return true;
    }
    static bool owned(const char* root) {
        struct stat st{};if(lstat(root,&st)!=0 || !S_ISDIR(st.st_mode))return false;
        char path[256];if(!join(root,".owner",path,sizeof(path)) || lstat(path,&st)!=0 || !S_ISREG(st.st_mode))return false;
        FILE* f=std::fopen(path,"r");if(!f)return false;char text[64]{};
        const size_t n=std::fread(text,1,sizeof(text)-1,f);const bool closed=std::fclose(f)==0;
        return closed && n==std::strlen(kOwner) && !std::strcmp(text,kOwner);
    }
    static bool allowedFile(const char* name) {
        const size_t n=std::strlen(name);
        return !std::strcmp(name,".owner") || !std::strcmp(name,".complete") ||
            !std::strcmp(name,"ds3ds.log") || !std::strcmp(name,"screenshot_top.ppm") ||
            !std::strcmp(name,"screenshot_bottom.ppm") ||
            (( !std::strncmp(name,"gameplay_",9) || !std::strncmp(name,"profile_",8) ||
               !std::strncmp(name,"benchmark_",10)) && n>4 && !std::strcmp(name+n-4,".csv"));
    }
    static bool mapDirectory(const char* name) {
        if(name[0]!='s' || !name[1])return false;
        for(const char* p=name+1;*p;++p)if(*p<'0'||*p>'9')return false;
        return std::strlen(name)<=11;
    }
    static bool safeTree(const char* root,bool remove,unsigned depth=0) {
        DIR* dir=opendir(root);if(!dir)return false;bool ok=true;
        while(auto* e=readdir(dir)) {
            if(!std::strcmp(e->d_name,".") || !std::strcmp(e->d_name,".."))continue;
            char path[256];struct stat st{};
            if(!join(root,e->d_name,path,sizeof(path)) || lstat(path,&st)!=0){ok=false;break;}
            if(S_ISREG(st.st_mode)) {
                if(!allowedFile(e->d_name) || (remove && unlink(path)!=0)){ok=false;break;}
            } else if(!depth && S_ISDIR(st.st_mode) && mapDirectory(e->d_name)) {
                if(!safeTree(path,false,1) || (remove && (!safeTree(path,true,1) || rmdir(path)!=0))){ok=false;break;}
            } else {ok=false;break;}
        }
        closedir(dir);return ok;
    }
};
} // namespace ds::app
