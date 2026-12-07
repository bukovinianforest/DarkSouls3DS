#include "gameplay/testing/taurus_input_test.h"
#pragma once
#include "gameplay/testing/player_moveset_input.h"
#include "gameplay/testing/humanity_input.h"
#include "gameplay/testing/equipment_input.h"
#include "gameplay/testing/world_interaction_input.h"
#include "gameplay/testing/burg_taurus_world_input.h"
#include "gameplay/testing/taurus_tower_input.h"
#include "gameplay/testing/taurus_victory_input.h"
#include "gameplay/testing/burg_world_trace.h"
#include <memory>
#include "gameplay/testing/recovery_input_test.h"
#include "gameplay/testing/route_resume_test.h"
#include "gameplay/testing/firelink_input_test.h"
#include "gameplay/testing/crow_return_input.h"
#include "gameplay/testing/female_merchant_input_test.h"
#include "gameplay/testing/burg_input_test.h"
#include "gameplay/testing/burg_combat_test.h"
#include "gameplay/testing/button_tap.h"
#include "gameplay/testing/queued_button_tap.h"
#include "gameplay/core/fixed_step.h"
namespace ds::runtime {
// Bounded state for optional input-only acceptance scenarios, not game progression.
struct DevelopmentInputState {
    WorldInteractionInput world_input{};QueuedButtonTap world_tap{},world_b_tap{};
    bool world_pending_b=false;
    QueuedButtonTap world_key_tap{},world_guard_tap{};
    uint32_t world_pending_key=0,world_key=0;
    bool world_guard=false;
    bool world_pending_a=false,world_exit=false;uint32_t world_steps=0;float world_log_time=0;int world_ladder=-1,world_door=-1;
    EquipmentInput equipment_input{};QueuedButtonTap equipment_tap{};
    uint32_t equipment_pending=0,equipment_key=0,equipment_steps=0;bool equipment_exit=false;
    HumanityInput humanity_input{};QueuedButtonTap humanity_tap{};
    uint8_t humanity_pending=0,humanity_key=0;bool humanity_exit=false;
    uint32_t humanity_steps=0,humanity_records=0;float humanity_log_time=0;
    PlayerMovesetInput moveset_input{};PlayerMovesetInput::Input moveset_intent{};
    QueuedButtonTap moveset_chord{},moveset_r{},moveset_y{},moveset_b{},moveset_lock{},moveset_item{};
    bool moveset_pending_r=false,moveset_pending_y=false,moveset_pending_b=false,moveset_pending_lock=false,moveset_pending_item=false,moveset_exit=false;
    uint8_t moveset_pending_chord=0,moveset_chord_kind=0;uint32_t moveset_frames=0,moveset_trace_records=0,moveset_chord_rejected=0;
    float moveset_log_time=0;

    QueuedButtonTap critical_r_tap{},critical_b_tap{},critical_parry_tap{},critical_lock_tap{};
    bool critical_pending_lock=false,critical_lock_sent=false,critical_pending_b=false,critical_pending_parry=false,critical_run=false,critical_run_previous=false;
    unsigned critical_phase=0;
    Vec3 critical_direction{};
    float critical_seconds=0;
    bool critical_pending_r=false;
    BurgTaurusWorldInput burg_world_input{};
    QueuedButtonTap burg_world_a_tap{};
    Vec3 burg_world_direction{};
    std::unique_ptr<BurgWorldTrace> burg_world_trace;
    bool burg_world_pending_a=false,burg_world_pending_exit=false;
    uint64_t burg_world_step=0;
    unsigned burg_world_last_waypoint=0;
    BurgTaurusWorldInput::Phase burg_world_last_phase=BurgTaurusWorldInput::Phase::Walk;

