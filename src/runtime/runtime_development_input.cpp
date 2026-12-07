#include "game_runtime.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::applyDevelopmentInput(Frame& frame_state) {
    bool autoplay_run = false;
    if (cfg.dev_route_autoplay && game_mode && !paused) {
        development_.route_time += frame_state.dt;
        development_.route_phase_time += frame_state.dt;
        development_.route_a_cooldown = std::fmax(0.0f, development_.route_a_cooldown - frame_state.dt);
        const bool dead = player.health() <= 0.0f || player.state() == CharacterState::Dead;
        if (dead) development_.route_was_dead = true;
        if (!cfg.dev_route_resume && !dead && development_.route_was_dead) {
            development_.route_was_dead = false;
            logf("route autoplay: respawned at %.2f %.2f %.2f (phase %d); restarting at the front gate",
                 player.position().x, player.position().y, player.position().z, development_.route_phase);
            development_.route_phase = development_.route_phase >= 4 ? 4 : 1;
            development_.route_waypoint = 0;
            development_.route_phase_time = 0.0f;
        }
        const RouteWaypoint* wps = nullptr;
        int wp_count = 0;
        switch (development_.route_phase) {
            case 1: wps = development_.kRouteGate; wp_count = 2; break;
            case 2: wps = development_.kRouteArena; wp_count = 3; break;
            case 3: wps = development_.kRouteEscape; wp_count = 4; break;
            case 4: wps = development_.kRouteBonfire; wp_count = 5; break;
            default: break;
        }
        const int gate = asylumDoorIndex(map_.actors, 1811111);
        const bool gate_closed = gate >= 0 && map_.actors.doors.state(gate) == DoorState::Closed;
        int next_phase = development_.route_phase;
        if (development_.route_phase == 0 && development_.route_phase_time >= 1.5f) next_phase = 1;
        bool at_last = false;
        if (!dead && wps && player.state() != CharacterState::Acting) {
            const int i = development_.route_waypoint < wp_count ? development_.route_waypoint : wp_count - 1;
            const float dx = wps[i].x - player.position().x, dz = wps[i].z - player.position().z;
            const float d = std::sqrt(dx * dx + dz * dz);
            at_last = development_.route_waypoint >= wp_count - 1 && d < 0.6f;
            if (d < 0.6f && development_.route_waypoint < wp_count - 1) ++development_.route_waypoint;
            if (d >= 0.35f) {
                const Vec3 dir(dx / d, 0.0f, dz / d);
                const Vec3 forward = forwardFromAngles(follow.orbitYaw(), 0.0f);
                const Vec3 right = cross(forward, Vec3(0, 1, 0));
                const float slow = development_.route_phase == 1 && development_.route_waypoint == wp_count - 1 ? 0.45f : 1.0f;
                frame_state.in.move_x = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, right))) * slow;
                frame_state.in.move_z = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, forward))) * slow;
                autoplay_run = development_.route_phase == 2 || development_.route_phase == 3;
            }
        }
        if (development_.route_phase == 1) {
            if (!gate_closed) next_phase = 2;
            else if (development_.route_waypoint == wp_count - 1 && development_.route_a_cooldown <= 0.0f && map_.actors.door_hint >= 0 &&
                     asylumDoorEntity(map_.actors.world.name(map_.actors.doors.handle(map_.actors.door_hint))) == 1811111) {
                development_.route_press_a = true;
                development_.route_a_cooldown = 1.0f;
                logf("route autoplay: A at the front gate prompt (%.2f %.2f %.2f)", player.position().x,
                     player.position().y, player.position().z);
            }
        } else if (development_.route_phase == 2 && at_last) {
            next_phase = 3;
        } else if (development_.route_phase == 3 && persistent_.progression.flag(11810312)) {
            next_phase = 4;
        } else if (development_.route_phase == 4 && at_last) {
            if (persistent_.progression.flag(11810984) && development_.route_phase_time > 2.0f) next_phase = 5;
            else if (map_.actors.bonfire_hint == 1811961 && development_.route_a_cooldown <= 0.0f) {
                development_.route_press_a = true;
                development_.route_a_cooldown = 2.0f;
                logf("route autoplay: A at bonfire 1811961");
            }
        }
        if (next_phase != development_.route_phase) {
            logf("route autoplay: phase %d -> %d at t=%.1f, player %.2f %.2f %.2f, flags 11810310/11/12/14/15 = %u/%u/%u/%u/%u",
                 development_.route_phase, next_phase, development_.route_time, player.position().x, player.position().y,
                 player.position().z, unsigned(persistent_.progression.flag(11810310)), unsigned(persistent_.progression.flag(11810311)),
                 unsigned(persistent_.progression.flag(11810312)), unsigned(persistent_.progression.flag(11810314)),
                 unsigned(persistent_.progression.flag(11810315)));
            if (next_phase == 5) logf("route autoplay: segment complete (escape, bonfire 1811961 rested)");
            development_.route_phase = next_phase;
            development_.route_waypoint = 0;
            development_.route_phase_time = 0.0f;
        }
        if ((development_.route_log_time += frame_state.dt) >= 2.0f) {
            development_.route_log_time = 0.0f;
            logf("route autoplay: t=%.1f phase %d wp %d player %.2f %.2f %.2f hp %.0f state %d boss %s hp %.0f",
                 development_.route_time, development_.route_phase, development_.route_waypoint, player.position().x, player.position().y,
                 player.position().z, player.health(), int(player.state()),
                 asylumDemonStateName(map_.actors.asylum_boss_controller.state()), map_.actors.asylum_boss_controller.hp());
        }
    }
    if (cfg.dev_bonfire_ball_autoplay && development_.route_phase == 5 && !development_.bonfire_ball_done &&
        game_mode && !paused && player.health() > 0.0f) {
        development_.bonfire_ball_time += frame_state.dt;
        development_.bonfire_ball_log_time += frame_state.dt;
        development_.bonfire_ball_a_cooldown = std::fmax(0.0f, development_.bonfire_ball_a_cooldown - frame_state.dt);
        const RouteWaypoint& ball_goal=development_.kBonfireBallPath[8];
        const float ball_dx=player.position().x-ball_goal.x,ball_dz=player.position().z-ball_goal.z;
        if (persistent_.progression.flag(11810201) && (!cfg.dev_route_resume ||
            (development_.bonfire_ball_waypoint==8 && ball_dx*ball_dx+ball_dz*ball_dz<0.30f*0.30f))) {
            development_.bonfire_ball_done = true;
            logf("dev bonfire-to-ball route: source wall flag 11810201 set at %.2f %.2f %.2f, t=%.1f",
                 player.position().x, player.position().y, player.position().z, development_.bonfire_ball_time);
        } else if (player.state() != CharacterState::Acting) {
            // Source event 11810090 moves the player through CP1 after an A press. Wait for
            // that actual event before proceeding past the light wall.
            if (persistent_.progression.flag(11810090) && development_.bonfire_ball_waypoint < 6 &&
                (!cfg.dev_route_resume || development_.bonfire_ball_waypoint==5)) development_.bonfire_ball_waypoint = 6;
            const RouteWaypoint& wp = development_.kBonfireBallPath[development_.bonfire_ball_waypoint];
            const float dx = wp.x - player.position().x, dz = wp.z - player.position().z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            const bool at_light_wall = development_.bonfire_ball_waypoint == 5 && !persistent_.progression.flag(11810090);
            if (at_light_wall && map_.actors.asylum_route_hint == 1 && development_.bonfire_ball_a_cooldown <= 0.0f) {
                development_.route_press_a = true;
                development_.bonfire_ball_a_cooldown = 1.5f;
                logf("dev bonfire-to-ball route: normal A at CP1 light wall 1811700, player %.2f %.2f %.2f",
                     player.position().x, player.position().y, player.position().z);
            } else if (!at_light_wall && distance < (development_.bonfire_ball_waypoint == 8 ? 0.30f : 0.95f) &&
                       development_.bonfire_ball_waypoint < 8) {
                ++development_.bonfire_ball_waypoint;
            }
            if (distance >= 0.30f && !(at_light_wall && map_.actors.asylum_route_hint == 1)) {
                const Vec3 dir(dx / distance, 0.0f, dz / distance);
                const Vec3 forward = forwardFromAngles(follow.orbitYaw(), 0.0f);
                const Vec3 right = cross(forward, Vec3(0, 1, 0));
                frame_state.in.move_x = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, right)));
                frame_state.in.move_z = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, forward)));
                autoplay_run = !at_light_wall;
            }
        }
        if (development_.bonfire_ball_log_time >= 3.0f) {
            development_.bonfire_ball_log_time = 0.0f;
            logf("dev bonfire-to-ball route: t=%.1f waypoint=%d player %.2f %.2f %.2f hint=%d CP1=%u ball=%u wall=%u hp=%.0f",
                 development_.bonfire_ball_time, development_.bonfire_ball_waypoint, player.position().x, player.position().y,
                 player.position().z, map_.actors.asylum_route_hint, unsigned(persistent_.progression.flag(11810090)),
                 unsigned(persistent_.progression.flag(11810211)), unsigned(persistent_.progression.flag(11810201)), player.health());
        }
    }
    if (cfg.dev_ball_oscar_autoplay && !development_.ball_oscar_done && (!cfg.dev_route_resume || development_.bonfire_ball_done) && game_mode && !paused &&
        player.health() > 0.0f) {
        development_.ball_oscar_time += frame_state.dt;
        development_.ball_oscar_log_time += frame_state.dt;
        if (persistent_.progression.flag(11810201) && player.state() != CharacterState::Acting) {
            const int current_waypoint = development_.ball_oscar_waypoint;
            const RouteWaypoint& wp = development_.kBallOscarPath[current_waypoint];
            const float dx = wp.x - player.position().x, dz = wp.z - player.position().z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            if (current_waypoint == 2 && distance < 0.9f) {
                development_.ball_oscar_done = true;
                logf("dev ball-to-Oscar route: reached Oscar at %.2f %.2f %.2f after source wall flag 11810201",
                     player.position().x, player.position().y, player.position().z);
            } else if (distance < 0.55f && current_waypoint < 2) {
                ++development_.ball_oscar_waypoint;
            }
            if (distance >= 0.35f) {
                const Vec3 dir(dx / distance, 0.0f, dz / distance);
                const Vec3 forward = forwardFromAngles(follow.orbitYaw(), 0.0f);
                const Vec3 right = cross(forward, Vec3(0, 1, 0));
                frame_state.in.move_x = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, right)));
                frame_state.in.move_z = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, forward)));
            }
        }
        if (development_.ball_oscar_log_time >= 2.0f) {
            development_.ball_oscar_log_time = 0.0f;
            logf("dev ball-to-Oscar route: t=%.1f waypoint=%d player %.2f %.2f %.2f ball=%u wall=%u hp=%.0f",
                 development_.ball_oscar_time, development_.ball_oscar_waypoint, player.position().x,
                 player.position().y, player.position().z,
                 unsigned(persistent_.progression.flag(11810211)), unsigned(persistent_.progression.flag(11810201)), player.health());
        }
    }
    if (cfg.dev_oscar_f2_autoplay && development_.oscar_test_passed &&
        game_mode && !paused && !development_.oscar_f2_done && player.health() > 0.0f) {
        development_.oscar_f2_time += frame_state.dt;
        development_.oscar_f2_log_time += frame_state.dt;
        development_.oscar_f2_a_cooldown = std::fmax(0.0f, development_.oscar_f2_a_cooldown - frame_state.dt);
        const int door = asylumDoorIndex(map_.actors, 1811106);
        const bool door_open = door >= 0 && map_.actors.doors.state(door) != DoorState::Closed;
        if (door_open && development_.oscar_f2_waypoint < 3) development_.oscar_f2_waypoint = 3;
        if (development_.oscar_f2_waypoint == 3 && !door_open) development_.oscar_f2_waypoint = 2;
        if (development_.oscar_f2_waypoint == 2 && !door_open && map_.actors.door_hint == door &&
            development_.oscar_f2_a_cooldown <= 0.0f) {
            development_.route_press_a = true;
            development_.oscar_f2_a_cooldown = 1.5f;
            logf("dev Oscar F2 route: normal A at door 1811106, goods 2012=%lu, player %.2f %.2f %.2f",
                 (unsigned long)persistent_.progression.quantity(2012), player.position().x,
                 player.position().y, player.position().z);
        }
        if (player.state() != CharacterState::Acting) {
            const int current_waypoint = development_.oscar_f2_waypoint;
            const RouteWaypoint& wp = development_.kOscarF2Path[current_waypoint];
            const float dx = wp.x - player.position().x, dz = wp.z - player.position().z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            const bool at_intact_wall = current_waypoint == 0 && !persistent_.progression.flag(11810201);
            if (current_waypoint == 3 && distance < 0.6f) {
                development_.oscar_f2_done = true;
                logf("dev Oscar F2 route: passed door 1811106 through normal movement; flag 11810106=%u",
                     unsigned(persistent_.progression.flag(11810106)));
            } else if (distance < 0.55f && current_waypoint < 3 && !at_intact_wall &&
                       (current_waypoint != 2 || door_open)) {
                ++development_.oscar_f2_waypoint;
            }
            if (distance >= 0.35f && (current_waypoint < 2 || door_open || distance > 0.6f)) {
                const Vec3 dir(dx / distance, 0.0f, dz / distance);
                const Vec3 forward = forwardFromAngles(follow.orbitYaw(), 0.0f);
                const Vec3 right = cross(forward, Vec3(0, 1, 0));
                frame_state.in.move_x = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, right)));
                frame_state.in.move_z = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, forward)));
            }
        }
        if (development_.oscar_f2_log_time >= 2.0f) {
            development_.oscar_f2_log_time = 0.0f;
            logf("dev Oscar F2 route: t=%.1f waypoint=%d player %.2f %.2f %.2f door_open=%u hint=%d flag=%u",
                 development_.oscar_f2_time, development_.oscar_f2_waypoint, player.position().x, player.position().y,
                 player.position().z, unsigned(door_open), map_.actors.door_hint,
                 unsigned(persistent_.progression.flag(11810106)));
        }
    }
    if (cfg.dev_oscar_fog_autoplay && development_.oscar_f2_done && game_mode && !paused &&
        !development_.fog_route_done && player.health() > 0.0f) {
        development_.fog_route_time += frame_state.dt;
        development_.fog_route_log_time += frame_state.dt;
        development_.fog_a_cooldown = std::fmax(0.0f, development_.fog_a_cooldown - frame_state.dt);
        if (map_.asylum_events.fogUsed()) {
            development_.fog_route_done = true;
            logf("dev F2-to-fog route: source action 11815390 completed at player %.2f %.2f %.2f",
                 player.position().x, player.position().y, player.position().z);
        } else {
            if (map_.actors.asylum_route_hint == 2 && development_.fog_a_cooldown <= 0.0f) {
                development_.route_press_a = true;
                development_.fog_a_cooldown = 1.5f;
                logf("dev F2-to-fog route: normal A at fog 1811990, player %.2f %.2f %.2f",
                     player.position().x, player.position().y, player.position().z);
            }
            if (player.state() != CharacterState::Acting) {
                const RouteWaypoint& wp = development_.kF2FogPath[development_.fog_waypoint];
                const float dx = wp.x - player.position().x, dz = wp.z - player.position().z;
                const float distance = std::sqrt(dx * dx + dz * dz);
                if (distance < 0.45f && development_.fog_waypoint < 6) ++development_.fog_waypoint;
                if (distance >= 0.35f) {
                    const Vec3 dir(dx / distance, 0.0f, dz / distance);
                    const Vec3 forward = forwardFromAngles(follow.orbitYaw(), 0.0f);
                    const Vec3 right = cross(forward, Vec3(0, 1, 0));
                    frame_state.in.move_x = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, right)));
                    frame_state.in.move_z = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, forward)));
                    autoplay_run = development_.fog_waypoint >= 1;
                }
            }
        }
        if (development_.fog_route_log_time >= 2.0f) {
            development_.fog_route_log_time = 0.0f;
            logf("dev F2-to-fog route: t=%.1f waypoint=%d player %.2f %.2f %.2f hint=%d fog_used=%u hp=%.0f",
                 development_.fog_route_time, development_.fog_waypoint, player.position().x, player.position().y,
                 player.position().z, map_.actors.asylum_route_hint, unsigned(map_.asylum_events.fogUsed()), player.health());
        }
    }
    if (cfg.dev_boss_combat_autoplay && development_.fog_route_done && !development_.boss_combat_done &&
        game_mode && !paused) {
        development_.boss_combat_time += frame_state.dt;
        development_.boss_combat_log_time += frame_state.dt;
        development_.boss_combat_attack_cooldown = std::fmax(0.0f, development_.boss_combat_attack_cooldown - frame_state.dt);
        if (persistent_.progression.flag(16)) {
            development_.boss_combat_done = true;
            logf("dev boss combat input: source boss defeat flag 16 reached at t=%.1f, goods 2011=%lu",
                 development_.boss_combat_time, (unsigned long)persistent_.progression.quantity(2011));
        } else if (player.health() <= 0.0f || player.state() == CharacterState::Dead) {
            if (!cfg.dev_route_resume) development_.boss_combat_done = true; // preserve the failed attempt and its normal death/reset diagnostics
            logf("dev boss combat input: player died at t=%.1f, boss HP %.1f; stopping input",
                 development_.boss_combat_time, map_.actors.asylum_boss_controller.hp());
        } else if (player.position().y < 200.0f && map_.actors.asylum_boss_spawned &&
                   map_.actors.asylum_boss_controller.active()) {
            const Vec3 target = map_.actors.asylum_boss.feet();
            const float dx = target.x - player.position().x, dz = target.z - player.position().z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            if (distance > 0.01f) {
                const Vec3 dir(dx / distance, 0.0f, dz / distance);
                const Vec3 forward = forwardFromAngles(follow.orbitYaw(), 0.0f);
                const Vec3 right = cross(forward, Vec3(0, 1, 0));
                // Keep the source actor as the target. A small stick deflection turns a
                // subsequent normal R attack toward it without writing the player's yaw.
                const float scale = distance > 2.7f ? 1.0f : 0.08f;
                frame_state.in.move_x = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, right) * scale));
                frame_state.in.move_z = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, forward) * scale));
                autoplay_run = distance > 2.7f;
            }
            const bool planned_death=cfg.dev_route_resume && development_.route_resume_test.waitForDeath();
            // Input tactics only: the old guarded-sword driver could die with
            // all five earned Estus unused. Release its guard and submit the
            // same Down input as a player; the ordinary item owner still
            // decides admission, animation, consumption, healing and interrupts.
            const bool needs_estus=!planned_death && player.health()<player.maxHealth()*.55f &&
                persistent_.progression.consumable()==201 && persistent_.progression.quantity(201)>0;
            const bool healing=needs_estus || estus_use.active();
            if(healing) {
                frame_state.in.move_x=frame_state.in.move_z=0;autoplay_run=false;
                if(needs_estus && !estus_use.active() && development_.boss_combat_attack_cooldown<=0) {
                    frame_state.down|=KEY_DDOWN;development_.boss_combat_attack_cooldown=1.0f;
                    logf("dev boss combat input: ordinary Down item request HP=%.3f Estus=%lu",
                         player.health(),(unsigned long)persistent_.progression.quantity(201));
                }
            }
            if(!planned_death && !healing) frame_state.held |= KEY_L; // planned acceptance death remains undefended
            if (!planned_death && !healing && distance <= 3.1f && development_.boss_combat_attack_cooldown <= 0.0f) {
                frame_state.down |= KEY_R;
                development_.boss_combat_attack_cooldown = 0.85f;
                logf("dev boss combat input: normal R at distance %.2f, player HP %.1f boss HP %.1f",
                     distance, player.health(), map_.actors.asylum_boss_controller.hp());
            }
        }
        if (development_.boss_combat_log_time >= 2.0f) {
            development_.boss_combat_log_time = 0.0f;
            const Vec3 b = map_.actors.asylum_boss.feet();
            logf("dev boss combat input: t=%.1f player %.2f %.2f %.2f HP %.1f boss %.2f %.2f %.2f HP %.1f state=%s hits=%lu",
                 development_.boss_combat_time, player.position().x, player.position().y, player.position().z,
                 player.health(), b.x, b.y, b.z, map_.actors.asylum_boss_controller.hp(),
                 asylumDemonStateName(map_.actors.asylum_boss_controller.state()), (unsigned long)map_.actors.hits);
        }
    }
    if (cfg.dev_ai_autoplay && game_mode && !paused && map_.actors.enemy_ai_count > 0 && player.health() > 0.0f) {
        development_.ai_autoplay_time += frame_state.dt;
        development_.ai_autoplay_attack = std::fmax(0.0f, development_.ai_autoplay_attack - frame_state.dt);
        const float phase_time = std::fmod(development_.ai_autoplay_time, 22.0f);
        const int phase = phase_time >= 14.0f && phase_time < 21.0f ? 1 : 0; // close combat, then escape
        if (phase != development_.ai_autoplay_phase) {
            development_.ai_autoplay_phase = phase;
            logf("AI autoplay phase=%s t=%.1f", phase ? "escape" : "engage", development_.ai_autoplay_time);
        }
        int target_actor = -1;
        float target_distance2 = 1.0e30f;
        for (int n = 0; n < map_.actors.enemy_ai_count; n++) {
            const int candidate_actor = map_.actors.enemy_ai[n].actor;
            if (candidate_actor < 0 || !map_.actors.actors[candidate_actor].aliveForGameplay()) continue;
            const Vec3 d = actorFeet(&map_.actors, candidate_actor) - player.position();
            const float d2 = d.x * d.x + d.z * d.z;
            if (d2 < target_distance2) { target_actor = candidate_actor; target_distance2 = d2; }
        }
        if (target_actor >= 0) {
            const Vec3 target = actorFeet(&map_.actors, target_actor);
            Vec3 wish = target - player.position();
            if (phase) wish = wish * -1.0f;
            const float distance = std::sqrt(wish.x * wish.x + wish.z * wish.z);
            if (distance > 0.01f) {
                const Vec3 dir(wish.x / distance, 0.0f, wish.z / distance);
                const Vec3 forward = forwardFromAngles(follow.orbitYaw(), 0.0f);
                const Vec3 right = cross(forward, Vec3(0, 1, 0));
                frame_state.in.move_x = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, right)));
                frame_state.in.move_z = std::fmax(-1.0f, std::fmin(1.0f, dot(dir, forward)));
            }
            if (phase || distance > 1.45f) autoplay_run = true;
            else {
                frame_state.held |= KEY_L;
                if (development_.ai_autoplay_attack <= 0.0f) {
                    frame_state.down |= KEY_R;
                    development_.ai_autoplay_attack = 1.1f;
                }
            }
        }
    }
    if(cfg.dev_route_resume && development_.route_resume_started && development_.route_resume_test.exiting()) {
        const Vec3 f=forwardFromAngles(follow.orbitYaw(),0);
        frame_state.in.move_x=dot(development_.route_resume_input.direction,cross(f,Vec3(0,1,0)));
        frame_state.in.move_z=dot(development_.route_resume_input.direction,f);
        autoplay_run=false;
        frame_state.held&=~KEY_L;
    }
    return autoplay_run;
}
}
