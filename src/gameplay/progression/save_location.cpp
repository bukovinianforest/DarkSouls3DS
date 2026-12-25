#include "save_location.h"
#include <initializer_list>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
namespace ds::gameplay {
namespace {
bool exists(const char* p) { struct stat st{}; return stat(p,&st)==0; }
bool parentDirs(const char* path) {
    char tmp[256];const size_t n=std::strlen(path);if(n>=sizeof(tmp))return false;
    std::memcpy(tmp,path,n+1);
    for(char* p=tmp+1;*p;++p)if(*p=='/') {
        *p=0;
        if(std::strchr(tmp,':')!=tmp+std::strlen(tmp)-1 && mkdir(tmp,0777)!=0 && errno!=EEXIST)return false;
        *p='/';
    }
    return true;
}
bool equalSave(const AsylumSaveData& a,const AsylumSaveData& b) {
    uint8_t aa[AsylumSaveCodec::kMaxEncodedBytes],bb[AsylumSaveCodec::kMaxEncodedBytes];
    const auto n=AsylumSaveCodec::encode(a,aa,sizeof(aa)), m=AsylumSaveCodec::encode(b,bb,sizeof(bb));
    return n && n==m && std::memcmp(aa,bb,n)==0;
}
bool legacyPath(const char* root, const char* name, char* out, size_t cap) {
    const int n=std::snprintf(out,cap,"%s/%s/asylum_progress.bin",root,name);
    return n>0&&size_t(n)<cap;
}
}
bool asylumSavePath(const char* root,const char* override_dir,char* out,size_t cap) {
    if(!root||!*root||!out||!cap)return false;
    char directory[224]{};
    if(override_dir&&*override_dir) {
        if(std::strlen(override_dir)>=sizeof(directory))return false;
        std::strcpy(directory,override_dir);
    } else if(const char* assets=std::strstr(root,"/assets/")) {
        const size_t n=size_t(assets-root);if(n+7>=sizeof(directory))return false;
        std::memcpy(directory,root,n);std::strcpy(directory+n,"/saves");
    } else {
        // Unversioned roots are already stable; keep their existing save path for compatibility.
        if(std::strlen(root)>=sizeof(directory))return false;
        std::strcpy(directory,root);
    }
    const int n=std::snprintf(out,cap,"%s/asylum_progress.bin",directory);
    return n>0&&size_t(n)<cap;
}
static SaveMigration inspectOrPrepare(const char* root,const char* dest,AsylumSaveData* loaded,bool migrate_legacy,bool read_only) {
    if(!root||!dest||!loaded)return SaveMigration::IoError;
    // Before Continue, recovery, quarantine or migration touch the slot.
    switch(AsylumSaveCodec::checkSlotVersion(dest)) {
    case AsylumSaveCodec::SlotStatus::NoNewerVersion: break;
    case AsylumSaveCodec::SlotStatus::NewerVersion: return SaveMigration::NewerVersion;
    case AsylumSaveCodec::SlotStatus::IoError: return SaveMigration::IoError;
    }
    if(AsylumSaveCodec::loadPrimaryFile(dest,loaded))return SaveMigration::Existing;
    char backup[256];if(std::snprintf(backup,sizeof(backup),"%s.bak",dest)>=int(sizeof(backup)))return SaveMigration::IoError;
    if(AsylumSaveCodec::loadPrimaryFile(backup,loaded)) {
        if(read_only)return SaveMigration::Recovered;
        // Preserve the corrupt primary, then recover from the validated backup. Never replace it
        // with a fresh game, and never overwrite a previous quarantine file.
        if(exists(dest)) {
            bool moved=false;char quarantine[256];
            for(unsigned i=0;i<32;++i) {
                if(std::snprintf(quarantine,sizeof(quarantine),"%s.corrupt-%u",dest,i)>=int(sizeof(quarantine)))break;
                if(!exists(quarantine)){moved=std::rename(dest,quarantine)==0;break;}
            }
            if(!moved)return SaveMigration::IoError;
        }
        return AsylumSaveCodec::saveFile(dest,*loaded)?SaveMigration::Recovered:SaveMigration::IoError;
    }
    if(exists(dest)||exists(backup))
        return AsylumSaveCodec::unknownDevelopmentFile(exists(dest)?dest:backup)?SaveMigration::Development:SaveMigration::Corrupt;
    if(read_only){
        char pending[256];
        const int n=std::snprintf(pending,sizeof(pending),"%s.tmp",dest);
        if(n<0||n>=int(sizeof(pending)))return SaveMigration::IoError;
        if(exists(pending))return SaveMigration::Corrupt;
    }
    if(!migrate_legacy)return (read_only||parentDirs(dest))?SaveMigration::NewGame:SaveMigration::IoError;
    AsylumSaveData candidate{};bool found=false, corrupt=false;
    auto consider=[&](const char* p) {
        AsylumSaveData save{};
        if(!AsylumSaveCodec::loadFile(p,&save)) { if(exists(p))corrupt=true;return true; }
        if(found&&!equalSave(candidate,save))return false;
        candidate=save;found=true;return true;
    };
    char legacy[256];
    if(std::snprintf(legacy,sizeof(legacy),"%s/asylum_progress.bin",root)>=int(sizeof(legacy)))return SaveMigration::IoError;
    if(std::strcmp(legacy,dest)!=0&&!consider(legacy))return SaveMigration::Ambiguous;
    if(const char* assets=std::strstr(root,"/assets/")) {
        char parent[224]{};const size_t len=size_t(assets-root)+7;
        if(len>=sizeof(parent))return SaveMigration::IoError;
        std::memcpy(parent,root,len);
        if(DIR* d=opendir(parent)) {
            bool ok=true;size_t count=0;
            while(dirent* e=readdir(d)) {
                if(e->d_name[0]=='.')continue;
                if(++count>256||!legacyPath(parent,e->d_name,legacy,sizeof(legacy))||!consider(legacy)){ok=false;break;}
            }
            closedir(d);if(!ok)return SaveMigration::Ambiguous;
        } else if(errno!=ENOENT)return SaveMigration::IoError;
    }
    if(!found) {
        if(corrupt)return SaveMigration::Corrupt;
        return (read_only||parentDirs(dest))?SaveMigration::NewGame:SaveMigration::IoError;
    }
    if(read_only){*loaded=candidate;return SaveMigration::Migrated;}
    if(!parentDirs(dest))return SaveMigration::IoError;
    char preserved[256];
    if(std::snprintf(preserved,sizeof(preserved),"%s.migration-backup",dest)>=int(sizeof(preserved)))return SaveMigration::IoError;
    // An interrupted migration may already have this backup; only reuse it if byte-equivalent.
    AsylumSaveData prior{};
    if(exists(preserved)) {
        if(!AsylumSaveCodec::loadFile(preserved,&prior)||!equalSave(candidate,prior))return SaveMigration::Ambiguous;
    } else if(!AsylumSaveCodec::saveFile(preserved,candidate))return SaveMigration::IoError;
    if(!AsylumSaveCodec::saveFile(dest,candidate))return SaveMigration::IoError;
    *loaded=candidate;return SaveMigration::Migrated;
}
SaveMigration prepareAsylumSave(const char* root,const char* dest,AsylumSaveData* loaded,bool legacy) {
    return inspectOrPrepare(root,dest,loaded,legacy,false);
}
SaveMigration inspectAsylumSave(const char* root,const char* dest,AsylumSaveData* loaded,bool legacy) {
    return inspectOrPrepare(root,dest,loaded,legacy,true);
}
bool archiveAsylumSave(const char* dest,char* archive,size_t capacity) {
    if(!dest||!*dest)return false;
    if(AsylumSaveCodec::checkSlotVersion(dest)!=AsylumSaveCodec::SlotStatus::NoNewerVersion)return false;
    if(archive){if(capacity<288)return false;archive[0]=0;}
    const char* suffix[]={"", ".bak", ".tmp"};
    char from[3][256]{},to[3][320]{},folder[288]{};bool present[3]{};bool any=false;
    for(unsigned i=0;i<3;++i){
        const int n=std::snprintf(from[i],sizeof(from[i]),"%s%s",dest,suffix[i]);
        if(n<0||n>=int(sizeof(from[i])))return false;
        struct stat st{};
        if(stat(from[i],&st)==0){if(!S_ISREG(st.st_mode))return false;present[i]=any=true;}
        else if(errno!=ENOENT)return false;
    }
    if(!any)return parentDirs(dest);
    bool created=false;
    for(unsigned i=0;i<100;++i){
        const int n=std::snprintf(folder,sizeof(folder),"%s.newgame-%02u",dest,i);
        if(n<0||n>=int(sizeof(folder)))return false;
        if(mkdir(folder,0777)==0){created=true;break;}
        if(errno!=EEXIST)return false;
    }
    if(!created)return false;
    for(unsigned i=0;i<3;++i)std::snprintf(to[i],sizeof(to[i]),"%s/progress%s",folder,suffix[i]);
    for(unsigned i=0;i<3;++i)if(present[i]&&std::rename(from[i],to[i])!=0){
        // Existing data always survives, even if a filesystem error also prevents rollback.
        for(unsigned j=0;j<i;++j)if(present[j])std::rename(to[j],from[j]);
        return false;
    }
    if(archive)std::snprintf(archive,capacity,"%s",folder);
    return true;
}
bool commitCreatedSave(const char* dest,const AsylumSaveData& candidate) {
    if(!dest || !parentDirs(dest))return false;
    // Refuse before staging, so a newer build's slot does not also gain a stale .create file.
    if(AsylumSaveCodec::checkSlotVersion(dest)!=AsylumSaveCodec::SlotStatus::NoNewerVersion)return false;
    char stage[256],archive[288]{};
    const int n=std::snprintf(stage,sizeof(stage),"%s.create",dest);
    if(n<0 || n>=int(sizeof(stage)))return false;
    // A leftover candidate is retained for diagnosis, never silently overwritten.
    if(exists(stage))return false;
    AsylumSaveData checked{};
    if(!AsylumSaveCodec::saveFile(stage,candidate) || !AsylumSaveCodec::loadPrimaryFile(stage,&checked) ||
       !equalSave(candidate,checked))return false;
    if(!archiveAsylumSave(dest,archive,sizeof(archive)))return false;
    if(std::rename(stage,dest)==0)return true;
    // Restore all previous active files if promotion fails. The archive is never deleted.
    if(archive[0])for(const char* suffix:{"",".bak",".tmp"}) {
        char from[320],to[256];std::snprintf(from,sizeof(from),"%s/progress%s",archive,suffix);
        std::snprintf(to,sizeof(to),"%s%s",dest,suffix);
        if(exists(from))std::rename(from,to);
    }
    return false;
}
const char* saveMigrationName(SaveMigration s) {
    switch(s){case SaveMigration::Existing:return "existing";case SaveMigration::NewGame:return "new-game";
    case SaveMigration::Recovered:return "recovered-backup-primary-preserved";
    case SaveMigration::NewerVersion:return "newer-version-preserved";
    case SaveMigration::Migrated:return "migrated-with-backup";case SaveMigration::Ambiguous:return "ambiguous-legacy-saves";
    case SaveMigration::Development:return "development-build-save-preserved";
    case SaveMigration::Corrupt:return "corrupt-save-preserved";default:return "io-error";}
}
const char* saveRefusalText(SaveMigration s) {
    switch(s){case SaveMigration::Existing:case SaveMigration::NewGame:case SaveMigration::Migrated:case SaveMigration::Recovered:return nullptr;
    case SaveMigration::NewerVersion:return "The save is from a newer version.";
    case SaveMigration::Development:return "The save is from an old test build.";
    case SaveMigration::Ambiguous:return "Several different old saves were found.";
    case SaveMigration::Corrupt:return "The save file is damaged.";
    default:return "The save could not be read.";}
}
} // namespace ds::gameplay