    FemaleMerchantInputTest merchant_test{};
    uint8_t merchant_test_stage=255;
    BurgCombatTest burg_combat_test{};
    TaurusInputTest taurus_test{};
    TaurusTowerInput tower_input{};
    TaurusTowerInput::Input tower_intent{};
    QueuedButtonTap tower_a_tap{},tower_r_tap{},tower_lock_tap{},tower_b_tap{},tower_item_tap{};
    Vec3 tower_roll_direction{};
    bool tower_pending_item=false;
    bool tower_pending_b=false,tower_pending_a=false,tower_pending_r=false,tower_pending_lock=false,tower_pending_exit=false;
    uint32_t tower_held=0;
    uint64_t tower_step=0;
    float tower_log_time=0;
    TaurusVictoryRun victory_input{};
    BurgCombatTest::Input victory_intent{};
    Vec3 victory_roll_direction{}; // retain the ordinary stick through queued B down/up
    QueuedButtonTap victory_a_tap{},victory_r_tap{},victory_lock_tap{},victory_item_tap{},victory_roll_tap{};
    bool victory_pending_a=false,victory_pending_r=false,victory_pending_lock=false;
    bool victory_pending_item=false,victory_pending_roll=false,victory_pending_exit=false;
    uint32_t victory_held=0;
    uint64_t victory_step=0;
    float victory_log_time=0;
    BurgCombatTest::Input burg_combat_input{};
    ButtonTap burg_roll_tap{};
    BurgInputTest burg_test{};
    BurgInputTest::Input burg_input{};
    float burg_log_time=0;
    bool burg_run_held=false;
    FirelinkInputTest firelink_test{};
    FirelinkInputTest::Input firelink_input{};
    CrowReturnInput::Input crow_input{};
    QueuedButtonTap crow_jump_tap{};
    bool crow_requested_run=false;
    float crow_log_time=0;
    bool crow_pending_a=false,crow_pending_exit=false;
    // One bounded frame of input provenance. No allocation or filesystem I/O.
    // Velocity is measured displacement / fixed step, not controller internals.
    struct CrowStep {
        uint64_t id=0;
        uint32_t frame=0,waypoint=0,phase=0,down=0,held=0,up=0;
        int index=0,count=0;
        float frame_ms=0,phase_seconds=0,sp_before=0,sp_after=0;
        Vec3 before{},after{},velocity{},movement{};
        CharacterState state_before{},state_after{};
        bool grounded_before=false,grounded_after=false,requested_run=false,run=false,jump=false,admitted=false;
    };
    CrowStep crow_steps[FixedStep::kMaxSteps]{};
    unsigned crow_step_count=0;
    uint64_t crow_step_id=0;
    float firelink_log_time{};
    float ai_autoplay_time{};
    float ai_autoplay_attack{};
    int ai_autoplay_phase{};
    RecoveryInputTest recovery_test{};
    RecoveryInputTest::Input recovery_input{};
    bool recovery_test_started{};
    float recovery_test_log_time{};
    RouteResumeTest route_resume_test{};
    RouteResumeTest::Input route_resume_input{};
    bool route_resume_started{};
    float route_resume_log_time{};
    struct RouteWaypoint { float x, z; };
    static constexpr RouteWaypoint kRouteGate[] = {{3.2f, -1.0f}, {3.2f, 3.1f}};
    static constexpr RouteWaypoint kRouteArena[] = {{3.2f, 6.0f}, {3.1f, 14.0f}, {3.1f, 22.0f}};
    static constexpr RouteWaypoint kRouteEscape[] = {{8.0f, 22.0f}, {12.0f, 24.0f}, {14.6f, 25.5f}, {17.5f, 25.5f}};
    static constexpr RouteWaypoint kRouteBonfire[] = {{21.0f, 25.5f}, {24.0f, 25.5f}, {28.0f, 25.5f}, {31.2f, 25.5f}, {32.4f, 25.9f}};
    int route_phase{};
    int route_waypoint{};
    float route_time{};
    float route_phase_time{};
    float route_a_cooldown{};
    float route_log_time{};
    bool route_was_dead{};
    bool route_press_a{};
    static constexpr RouteWaypoint kBonfireBallPath[] = {
        {34.411f, 22.155f}, {39.000f, 20.650f}, {39.000f, 19.000f},
        {39.000f, -20.000f}, {34.970f, -20.000f}, {6.524f, -19.120f},
        {3.222f, -16.178f}, {-6.976f, -13.996f}, {-8.898f, -7.560f}
    };
    int bonfire_ball_waypoint{};
    float bonfire_ball_time{};
    float bonfire_ball_log_time{};
    float bonfire_ball_a_cooldown{};
    bool bonfire_ball_done{};
    static constexpr RouteWaypoint kBallOscarPath[] = {
        {-8.898f, -13.996f}, {-8.651f, -17.827f}, {-4.91f, -21.49f}
    };
    int ball_oscar_waypoint{};
    float ball_oscar_time{};
    float ball_oscar_log_time{};
    bool ball_oscar_done{};
    static constexpr RouteWaypoint kOscarF2Path[] = {
        {-8.651f, -17.827f}, {-8.898f, -13.996f}, {-7.87f, 8.33f}, {-7.87f, 10.5f}
    };
    int oscar_f2_waypoint{};
    float oscar_f2_time{};
    float oscar_f2_log_time{};
    float oscar_f2_a_cooldown{};
    bool oscar_f2_done{};
    static constexpr RouteWaypoint kF2FogPath[] = {
        {-7.511f, 22.351f}, {-5.562f, 35.100f}, {-0.500f, 37.500f},
        {2.500f, 37.500f}, {3.200f, 36.500f}, {3.200f, 36.000f},
        {3.200f, 35.100f}
    };
    int fog_waypoint{};
    float fog_route_time{};
    float fog_route_log_time{};
    float fog_a_cooldown{};
    bool fog_route_done{};
    float boss_combat_time{};
    float boss_combat_log_time{};
    float boss_combat_attack_cooldown{};
    bool boss_combat_done{};
    enum class OscarTestPhase : uint8_t { WaitInteract, Opening, FirstDialogue, WaitRepeat, Reopening, RepeatDialogue, Done };
    OscarTestPhase oscar_test_phase{};
    float oscar_test_next_input{};
    uint8_t oscar_test_open_retries{};
    uint32_t oscar_test_reward_estus{};
    uint32_t oscar_test_reward_key{};
    bool oscar_test_passed{};
};
}
