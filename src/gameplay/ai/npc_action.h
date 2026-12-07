#pragma once
#include <cstdint>

namespace ds::gameplay {
// A noncombat ESD animation action. AnimationSystem remains the only animation clock.
// This adapter supports the verified enemyCommon 149 -> 150/151 chain, not general ESD.
struct NpcActionProfile {
    uint32_t request=0, startup=0, success=0, blocked=0, effect=0;
    float effect_time=0, heal_fraction=0, blend=0;
};
struct NpcActionCommand {
    uint32_t clip=0, effect=0;
    float heal_fraction=0;
};
enum class NpcActionResult : uint8_t { None, Running, Completed, Failed };
class NpcAction {
public:
    bool configure(const NpcActionProfile&, const float durations[3]);
    NpcActionCommand start(uint32_t request,float lifetime);
    NpcActionCommand sample(uint32_t clip,float time,bool finished,bool blocked,float dt);
    void reset(); // retain validated assets, clear all per-life action state
    void cancel();
    bool ready()const{return ready_;}
    bool running()const{return result_==NpcActionResult::Running;}
    NpcActionResult result()const{return result_;}
    float blend()const{return profile_.blend;}
private:
    NpcActionProfile profile_{};
    float durations_[3]{},elapsed_=0,lifetime_=0,previous_=0;
    uint8_t phase_=0;
    bool ready_=false,applied_=false;
    NpcActionResult result_=NpcActionResult::None;
};
}
