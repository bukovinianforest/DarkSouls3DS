#pragma once
#include <cstdint>
#include "burg_encounter_tables.h"
namespace ds::gameplay {
// Narrow adapter for m10_01_00_00 EMEVD11015112, the lower Parish passage ambush. Hollow
// 1010111 waits with its AI off. Player contact or region 1012122 wakes it in place; region
// 1012121 wakes it with nest 1012120 and AI command 10 (its battle goal returns to the nest)
// until region 1012122 or contact clears the command. RestartOnRest: the state lives in the map
// session and re-arms on every map load and rest, so no persistent flag is written.
class ParishPassageAmbush {
public:
    static constexpr const auto& kSource=burg_encounter::kPassageAmbush;
    enum class Phase : uint8_t { Waiting,Nesting,Complete };
    enum Command : uint8_t { None=0,EnableAi=1,SetNest=2,ClearCommand=4 };
    void reset() { phase_=Phase::Waiting; }
    Phase phase() const { return phase_; }
    bool aiEnabled() const { return phase_!=Phase::Waiting; }
    // Source AICommand(10) holds from SetNest until the second wait completes.
    int eventRequest() const { return phase_==Phase::Nesting ? kSource.command : -1; }
    uint8_t tick(bool attacked,bool in_wake,bool in_nest_trigger) {
        if(phase_==Phase::Waiting) {
            // LastResult(AND_1) takes precedence when both conditions pass.
            if(attacked || in_wake){phase_=Phase::Complete;return EnableAi;}
            if(in_nest_trigger){phase_=Phase::Nesting;return EnableAi|SetNest;}
        } else if(phase_==Phase::Nesting && (in_wake || attacked)) {
            phase_=Phase::Complete;return ClearCommand;
        }
        return None;
    }
private:
    Phase phase_=Phase::Waiting;
};
} // namespace ds::gameplay
