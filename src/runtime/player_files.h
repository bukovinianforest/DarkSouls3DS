// Where the player's files lie on the card. Every map shares one folder, <root>/chars/c0000: the c0000
// variants, the weapon class packs (wp_aNN.dsa), the armor packs (ar_<id>.dsa) and their textures. A file
// in the map's own folder, <root>/maps/<map>/chars/c0000, wins: the map's action pack wp_a99.dsa, and a
// c0000 that holds clips only that map plays (m10_01, the Undead Parish).
#pragma once
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
namespace ds::runtime {
// map_dir: <root>/maps/<map>/chars/c0000. Fills `out` with <root>/chars/c0000; false when the path has
// another form or does not fit.
inline bool sharedPlayerDir(const char* map_dir, char* out, size_t size) {
    const char* maps=nullptr;
    for(const char* p=std::strstr(map_dir,"/maps/");p;p=std::strstr(p+1,"/maps/"))maps=p;
    if(!maps)return false;
    const int n=std::snprintf(out,size,"%.*s/chars/c0000",int(maps-map_dir),map_dir);
    return n>0 && size_t(n)<size;
}
// Fills `out` with the folder that holds `file`: the map's, else the shared one, else the map's again
// (the caller's open then fails and names it). One or two directory lookups: at a load or an equipment
// change, never per frame. False only when the path does not fit.
inline bool playerFileDir(const char* map_dir, const char* file, char* out, size_t size) {
    char path[256];
    struct stat info;
    const int n=std::snprintf(path,sizeof(path),"%s/%s",map_dir,file);
    if(!map_dir[0] || n<=0 || size_t(n)>=sizeof(path))return false;
    if(stat(path,&info)!=0 && sharedPlayerDir(map_dir,out,size)) {
        const int m=std::snprintf(path,sizeof(path),"%s/%s",out,file);
        if(m>0 && size_t(m)<sizeof(path) && stat(path,&info)==0)return true;
    }
    const int k=std::snprintf(out,size,"%s",map_dir);
    return k>0 && size_t(k)<size;
}
inline bool playerFileExists(const char* map_dir, const char* file) {
    char dir[224],path[256];
    struct stat info;
    if(!playerFileDir(map_dir,file,dir,sizeof(dir)))return false;
    const int n=std::snprintf(path,sizeof(path),"%s/%s",dir,file);
    return n>0 && size_t(n)<sizeof(path) && stat(path,&info)==0;
}
}  // namespace ds::runtime
