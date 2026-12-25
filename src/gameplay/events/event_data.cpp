#include "event_data.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "engine/core/crc32.h"
#include "engine/core/finite.h"
namespace ds::gameplay::events {
namespace {
constexpr uint32_t kMaxFile=512u<<10;
template<class T> LoadError section(const uint8_t* file,const dsf::FileHeader& h,uint32_t type,Table<T>* out) {
    const auto* table=reinterpret_cast<const dsf::SectionEntry*>(file+h.section_table_offset);
    for(uint32_t i=0;i<h.section_count;++i) {
        const auto& s=table[i];
        if(s.type!=type)continue;
        if(s.offset%4 || uint64_t(s.count)*sizeof(T)!=s.size || uint64_t(s.offset)+s.size>h.meta_end)return LoadError::BadSectionTable;
        out->rows=reinterpret_cast<const T*>(file+s.offset);out->count=s.count;
        return LoadError::None;
    }
    return LoadError::MissingSection;
}
template<int N> bool finite(const float (&v)[N]) {
    for(float x:v)if(!ds::isFinite(x))return false;
    return true;
}
template<size_t N> bool terminated(const char (&name)[N]) { return std::memchr(name,0,sizeof(name))!=nullptr; }
}
LoadError EventData::load(const char* path,uint32_t map) {
    unload();
    FILE* f=path?std::fopen(path,"rb"):nullptr;
    if(!f)return LoadError::FileNotFound;
    std::fseek(f,0,SEEK_END);const long size=std::ftell(f);std::fseek(f,0,SEEK_SET);
    LoadError e=LoadError::None;
    if(size<long(sizeof(dsf::FileHeader)) || size>long(kMaxFile))e=LoadError::Truncated;
    else if(!(file_=static_cast<uint8_t*>(std::malloc(size_t(size)))))e=LoadError::OutOfMemory;
    else if(std::fread(file_,1,size_t(size),f)!=size_t(size))e=LoadError::ReadFailed;
    std::fclose(f);
    if(e==LoadError::None)e=bind(uint32_t(size),map);
    if(e!=LoadError::None)unload();
    return e;
}
void EventData::unload() {
    std::free(file_);file_=nullptr;bytes_=0;
    events={};instructions={};parameters={};starts={};regions={};objects={};dummies={};riders={};clips={};acts={};breakables={};lifts={};ladders={};
    switches={};vfx={};travels={};treasures={};texts={};flags={};arguments={};text={};
}
LoadError EventData::bind(uint32_t size,uint32_t map) {
    const auto& h=*reinterpret_cast<const dsf::FileHeader*>(file_);
    if(h.magic!=dsf::kEventMagic)return LoadError::BadMagic;
    if(h.version!=dsf::kEventVersion)return LoadError::BadVersion;
    if(h.file_size!=size || h.header_size!=sizeof(h) || h.section_table_offset!=sizeof(h) || h.meta_end>size)return LoadError::Truncated;
    if(h.section_count>64 || sizeof(h)+h.section_count*sizeof(dsf::SectionEntry)>h.meta_end)return LoadError::BadSectionTable;
    if(crc32(file_+sizeof(h),h.meta_end-sizeof(h))!=h.meta_crc32)return LoadError::CrcMismatch;
    Table<dsf::EventInfo> info;
    LoadError e=LoadError::None;
    const auto bindTo=[&](uint32_t type,auto* out) { if(e==LoadError::None)e=section(file_,h,type,out); };
    bindTo(dsf::kSecEventInfo,&info);bindTo(dsf::kSecEventRows,&events);bindTo(dsf::kSecEventInstructions,&instructions);
    bindTo(dsf::kSecEventParameters,&parameters);bindTo(dsf::kSecEventArguments,&arguments);bindTo(dsf::kSecEventStarts,&starts);
    bindTo(dsf::kSecEventRegions,&regions);bindTo(dsf::kSecEventObjects,&objects);bindTo(dsf::kSecEventDummies,&dummies);
    bindTo(dsf::kSecEventClips,&clips);bindTo(dsf::kSecEventObjActs,&acts);bindTo(dsf::kSecEventLadders,&ladders);
    bindTo(dsf::kSecEventBreakables,&breakables);bindTo(dsf::kSecEventLifts,&lifts);
    bindTo(dsf::kSecEventSwitches,&switches);bindTo(dsf::kSecEventVfx,&vfx);bindTo(dsf::kSecEventTravels,&travels);bindTo(dsf::kSecEventTexts,&texts);
    bindTo(dsf::kSecEventTextData,&text);bindTo(dsf::kSecEventFlags,&flags);
    if(e!=LoadError::None)return e;
    if(section(file_,h,dsf::kSecEventTreasures,&treasures)==LoadError::BadSectionTable)return LoadError::BadSectionTable;
    if(section(file_,h,dsf::kSecEventRiders,&riders)==LoadError::BadSectionTable)return LoadError::BadSectionTable;
    const auto holds=[](uint32_t first,uint32_t n,uint32_t all) { return first<=all && n<=all-first; };
    bool ok=info.count==1 && info[0].map==map && (!text.count || !text[text.count-1]);
    for(uint32_t i=0;ok && i<events.count;++i)
        ok=holds(events[i].first,events[i].count,instructions.count) && events[i].rest<=2 && (!i || events[i-1].id<events[i].id);
    for(const auto& i:instructions) {
        ok=ok && i.size<=dsf::kMaxInstructionArguments && i.arguments%4==0 && holds(i.arguments,i.size,arguments.count) &&
            holds(i.first_parameter,i.parameters,parameters.count);
        for(uint32_t k=0;ok && k<i.parameters;++k)ok=uint32_t(parameters[i.first_parameter+k].write)+parameters[i.first_parameter+k].size<=i.size;
        if(!ok)break;
    }
    for(uint32_t i=0;ok && i<starts.count;++i) {
        const auto& s=starts[i];
        ok=s.row<events.count && s.size<=dsf::kMaxEventArguments && s.arguments%4==0 && holds(s.arguments,s.size,arguments.count) &&
            (!i || starts[i-1].row<s.row || (starts[i-1].row==s.row && starts[i-1].slot<=s.slot));
    }
    for(const auto& r:regions)ok=ok && r.shape<=dsf::kEventRegionBox && finite(r.position) && finite(r.axis_x) && finite(r.axis_z) && finite(r.size);
    for(const auto& o:objects)ok=ok && terminated(o.part) && finite(o.position) && finite(o.rotation) && holds(o.first_dummy,o.dummies,dummies.count);
    for(const auto& d:dummies)ok=ok && finite(d.position) && finite(d.forward) && d.lift<int32_t(lifts.count);
    ok=ok && (!riders.count || riders.count==dummies.count);
    for(const auto& r:riders)ok=ok && terminated(r.bone);
    for(const auto& l:lifts)ok=ok && l.object<objects.count && terminated(l.part) && terminated(l.bone) &&
        ds::isFinite(l.low) && ds::isFinite(l.high) && l.low<=0 && l.high>=0;
    for(const auto& a:acts)ok=ok && a.object<objects.count && ds::isFinite(a.distance);
    for(const auto& b:breakables)ok=ok && b.object<objects.count && finite(b.box_center) && finite(b.box_half);
    for(const auto& s:switches)ok=ok && terminated(s.part);
    for(const auto& t:travels)ok=ok && finite(t.position) && ds::isFinite(t.yaw);
    for(const auto& v:vfx)ok=ok && finite(v.position) && finite(v.forward);
    for(const auto& t:treasures)ok=ok && finite(t.position) && finite(t.shine) && t.object<int32_t(objects.count);
    for(const auto& t:texts)ok=ok && t.offset<text.count;
    for(uint32_t i=1;i<flags.count;++i)ok=ok && flags[i-1]<flags[i];
    if(!ok)return LoadError::BadReference;
    bytes_=size;
    return LoadError::None;
}
int EventData::object(int32_t entity) const {
    if(entity>0)for(uint32_t i=0;i<objects.count;++i)if(objects[i].entity==entity)return int(i);
    return -1;
}
const dsf::EventDummy* EventData::dummy(const dsf::EventObject& o,int32_t id) const {
    for(uint32_t i=0;i<o.dummies;++i)if(dummies[o.first_dummy+i].id==id)return &dummies[o.first_dummy+i];
    return nullptr;
}
const dsf::EventClip* EventData::clip(const dsf::EventObject& o,int32_t id) const {
    if(o.model>=0)for(const auto& c:clips)if(c.model==o.model && c.id==id)return &c;
    return nullptr;
}
const char* EventData::message(int32_t id) const {
    for(const auto& t:texts)if(t.id==id)return text.rows+t.offset;
    return nullptr;
}
bool inside(const dsf::EventRegion& r,const Vec3& p) {
    const float dx=p.x-r.position[0],dy=p.y-r.position[1],dz=p.z-r.position[2];
    switch(r.shape) {
    case dsf::kEventRegionSphere:return dx*dx+dy*dy+dz*dz<=r.size[0]*r.size[0];
    case dsf::kEventRegionCylinder:return dx*dx+dz*dz<=r.size[0]*r.size[0] && dy>=0 && dy<=r.size[1];
    case dsf::kEventRegionBox:
        return std::fabs(dx*r.axis_x[0]+dz*r.axis_x[1])<=r.size[0]*.5f && std::fabs(dx*r.axis_z[0]+dz*r.axis_z[1])<=r.size[2]*.5f &&
            dy>=0 && dy<=r.size[1];
    default:return false;
    }
}
Vec3 forward(const dsf::EventRegion& r) {
    const Vec3 f(r.axis_z[0],0,r.axis_z[1]);
    const float n=length(f);
    return n>1e-4f?f*(1/n):Vec3(0,0,1);
}
Vec3 across(const dsf::EventRegion& a,const dsf::EventRegion& b,const Vec3& p) {
    const auto stretch=[](float from,float to){return from>0?to/from:1.f;};
    const float dx=p.x-a.position[0],dz=p.z-a.position[2];
    const float x=(dx*a.axis_x[0]+dz*a.axis_x[1])*stretch(a.size[0],b.size[0]),z=(dx*a.axis_z[0]+dz*a.axis_z[1])*stretch(a.size[2],b.size[2]);
    return Vec3(b.position[0]+x*b.axis_x[0]+z*b.axis_z[0],b.position[1]+(p.y-a.position[1])*stretch(a.size[1],b.size[1]),
                b.position[2]+x*b.axis_x[1]+z*b.axis_z[1]);
}
} // namespace ds::gameplay::events
