#include "bonfire_ui.h"
#include "game_runtime.h"
#include "app/input_devices.h"
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/progression/player_status.h"
namespace ds::runtime {
using namespace ds::app;

namespace {
// System page graphics options <-> the renderer's PicaScale configuration. The menu choice lasts for
// this session; config.ini keeps the start-up value.
ds::ui::GraphicsSnapshot graphicsOptions(const Renderer& renderer) {
    using namespace ds::picascale;
    const UpscaleConfig& c = renderer.picaScaleConfig();
    const Telemetry& t = renderer.picaScale();
    ds::ui::GraphicsSnapshot g;
    g.supported = true;
    // UpscaleMode and GraphicsUpscaler share their order (Disabled/Off, Nearest, Bilinear, PicaSharpen).
    g.upscaler = c.enabled() ? uint8_t(c.mode) : uint8_t(ds::ui::kUpscalerOff);
    uint32_t profile = nearestProfile(c.renderScale);  // kProfiles[1..5] = 90 % .. 50 %
    if (profile == 0) profile = ds::ui::kResolution80;
    g.resolution = c.resolutionMode == ResolutionMode::Dynamic ? uint8_t(ds::ui::kResolutionDynamic) : uint8_t(profile);
    g.contrast = uint8_t(renderer.toneGrade());
    g.unavailable = c.enabled() && !t.active;
    g.world_width = t.viewport.screenWidth();
    g.world_height = t.viewport.screenHeight();
    return g;
}

void applyGraphicsOption(Renderer& renderer, const ds::ui::UIAction& action) {
    using namespace ds::picascale;
    static_assert(uint8_t(UpscaleMode::PicaSharpen) == ds::ui::kUpscalerSharpen, "menu order follows UpscaleMode");
    static_assert(kProfileCount == ds::ui::kResolutionCount, "menu rows 1..5 are kProfiles[1..5]");
    UpscaleConfig c = renderer.picaScaleConfig();
    c.cycleFrames = 0;  // a development A/B cycle ends when the player picks a setting
    if (action.type == ds::ui::UIActionType::SetUpscaler) {
        if (action.slot == ds::ui::kUpscalerOff || action.slot >= ds::ui::kUpscalerCount) {
            c.mode = UpscaleMode::Disabled;
        } else {
            c.mode = UpscaleMode(action.slot);
            if (c.resolutionMode == ResolutionMode::Native) c.resolutionMode = ResolutionMode::Fixed;
        }
    } else if (action.slot == ds::ui::kResolutionDynamic) {
        c.resolutionMode = ResolutionMode::Dynamic;
    } else if (action.slot < ds::ui::kResolutionCount) {
        c.resolutionMode = ResolutionMode::Fixed;
        c.renderScale = kProfiles[action.slot].scale;
    }
    renderer.setPicaScale(c);
    logf("[PicaScale] menu: upscaler=%s resolution_mode=%s render_scale=%.2f", modeName(c.mode),
         resolutionModeName(c.resolutionMode), c.renderScale);
}
}  // namespace
bool GameRuntime::pollInput(Frame& frame_state) {
    if(aptCheckHomePressRejected()){logf("exit requested: HOME");return false;}

    uint64_t t_now = ticks();
    frame_state.frame_ms= float(double(t_now - frame_start) / kTicksPerMs);
    frame_start = t_now;
    frame_state.dt= frame_state.frame_ms / 1000.0f;
    if (frame_state.dt > 0.1f) frame_state.dt = 0.1f;
    if (cfg.autoexit > 0 && msSince(run_start) > cfg.autoexit * 1000.0f) {
        logf("autoexit after %.0f s", cfg.autoexit);
        return false;
    }

    if(avatar_ready && defense_humanity!=persistent_.progression.humanity()) {
        auto settings=player.combatSettings();applyKnightArmor(persistent_.progression,&settings);
        player.setCombatSettings(settings);defense_humanity=persistent_.progression.humanity();
        applyResistances(persistent_.progression,persistent_.player_.effects()); // curse resistance follows humanity
    }
    // A curse caught or lifted: SpEffect 71 halves the maximum and the current HP keeps its share (bCurrHPIndependeMaxHP 0).
    if(const uint8_t cursed=persistent_.progression.flag(bonfire_source::kCurseFlag);avatar_ready && applied_curse!=cursed && player.health()>0) {
        const float share=player.health()/player.maxHealth();
        refreshPlayerStats(true);applied_curse=cursed;
        const float change=player.maxHealth()*share-player.health();
        if(change>0)player.heal(change);
    }
    // --- update -------------------------------------------------------------------------
    frame_state.t0= ticks();
    legacy_collision.resetTiming();
    api_collision.resetTiming();
    camera_collision.resetTiming();
    frame_state.debris_ms= 0;
    frame_state.controller_ms= 0; frame_state.camera_ms= 0;
    frame_state.ai_ms= 0; frame_state.boss_ms= 0; frame_state.character_ms= 0; frame_state.combat_ms= 0; frame_state.audio_ms= 0; frame_state.ambience_ms= 0;
    frame_state.lock_rays= 0;
    frame_state.ui_update_ms= 0.0f; frame_state.ui_upper_ms= 0.0f; frame_state.ui_lower_ms= 0.0f;
    frame_state.ui_lower_drawn= 0;
    map_.actors.last_hit = -1;
    frame_state.simulation_steps= 0;
    development_.crow_step_count=0;
    // World layout (A roll/run, B interact) only while the world takes input; a layout change starts
    // with a barrier so a key held across it gives no edge in the other meaning.
    const bool world_layout=game_mode && !device_context_blocked_ && !map_.bonfire_menu.active();
    if(world_layout!=world_button_layout_){app.inputDevices().barrier();world_button_layout_=world_layout;}
    const auto device_input=app.inputDevices().scan();
    frame_state.down=device_input.down;frame_state.held=device_input.held;frame_state.up=device_input.up;
    remastered_layout_=remasteredControls(ControlLayout(cfg.controls),is_new3ds);
    if(world_layout){
        const auto keys=remastered_layout_?remasteredButtons:worldButtons;
        frame_state.down=keys(frame_state.down);frame_state.held=keys(frame_state.held);frame_state.up=keys(frame_state.up);
    }
    frame_state.camera_stick=device_input.camera;
    if(device_input.resumed){
        lock_switch_input.reset();
        pending_roll=pending_jump=b_jump_press=b_tracking=false;b_held_time=0;
        combat_input.clear();combat_chords.reset();left_chord.reset();ui_input.reset();fixed_clock.reset();
    }
    frame_state.raw_down=frame_state.down;frame_state.raw_held=frame_state.held;frame_state.raw_up=frame_state.up;
    const bool world_enabled=BurgInputTest::worldInteractionFixture(cfg.dev_burg_input) && avatar_ready && game_mode && !paused;
    const auto world_edge=development_.world_tap.tick(world_enabled && development_.world_pending_a,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_A)!=0,!world_enabled);
    development_.world_pending_a=false;
    if(world_edge.down)frame_state.down|=KEY_A;if(world_edge.held)frame_state.held|=KEY_A;if(world_edge.up)frame_state.up|=KEY_A;
    const auto world_b=development_.world_b_tap.tick(world_enabled && development_.world_pending_b,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_B)!=0,!world_enabled);
    development_.world_pending_b=false;
    if(world_b.down)frame_state.down|=KEY_B;if(world_b.held)frame_state.held|=KEY_B;if(world_b.up)frame_state.up|=KEY_B;
    if(world_enabled && (world_b.down||world_b.up))logf("world B HID frame=%lu step=%lu down=%u held=%u up=%u",(unsigned long)frame,(unsigned long)development_.world_steps,unsigned(world_b.down),unsigned(world_b.held),unsigned(world_b.up));
    auto& wi=development_;
    if(world_enabled && wi.world_pending_key && !wi.world_key)wi.world_key=wi.world_pending_key;
    const u32 key=wi.world_key;
    const auto edge=wi.world_key_tap.tick(world_enabled && wi.world_pending_key,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&key)!=0,!world_enabled);
    wi.world_pending_key=0;
    if(edge.down)frame_state.down|=key;if(edge.held)frame_state.held|=key;if(edge.up)frame_state.up|=key;
    if(world_enabled && (edge.down||edge.up))logf("world action HID frame=%lu step=%lu key=%lx down=%u held=%u up=%u",(unsigned long)frame,(unsigned long)wi.world_steps,(unsigned long)key,unsigned(edge.down),unsigned(edge.held),unsigned(edge.up));
    if(edge.up || !world_enabled)wi.world_key=0;
    const auto guard=wi.world_guard_tap.tickHeld(false,world_enabled && wi.world_guard,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_L)!=0,!world_enabled);
    if(guard.down)frame_state.down|=KEY_L;if(guard.held)frame_state.held|=KEY_L;if(guard.up)frame_state.up|=KEY_L;
    if(world_enabled && (world_edge.down||world_edge.up))logf("world HID frame=%lu step=%lu mode=%d raw=%lx/%lx/%lx merged=%lx/%lx/%lx rejected=%lu",
        (unsigned long)frame,(unsigned long)development_.world_steps,cfg.dev_burg_input,(unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,
        (unsigned long)frame_state.raw_up,(unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up,(unsigned long)development_.world_tap.rejected());
    if(world_enabled && development_.world_exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    const bool equipment_enabled=BurgInputTest::equipmentFixture(cfg.dev_burg_input) && avatar_ready && game_mode && !paused;
    auto& eq=development_;
    if(equipment_enabled && eq.equipment_pending && !eq.equipment_key)eq.equipment_key=eq.equipment_pending;
    const uint32_t eq_mask=eq.equipment_key;
    const auto eq_edge=eq.equipment_tap.tick(equipment_enabled && eq.equipment_pending,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&eq_mask)!=0,!equipment_enabled);
    eq.equipment_pending=0;
    if(eq_edge.down)frame_state.down|=eq_mask;if(eq_edge.held)frame_state.held|=eq_mask;if(eq_edge.up)frame_state.up|=eq_mask;
    if(equipment_enabled && (eq_edge.down||eq_edge.up))logf("equipment HID frame=%lu step=%lu key=%lx raw=%lx/%lx/%lx merged=%lx/%lx/%lx rejected=%lu",(unsigned long)frame,(unsigned long)eq.equipment_steps,(unsigned long)eq_mask,(unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,(unsigned long)frame_state.raw_up,(unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up,(unsigned long)eq.equipment_tap.rejected());
    if(eq_edge.up || !equipment_enabled)eq.equipment_key=0;
    if(equipment_enabled && eq.equipment_exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    const bool humanity_enabled=BurgInputTest::humanityFixture(cfg.dev_burg_input) && avatar_ready && game_mode && !paused;
    auto& h=development_;
    if(humanity_enabled && h.humanity_pending && !h.humanity_key)h.humanity_key=h.humanity_pending;
    const uint32_t humanity_mask=h.humanity_key==HumanityInput::A?KEY_A:h.humanity_key==HumanityInput::B?KEY_B:
        h.humanity_key==HumanityInput::Up?KEY_DUP:h.humanity_key==HumanityInput::Down?KEY_DDOWN:0;
    const auto humanity_edge=h.humanity_tap.tick(humanity_enabled && h.humanity_pending!=0,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&humanity_mask)!=0,!humanity_enabled);
    h.humanity_pending=0;
    if(humanity_edge.down)frame_state.down|=humanity_mask;if(humanity_edge.held)frame_state.held|=humanity_mask;if(humanity_edge.up)frame_state.up|=humanity_mask;
    if(humanity_enabled && (humanity_edge.down||humanity_edge.up))logf("humanity HID frame=%lu step=%lu key=%lu raw=%lx/%lx/%lx merged=%lx/%lx/%lx rejected=%lu",
        (unsigned long)frame,(unsigned long)h.humanity_steps,(unsigned long)humanity_mask,(unsigned long)frame_state.raw_down,
        (unsigned long)frame_state.raw_held,(unsigned long)frame_state.raw_up,(unsigned long)frame_state.down,
        (unsigned long)frame_state.held,(unsigned long)frame_state.up,(unsigned long)h.humanity_tap.rejected());
    if(humanity_edge.up||!humanity_enabled)h.humanity_key=0;
    if(humanity_enabled&&h.humanity_exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    const bool moveset_enabled=BurgInputTest::movesetFixture(cfg.dev_burg_input) && avatar_ready && game_mode && !paused;
    auto& move=development_;
    if(moveset_enabled && move.moveset_pending_chord){
        if(!move.moveset_chord_kind)move.moveset_chord_kind=move.moveset_pending_chord;
        else if(move.moveset_chord_kind!=move.moveset_pending_chord){++move.moveset_chord_rejected;move.moveset_pending_chord=0;}
    }
    const uint32_t chord_mask=move.moveset_chord_kind==1?(KEY_R|KEY_Y):move.moveset_chord_kind==2?(KEY_A|KEY_R):move.moveset_chord_kind==3?(KEY_A|KEY_Y):0;
    const auto chord=move.moveset_chord.tick(moveset_enabled && move.moveset_pending_chord!=0,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&chord_mask)!=0,!moveset_enabled);
    move.moveset_pending_chord=0;
    if(chord.down)frame_state.down|=chord_mask;if(chord.held)frame_state.held|=chord_mask;if(chord.up)frame_state.up|=chord_mask;
    if(chord.up || !moveset_enabled)move.moveset_chord_kind=0;
    auto merge_moveset=[&](QueuedButtonTap& queue,bool& pending,uint32_t key){
        const auto edge=queue.tick(moveset_enabled && pending,((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&key)!=0,!moveset_enabled);pending=false;
        if(edge.down)frame_state.down|=key;if(edge.held)frame_state.held|=key;if(edge.up)frame_state.up|=key;
        return edge.down||edge.up;
    };
    bool moveset_edge=chord.down||chord.up;
    moveset_edge|=merge_moveset(move.moveset_r,move.moveset_pending_r,KEY_R);
    moveset_edge|=merge_moveset(move.moveset_y,move.moveset_pending_y,KEY_Y);
    moveset_edge|=merge_moveset(move.moveset_b,move.moveset_pending_b,KEY_B);
    moveset_edge|=merge_moveset(move.moveset_lock,move.moveset_pending_lock,KEY_DUP);
    moveset_edge|=merge_moveset(move.moveset_item,move.moveset_pending_item,KEY_DDOWN);
    if(moveset_enabled && move.moveset_intent.guard && !((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_L))frame_state.held|=KEY_L;
    if(moveset_enabled && move.moveset_exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    if(moveset_enabled && moveset_edge)logf("moveset HID frame=%lu step=%lu mode=%d raw=%lx/%lx/%lx merged=%lx/%lx/%lx chord=%lx rejected=%lu",
        (unsigned long)frame,(unsigned long)move.moveset_frames,cfg.dev_burg_input,(unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,
        (unsigned long)frame_state.raw_up,(unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up,
        (unsigned long)chord_mask,(unsigned long)move.moveset_chord_rejected);
    const bool critical_enabled=BurgInputTest::combatFixture(cfg.dev_burg_input) && avatar_ready && game_mode && !paused &&
        (world_maps::is(cfg.map,world_maps::Burg) || world_maps::is(cfg.map,world_maps::Asylum));
    const auto critical_edge=development_.critical_r_tap.tick(critical_enabled && development_.critical_pending_r,
        ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_R)!=0,!critical_enabled);
    development_.critical_pending_r=false;
    if(critical_edge.down)frame_state.down|=KEY_R;
    if(critical_edge.held)frame_state.held|=KEY_R;
    if(critical_edge.up)frame_state.up|=KEY_R;
    if(critical_enabled && (critical_edge.down || critical_edge.up))
        logf("critical fixture HID frame=%lu fixed_time=%.6f raw=%lx/%lx/%lx merged=%lx/%lx/%lx rejected=%lu",
            (unsigned long)frame,development_.critical_seconds,(unsigned long)frame_state.raw_down,
            (unsigned long)frame_state.raw_held,(unsigned long)frame_state.raw_up,(unsigned long)frame_state.down,
            (unsigned long)frame_state.held,(unsigned long)frame_state.up,(unsigned long)development_.critical_r_tap.rejected());
    if(BurgInputTest::combatFixture(cfg.dev_burg_input) && (frame_state.raw_down || frame_state.raw_up))
        logf("critical HID frame=%lu down=%lu held=%lu up=%lu position=%.5f %.5f %.5f yaw=%.5f HP=%.5f SP=%.5f",
            (unsigned long)frame,(unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,(unsigned long)frame_state.raw_up,
            player.position().x,player.position().y,player.position().z,player.yaw(),player.health(),player.stamina());
    if(critical_enabled && cfg.dev_burg_input!=BurgInputTest::kCriticalFixture) {
        const auto b=development_.critical_b_tap.tick(development_.critical_pending_b,
            ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_B)!=0);
        const auto parry=development_.critical_parry_tap.tick(development_.critical_pending_parry,
            ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_Y)!=0);
        const auto lock_edge=development_.critical_lock_tap.tick(development_.critical_pending_lock,
            ((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_DUP)!=0);
        development_.critical_pending_lock=false;
        if(lock_edge.down)frame_state.down|=KEY_DUP;if(lock_edge.held)frame_state.held|=KEY_DUP;if(lock_edge.up)frame_state.up|=KEY_DUP;
        development_.critical_pending_b=development_.critical_pending_parry=false;
        if(b.down)frame_state.down|=KEY_B;if(b.held)frame_state.held|=KEY_B;if(b.up)frame_state.up|=KEY_B;
        if(parry.down)frame_state.down|=KEY_Y;
        if(parry.held)frame_state.held|=KEY_Y|KEY_L;
        if(parry.up)frame_state.up|=KEY_Y|KEY_L;
        if(development_.critical_run && !development_.critical_run_previous)frame_state.down|=KEY_B;
        if(development_.critical_run)frame_state.held|=KEY_B;
        if(!development_.critical_run && development_.critical_run_previous)frame_state.up|=KEY_B;
        development_.critical_run_previous=development_.critical_run;
        const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
        frame_state.in.move_x=dot(development_.critical_direction,cross(forward,Vec3(0,1,0)));
        frame_state.in.move_z=dot(development_.critical_direction,forward);
        if(b.down || b.up || parry.down || parry.up || critical_edge.down)
            logf("combat fixture HID mode=%d frame=%lu time=%.6f merged=%lx/%lx/%lx move=%.5f %.5f HP=%.6f SP=%.6f grounded=%u state=%u",
                cfg.dev_burg_input,(unsigned long)frame,development_.critical_seconds,(unsigned long)frame_state.down,
                (unsigned long)frame_state.held,(unsigned long)frame_state.up,frame_state.in.move_x,frame_state.in.move_z,
                player.health(),player.stamina(),unsigned(player.grounded()),unsigned(player.state()));
    }
    const auto crow_jump=[&](bool request,bool cancel) {
        const bool physical_b=((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_B)!=0;
        const auto edge=development_.crow_jump_tap.tick(request,physical_b,cancel);
        if(edge.down)frame_state.down|=KEY_B;
        if(edge.held)frame_state.held|=KEY_B;
        if(edge.up)frame_state.up|=KEY_B;
    };
    if(map_.crow_transfer.state()!=CrowTransfer::State::Idle) {
        crow_jump(false,true);
        if((frame_state.down&KEY_START) && (frame_state.held&KEY_SELECT))return false;
        if(frame_state.down&KEY_START)map_.crow_transfer.skip();
        return true;
    }
    development_.firelink_input={};
    development_.crow_input={};
    if(cfg.dev_crow_input && avatar_ready) {
        CrowReturnInput::View v;v.feet=player.position();v.map=world_maps::place(world_maps::id(cfg.map));
        v.alive=player.health()>0;v.grounded=player.grounded();v.phase=map_.crow_nest.phase();
        v.state=player.state();
        v.available=map_.crow_nest.available(v.map,persistent_.progression,player);
        // Mode6 world feedback is sampled by the existing fixed-step loop,
        // immediately before each actual movement tick. Native A/exit requests
        // remain poll-owned and survive the intervening simulation ticks.
        CrowReturnInput::Input input;
        if(cfg.dev_crow_input==6) {
            input.a=development_.crow_pending_a;input.exit=development_.crow_pending_exit;
            development_.crow_pending_a=development_.crow_pending_exit=false;
        } else input=persistent_.crow_return_input_.tick(frame_state.dt,v,cfg.dev_crow_input);
        development_.crow_input=input;development_.crow_log_time+=frame_state.dt;
        if(cfg.dev_crow_input==6 || development_.crow_log_time>1 || input.a || input.exit) {
            development_.crow_log_time=0;
            logf("crow HID mode=%d time=%.3f map=%lu phase=%u A=%u exit=%u failed=%u grounded=%u pos=(%.4f %.4f %.4f) dir=(%.4f %.4f) checkpoint=%lu Oscar1062=%u Crest=%lu first11020000=%u",
                cfg.dev_crow_input,persistent_.crow_return_input_.seconds(),(unsigned long)v.map,unsigned(v.phase),
                unsigned(input.a),unsigned(input.exit),unsigned(persistent_.crow_return_input_.failed()),unsigned(v.grounded),
                v.feet.x,v.feet.y,v.feet.z,input.direction.x,input.direction.z,(unsigned long)active_respawn_entity,
                unsigned(persistent_.progression.flag(1062)),(unsigned long)persistent_.progression.quantity(ItemKind::Weapon,1456000),
                unsigned(persistent_.progression.flag(11020000)));
            if(cfg.dev_crow_input==6) {
                const auto& world=persistent_.crow_return_input_.world();
                logf("crow world HID frame=%lu frame_ms=%.6f stage=%u waypoint=%u run=%u jump=%u complete=%u reason=%s yaw=%.8f stamina=%.3f flags11020300=%u/11020302=%u",
                    (unsigned long)frame,frame_state.frame_ms,unsigned(world.phase()),world.waypoint(),unsigned(input.run),unsigned(input.jump),
                    unsigned(world.complete()),world.reason(),follow.orbitYaw(),player.stamina(),
                    unsigned(persistent_.progression.flag(11020300)),unsigned(persistent_.progression.flag(11020302)));
            }
            if(cfg.dev_crow_input==4 || cfg.dev_crow_input==5)logf("crow world route partial=1 segment_complete=%u waypoint=%u capsule_radius=%.4f height=%.4f step=%.4f",
                unsigned(persistent_.crow_return_input_.segmentComplete()),persistent_.crow_return_input_.waypoint(),
                player.settings().radius,player.settings().height,player.settings().step_height);
            if(cfg.dev_crow_input>=4 && input.exit) {
                CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&map_.player_collision_layers;
                GroundHit ground;CollisionHit contact;NavPoint nav;
                const bool supported=map_.col_query.groundQuery(v.feet,.5f,2,player.settings().radius,filter,&ground);
                filter.non_walkable_only=true;
                const float radius=player.settings().radius,height=player.settings().height;
                const bool hit=map_.col_query.sweepCapsule(v.feet+Vec3(0,radius,0),v.feet+Vec3(0,height-radius,0),
                    radius,input.direction*.12f,filter,&contact);
                const bool poly=map_.navmesh.nearestPoly(v.feet,2,NavFilter(),&nav);
                logf("crow world blocker grounded=%u ground_part=%u ground_triangle=%lu ground_y=%.6f sweep=%u part=%u triangle=%lu normal=(%.6f %.6f %.6f) penetration=%u nav_poly=%ld; diagnostic query only, no movement/flag mutation",
                    unsigned(supported),supported?ground.surface.part:0,(unsigned long)(supported?ground.surface.triangle:0),supported?ground.height:0,
                    unsigned(hit),hit?contact.surface.part:0,(unsigned long)(hit?contact.surface.triangle:0),contact.normal.x,contact.normal.y,contact.normal.z,
                    unsigned(hit && contact.start_penetrating),long(poly?nav.poly:-1));
                if(cfg.dev_crow_input==5) {
                    // Source MSB lower lift region1022000. Observe the current
                    // collision/event state; do not walk into the shaft or
                    // complete the upper-activation11020300 prerequisite.
                    GroundHit lift_ground;
                    const bool lift_support=map_.col_query.groundQuery(Vec3(-7.22f,-44.65f,-106.79f),.5f,3,
                                                                       player.settings().radius,filter,&lift_ground);
                    logf("crow source lift1021000: lower_region1022000 support=%u flags11020300=%u/11020302=%u; read-only source probe",
                         unsigned(lift_support),unsigned(persistent_.progression.flag(11020300)),
                         unsigned(persistent_.progression.flag(11020302)));
                }
            }
        }
        if(input.a)frame_state.down|=KEY_A;
        if(input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    // Poll even when the driver is disabled/cancelled: a virtual press still owes
    // its release. Run remains the existing ordinary driver request; no physics,
    // stamina, controller state or physical HID mask is changed here.
    const bool crow_cancel=cfg.dev_crow_input!=6 || !avatar_ready || paused || !game_mode;
    const bool physical_b=((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_B)!=0;
    if(crow_cancel || physical_b)crow_jump(false,crow_cancel);
    if(crow_cancel)development_.crow_pending_a=development_.crow_pending_exit=false;
    // M7.5: consume only pending ordinary button edges. Route feedback advances
    // inside actual fixed simulation steps, never from render-poll timing.
    const bool burg_world_enabled=cfg.dev_burg_input==40 && avatar_ready && game_mode && !paused;
    const bool physical_a=((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_A)!=0;
    const auto burg_a=development_.burg_world_a_tap.tick(burg_world_enabled && development_.burg_world_pending_a,
                                                       physical_a,!burg_world_enabled);
    if(burg_a.down)frame_state.down|=KEY_A;
    if(burg_a.held)frame_state.held|=KEY_A;
    if(burg_a.up)frame_state.up|=KEY_A;
    if(burg_world_enabled && development_.burg_world_pending_exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    development_.burg_world_pending_a=development_.burg_world_pending_exit=false;
    if(burg_a.down || burg_a.up)logf("Burg ordinary A HID frame=%lu raw=%lx/%lx/%lx merged=%lx/%lx/%lx virtual=%u/%u/%u rejected=%lu",
        (unsigned long)frame,(unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,(unsigned long)frame_state.raw_up,
        (unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up,
        unsigned(burg_a.down),unsigned(burg_a.held),unsigned(burg_a.up),(unsigned long)development_.burg_world_a_tap.rejected());
    development_.burg_input={};
    if(cfg.dev_burg_input>0 && cfg.dev_burg_input<=3 && avatar_ready) {
        BurgInputTest::View v;
        v.feet=player.position();v.alive=player.health()>0;v.grounded=player.grounded();
        v.map=world_maps::id(cfg.map);v.checkpoint=active_respawn_entity;v.menu=map_.bonfire_menu.active();
        const auto before=development_.burg_test.phase();
        development_.burg_input=development_.burg_test.tick(frame_state.dt,v,unsigned(cfg.dev_burg_input));
        development_.burg_log_time+=frame_state.dt;
        if(before!=development_.burg_test.phase() || development_.burg_log_time>=2 || development_.burg_input.exit) {
            development_.burg_log_time=0;
            logf("Burg input: phase=%u waypoint=%u t=%.2f pos=(%.5f %.5f %.5f) grounded=%u checkpoint=%lu menu=%u",
                unsigned(development_.burg_test.phase()),development_.burg_test.waypoint(),development_.burg_test.elapsed(),
                v.feet.x,v.feet.y,v.feet.z,unsigned(v.grounded),(unsigned long)v.checkpoint,unsigned(v.menu));
        }
        if(development_.burg_input.a)frame_state.down|=KEY_A;
        if(development_.burg_input.b)frame_state.down|=KEY_B;
        if(development_.burg_input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    development_.burg_combat_input={};
    if(cfg.dev_burg_input==BurgInputTest::kSeamResidency && avatar_ready && game_mode && !paused){
        auto& driver=persistent_.seam_residency_input;const auto before=driver.crossings();
        const auto input=driver.tick(frame_state.dt,world_maps::id(cfg.map),player.position(),player.health()>0);
        development_.burg_combat_input.direction=input.direction; // existing post-HID movement consumer
        if(frame==0 || before!=driver.crossings() || input.exit)
            logf("seam residency HID map=%s crossings=%lu complete=%u failed=%u player=(%.7f %.7f %.7f) input=(%.7f %.7f) frame=%lu",
                cfg.map,(unsigned long)driver.crossings(),unsigned(driver.complete()),unsigned(driver.failed()),
                player.position().x,player.position().y,player.position().z,input.direction.x,input.direction.z,(unsigned long)frame);
        if(input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    // Requests are made from current executed fixed steps. Poll ownership keeps
    // A/R/lock down/up edges intact across zero-step and multi-step frames.
    const bool tower_enabled=TaurusTowerInput::enabled(cfg.dev_burg_input) && avatar_ready && game_mode && !paused;
    bool tower_button_edge=false;
    auto tower_tap=[&](QueuedButtonTap& tap,bool request,u32 key) {
        const auto edge=tap.tick(tower_enabled && request,((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&key)!=0,!tower_enabled);
        if(edge.down)frame_state.down|=key;
        if(edge.held)frame_state.held|=key;
        if(edge.up)frame_state.up|=key;
        tower_button_edge|=edge.down || edge.up;
    };
    tower_tap(development_.tower_a_tap,development_.tower_pending_a,KEY_A);
    tower_tap(development_.tower_r_tap,development_.tower_pending_r,KEY_R);
    tower_tap(development_.tower_lock_tap,development_.tower_pending_lock,KEY_DUP);
    tower_tap(development_.tower_item_tap,development_.tower_pending_item,KEY_DDOWN);
    const u32 tower_physical=frame_state.raw_down|frame_state.raw_held|frame_state.raw_up;
    const auto b_edge=development_.tower_b_tap.tickHeld(tower_enabled && development_.tower_pending_b,
        tower_enabled && development_.tower_intent.run,(tower_physical&KEY_B)!=0,!tower_enabled);
    if(b_edge.down)frame_state.down|=KEY_B;
    if(b_edge.held)frame_state.held|=KEY_B;
    if(b_edge.up)frame_state.up|=KEY_B;
    tower_button_edge|=b_edge.down || b_edge.up;
    const u32 tower_held=tower_enabled && development_.tower_intent.guard?KEY_L:0;
    const u32 tower_down=(tower_held&~development_.tower_held)&~tower_physical;
    const u32 tower_up=(development_.tower_held&~tower_held)&~tower_physical;
    frame_state.down|=tower_down;frame_state.held|=tower_held&~tower_physical;frame_state.up|=tower_up;
    development_.tower_held=tower_held;
    if(tower_enabled && (tower_down || tower_up || tower_button_edge || development_.tower_pending_a || development_.tower_pending_r || development_.tower_pending_lock || development_.tower_pending_exit))
        logf("Taurus tower HID frame=%lu step=%llu phase=%u raw=%lx/%lx/%lx merged=%lx/%lx/%lx requests=A%u/R%u/lock%u/exit%u queues_rejected=%lu/%lu/%lu",
            (unsigned long)frame,(unsigned long long)development_.tower_step,unsigned(development_.tower_input.phase()),
            (unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,(unsigned long)frame_state.raw_up,
            (unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up,
            unsigned(development_.tower_pending_a),unsigned(development_.tower_pending_r),unsigned(development_.tower_pending_lock),unsigned(development_.tower_pending_exit),
            (unsigned long)development_.tower_a_tap.rejected(),(unsigned long)development_.tower_r_tap.rejected(),(unsigned long)development_.tower_lock_tap.rejected());
    if(tower_enabled && development_.tower_pending_exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    development_.tower_pending_b=development_.tower_pending_a=development_.tower_pending_r=development_.tower_pending_lock=development_.tower_pending_exit=development_.tower_pending_item=false;
    const bool victory_enabled=BurgInputTest::victory(cfg.dev_burg_input) && avatar_ready && game_mode && !paused;
    bool victory_edge=false;
    const auto victory_tap=[&](QueuedButtonTap& tap,bool request,u32 key) {
        const auto edge=tap.tick(victory_enabled && request,((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&key)!=0,!victory_enabled);
        if(edge.down)frame_state.down|=key;
        if(edge.held)frame_state.held|=key;
        if(edge.up)frame_state.up|=key;
        victory_edge|=edge.down || edge.up;
    };
    victory_tap(development_.victory_a_tap,development_.victory_pending_a,KEY_A);
    victory_tap(development_.victory_r_tap,development_.victory_pending_r,KEY_R);
    victory_tap(development_.victory_lock_tap,development_.victory_pending_lock,KEY_DUP);
    victory_tap(development_.victory_item_tap,development_.victory_pending_item,KEY_DDOWN);
    victory_tap(development_.victory_roll_tap,development_.victory_pending_roll,KEY_B);
    const u32 victory_physical=frame_state.raw_down|frame_state.raw_held|frame_state.raw_up;
    const u32 victory_held=victory_enabled && development_.victory_intent.guard?KEY_L:0;
    const u32 victory_down=(victory_held&~development_.victory_held)&~victory_physical;
    const u32 victory_up=(development_.victory_held&~victory_held)&~victory_physical;
    frame_state.down|=victory_down;frame_state.held|=victory_held&~victory_physical;frame_state.up|=victory_up;
    development_.victory_held=victory_held;
    if(victory_enabled && (victory_edge || victory_down || victory_up || development_.victory_pending_exit))
        logf("Taurus victory HID frame=%lu step=%llu phase=%u raw=%lx/%lx/%lx merged=%lx/%lx/%lx requests=A%u/R%u/lock%u/item%u/roll%u/exit%u queues_rejected=%lu/%lu/%lu/%lu/%lu",
            (unsigned long)frame,(unsigned long long)development_.victory_step,unsigned(development_.victory_input.phase()),
            (unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,(unsigned long)frame_state.raw_up,
            (unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up,
            unsigned(development_.victory_pending_a),unsigned(development_.victory_pending_r),unsigned(development_.victory_pending_lock),
            unsigned(development_.victory_pending_item),unsigned(development_.victory_pending_roll),unsigned(development_.victory_pending_exit),
            (unsigned long)development_.victory_a_tap.rejected(),(unsigned long)development_.victory_r_tap.rejected(),
            (unsigned long)development_.victory_lock_tap.rejected(),(unsigned long)development_.victory_item_tap.rejected(),(unsigned long)development_.victory_roll_tap.rejected());
    if(victory_enabled && development_.victory_pending_exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    development_.victory_pending_a=development_.victory_pending_r=development_.victory_pending_lock=false;
    development_.victory_pending_item=development_.victory_pending_roll=development_.victory_pending_exit=false;
    if(((cfg.dev_burg_input>=4 && cfg.dev_burg_input<20) || (cfg.dev_burg_input>=27 && cfg.dev_burg_input<=32) || (cfg.dev_burg_input>=35 && cfg.dev_burg_input<=39)) && avatar_ready) {
        BurgCombatTest::View v;v.feet=player.position();v.hp=player.health();v.max_hp=player.maxHealth();
        v.grounded=player.grounded();v.treasure=persistent_.progression.flag(51010440);
        v.treasure70=persistent_.progression.flag(51010070);v.treasure70_count=persistent_.progression.quantity(401);
        v.blue_ring=persistent_.progression.flag(51010160);
        v.oscar_defeated=persistent_.progression.enemyDefeated(6024);v.crest_count=persistent_.progression.quantity(ItemKind::Weapon,1456000);
        v.burg_bonfire=persistent_.progression.flag(burg_source::kBonfireFlag);
        v.black_defeated=persistent_.progression.flag(optional_encounter::kBlackKnightDefeated);
        v.loot_count=persistent_.progression.enemyLootCount();
        if(v.loot_count)v.loot=persistent_.progression.enemyLoot(0)->position;
        v.estus_count=persistent_.progression.quantity(201);
        v.stamina=player.stamina();v.alive=player.health()>0;v.locked=lock.locked();v.menu=map_.bonfire_menu.active();
        if(map_.actors.bonfire_hint>=0)v.bonfire_hint=uint32_t(map_.actors.bonfire_hint);
        v.map=world_maps::id(cfg.map);v.souls=persistent_.progression.souls();v.checkpoint=active_respawn_entity;
        const auto snapshot=persistent_.progression.snapshot();v.recovery_map=snapshot.recovery_map;
        v.recovery=persistent_.progression.recovery().position;v.recovery_souls=persistent_.progression.recovery().souls;
        for(int n=0;n<map_.actors.enemy_ai_count && v.count<12;++n) {
            const auto& a=map_.actors.actors[map_.actors.enemy_ai[n].actor];
            if(cfg.dev_burg_input>=27 && cfg.dev_burg_input<=32 && a.entity_id!=6024)continue;
            v.enemies[v.count++]={a.progression_key,actorFeet(&map_.actors,map_.actors.enemy_ai[n].actor),a.health,a.aliveForGameplay(),
                map_.actors.npc_attacks.phase(map_.actors.enemy_ai[n].actor)==NpcAttackPhase::Attacking};
            if((cfg.dev_burg_input>=27 && cfg.dev_burg_input<=32) || cfg.dev_burg_input==35) {
                auto& observed=v.enemies[v.count-1];
                const auto handle=map_.actors.world.animation(a.ch);const int clip=map_.actors.anim.clip(handle);
                observed.attack_time=map_.actors.anim.time(handle);
                const auto& cd=map_.actors.models[a.model].data;
                if(clip>=0 && unsigned(clip)<cd.anim_count) {
                    const auto& motion=cd.anims[clip];const dsf::TaeEvent* events=characterClipEvents(cd,unsigned(clip));
                    for(unsigned e=0;events && e<motion.event_count;++e) {
                        const auto& event=events[e];
                        if(event.type!=1)continue;
                        if(observed.first_window<0 || event.start<observed.first_window)observed.first_window=event.start;
                        if(event.end>observed.last_window)observed.last_window=event.end;
                    }
                }
            }
        }
        if(cfg.dev_burg_input==12 || cfg.dev_burg_input==13)
            for(unsigned n=0;n<ProjectilePool::kCapacity;++n) {
                const auto& shot=map_.actors.projectiles.shots()[n];
                if(shot.active && !shot.detonated && shot.spec.source_bullet==25400)v.firebomb_age=shot.time;
            }
        auto& driver=cfg.dev_burg_input==11 ? persistent_.burg_finalization_input_ : development_.burg_combat_test;
        const auto before=driver.phase();
        const auto input=driver.tick(frame_state.dt,v,unsigned(cfg.dev_burg_input));
        development_.burg_combat_input=input;development_.burg_log_time+=frame_state.dt;
        if(before!=driver.phase() || development_.burg_log_time>2 || input.exit ||
           ((cfg.dev_burg_input==10 || cfg.dev_burg_input==11 || cfg.dev_burg_input==17 || cfg.dev_burg_input==39) && input.a)) {
            development_.burg_log_time=0;
            logf("Burg combat input phase=%u mode=%d t=%.2f map=%lu pos=(%.4f %.4f %.4f) HP=%.3f SP=%.3f souls=%lu recovery_map=%lu recovery=%lu checkpoint=%lu treasure=%u waypoint=%u",
                unsigned(driver.phase()),cfg.dev_burg_input,driver.seconds(),
                (unsigned long)v.map,v.feet.x,v.feet.y,v.feet.z,v.hp,v.stamina,(unsigned long)v.souls,
                (unsigned long)v.recovery_map,(unsigned long)v.recovery_souls,(unsigned long)v.checkpoint,unsigned(v.treasure),driver.waypoint());
            if(cfg.dev_burg_input==36 || cfg.dev_burg_input==38) {
                NavPoint nav;NavFilter nav_filter;const bool on_nav=map_.navmesh.nearestPoly(v.feet,1.5f,nav_filter,&nav);
                CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&map_.player_collision_layers;
                CollisionHit floor,wall;const bool floor_hit=map_.col_query.raycast(v.feet+Vec3(0,.4f,0),Vec3(0,-1,0),1,filter,&floor);
                const bool wall_hit=length(input.direction)>.001f && map_.col_query.raycast(v.feet+Vec3(0,1,0),normalize(input.direction),1.5f,filter,&wall);
                bool region=false;if(map_.actors.original_ai.data())map_.actors.original_ai.data()->contains(BurgAlleyEvent::kTrigger,v.feet,region);
                logf("Burg world-access yaw=%.6f grounded=%u capsule=(%.3f %.3f) last_ground=(%.6f %.6f %.6f) nav=%d flags=%u region1012170=%u input=(%.4f %.4f) A=%u object_state=%u event_phase=%u flags=%u/%u",
                    player.yaw(),unsigned(player.grounded()),player.settings().radius,player.settings().height,
                    last_safe_soul_position.x,last_safe_soul_position.y,last_safe_soul_position.z,on_nav?nav.poly:-1,
                    on_nav?unsigned(map_.navmesh.flags(nav.poly)):0,unsigned(region),input.direction.x,input.direction.z,unsigned(input.a),
                    unsigned(map_.actors.doors.state(map_.burg_ambush_door)),unsigned(map_.burg_alley.phase()),
                    unsigned(persistent_.progression.flag(BurgAlleyEvent::kEvent)),unsigned(persistent_.progression.flag(BurgAlleyEvent::kObjectState)));
                if(floor_hit)logf("Burg world-access support tri=%lu part=%s normal=(%.6f %.6f %.6f)",(unsigned long)floor.surface.triangle,
                    map_.coll.parts[floor.surface.part].name,floor.normal.x,floor.normal.y,floor.normal.z);
                if(wall_hit)logf("Burg world-access forward tri=%lu part=%s normal=(%.6f %.6f %.6f)",(unsigned long)wall.surface.triangle,
                    map_.coll.parts[wall.surface.part].name,wall.normal.x,wall.normal.y,wall.normal.z);
            }
            if(cfg.dev_burg_input>=27 && cfg.dev_burg_input<=32)logf("Oscar ordinary input mode=%d defeated=%u crest=%lu actor_count=%u HP=%.2f SP=%.2f A=%u R=%u L=%u B=%u",
                cfg.dev_burg_input,unsigned(v.oscar_defeated),(unsigned long)v.crest_count,v.count,v.hp,v.stamina,unsigned(input.a),unsigned(input.attack),unsigned(input.guard),unsigned(input.roll));
            if(cfg.dev_burg_input==39)logf("Oscar rest input defeated=%u crest=%lu bonfire_hint=%lu checkpoint=%lu grounded=%u menu=%u A=%u B=%u",
                unsigned(v.oscar_defeated),(unsigned long)v.crest_count,(unsigned long)v.bonfire_hint,
                (unsigned long)v.checkpoint,unsigned(v.grounded),unsigned(v.menu),unsigned(input.a),unsigned(input.b));
            if(cfg.dev_burg_input==35 || cfg.dev_burg_input==37)logf("Black Knight ordinary input mode=%d defeated=%u loot=%lu chunk=%lu A=%u grounded=%u",
                cfg.dev_burg_input,unsigned(v.black_defeated),(unsigned long)v.loot_count,(unsigned long)persistent_.progression.quantity(1030),unsigned(input.a),unsigned(v.grounded));
            if(cfg.dev_burg_input==17)logf("Optional ring input flag51010160=%u accessory147=%lu ordinary_A=%u grounded=%u",
                unsigned(v.blue_ring),(unsigned long)persistent_.progression.quantity(ItemKind::Accessory,147),unsigned(input.a),unsigned(v.grounded));
            if(cfg.dev_burg_input==10 || cfg.dev_burg_input==11)
                logf("Burg treasure input flag51010070=%u goods401=%lu hint=%d ordinary_A=%u grounded=%u menu=%u",
                    unsigned(v.treasure70),(unsigned long)v.treasure70_count,map_.burg_treasure_hint,unsigned(input.a),unsigned(v.grounded),unsigned(v.menu));
        }
        if(input.attack)frame_state.down|=KEY_R;
        if(input.heavy)frame_state.down|=KEY_Y;
        if(input.item)frame_state.down|=KEY_DDOWN;
        if(input.guard)frame_state.held|=KEY_L;
        // B hold uses production run admission; no direct movement-state mutation.
        if(input.run && !development_.burg_run_held)frame_state.down|=KEY_B;
        if(input.run)frame_state.held|=KEY_B;
        if(!input.run && development_.burg_run_held)frame_state.up|=KEY_B;
        development_.burg_run_held=input.run;
        const auto roll_tap=development_.burg_roll_tap.tick(input.roll,(frame_state.held&KEY_B)!=0);
        if(roll_tap.down)frame_state.down|=KEY_B;
        if(roll_tap.held)frame_state.held|=KEY_B;
        if(roll_tap.up)frame_state.up|=KEY_B;
        if(cfg.dev_burg_input==13 && input.roll)logf("Burg firebomb input: ordinary_roll age=%.6f pos=(%.4f %.4f %.4f)",v.firebomb_age,v.feet.x,v.feet.y,v.feet.z);
        if(input.lock)frame_state.down|=KEY_DUP;
        if(input.a)frame_state.down|=KEY_A;
        if(input.b)frame_state.down|=KEY_B;
        if(input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    if(cfg.dev_burg_input>=20 && cfg.dev_burg_input<=26 && avatar_ready) {
        const auto& a=map_.actors;TaurusInputTest::View view;
        view.player=player.position();view.hp=player.health();view.grounded=player.grounded();view.locked=lock.locked();
        view.stamina=player.stamina();view.climbing=player.state()==CharacterState::Climbing;
        view.boss=a.taurus_boss.feet();view.boss_hp=a.taurus_controller.hp();
        const auto state=a.taurus_controller.state();view.defeated=state==AsylumDemonState::Defeated;view.active=state!=AsylumDemonState::Standby && state!=AsylumDemonState::Entrance && a.taurus_boss.active();
        const auto clip=a.taurus_boss.clipState();view.clip=clip.anim_id;view.clip_time=clip.time;
        if(clip.clip>=0 && a.taurus_boss.data()) {
            const auto& data=*a.taurus_boss.data();const auto& animation=data.anims[clip.clip];
            const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(clip.clip));
            for(unsigned k=0;events && k<animation.event_count;++k){const auto& e=events[k];if(e.type==1){if(view.first_window<0 || e.start<view.first_window)view.first_window=e.start;if(e.end>view.last_window)view.last_window=e.end;}}
        }
        const auto input=development_.taurus_test.tick(frame_state.dt,view,unsigned(cfg.dev_burg_input));
        development_.burg_combat_input=input;
        if(input.attack)frame_state.down|=KEY_R;
        if(input.guard)frame_state.held|=KEY_L;
        if(input.item)frame_state.down|=KEY_DDOWN;
        if(input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
        if(input.a){frame_state.down|=KEY_A;logf("Taurus ordinary A state=%u grounded=%u action=%lu climb=%lu pos=(%.4f %.4f %.4f)",unsigned(player.state()),unsigned(player.grounded()),(unsigned long)player.actionClipId(),(unsigned long)player.climbClipId(),view.player.x,view.player.y,view.player.z);}
        if(input.lock)frame_state.down|=KEY_DUP;
        const auto tap=development_.burg_roll_tap.tick(input.roll,(frame_state.held&KEY_B)!=0);
        if(tap.down)frame_state.down|=KEY_B;
        if(tap.held)frame_state.held|=KEY_B;
        if(tap.up)frame_state.up|=KEY_B;
        development_.burg_log_time+=frame_state.dt;
        if(development_.burg_log_time>=1) {
            development_.burg_log_time=0;
            logf("Taurus ordinary input mode=%d player=%.4f %.4f %.4f ground=%u HP=%.3f SP=%.3f boss=%.4f %.4f %.4f hp=%.3f state=%s clip=%lu time=%.4f",
                cfg.dev_burg_input,view.player.x,view.player.y,view.player.z,unsigned(view.grounded),view.hp,player.stamina(),view.boss.x,view.boss.y,view.boss.z,view.boss_hp,asylumDemonStateName(state),(unsigned long)clip.anim_id,clip.time);
        }
    }
    if(cfg.dev_firelink_input==5 && avatar_ready) {
        FemaleMerchantInputTest::View view;
        view.alive=player.health()>0;view.grounded=player.grounded();view.stage=map_.merchant.stage();
        view.items=persistent_.progression.quantity(270);view.souls=persistent_.progression.souls();
        const auto input=development_.merchant_test.tick(frame_state.dt,view);
        if(development_.merchant_test_stage!=uint8_t(view.stage) || input.exit) {
            development_.merchant_test_stage=uint8_t(view.stage);
            logf("Merchant input t=%.3f stage=%u goods270=%lu souls=%lu passed=%u exit=%u",development_.merchant_test.elapsed(),unsigned(view.stage),(unsigned long)view.items,(unsigned long)view.souls,unsigned(development_.merchant_test.passed()),unsigned(input.exit));
        }
        if(input.a)frame_state.down|=KEY_A;
        if(input.b)frame_state.down|=KEY_B;
        if(input.select)frame_state.down|=KEY_SELECT;
        if(input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    if(cfg.dev_firelink_input && cfg.dev_firelink_input!=5 && avatar_ready) {
        FirelinkInputTest::View v;
        v.feet=player.position();v.grounded=player.grounded();v.alive=player.health()>0;
        v.map=persistent_.progression.currentMap();v.menu=map_.bonfire_menu.active();
        v.talking=map_.firelink_events.talking();v.rested=persistent_.progression.flag(11020992);
        v.crest_done=persistent_.progression.flag(71100026);
        v.stop_at_bonfire=cfg.dev_firelink_input==4;v.extended=cfg.dev_firelink_input>=2;v.recovery_test=cfg.dev_firelink_input==3;
        v.anastacia_done=persistent_.progression.flag(71020020);v.petrus_done=persistent_.progression.flag(71020080);
        v.recovery=persistent_.progression.recovery().position;
        v.recovery_active=persistent_.progression.recoveryOnCurrentMap();
        v.recover_ready=canRecoverSouls(persistent_.progression,player,gameplayCollision());
        v.souls=persistent_.progression.souls();v.recoverable=persistent_.progression.recovery().souls;
        v.deaths=map_.actors.deaths;v.checkpoint=active_respawn_entity;
        v.humanity_goods=persistent_.progression.quantity(500);v.treasure_done=persistent_.progression.flag(51020000);
        v.exit_ready=persistent_.progression.flag(16) && persistent_.progression.flag(11810110) &&
            persistent_.progression.quantity(2011)>0 && !persistent_.progression.flag(11810000);
        if(map_.firelink_npc_hint>=0)v.npc_hint=firelink_source::kNpcs[map_.firelink_npc_hint].entity;
        if(map_.solaire_hint)v.npc_hint=6001;
        const auto before=development_.firelink_test.phase();
        development_.firelink_input=development_.firelink_test.tick(frame_state.dt,v);
        development_.firelink_log_time+=frame_state.dt;
        if(before!=development_.firelink_test.phase() || development_.firelink_log_time>=3 || development_.firelink_input.exit) {
            development_.firelink_log_time=0;
            logf("Firelink input: phase=%u->%u t=%.2f feet=%.3f %.3f %.3f ground=%u rest=%u talk=%u crest=%u Estus=%lu/%lu souls=%lu reason=%s waypoint=%u NPC=%lu recovery=%u/%lu deaths=%lu",
                 unsigned(before),unsigned(development_.firelink_test.phase()),development_.firelink_test.elapsed(),
                 v.feet.x,v.feet.y,v.feet.z,unsigned(v.grounded),unsigned(v.rested),unsigned(v.talking),unsigned(v.crest_done),
                 (unsigned long)persistent_.progression.quantity(201),(unsigned long)persistent_.progression.estusCapacity(),
                 (unsigned long)persistent_.progression.souls(),development_.firelink_test.reason(),development_.firelink_test.waypoint(),
                 (unsigned long)v.npc_hint,unsigned(v.recovery_active),(unsigned long)v.recoverable,(unsigned long)v.deaths);
        }
        if(development_.firelink_input.a)frame_state.down|=KEY_A;
        if(development_.firelink_input.b)frame_state.down|=KEY_B;
        if(development_.firelink_input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    development_.recovery_input={};
    if (cfg.dev_recovery_autoplay && frame>=30 && avatar_ready && !bench.active) {
        RecoveryInputTest::View v;
        v.feet=player.position();v.recovery=persistent_.progression.recovery().position;
        v.souls=persistent_.progression.souls();v.recoverable=persistent_.progression.recovery().souls;
        v.deaths=map_.actors.deaths;v.hits_taken=map_.actors.hits_taken;v.checkpoint=active_respawn_entity;
        v.estus=persistent_.progression.quantity(201);v.capacity=persistent_.progression.estusCapacity();
        v.alive=player.health()>0;v.grounded=player.grounded();
        v.recover_ready=canRecoverSouls(persistent_.progression,player,gameplayCollision());
        for(int i=0;i<map_.actors.actor_count;++i) if(map_.actors.actors[i].entity_id==1810112) {
            v.target_present=map_.actors.actors[i].visit_enabled;v.target_alive=map_.actors.actors[i].aliveForGameplay();break;
        }
        if(!development_.recovery_test_started) {
            development_.recovery_test.begin(v,RecoveryInputTest::Mode(cfg.dev_recovery_autoplay-1));development_.recovery_test_started=true;
            logf("recovery input test begin: mode=%d baseline=%lu checkpoint=%lu target=1810112; no gameplay mutations",
                 cfg.dev_recovery_autoplay,(unsigned long)development_.recovery_test.expectedSouls(),(unsigned long)v.checkpoint);
        }
        const auto previous=development_.recovery_test.phase();
        development_.recovery_input=development_.recovery_test.tick(frame_state.dt,v);
        development_.recovery_test_log_time+=frame_state.dt;
        if(previous!=development_.recovery_test.phase() || development_.recovery_test_log_time>=5 || development_.recovery_input.exit) {
            development_.recovery_test_log_time=0;
            logf("recovery input test: %s -> %s t=%.2f feet=%.3f %.3f %.3f hp=%.1f souls=%lu recoverable=%lu "
                 "deaths=%lu hits=%lu Estus=%lu/%lu ready=%u reason=%s",
                 RecoveryInputTest::name(previous),RecoveryInputTest::name(development_.recovery_test.phase()),development_.recovery_test.elapsed(),
                 v.feet.x,v.feet.y,v.feet.z,player.health(),(unsigned long)v.souls,(unsigned long)v.recoverable,
                 (unsigned long)v.deaths,(unsigned long)v.hits_taken,(unsigned long)v.estus,(unsigned long)v.capacity,
                 unsigned(v.recover_ready),development_.recovery_test.reason());
        }
        if(development_.recovery_input.interact) frame_state.down|=KEY_A;
        if(development_.recovery_input.exit) {frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    development_.route_resume_input={};
    if(cfg.dev_route_resume && avatar_ready && !bench.active) {
        RouteResumeTest::View v;
        v.feet=player.position();v.hp=player.health();v.alive=v.hp>0;v.grounded=player.grounded();
        v.boss_hp=map_.actors.asylum_boss_controller.hp();v.boss_active=map_.actors.asylum_boss_controller.active();
        v.deaths=map_.actors.deaths;v.hits=map_.actors.hits_taken;v.checkpoint=active_respawn_entity;
        v.estus=persistent_.progression.quantity(201);v.capacity=persistent_.progression.estusCapacity();v.key=persistent_.progression.quantity(2011);
        v.intro=persistent_.progression.flag(11810002);v.escaped=persistent_.progression.flag(11810312);v.rested=persistent_.progression.flag(11810984);
        v.defeated=persistent_.progression.flag(16);v.complete=persistent_.progression.flag(11810000);
        v.final_arena=map_.asylum_events.fogUsed() && insideAsylumRegion(1812990,v.feet) && v.feet.y<200;
        const int exit_door=asylumDoorIndex(map_.actors,1811110);
        v.exit_open=exit_door>=0 && map_.actors.doors.state(exit_door)==DoorState::Open;
        if(!development_.route_resume_started) {
            development_.route_resume_test.begin(v,cfg.dev_route_resume==2);development_.route_resume_started=true;
            logf("route resume begin: mode=%d checkpoint=%lu boss_hp=%.0f souls=%lu; input only, saves enabled",
                 cfg.dev_route_resume,(unsigned long)v.checkpoint,v.boss_hp,(unsigned long)persistent_.progression.souls());
        }
        const auto before=development_.route_resume_test.phase();
        development_.route_resume_input=development_.route_resume_test.tick(frame_state.dt,v);development_.route_resume_log_time+=frame_state.dt;
        if(development_.route_resume_input.restart_route) {
            // Only diagnostic navigation cursors reset. The original respawn owns all gameplay state.
            development_.route_phase=5;development_.route_waypoint=0;development_.route_was_dead=false;
            development_.bonfire_ball_done=development_.ball_oscar_done=development_.oscar_f2_done=development_.fog_route_done=development_.boss_combat_done=false;
            development_.bonfire_ball_waypoint=development_.ball_oscar_waypoint=development_.oscar_f2_waypoint=development_.fog_waypoint=0;
            development_.bonfire_ball_time=development_.ball_oscar_time=development_.oscar_f2_time=development_.fog_route_time=development_.boss_combat_time=0;
            development_.oscar_test_passed=persistent_.progression.quantity(2012)==1 && persistent_.progression.estusCapacity()==5 &&
                persistent_.progression.flag(11810591) && persistent_.progression.flag(71810053);
            development_.oscar_test_phase=development_.oscar_test_passed ? OscarTestPhase::Done : OscarTestPhase::WaitInteract;
            development_.oscar_test_next_input=msSince(run_start)/1000.0f+1.8f;
            logf("route resume: ordinary respawn verified, reusing checkpoint->Oscar->fog input route, gifts=%u",
                 unsigned(development_.oscar_test_passed));
        }
        if(before!=development_.route_resume_test.phase() || development_.route_resume_log_time>=5 || development_.route_resume_input.exit) {
            development_.route_resume_log_time=0;
            logf("route resume: %s -> %s t=%.2f feet=%.3f %.3f %.3f hp=%.1f boss_hp=%.1f deaths=%lu "
                 "hits=%lu key=%lu Estus=%lu/%lu complete=%u reason=%s",
                 RouteResumeTest::name(before),RouteResumeTest::name(development_.route_resume_test.phase()),development_.route_resume_test.elapsed(),
                 v.feet.x,v.feet.y,v.feet.z,v.hp,v.boss_hp,(unsigned long)v.deaths,(unsigned long)v.hits,
                 (unsigned long)v.key,(unsigned long)v.estus,(unsigned long)v.capacity,unsigned(v.complete),development_.route_resume_test.reason());
        }
        if(development_.route_resume_input.interact)frame_state.down|=KEY_A;
        if(development_.route_resume_input.exit){frame_state.down|=KEY_START;frame_state.held|=KEY_SELECT;}
    }
    if (cfg.dev_oscar_autoplay && ui_active && !bench.active && development_.oscar_test_phase != OscarTestPhase::Done) {
        const float elapsed = msSince(run_start) / 1000.0f;
        auto tapA = [&]() { frame_state.down |= KEY_A; };
        switch (development_.oscar_test_phase) {
            case OscarTestPhase::WaitInteract:
                if (elapsed >= development_.oscar_test_next_input &&
                    (!cfg.dev_ball_oscar_autoplay || development_.ball_oscar_done)) {
                    tapA();
                    development_.oscar_test_phase = OscarTestPhase::Opening;
                    development_.oscar_test_next_input = elapsed + 0.9f;
                    logf("dev Oscar UI test: injected normal A interaction at frame %lu", (unsigned long)frame);
                }
                break;
            case OscarTestPhase::Opening:
                if (map_.oscar_controller.dialogueActive()) {
                    development_.oscar_test_phase = OscarTestPhase::FirstDialogue;
                    development_.oscar_test_next_input = elapsed + 0.9f;
                    logf("dev Oscar UI test: dialogue opened through gameplay interaction");
                } else if (elapsed >= development_.oscar_test_next_input && development_.oscar_test_open_retries < 2) {
                    ++development_.oscar_test_open_retries;
                    tapA();
                    development_.oscar_test_next_input = elapsed + 0.9f;
                    logf("dev Oscar UI test: retry A interaction %u", unsigned(development_.oscar_test_open_retries));
                } else if (elapsed >= development_.oscar_test_next_input) {
                    development_.oscar_test_phase = OscarTestPhase::Done;
                    logf("dev Oscar UI test: FAILED to open Oscar dialogue from the direct start");
                }
                break;
            case OscarTestPhase::FirstDialogue:
                if (!map_.oscar_controller.dialogueActive()) {
                    if (persistent_.progression.flag(11810591) && persistent_.progression.flag(71810053)) {
                        development_.oscar_test_reward_estus = persistent_.progression.quantity(201);
                        development_.oscar_test_reward_key = persistent_.progression.quantity(2012);
                        development_.oscar_test_phase = OscarTestPhase::WaitRepeat;
                        development_.oscar_test_next_input = elapsed + 1.2f;
                        logf("dev Oscar UI test: first conversation ended; flags 71810050/51/53=%u/%u/%u; goods 201=%lu 2012=%lu",
                             unsigned(persistent_.progression.flag(71810050)), unsigned(persistent_.progression.flag(71810051)),
                             unsigned(persistent_.progression.flag(71810053)), (unsigned long)development_.oscar_test_reward_estus,
                             (unsigned long)development_.oscar_test_reward_key);
                    } else {
                        development_.oscar_test_phase = OscarTestPhase::Done;
                        logf("dev Oscar UI test: FAILED; dialogue ended before expected gifts/farewell flags");
                    }
                } else if (elapsed >= development_.oscar_test_next_input) {
                    logf("dev Oscar UI test: normal A advance state=%u line=%u choice=%u at frame %lu",
                         unsigned(map_.oscar_controller.talkState()), unsigned(map_.oscar_controller.lineIndex()),
                         unsigned(map_.oscar_controller.awaitingChoice() ? ui.model().dialogue.selected_choice : 0),
                         (unsigned long)frame);
                    tapA();
                    development_.oscar_test_next_input = elapsed + 0.9f;
                }
                break;
            case OscarTestPhase::WaitRepeat:
                if (elapsed >= development_.oscar_test_next_input) {
                    tapA();
                    development_.oscar_test_phase = OscarTestPhase::Reopening;
                    development_.oscar_test_next_input = elapsed + 0.9f;
                    logf("dev Oscar UI test: injected second normal A interaction");
                }
                break;
            case OscarTestPhase::Reopening:
                if (map_.oscar_controller.dialogueActive()) {
                    development_.oscar_test_phase = OscarTestPhase::RepeatDialogue;
                    development_.oscar_test_next_input = elapsed + 0.9f;
                    logf("dev Oscar UI test: second conversation opened through existing UI");
                } else if (elapsed >= development_.oscar_test_next_input) {
                    development_.oscar_test_phase = OscarTestPhase::Done;
                    logf("dev Oscar UI test: FAILED to reopen Oscar after the first conversation");
                }
                break;
            case OscarTestPhase::RepeatDialogue:
                if (!map_.oscar_controller.dialogueActive()) {
                    const bool unchanged = persistent_.progression.quantity(201) == development_.oscar_test_reward_estus &&
                                           persistent_.progression.quantity(2012) == development_.oscar_test_reward_key;
                    logf("dev Oscar UI test: duplicate reward check %s; goods 201=%lu (before %lu) 2012=%lu (before %lu)",
                         unchanged ? "PASS" : "FAIL", (unsigned long)persistent_.progression.quantity(201),
                         (unsigned long)development_.oscar_test_reward_estus, (unsigned long)persistent_.progression.quantity(2012),
                         (unsigned long)development_.oscar_test_reward_key);
                    development_.oscar_test_passed = unchanged && development_.oscar_test_reward_key == 1 && development_.oscar_test_reward_estus == 5;
                    development_.oscar_test_phase = OscarTestPhase::Done;
                } else if (elapsed >= development_.oscar_test_next_input) {
                    logf("dev Oscar UI test: normal A repeat-dialogue state=%u line=%u at frame %lu",
                         unsigned(map_.oscar_controller.talkState()), unsigned(map_.oscar_controller.lineIndex()),
                         (unsigned long)frame);
                    tapA();
                    development_.oscar_test_next_input = elapsed + 0.9f;
                }
                break;
            case OscarTestPhase::Done: break;
        }
    }
    if (!diagnostic_mode && (frame_state.down & KEY_START) && (frame_state.held & KEY_SELECT)) return false;
    if(homeward_confirmation_ && (!ui.dialogueActive() || player.health()<=0 ||
       player.state()==CharacterState::Staggered || !player.grounded())) {
        homeward_confirmation_=false;ui.clearDialogue();
    }
    if(map_.bonfire_menu.active() && (!nearBonfire(map_.bonfire_menu.bonfire()) ||
       player.state()==CharacterState::Dead || player.state()==CharacterState::Staggered ||
       player.health()<bonfire_menu_health ||
       map_.actors.hits_taken+map_.actors.blocked!=bonfire_menu_contacts ||
       !BonfireController::actionsAvailable(map_.bonfire_menu.bonfire(),persistent_.progression))) {
        logf("bonfire menu interrupted entity=%lu hp=%.1f",(unsigned long)map_.bonfire_menu.bonfire(),player.health());
        map_.bonfire_menu.interrupt(player);ui.clearDialogue();ui.setLevelUp({});
    }
    if (ui_active) {
        touchPosition touch{};
        if (frame_state.held & KEY_TOUCH) hidTouchRead(&touch);
        // Bounded virtual touch is an ordinary HID coordinate, handled by the
        // same mapper/hit-test as a physical tap. Physical touch always wins.
        if(equipment_enabled && eq_mask==KEY_TOUCH && (eq_edge.down||eq_edge.held) &&
           !((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_TOUCH)){touch.px=150;touch.py=220;}
        uint64_t ui_t0 = ticks();
        ui.setGraphics(graphicsOptions(renderer));
        ui.setCameraSpeed(ds::ui::cameraSpeedStep(cfg.camera_sensitivity));
        ui.setControls(cfg.controls,remastered_layout_);
        ui.update(ui_input.map(frame_state.down, frame_state.held, touch.px, touch.py, frame_state.dt), frame_state.dt);
        for (ds::ui::UIAction action; (action = ui.consumeAction()).type != ds::ui::UIActionType::None;) {
            if(action.type==ds::ui::UIActionType::QuitGame){logf("exit requested: System / Quit Game");return false;}
            if(action.type==ds::ui::UIActionType::SetUpscaler || action.type==ds::ui::UIActionType::SetResolution) {
                applyGraphicsOption(renderer,action);
                continue;
            }
            if(action.type==ds::ui::UIActionType::SetContrast) {
                renderer.setToneGrade(action.slot);
                logf("contrast: %u (System menu)",renderer.toneGrade());
                continue;
            }
            if(action.type==ds::ui::UIActionType::SetCameraSpeed) {
                cfg.camera_sensitivity=ds::ui::cameraSpeedScale(action.slot);ui.setCameraSpeed(action.slot);
                logf("camera speed: %.2f (System menu)",cfg.camera_sensitivity);
                continue;
            }
            if(action.type==ds::ui::UIActionType::SetControls) {
                cfg.controls=action.slot;remastered_layout_=remasteredControls(ControlLayout(cfg.controls),is_new3ds);
                ui.setControls(cfg.controls,remastered_layout_);
                logf("controls: %u, Remastered layout %s (System menu)",unsigned(cfg.controls),remastered_layout_?"on":"off");
                continue;
            }
            if(homeward_confirmation_) {
                if(action.type==ds::ui::UIActionType::DialogueChoice || action.type==ds::ui::UIActionType::DialogueCancel) {
                    const bool yes=action.type==ds::ui::UIActionType::DialogueChoice && action.slot==0;
                    homeward_confirmation_=false;ui.clearDialogue();
                    const int hand=homeward_spell_;homeward_spell_=-1;
                    if(yes && !(hand>=0?beginSpellCast(uint8_t(hand),true):beginConsumable(homeward_confirmation_goods_,true)))
                        ui.postMessage(homeward_confirmation_goods_==homeward_source::kGoods || homeward_confirmation_goods_==darksign_source::kGoods?
                                       "Cannot return now":"Cannot use item now",2.0f,true);
                }
                continue;
            }
            if(map_module_.get().uiAction(*this,action))continue;
            if(action.type==ds::ui::UIActionType::LevelIncrease || action.type==ds::ui::UIActionType::LevelDecrease ||
               action.type==ds::ui::UIActionType::LevelConfirm || action.type==ds::ui::UIActionType::LevelCancel) {
                auto& session=map_.bonfire_menu.leveling();
                if(map_.bonfire_menu.stage()!=BonfireMenu::Stage::Leveling || !session.active())continue;
                if(action.type==ds::ui::UIActionType::LevelCancel)map_.bonfire_menu.finishLeveling();
                else if(action.type==ds::ui::UIActionType::LevelConfirm) {
                    const auto cost=session.cost(),before=persistent_.progression.souls();
                    const auto result=session.commit(persistent_.progression);
                    logf("levelup result=%u cost=%lu souls=%lu->%lu level=%u",unsigned(result),(unsigned long)cost,
                         (unsigned long)before,(unsigned long)persistent_.progression.souls(),persistent_.progression.stats().level);
                    if(result==LevelUpService::Result::Applied){refreshPlayerStats();saveProgression(true);ui.postMessage("Level increased",2);}
                    else ui.postMessage("Level up not applied",2,true);
                    map_.bonfire_menu.finishLeveling();
                } else session.adjust(Attribute(action.slot),action.type==ds::ui::UIActionType::LevelIncrease?1:-1);
                ui.setLevelUp(ds::ui::levelUpPreview(session,persistent_.progression,
                    persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand,player.health()));
                showBonfireMenu(ui,map_.bonfire_menu,persistent_.progression);
                continue;
            }
            if(action.type==ds::ui::UIActionType::ServiceMove || action.type==ds::ui::UIActionType::ServicePick ||
               action.type==ds::ui::UIActionType::ServiceBack) {
                auto& menu=map_.bonfire_menu;
                if(!menu.active())continue;
                if(action.type==ds::ui::UIActionType::ServiceMove) {
                    const int page=ds::ui::ServiceSnapshot::kRows;
                    menu.move(action.slot==ds::ui::kServiceUp?-1:action.slot==ds::ui::kServiceDown?1:action.slot==ds::ui::kServicePageUp?-page:page,
                              persistent_.progression);
                } else if(action.type==ds::ui::UIActionType::ServicePick) {
                    const auto& shown=ui.model().service;
                    // A tap on another row selects it first, as in the other menus.
                    if(action.slot!=shown.cursor)menu.setCursor(shown.first+action.slot);
                    else {
                        const auto stage=menu.stage();
                        const auto result=menu.pick(persistent_.progression,&player);
                        if(stage==BonfireMenu::Stage::Attuning) {
                            logf("attunement result=%u spells=%u slots=%u/%u",unsigned(menu.attuneResult()),persistent_.progression.spellCount(),
                                 persistent_.progression.usedSpellSlots(),persistent_.progression.attunementSlots());
                            if(menu.attuneResult()==ProgressionState::AttuneResult::Attuned ||
                               menu.attuneResult()==ProgressionState::AttuneResult::Removed)saveProgression(false);
                        } else logf("bonfire menu entity=%lu row=%u stage=%u result=%u",(unsigned long)menu.bonfire(),menu.cursor(),
                                    unsigned(menu.stage()),unsigned(result));
                    }
                } else menu.back(&player);
                showBonfireMenu(ui,menu,persistent_.progression);
                continue;
            }
            if(map_.bonfire_menu.stage()==BonfireMenu::Stage::Improving && (action.type==ds::ui::UIActionType::DialogueAdvance ||
               action.type==ds::ui::UIActionType::DialogueChoice || action.type==ds::ui::UIActionType::DialogueCancel)) {
                const bool yes=action.type==ds::ui::UIActionType::DialogueChoice && action.slot==0;
                if(map_.bonfire_menu.improving().answer(yes,persistent_.progression))equipmentImproved();
                showBonfireMenu(ui,map_.bonfire_menu,persistent_.progression);
                continue;
            }
            if(map_.bonfire_menu.active() && (action.type==ds::ui::UIActionType::DialogueAdvance ||
               action.type==ds::ui::UIActionType::DialogueChoice || action.type==ds::ui::UIActionType::DialogueCancel)) {
                const uint32_t bonfire=map_.bonfire_menu.bonfire(),before=persistent_.progression.humanity();
                if(action.type==ds::ui::UIActionType::DialogueChoice) {
                    const auto result=map_.bonfire_menu.choose(action.slot,persistent_.progression,&player);
                    logf("bonfire action entity=%lu action=%u stage=%u result=%u humanity=%lu->%lu human=%u level=%u Estus=%lu/%lu",
                        (unsigned long)bonfire,unsigned(map_.bonfire_menu.action()),unsigned(map_.bonfire_menu.stage()),unsigned(result),
                        (unsigned long)before,(unsigned long)persistent_.progression.humanity(),unsigned(persistent_.progression.human()),
                        unsigned(persistent_.progression.bonfireLevel(bonfire)),(unsigned long)persistent_.progression.quantity(201),
                        (unsigned long)persistent_.progression.estusCapacity());
                } else map_.bonfire_menu.back(&player);
                showBonfireMenu(ui,map_.bonfire_menu,persistent_.progression);
                continue;
            }
            if (action.type == ds::ui::UIActionType::DialogueAdvance ||
                action.type == ds::ui::UIActionType::DialogueChoice ||
                action.type == ds::ui::UIActionType::DialogueCancel) {
                const uint16_t talk_state_before = map_.oscar_controller.talkState();
                const uint16_t talk_line_before = map_.oscar_controller.lineIndex();
                const uint32_t estus_before = persistent_.progression.quantity(201);
                const uint32_t east_key_before = persistent_.progression.quantity(2012);
                OscarResult result;
                if (action.type == ds::ui::UIActionType::DialogueAdvance)
                    result = map_.oscar_controller.advance(persistent_.progression, map_.oscar_dialogue_bank.lineCount(map_.oscar_controller.talkState()));
                else if (action.type == ds::ui::UIActionType::DialogueChoice)
                    result = map_.oscar_controller.choose(persistent_.progression, action.slot);
                else
                    result = map_.oscar_controller.cancel();
                if (result.action == OscarAction::EstusGift) {
                    const uint32_t gained = persistent_.progression.quantity(201) - estus_before;
                    if (gained && oscar_notice_count < 3) {
                        oscar_notice_goods[oscar_notice_count] = 201;
                        oscar_notice_counts[oscar_notice_count++] = gained;
                    }
                    logf("Oscar t181602 state 21 complete: lot 1082 gave Estus Flask x5; flag 11810590 set");
                } else if (result.action == OscarAction::KeyGift) {
                    const uint32_t key_gained = persistent_.progression.quantity(2012) - east_key_before;
                    const uint32_t estus_gained = persistent_.progression.quantity(201) - estus_before;
                    if (key_gained && oscar_notice_count < 3) {
                        oscar_notice_goods[oscar_notice_count] = 2012;
                        oscar_notice_counts[oscar_notice_count++] = key_gained;
                    }
                    logf("Oscar t181602 key gift: lot 1080 delta goods 2012=%lu Estus=%lu; flag 11810591=%u",
                         (unsigned long)key_gained, (unsigned long)estus_gained,
                         unsigned(persistent_.progression.flag(11810591)));
                } else if (result.action == OscarAction::Accepted) {
                    logf("Oscar t181602: accepted choice; entering state 21");
                } else if (result.action == OscarAction::Refused) {
                    logf("Oscar t181602: refusal branch/state %u", unsigned(result.talk_state));
                } else if (result.action == OscarAction::Farewell) {
                    logf("Oscar t181602: farewell complete; flag 71810053=%u", unsigned(persistent_.progression.flag(71810053)));
                } else if (result.action == OscarAction::Canceled) {
                    logf("Oscar t181602: conversation canceled before pending reward transition");
                }
                logf("Oscar t181602 transition: state %u line %u -> result state %u line %u; "
                     "flags 71810050/51/52=%u/%u/%u 11810590/91/92=%u/%u/%u; goods 201=%lu 2012=%lu; dialogue_active=%u",
                     unsigned(talk_state_before), unsigned(talk_line_before), unsigned(result.talk_state),
                     unsigned(result.line_index), unsigned(persistent_.progression.flag(71810050)),
                     unsigned(persistent_.progression.flag(71810051)), unsigned(persistent_.progression.flag(71810052)),
                     unsigned(persistent_.progression.flag(11810590)), unsigned(persistent_.progression.flag(11810591)),
                     unsigned(persistent_.progression.flag(11810592)), (unsigned long)persistent_.progression.quantity(201),
                     (unsigned long)persistent_.progression.quantity(2012), unsigned(map_.oscar_controller.dialogueActive()));
                if (map_.oscar_controller.dialogueActive()) {
                    if (!publishOscarDialogue(ui, map_.oscar_controller, map_.oscar_dialogue_bank)) {
                        logf("Oscar t181602: missing text state=%u line=%u; canceling dialogue safely",
                             unsigned(map_.oscar_controller.talkState()), unsigned(map_.oscar_controller.lineIndex()));
                        map_.oscar_controller.cancel();
                        ui.clearDialogue();
                    } else {
                        const OscarDialogueLine* line = map_.oscar_dialogue_bank.line(map_.oscar_controller.talkState(),
                                                                                 map_.oscar_controller.lineIndex());
                        if (line) logf("Oscar t181602 dialogue line: state=%u message=%lu voice=%lu",
                                       unsigned(line->state), (unsigned long)line->message_id,
                                       (unsigned long)line->voice_id);
                    }
                } else {
                    ui.clearDialogue();
                }
            } else if (action.type == ds::ui::UIActionType::UseItem && action.item.space == ds::ui::ItemSpace::Goods &&
                ProgressionState::quickItemSupported(action.item.id)) {
                if (useListedItem(action.item.id)) {
                    ui.closeMenu();
                } else ui.postMessage(persistent_.progression.quantity(action.item.id) ? "Cannot use item now" : "No item remaining", 1.5f, true);
            } else if (action.type == ds::ui::UIActionType::SelectItem && action.item.space == ds::ui::ItemSpace::Goods &&
                       persistent_.progression.quickItem(action.slot)==action.item.id &&
                       persistent_.progression.selectQuickSlot(action.slot)) {
                logf("quick item selected slot=%u goods=%lu",unsigned(action.slot),(unsigned long)action.item.id);
            } else if (action.type == ds::ui::UIActionType::AssignQuickSlot &&
                       (!action.item.valid() || action.item.space==ds::ui::ItemSpace::Goods) &&
                       persistent_.progression.assignQuickSlot(action.slot,action.item.valid()?action.item.id:0)) {
                logf("quick item assigned slot=%u goods=%lu active=%u",unsigned(action.slot),
                     (unsigned long)persistent_.progression.quickItem(action.slot),unsigned(persistent_.progression.activeQuickSlot()));
            } else if (action.type==ds::ui::UIActionType::SelectAmmo && action.item.space==ds::ui::ItemSpace::Weapon &&
                       !bow_use.active() && (player.state()==CharacterState::Idle || player.moving()) &&
                       persistent_.progression.selectAmmo(action.item.id)) {
                ui.postItemMessage(action.item," selected",1.5f);
                logf("player ammo selected id=%lu quantity=%lu",(unsigned long)action.item.id,
                     (unsigned long)persistent_.progression.quantity(ItemKind::Weapon,action.item.id));
            } else if(action.type==ds::ui::UIActionType::CycleSpell && !spell_use.active()) {
                cyclePlayerSpell();
            } else if(action.type==ds::ui::UIActionType::SwitchGrip) {
                combat_input.submit(CombatInputBuffer::Command::WeaponSwitch);
            } else if ((action.type==ds::ui::UIActionType::EquipItem || action.type==ds::ui::UIActionType::UnequipItem ||
                        action.type==ds::ui::UIActionType::ActivateHandSlot) && changePlayerEquipment(action)) {
                ui.postMessage("Equipment updated",1.5f);
            } else if(action.type==ds::ui::UIActionType::ActivateHandSlot) {
                // changePlayerEquipment's rule: standing or walking, not guarding or using an item.
                logf("hand swap refused slot=%u state=%u",unsigned(action.slot),unsigned(player.state()));
                ui.postMessage("Cannot switch weapons now",1.5f,true);
            } else {
                logf("UI action rejected: type=%u item=%lu slot=%u (gameplay action unsupported)",
                     unsigned(action.type), (unsigned long)action.item.id, unsigned(action.slot));
                ui.postMessage("That action is not supported", 1.5f, true);
            }
        }
        if (!map_.oscar_controller.dialogueActive() && oscar_notice_next < oscar_notice_count &&
            ui.model().notice_time <= 0.0f) {
            ui.postItemNotice(ds::ui::goods(oscar_notice_goods[oscar_notice_next]),
                              oscar_notice_counts[oscar_notice_next], 4.0f);
            logf("Oscar reward notice shown after dialogue: goods=%lu count=%lu",
                 (unsigned long)oscar_notice_goods[oscar_notice_next],
                 (unsigned long)oscar_notice_counts[oscar_notice_next]);
            ++oscar_notice_next;
            if (oscar_notice_next == oscar_notice_count) {
                oscar_notice_next = 0;
                oscar_notice_count = 0;
            }
        }
        u32 ui_keys_used = ui_input.hidMask(ui.inputMask()) | KEY_TOUCH;
        // Opening an inventory/dialogue must not turn its consumed R input
        // into an unintended bow release. The current pose safely finishes.
        if(ui.menuOpen() || ui.dialogueActive()){bow_use.cancel();combat_input.clear();}
        map_module_.get().uiInput(*this,frame_state);
        if (ui.menuOpen() || ui.dialogueActive() || map_.bonfire_menu.active()) ui_keys_used |= KEY_Y | KEY_L | KEY_R | KEY_ZL | KEY_ZR;  // heavy attack is not a menu action
        frame_state.down &= ~ui_keys_used;
        frame_state.held &= ~ui_keys_used;
        frame_state.ui_update_ms = msSince(ui_t0);
    }

    if (diagnostic_mode) {
        if ((frame_state.down & KEY_START) && (frame_state.held & KEY_SELECT)) return false;
        if (frame_state.down & KEY_START) paused = !paused;
        if (cfg.dev_opening && (frame_state.down & KEY_B) && !map_.cutscene_diagnostic.skipSequence())
            logf("REMO opening: skip ignored (sequence inactive)");
        if (!cfg.dev_opening && (frame_state.down & KEY_DLEFT)) map_.cutscene_diagnostic.nextTrack(-1);
        if (!cfg.dev_opening && (frame_state.down & KEY_DRIGHT)) map_.cutscene_diagnostic.nextTrack(1);
        if (!cfg.dev_opening && (frame_state.down & KEY_B)) map_.cutscene_diagnostic.restart();
        if (!cfg.dev_opening && (frame_state.down & KEY_X)) {
            const unsigned next = (static_cast<unsigned>(map_.cutscene_diagnostic.positionHypothesis()) + 1u) % 4u;
            map_.cutscene_diagnostic.setPositionHypothesis(static_cast<CameraPositionHypothesis>(next));
        }
        if (!cfg.dev_opening && (frame_state.down & KEY_Y)) {
            const unsigned next = (static_cast<unsigned>(map_.cutscene_diagnostic.orientationHypothesis()) + 1u) % 5u;
            map_.cutscene_diagnostic.setOrientationHypothesis(static_cast<CameraOrientationHypothesis>(next));
        }
        if (!map_.cutscene_diagnostic.update(frame_state.dt, paused, map_.cameras, map_.diagnostic_camera))
            logf("REMO camera diagnostic: camera update rejected track %u", unsigned(map_.cutscene_diagnostic.trackId()));
        if (cfg.dev_opening && map_.opening_sound_cues_ready && map_.audio.initialized()) {
            map_.audio.setListener(map_.cutscene_diagnostic.position(), 0.0f);
            map_.opening_sound_cues.update(map_.cutscene_diagnostic.trackId(), map_.cutscene_diagnostic.time(),
                                      map_.cutscene_diagnostic.position(), &map_.audio);
        }
        if (map_.diagnostic_actor_ready) {
            const uint32_t active_cut = map_.cutscene_diagnostic.trackId();
            if (active_cut != map_.remo_actor_last_cut) {
                map_.remo_actor_last_cut = active_cut;
                if (map_.remo_actor_model)
                    map_.remo_actor_playback.select(active_cut, 1810105, map_.remo_actor_model);
            }
            const bool actor_cut_active = map_.remo_actor_playback.loaded() &&
                                          active_cut == map_.remo_actor_playback.cutId();
            if (actor_cut_active) {
                CharTransform pose_root{};
                if (map_.remo_actor_playback.sample(map_.cutscene_diagnostic.time(), &pose_root, map_.remo_actor_skin,
                                               map_.remo_actor_skin_count)) {
                    map_.actors.world.setTransform(map_.remo_actor_handle, pose_root);
                    map_.actors.world.setVisible(map_.remo_actor_handle, true);
                } else {
                    map_.actors.world.setVisible(map_.remo_actor_handle, false);
                }
            } else {
                map_.actors.world.setVisible(map_.remo_actor_handle, false);
            }
        }
        for (ExtraRemoActor& slot : map_.extra_remo_actors) {
            if (!slot.handle) continue;
            const uint32_t active_cut = map_.cutscene_diagnostic.trackId();
            if (slot.multi_cut && slot.selected_cut != active_cut) {
                slot.selected_cut = active_cut;
                if (slot.model) slot.playback.select(active_cut, slot.entity_id, slot.model);
            }
            if (slot.playback.loaded() && slot.playback.cutId() == active_cut) {
                CharTransform actor_root{};
                if (slot.playback.sample(map_.cutscene_diagnostic.time(), &actor_root, slot.skin, slot.skin_count)) {
                    map_.actors.world.setTransform(slot.handle, actor_root);
                    map_.actors.world.setVisible(slot.handle, true);
                } else {
                    map_.actors.world.setVisible(slot.handle, false);
                }
            } else {
                map_.actors.world.setVisible(slot.handle, false);
            }
        }
        for(auto& slot:map_.remo_objects) {
            if(!slot.handle || !slot.skin)continue;
            const uint32_t cut=map_.cutscene_diagnostic.trackId();
            if(slot.cut!=cut) {slot.cut=cut;slot.playback.select(cut,slot.entity,slot.model);}
            CharTransform root;
            if(slot.playback.loaded() && slot.playback.sample(map_.cutscene_diagnostic.time(),&root,slot.skin,slot.bones)) {
                map_.actors.world.setTransform(slot.handle,root);
                map_.actors.world.setExternalSkinMatrices(slot.handle,slot.playback.boneCount()?slot.skin:nullptr,
                                                    slot.playback.boneCount()?slot.bones:0);
                map_.actors.world.setVisible(slot.handle,true);
            } else {
                map_.actors.world.setExternalSkinMatrices(slot.handle,nullptr,0);
                map_.actors.world.setTransform(slot.handle,slot.original_transform);
                map_.actors.world.setVisible(slot.handle,!slot.source_only && slot.original_visible);
            }
        }
        if (cfg.dev_opening && !map_.cutscene_diagnostic.sequenceActive() &&
            map_.cutscene_diagnostic.sequenceTime() >= map_.cutscene_diagnostic.sequenceDuration()) {
            diagnostic_mode = false;
            game_mode = avatar_ready;
            paused = false;
            map_.releaseRemoObjects();
            if (game_mode) {
                map_.cameras.position(map_.diagnostic_camera, &opening_handoff_from_position);
                map_.cameras.rotation(map_.diagnostic_camera, opening_handoff_from_rotation);
                opening_handoff_from_fov = map_.cameras.fov(map_.diagnostic_camera);
                opening_handoff = map_.cameras.valid(map_.handoff_target_camera);
                opening_handoff_elapsed = 0.0f;
                if (!opening_handoff) {
                    map_.cameras.destroy(map_.diagnostic_camera);
                    map_.diagnostic_camera = CameraHandle();
                }
                cfg.game = true;
                // Diagnostic startup begins with MSB markers visible. Do not carry those
                // debug boxes into the normal gameplay scene after the REMO handoff.
                markers = false;
                if (map_.diagnostic_actor_ready) {
                    map_.actors.world.destroy(map_.remo_actor_handle);
                    map_.remo_actor_handle = CharHandle();
                    map_.diagnostic_actor_ready = false;
                    free(map_.remo_actor_skin);
                    map_.remo_actor_skin = nullptr;
                    map_.remo_actor_skin_count = 0;
                }
                for (ExtraRemoActor& slot : map_.extra_remo_actors) {
                    if (slot.handle) map_.actors.world.destroy(slot.handle);
                    slot.handle = CharHandle();
                    free(slot.skin);
                    slot.skin = nullptr;
                    slot.skin_count = 0;
                }
                map_.remo_actor_playback.shutdown();
                for (ExtraRemoActor& slot : map_.extra_remo_actors) slot.playback.shutdown();
                map_.scfg.geometry_budget = gameplayGeometryBudget();
                logf("REMO memory: actors released; normal used %lu KiB, linear free %lu KiB; geometry %lu KiB",
                     (unsigned long)(mallinfo().uordblks / 1024), (unsigned long)(linearSpaceFree() / 1024),
                     (unsigned long)(map_.scfg.geometry_budget / 1024));
                for (int i = 0; i < map_.actors.actor_count; ++i)
                    map_.actors.world.setVisible(map_.actors.actors[i].ch, map_.remo_map_actor_visible[i]);
                if (map_.actors.asylum_boss_spawned)
                    map_.actors.world.setVisible(map_.actors.asylum_boss.handle(), map_.remo_boss_was_visible);
                player.setStart(player_start, player_start_yaw, &gameplayCollision());
                player_animation.reset();
                follow.reset(player.position(), player.yaw(), &cameraCollision());
                persistent_.progression.setFlag(11810002, true);
                logf("REMO opening playback complete: handed off at region 1812011; flag 11810002 set");
                if (cfg.csv && avatar_ready && !game_trace.active() && !game_trace.start(gameplay_csv))
                    logf("gameplay CSV could not be opened after REMO handoff");
            } else {
                logf("REMO opening playback complete: gameplay unavailable; flag 11810002 not set");
            }
        }
    } else {
    if ((frame_state.down & KEY_START) && (!game_mode || (frame_state.held & KEY_SELECT))) return false;
    if (game_mode && (frame_state.down & KEY_START)) {
        paused = !paused;
        fixed_clock.reset();
        pending_roll = pending_jump = b_jump_press = b_tracking = false;
        combat_input.clear();
        b_held_time = 0;
    }
    hidCircleRead(&frame_state.cp);
    {
        const app::Stick move=app::moveStick(frame_state.cp.dx,frame_state.cp.dy);
        frame_state.in.move_x = move.x;
        frame_state.in.move_z = move.y;
    }
    if(cfg.dev_crow_input) {
        const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
        frame_state.in.move_x=dot(development_.crow_input.direction,cross(forward,Vec3(0,1,0)));
        frame_state.in.move_z=dot(development_.crow_input.direction,forward);
    }
    if(cfg.dev_burg_input && !BurgInputTest::combatFixture(cfg.dev_burg_input)) {
        const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
        frame_state.in.move_x=dot((cfg.dev_burg_input>=4?development_.burg_combat_input.direction:development_.burg_input.direction),cross(forward,Vec3(0,1,0)));
        frame_state.in.move_z=dot((cfg.dev_burg_input>=4?development_.burg_combat_input.direction:development_.burg_input.direction),forward);
    }
    if(critical_enabled && cfg.dev_burg_input!=BurgInputTest::kCriticalFixture) {
        const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
        frame_state.in.move_x=dot(development_.critical_direction,cross(forward,Vec3(0,1,0)));
        frame_state.in.move_z=dot(development_.critical_direction,forward);
    }
    if(cfg.dev_burg_input==24 && player.state()==CharacterState::Climbing) {
        frame_state.in.move_x=0;frame_state.in.move_z=1; // ordinary Circle Pad up on the ladder
    }
    if(cfg.dev_firelink_input && development_.firelink_test.phase()!=FirelinkInputTest::Phase::HoldBonfire) {
        const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
        frame_state.in.move_x=dot(development_.firelink_input.direction,cross(forward,Vec3(0,1,0)));
        frame_state.in.move_z=dot(development_.firelink_input.direction,forward);
    }
    if(cfg.dev_recovery_autoplay && development_.recovery_test_started) {
        const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
        frame_state.in.move_x=dot(development_.recovery_input.direction,cross(forward,Vec3(0,1,0)));
        frame_state.in.move_z=dot(development_.recovery_input.direction,forward);
    }
    frame_state.in.turn = (frame_state.held & KEY_L ? 1.0f : 0.0f) - (frame_state.held & KEY_R ? 1.0f : 0.0f);
    frame_state.in.look = (frame_state.held & KEY_DUP ? 1.0f : 0.0f) - (frame_state.held & KEY_DDOWN ? 1.0f : 0.0f);
    frame_state.in.rise = (frame_state.held & KEY_A ? 1.0f : 0.0f) - (frame_state.held & KEY_B ? 1.0f : 0.0f);
    frame_state.in.speed_up = frame_state.down & KEY_DRIGHT;
    frame_state.in.speed_down = frame_state.down & KEY_DLEFT;
    frame_state.in.reset = !cfg.game && (frame_state.down & KEY_SELECT);
    frame_state.in.toggle_walk = frame_state.down & KEY_Y;
    if ((frame_state.down & KEY_SELECT) && !bench.active && allowFreeCameraToggle(cfg) && avatar_ready) {
        game_mode = !game_mode;
        paused = false;
        pending_roll = pending_jump = b_jump_press = b_tracking = false;
        combat_input.clear();
        b_held_time = 0;
        fixed_clock.reset();
        releaseLock(LockLoss::Reset);
        if (game_mode) follow.reset(player.position(), follow.orbitYaw(), &cameraCollision());
        else cam.teleport(follow.position(), follow.yaw(), follow.pitch());
        logf("camera mode: %s at frame %lu", game_mode ? "game" : "debug", (unsigned long)frame);
    }
    if ((frame_state.down & KEY_X) && !game_mode && !bench.active && !cfg.csv_capture_lock) {
        if (map_.prof.csvActive()) {
            const bool enabled = !map_.prof.csvEnabled();
            map_.prof.setCsvEnabled(enabled);
            game_trace.setEnabled(enabled);
            logf("CSV capture: %s at frame %lu", enabled ? "resumed" : "paused", (unsigned long)frame);
        }
        else {
            map_.prof.startCsv(csv_path);
            if (cfg.game && avatar_ready && !game_trace.start(gameplay_csv)) logf("gameplay CSV could not be opened");
            logf("CSV capture: started at frame %lu", (unsigned long)frame);
        }
    }
    if ((frame_state.down & KEY_TOUCH) && !bench.active && !game_mode) {
        touchPosition tp;
        hidTouchRead(&tp);
        if (tp.py < 192) {
            // Keep the large HUD area inert; toggles occupy the bottom control strip only.
        } else if (tp.px < 80) {
            use_groups = !use_groups;
        } else if (tp.px < 160) {
            fog = !fog;
            renderer.setFog(fog);
        } else if (tp.px < 240) {
            markers = !markers;
        } else if (game_mode) {
            respawn("reset");
            fade_in = 0;
        } else if (map_.scene.data().entity_count) {
            entity_cursor = (entity_cursor + 1) % int(map_.scene.data().entity_count);
            placeAtEntity(&cam, map_.scene.data().entities[entity_cursor]);
        }
    }
    }
    const bool ui_now_active = ui_ready && game_mode && !diagnostic_mode;
    if (ui_now_active != ui_previous_active) {
        ui_input.reset();
        if (ui_now_active) {
            ui_renderer.invalidateLower();
        } else {
            ui.closeMenu();
            consoleClear();
            if (!playersFilm() && (!game_mode || (cfg.ui && !ui_ready)))
                printOverlayStatic(diagnostic_mode, map_.diagnostic_actor_ready);
        }
        ui_previous_active = ui_now_active;
    }
    ui_active = ui_now_active;
    frame_state.console_hud_active= !ui_active && !playersFilm() && (!game_mode || (cfg.ui && !ui_ready));
    const bool blocked=paused || ui.menuOpen() || ui.dialogueActive() || !avatar_ready ||
        player.health()<=0 || (map_.cameras.active() && map_.cameras.active()!=map_.bow_camera);
    if(blocked!=device_context_blocked_){
        lock_switch_input.reset();
        app.inputDevices().barrier();frame_state.down=frame_state.held=frame_state.up=0;
        frame_state.camera_stick={};pending_roll=pending_jump=b_jump_press=b_tracking=false;
        b_held_time=0;combat_input.clear();combat_chords.reset();left_chord.reset();
        device_context_blocked_=blocked;
    }
    if(blocked)frame_state.camera_stick={};
    return true;
}
}
