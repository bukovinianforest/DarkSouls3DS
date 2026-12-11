#pragma once
#include "bell_gargoyle_source_tables.h"
#include "gameplay/progression/progression_state.h"
namespace ds::gameplay {
// Port of the m10_01 Bell Gargoyle EMEVD chain (KB gameplay semantics 23):
//   11015390 boss fog walk (flag set by the runtime when the walk completes),
//   11010000 statue swap when the player enters 1012999 after the walk (cutscene 100110 not played),
//   11015393 battle start in 1012996, 11015392 first AI and bar in 1012990,
//   11015396 second gargoyle at HealthRatio(1010800) <= 0.6: ShortMove 1012650 + clip 7001, then AI and bar,
//   11010001 both dead: flag 3, KillBoss(GameAreaParam 1010800), both fog walls removed.
// 11010000, 11015390 and 11015393 are persistent event flags. 11015392/11015396 are RestartOnRest:
// their state is session-local and reset on rest, death and map load.
struct BellGargoyleInput {
    bool player_alive=true;
    bool in_swap_region=false,in_arena=false,in_battle_region=false;
    float first_hp_ratio=1;
    bool first_dead=false,second_dead=false;
    bool join_finished=false; // ForceAnimation(1010801,7001,wait_for_completion) returned
};
struct BellGargoyleOutput {
    bool swap=false,first_ai=false,start_join=false,second_ai=false,victory=false;
};
// KillBoss: the pair's only soul reward (NpcParam getSoul 0). Lots 53500000/53500100, the tail lot
// 53520000 and common event 970 (Twin Humanities) are not part of this transaction.
inline bool finishBellGargoyles(ProgressionState& progression) {
    if(progression.flag(bell_gargoyle_source::kDefeated))return false;
    auto candidate=progression;
    if(!candidate.setFlag(bell_gargoyle_source::kDefeated))return false;
    candidate.addSouls(bell_gargoyle_source::kSouls);
    progression=candidate;return true;
}
class BellGargoyleEncounter {
public:
    enum class Second : uint8_t { Standby, Joining, Active };
    void reset(){first_ai_=false;second_=Second::Standby;}
    bool firstAi()const{return first_ai_;}
    Second second()const{return second_;}
    // Boss bar slots 0 (1010800) and 1 (1010801), as EnableBossHealthBar.
    bool bar(unsigned slot)const{return slot==0?first_ai_:second_==Second::Active;}
    BellGargoyleOutput update(ProgressionState& p,const BellGargoyleInput& in) {
        namespace s=bell_gargoyle_source;
        BellGargoyleOutput out;
        if(p.flag(s::kDefeated))return out;
        if(!p.flag(s::kBattle) && in.player_alive && in.in_battle_region)p.setFlag(s::kBattle);
        if(!p.flag(s::kSwap) && in.player_alive && p.flag(s::kFogWalked) && in.in_swap_region && p.setFlag(s::kSwap))
            out.swap=true;
        if(!first_ai_ && p.flag(s::kSwap) && p.flag(s::kBattle) && in.in_arena)first_ai_=out.first_ai=true;
        if(second_==Second::Standby && in.first_hp_ratio<=s::kJoinRatio){second_=Second::Joining;out.start_join=true;}
        if(second_==Second::Joining && in.join_finished){second_=Second::Active;out.second_ai=true;}
        if(in.first_dead && in.second_dead && finishBellGargoyles(p))out.victory=true;
        return out;
    }
private:
    bool first_ai_=false;
    Second second_=Second::Standby;
};
}
