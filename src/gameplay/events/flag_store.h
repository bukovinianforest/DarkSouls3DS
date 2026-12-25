// The event flags as a script sees them: the ones of the save, and those that live only as long as the map.
#pragma once
#include <cstdint>
namespace ds::gameplay::events {
class FlagStore {
public:
    virtual bool flag(uint32_t id) const=0;
    virtual void setFlag(uint32_t id,bool on)=0;
    // Changes whenever a flag may have; 0: never the same, ask each time.
    virtual uint32_t flagRevision() const { return 0; }
protected:
    ~FlagStore()=default;
};
} // namespace ds::gameplay::events
