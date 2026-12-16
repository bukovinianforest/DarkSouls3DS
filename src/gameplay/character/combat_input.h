#pragma once
#include <cmath>
#include <cstdint>

namespace ds::gameplay {
// One unexecuted button edge, not a queue. .4 s preserves the existing port's
// attack-buffer policy; this is not a claimed native DS1 constant. Advance on
// the same fixed clock as action gates. Holding a button never calls submit.
class CombatInputBuffer {
public:
    enum class Command : uint8_t { None, Light, Heavy, Roll, Jump, Item, Parry, WeaponSwitch, Kick, JumpAttack, LeftLight };
    void submit(Command command,uint32_t item=0) {
        command_=command;item_=item;remaining_=command==Command::None?0:kLifetime;
    }
    void clear() {submit(Command::None);}
    void advance(float dt) {
        if(!std::isfinite(dt)||dt<0){clear();return;}
        remaining_=std::fmax(0.0f,remaining_-dt);
        if(remaining_<=1e-6f)clear(); // .4 s is exactly 24 fixed ticks, within float rounding
    }
    Command command() const {return command_;}
    uint32_t item() const {return item_;}
    static constexpr float kLifetime=.4f;
private:
    Command command_=Command::None;
    uint32_t item_=0;
    float remaining_=0;
};
} // namespace ds::gameplay
