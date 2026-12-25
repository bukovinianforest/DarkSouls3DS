#include "item_catalog.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include "engine/core/crc32.h"
namespace ds::gameplay::item_catalog {
namespace {
constexpr uint32_t kMaxFile=256u<<10,kMaxSections=8;
Catalog g_catalog;
// The details file stays open: a menu reads one record at a time.
struct Details {
    int file=-1;
    uint32_t captions=0,caption_count=0,icons=0,icon_count=0;
} g_details;

template<class T> bool bind(const uint8_t* file,const dsf::FileHeader& h,uint32_t type,const T** rows,uint32_t* count) {
    const auto* table=reinterpret_cast<const dsf::SectionEntry*>(file+h.section_table_offset);
    for(uint32_t i=0;i<h.section_count;++i) {
        const auto& s=table[i];
        if(s.type!=type)continue;
        if(s.offset%4 || uint64_t(s.count)*sizeof(T)!=s.size || uint64_t(s.offset)+s.size>h.meta_end)return false;
        *rows=reinterpret_cast<const T*>(file+s.offset);*count=s.count;
        return true;
    }
    return false;
}
bool readAt(int file,uint32_t offset,void* out,size_t size) {
    if(file<0 || ::lseek(file,off_t(offset),SEEK_SET)!=off_t(offset))return false;
    auto* at=static_cast<uint8_t*>(out);
    while(size) {
        const auto n=::read(file,at,size);
        if(n<=0)return false;
        at+=n;size-=size_t(n);
    }
    return true;
}
void closeDetails() {
    if(g_details.file>=0)::close(g_details.file);
    g_details=Details();
}
void openDetails(const char* path) {
    struct { dsf::FileHeader header;dsf::SectionEntry sections[kMaxSections]; } head;
    Details d;
    d.file=::open(path,O_RDONLY);
    const auto& h=head.header;
    if(!readAt(d.file,0,&head.header,sizeof(head.header)) || h.magic!=dsf::kItemDetailMagic || h.version!=dsf::kItemVersion ||
       h.section_table_offset!=sizeof(h) || h.section_count>kMaxSections ||
       !readAt(d.file,sizeof(h),head.sections,h.section_count*sizeof(dsf::SectionEntry))) {
        if(d.file>=0)::close(d.file);
        return;
    }
    for(uint32_t i=0;i<h.section_count;++i) {
        const auto& s=head.sections[i];
        if(uint64_t(s.offset)+s.size>h.file_size)continue;
        if(s.type==dsf::kSecItemCaptions && uint64_t(s.count)*dsf::kItemCaptionBytes==s.size)d.captions=s.offset,d.caption_count=s.count;
        if(s.type==dsf::kSecItemIcons && uint64_t(s.count)*kIconBytes==s.size)d.icons=s.offset,d.icon_count=s.count;
    }
    g_details=d;
}
bool readCaption(uint32_t row,char* out) {
    if(row>=g_details.caption_count || !readAt(g_details.file,g_details.captions+row*dsf::kItemCaptionBytes,out,dsf::kItemCaptionBytes)) {
        out[0]=0;return false;
    }
    out[dsf::kItemCaptionBytes-1]=0;
    return true;
}
bool readIcon(uint32_t index,uint8_t* texels) {
    return index<g_details.icon_count && readAt(g_details.file,g_details.icons+index*kIconBytes,texels,kIconBytes);
}
LoadError fail(LoadError e) { unload();return e; }
}

LoadError load(const char* directory) {
    unload();
    char path[160];
    if(!directory || std::snprintf(path,sizeof(path),"%s/catalog.dsi",directory)>=int(sizeof(path)))return LoadError::FileNotFound;
    FILE* f=std::fopen(path,"rb");
    if(!f)return LoadError::FileNotFound;
    std::fseek(f,0,SEEK_END);const long size=std::ftell(f);std::fseek(f,0,SEEK_SET);
    if(size<long(sizeof(dsf::FileHeader)) || size>long(kMaxFile)){std::fclose(f);return LoadError::Truncated;}
    auto* file=static_cast<uint8_t*>(std::malloc(size_t(size)));
    const bool read=file && std::fread(file,1,size_t(size),f)==size_t(size);
    std::fclose(f);
    g_catalog.file=file;
    if(!file)return LoadError::OutOfMemory;
    if(!read)return fail(LoadError::ReadFailed);
    const auto& h=*reinterpret_cast<const dsf::FileHeader*>(file);
    if(h.magic!=dsf::kItemMagic)return fail(LoadError::BadMagic);
    if(h.version!=dsf::kItemVersion)return fail(LoadError::BadVersion);
    if(h.file_size!=uint32_t(size) || h.header_size!=sizeof(h) || h.section_table_offset!=sizeof(h) || h.meta_end>h.file_size)
        return fail(LoadError::Truncated);
    if(h.section_count>kMaxSections || sizeof(h)+h.section_count*sizeof(dsf::SectionEntry)>h.meta_end)return fail(LoadError::BadSectionTable);
    if(crc32(file+sizeof(h),h.meta_end-sizeof(h))!=h.meta_crc32)return fail(LoadError::CrcMismatch);
    Catalog& c=g_catalog;uint32_t text=0,slots=0;
    if(!bind(file,h,dsf::kSecItems,&c.rows,&c.count) || !bind(file,h,dsf::kSecItemNames,&c.names,&text) ||
       !bind(file,h,dsf::kSecItemLots,&c.lots,&c.lot_count) || !bind(file,h,dsf::kSecItemLotSlots,&c.slots,&slots))
        return fail(LoadError::MissingSection);
    bind(file,h,dsf::kSecItemPrices,&c.prices,&c.price_count);
    bool ok=c.count && text && !c.names[text-1];
    for(uint32_t i=1;ok && i<c.price_count;++i)ok=c.prices[i-1].key<c.prices[i].key;
    for(uint32_t i=0;ok && i<c.count;++i)
        ok=c.rows[i].key && c.rows[i].name<text && c.rows[i].category<dsf::kItemCategoryCount && (!i || c.rows[i-1].key<c.rows[i].key);
    for(uint32_t i=0;ok && i<c.lot_count;++i)
        ok=uint32_t(c.lots[i].first)+c.lots[i].count<=slots && (!i || c.lots[i-1].id<c.lots[i].id);
    if(!ok)return fail(LoadError::BadReference);
    if(std::snprintf(path,sizeof(path),"%s/details.dsi",directory)<int(sizeof(path)))openDetails(path);
    if(g_details.caption_count==c.count)c.read_caption=readCaption;
    if(g_details.icon_count)c.read_icon=readIcon;
    g_active=&g_catalog;
    return LoadError::None;
}
void unload() {
    g_active=nullptr;
    closeDetails();
    std::free(g_catalog.file);
    g_catalog=Catalog();
}
} // namespace ds::gameplay::item_catalog
