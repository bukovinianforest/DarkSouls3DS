#include "render_preset.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
namespace ds::renderlab {
const char* presetError(PresetError e){switch(e){case PresetError::None:return "OK";case PresetError::Missing:return "not found";case PresetError::Io:return "I/O error";case PresetError::Invalid:return "invalid preset";case PresetError::Incompatible:return "incompatible identity";case PresetError::Capacity:return "override capacity";case PresetError::ReplaceFailed:return "replace unavailable";}return "unknown";}
static char* trim(char* s){while(*s==' '||*s=='\t'||*s=='\r')++s;size_t n=std::strlen(s);while(n&&(s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r'||s[n-1]=='\n'))s[--n]=0;return s;}
PresetResult loadPreset(const char* path,const char* asset,Preset* out){
    if(!path||!out||!validAsset(asset))return {PresetError::Invalid};
    FILE* f=std::fopen(path,"r");if(!f)return {errno==ENOENT?PresetError::Missing:PresetError::Io};
    Preset p;std::memcpy(p.asset,asset,41);PresetResult result;unsigned identities=0,global_mask=0,section=0;
    Override* current=nullptr;bool global_seen=false;char buffer[256];unsigned total=0;
    while(std::fgets(buffer,sizeof(buffer),f)){
        ++result.line;total+=std::strlen(buffer);
        if(total>16384 || (!std::strchr(buffer,'\n')&&!std::feof(f))){result.error=PresetError::Invalid;break;}
        char* s=trim(buffer);if(!*s||*s=='#'||*s==';')continue;
        if(*s=='['){
            char* end=std::strchr(s,']');if(!end||end[1]){result.error=PresetError::Invalid;break;}*end=0;++s;current=nullptr;
            if(!std::strcmp(s,"renderlab")){if(section||identities){result.error=PresetError::Invalid;break;}section=1;}
            else if(!std::strcmp(s,"global")){if(global_seen){result.error=PresetError::Invalid;break;}global_seen=true;section=2;}
            else{
                const bool material=!std::strncmp(s,"material:",9);const bool map=!std::strncmp(s,"map:",4);
                if(!material&&!map){result.error=PresetError::Invalid;break;}
                char* name=s+(material?9:4);uint64_t id=0;
                if(material){char* comma=std::strchr(name,',');if(!comma||std::strlen(comma+1)!=16){result.error=PresetError::Invalid;break;}*comma++=0;
                    for(unsigned i=0;i<16;++i)if(!((comma[i]>='0'&&comma[i]<='9')||(comma[i]>='a'&&comma[i]<='f'))){result.error=PresetError::Invalid;break;}
                    if(result.error!=PresetError::None)break;id=std::strtoull(comma,nullptr,16);if(!id){result.error=PresetError::Invalid;break;}}
                if(!validMap(name)){result.error=PresetError::Invalid;break;}
                auto& n=material?p.material_count:p.map_count;auto* list=material?p.materials:p.maps;
                if(n==(material?Preset::kMaterials:Preset::kMaps)){result.error=PresetError::Capacity;break;}
                current=&list[n++];std::snprintf(current->map,sizeof(current->map),"%s",name);current->material=id;section=3;
            }
            continue;
        }
        char* eq=std::strchr(s,'=');if(!eq||!section){result.error=PresetError::Invalid;break;}*eq++=0;char* key=trim(s);char* value=trim(eq);
        if(section==1){
            unsigned bit=0;bool correct=false;
            if(!std::strcmp(key,"schema")){bit=1;correct=!std::strcmp(value,"1");}
            else if(!std::strcmp(key,"renderer")){bit=2;correct=!std::strcmp(value,kRenderer);}
            else if(!std::strcmp(key,"asset")){bit=4;correct=!std::strcmp(value,asset);}
            else{++result.unknown;continue;}
            if(identities&bit){result.error=PresetError::Invalid;break;}identities|=bit;
            if(!correct){result.error=PresetError::Incompatible;break;}
        }else{
            unsigned index=0;while(index<kParams&&std::strcmp(key,parameter(Param(index)).key))++index;
            if(index==kParams){++result.unknown;continue;}
            char* tail=nullptr;errno=0;const float number=std::strtof(value,&tail);
            Values& v=section==2?p.global:current->values;
            const unsigned bit=1u<<index;const unsigned mask=section==2?global_mask:current->mask;
            if(!*value||errno||!tail||*tail||(mask&bit)||!v.set(Param(index),number)||(current&&current->material&&!parameter(Param(index)).material)){
                result.error=PresetError::Invalid;break;}
            if(section==2)global_mask|=bit;else current->mask|=bit;
        }
    }
    if(std::ferror(f))result.error=PresetError::Io;
    if(std::fclose(f)!=0)result.error=PresetError::Io;
    if(result.ok()&&(identities!=7||!p.valid()))result.error=PresetError::Invalid;
    if(result.ok())*out=p;return result;
}
PresetResult savePreset(const char* path,const Preset& p){
    if(!path||!p.valid())return {PresetError::Invalid};char temp[224];
    const int length=std::snprintf(temp,sizeof(temp),"%s.tmp",path);if(length<0||size_t(length)>=sizeof(temp))return {PresetError::Invalid};
    const int fd=::open(temp,O_WRONLY|O_CREAT|O_EXCL,0600);if(fd<0)return {PresetError::Io};
    FILE* f=::fdopen(fd,"w");if(!f){::close(fd);std::remove(temp);return {PresetError::Io};}
    bool ok=std::fprintf(f,"[renderlab]\nschema=%u\nrenderer=%s\nasset=%s\n[global]\n",kSchema,kRenderer,p.asset)>0;
    for(unsigned i=0;i<kParams;++i)ok=(std::fprintf(f,"%s=%.9g\n",parameter(Param(i)).key,double(p.global.v[i]))>0)&&ok;
    for(unsigned group=0;group<2;++group){
        const auto* list=group?p.materials:p.maps;unsigned count=group?p.material_count:p.map_count;
        for(unsigned i=0;i<count;++i){const auto& o=list[i];
            if(group)ok=(std::fprintf(f,"[material:%s,%016llx]\n",o.map,(unsigned long long)o.material)>0)&&ok;
            else ok=(std::fprintf(f,"[map:%s]\n",o.map)>0)&&ok;
            for(unsigned n=0;n<kParams;++n)if(o.mask&(1u<<n))ok=(std::fprintf(f,"%s=%.9g\n",parameter(Param(n)).key,double(o.values.v[n]))>0)&&ok;
        }
    }
    if(std::fflush(f)!=0||std::ferror(f))ok=false;if(std::fclose(f)!=0)ok=false;
    Preset verify;const auto parsed=ok?loadPreset(temp,p.asset,&verify):PresetResult{PresetError::Io};
    // Field-wise roundtrip, not struct padding or uninitialised bytes.
    auto same=[](const Values& a,const Values& b){for(unsigned i=0;i<kParams;++i)if(a.v[i]!=b.v[i])return false;return true;};
    bool equal=parsed.ok()&&same(p.global,verify.global)&&p.map_count==verify.map_count&&p.material_count==verify.material_count;
    for(unsigned group=0;equal&&group<2;++group){const auto* a=group?p.materials:p.maps;const auto* b=group?verify.materials:verify.maps;unsigned n=group?p.material_count:p.map_count;
        for(unsigned i=0;i<n;++i)equal=equal&&!std::strcmp(a[i].map,b[i].map)&&a[i].material==b[i].material&&a[i].mask==b[i].mask&&same(a[i].values,b[i].values);}
    if(!equal){std::remove(temp);return {PresetError::Io};}
    if(std::rename(temp,path)!=0){std::remove(temp);return {PresetError::ReplaceFailed};}return {};
}
} // namespace ds::renderlab
