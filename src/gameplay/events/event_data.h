// The event script of a map without a hand-written module, loaded from its events.dsq (dsm_format.h). Rows only: the
// interpreter is event_vm.h, what an instruction does is the runtime's (runtime/maps/scripted_map.h).
#pragma once
#include <cstdint>
#include "engine/assets/scene_file.h"
#include "engine/math3d.h"
namespace ds::gameplay::events {
template<class T> struct Table {
    const T* rows=nullptr;
    uint32_t count=0;
    const T* begin() const { return rows; }
    const T* end() const { return rows+count; }
    const T& operator[](uint32_t i) const { return rows[i]; }
};
class EventData {
public:
    EventData()=default;
    ~EventData() { unload(); }
    EventData(const EventData&)=delete;
    EventData& operator=(const EventData&)=delete;
    // Reads and checks the whole file: every index and offset below is safe afterwards. FileNotFound: no script.
    LoadError load(const char* path,uint32_t map);
    void unload();
    bool loaded() const { return file_!=nullptr; }
    uint32_t bytes() const { return bytes_; }

    Table<dsf::EventRow> events;
    Table<dsf::EventInstruction> instructions;
    Table<dsf::EventParameter> parameters;
    Table<dsf::EventStart> starts;
    Table<dsf::EventRegion> regions;
    Table<dsf::EventObject> objects;
    Table<dsf::EventDummy> dummies;
    Table<dsf::EventRider> riders;       // one a dummy, or none at all
    Table<dsf::EventClip> clips;
    Table<dsf::EventObjAct> acts;
    Table<dsf::EventBreakable> breakables;
    Table<dsf::EventLift> lifts;
    Table<dsf::EventLadder> ladders;
    Table<dsf::EventSwitch> switches;
    Table<dsf::EventVfx> vfx;
    Table<dsf::EventTravel> travels;
    Table<dsf::EventTreasure> treasures;
    Table<dsf::EventText> texts;
    Table<uint32_t> flags;                                              // ascending: read by the script, forgotten with the map
    Table<uint8_t> arguments;
    Table<char> text;

    const dsf::EventRegion* region(int32_t entity) const { return entity>0?find(regions,entity):nullptr; }
    const dsf::EventVfx* effect(int32_t entity) const { return entity>0?find(vfx,entity):nullptr; }
    const dsf::EventTravel* travel(int32_t entity) const { return entity>0?find(travels,entity):nullptr; }
    const dsf::EventLadder* ladder(int32_t entity) const { return entity>0?find(ladders,entity):nullptr; }
    int object(int32_t entity) const;                                   // OBJC row, -1: none
    const dsf::EventDummy* dummy(const dsf::EventObject&,int32_t id) const;
    const dsf::EventClip* clip(const dsf::EventObject&,int32_t id) const;
    const char* message(int32_t id) const;                              // null: no such text
private:
    template<class T> static const T* find(const Table<T>& t,int32_t entity) {
        for(const T& row:t)if(row.entity==entity)return &row;
        return nullptr;
    }
    LoadError bind(uint32_t size,uint32_t map);
    uint8_t* file_=nullptr;
    uint32_t bytes_=0;
};
// The original's point test (native 0x3F0AD0 for boxes): boxes and cylinders stand on their position and turn about
// the vertical axis only. A point region holds nothing.
bool inside(const dsf::EventRegion&,const Vec3& point);
Vec3 forward(const dsf::EventRegion&);                                  // horizontal, unit
// Where a point of one box lies in another, stretched with it.
Vec3 across(const dsf::EventRegion& from,const dsf::EventRegion& to,const Vec3& point);
} // namespace ds::gameplay::events
