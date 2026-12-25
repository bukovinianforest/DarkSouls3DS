// Builds an events.dsq in memory for host tests: events line by line, the starts and the placed things.
#pragma once
#include "engine/assets/dsm_format.h"
#include "engine/core/crc32.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
struct EventScript {
    // Argument bytes: a value per field, padded the way the game's files are (natural alignment).
    struct Args {
        std::vector<uint8_t> bytes;
        template<class T> Args& put(T v) {
            while(bytes.size()%sizeof(T))bytes.push_back(0);
            const auto* p=reinterpret_cast<const uint8_t*>(&v);bytes.insert(bytes.end(),p,p+sizeof(T));return *this;
        }
        Args& b(int v) { return put(int8_t(v)); }
        Args& h(int v) { return put(int16_t(v)); }
        Args& i(int v) { return put(int32_t(v)); }
        Args& f(float v) { return put(v); }
    };
    std::vector<dsf::EventRow> rows;
    std::vector<dsf::EventInstruction> lines;
    std::vector<dsf::EventParameter> parameters;
    std::vector<dsf::EventStart> starts;
    std::vector<uint8_t> arguments;
    std::vector<dsf::EventRegion> regions;
    std::vector<dsf::EventObject> objects;
    std::vector<dsf::EventDummy> dummies;
    std::vector<dsf::EventClip> clips;
    std::vector<dsf::EventObjAct> acts;
    std::vector<dsf::EventBreakable> breakables;
    std::vector<dsf::EventLift> lifts;
    std::vector<dsf::EventTravel> travels;
    std::vector<dsf::EventLadder> ladders;
    std::vector<dsf::EventSwitch> switches;
    std::vector<dsf::EventVfx> vfx;
    std::vector<dsf::EventText> texts;
    std::string text;
    std::vector<uint32_t> flags;                 // forgotten with the map
    uint32_t map=1000;

    uint32_t block(std::vector<uint8_t> bytes) {
        while(arguments.size()%4)arguments.push_back(0);
        const uint32_t at=uint32_t(arguments.size());arguments.insert(arguments.end(),bytes.begin(),bytes.end());return at;
    }
    EventScript& event(uint32_t id,int rest=0) {
        dsf::EventRow r{};r.id=id;r.first=uint32_t(lines.size());r.rest=uint8_t(rest);rows.push_back(r);return *this;
    }
    EventScript& line(int category,int index,const Args& a=Args()) {
        dsf::EventInstruction i{};i.category=uint16_t(category);i.index=uint8_t(index);i.size=uint8_t(a.bytes.size());
        i.arguments=block(a.bytes);lines.push_back(i);
        auto& r=rows.back();++r.count;
        r.conditions=uint8_t(r.conditions+(category<1000 || category==1001 || (category==2003 && (index==1 || index==18))));
        return *this;
    }
    EventScript& from(int read,int write,int size=4) {  // the last line takes start arguments
        auto& i=lines.back();if(!i.parameters)i.first_parameter=uint16_t(parameters.size());
        ++i.parameters;parameters.push_back({uint8_t(write),uint8_t(read),uint8_t(size),0});return *this;
    }
    EventScript& start(uint32_t id,int slot=0,const Args& a=Args(),bool initial=false) {
        dsf::EventStart s{};
        for(size_t k=0;k<rows.size();++k)if(rows[k].id==id)s.row=uint16_t(k);
        s.slot=slot;s.size=uint8_t(a.bytes.size());s.initial=initial;s.arguments=block(a.bytes);starts.push_back(s);return *this;
    }
    // RunEvent line and its start.
    static Args run(int slot,int id,const Args& a=Args()) { Args r;r.i(slot).i(id);r.bytes.insert(r.bytes.end(),a.bytes.begin(),a.bytes.end());return r; }
    void message(int id,const char* s) { texts.push_back({id,uint32_t(text.size())});text+=s;text.push_back('\0'); }

    std::vector<uint8_t> build() const {
        using namespace dsf;
        std::vector<SectionEntry> table;std::vector<uint8_t> body;
        constexpr uint32_t kSections=20;
        const uint32_t base=uint32_t(sizeof(FileHeader)+kSections*sizeof(SectionEntry));
        const auto add=[&](uint32_t type,const void* p,size_t bytes,size_t count) {
            while(body.size()%4)body.push_back(0);
            SectionEntry s{};s.type=type;s.offset=base+uint32_t(body.size());s.size=uint32_t(bytes);s.count=uint32_t(count);table.push_back(s);
            if(bytes)body.insert(body.end(),static_cast<const uint8_t*>(p),static_cast<const uint8_t*>(p)+bytes);
        };
        const auto rowsOf=[&](uint32_t type,const auto& v) { add(type,v.data(),v.size()*sizeof(v[0]),v.size()); };
        auto sorted=starts;
        std::stable_sort(sorted.begin(),sorted.end(),[](const EventStart& a,const EventStart& b) { return a.row!=b.row?a.row<b.row:a.slot<b.slot; });
        const EventInfo info{map,{}};
        add(kSecEventInfo,&info,sizeof(info),1);rowsOf(kSecEventRows,rows);rowsOf(kSecEventInstructions,lines);
        rowsOf(kSecEventParameters,parameters);rowsOf(kSecEventArguments,arguments);rowsOf(kSecEventStarts,sorted);
        rowsOf(kSecEventRegions,regions);rowsOf(kSecEventObjects,objects);rowsOf(kSecEventDummies,dummies);rowsOf(kSecEventClips,clips);
        rowsOf(kSecEventObjActs,acts);rowsOf(kSecEventBreakables,breakables);rowsOf(kSecEventLifts,lifts);rowsOf(kSecEventTravels,travels);
        rowsOf(kSecEventLadders,ladders);rowsOf(kSecEventSwitches,switches);rowsOf(kSecEventVfx,vfx);
        rowsOf(kSecEventTexts,texts);add(kSecEventTextData,text.data(),text.size(),text.size());rowsOf(kSecEventFlags,flags);
        std::vector<uint8_t> out(base);out.insert(out.end(),body.begin(),body.end());
        std::memcpy(out.data()+sizeof(FileHeader),table.data(),table.size()*sizeof(SectionEntry));
        FileHeader h{};h.magic=kEventMagic;h.version=kEventVersion;h.header_size=sizeof(h);h.file_size=h.meta_end=uint32_t(out.size());
        h.section_table_offset=sizeof(h);h.section_count=kSections;h.meta_crc32=ds::crc32(out.data()+sizeof(h),out.size()-sizeof(h));
        std::memcpy(out.data(),&h,sizeof(h));
        return out;
    }
    std::string store(const std::string& dir) const {
        const auto bytes=build();const std::string path=dir+"/events.dsq";
        if(FILE* f=std::fopen(path.c_str(),"wb")){std::fwrite(bytes.data(),1,bytes.size(),f);std::fclose(f);}
        return path;
    }
};
