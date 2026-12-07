#include "actor_integration.h"
#include "app/app_platform.h"
namespace ds::runtime {
using namespace ds::app;

const char* collisionPartName(const void* ctx, uint32_t i) { return static_cast<const CollisionData*>(ctx)->parts[i].name; }

int currentPart(const CollisionWorld& world, const Vec3& eye, bool asylum_water_rules) {
    return ds::visuals::visualPartBelow(world,eye,asylum_water_rules);
}

void printOverlayStatic(bool diagnostic, bool actor) {
    if (diagnostic) {
        printf("\x1b[1;1H\x1b[36mREMO camera diagnostic: 180101\x1b[0m\n");
        printf("D-Pad L/R cut   START pause   B restart\n");
        printf("X origin hypothesis   Y rotation convention (0=source)\n");
        printf("SELECT+START exits to Wi-Fi agent\n");
        printf(actor ? "DCA c2500_0004 visible in cut0030 only\n" : "No actor, gameplay, TAE, sounds or flags\n");
        return;
    }
    printf("\x1b[21;1H\x1b[33m-- controls --\x1b[0m\n");
    printf("CPad move B tap evade/hold run\n");
    printf("running: B again = jump  A open door\n");
    printf("R attack Y heavy L guard DUp lock\n");
    printf("SELECT debug  X CSV log  DL/DR cam\n");
    printf("DEBUG: L/R turn Y walk/fly\n");
    printf("START pause; SELECT+START exit\n");
    printf("Touch: [groups] [fog] [marks] [reset]\n");
    printf("\x1b[28;1H* gpu: citro3d drawing time; in an\n  emulator it is not real GPU time\n");
}

void printOverlayLine(int line, const Profiler& prof, const SceneData& s, const Config& cfg, const FreeCamera& cam,
                      const DrawList& dl, const StreamStats& ss, const RenderStats& rs, const Renderer& r,
                      const CollisionData& cd, int part, int env, bool use_groups, bool fog, bool markers,
                      const char* point, const Benchmark& bench, const Actors& actors, float anim_ms,
                      const CharacterController* player, const GameplayFrame& game_frame, bool paused, bool avatar_ready) {
    const FrameSample& a = prof.smoothed();
    Vec3 p = player ? player->position() : cam.position();
    printf("\x1b[%d;1H", line + 1);
    switch (line) {
        case 0: printf("\x1b[36mDarkSouls3DS\x1b[0m %s [%s]          ", s.info->map_id, s.info->quality); break;
        case 1: printf("FPS %5.1f  frame %5.1f ms (33.3)    ", prof.fps(), a.frame_ms); break;
        case 2: printf(" update %4.1f stream %4.1f cull %4.1f  ", a.update_ms, a.stream_ms, a.cull_ms); break;
        case 3: printf(" submit %4.1f wait %5.1f gpu* %5.1f ", a.submit_ms, a.wait_ms, a.gpu_ms); break;
        case 4: printf(" cmdbuf %3.0f%%  %s          ", a.cmdbuf * 100.0f, ss.loading ? "streaming" : "         "); break;
        case 5:
            printf("draws %4lu tris %6lu verts %6lu  ", (unsigned long)rs.draw_calls, (unsigned long)rs.triangles,
                   (unsigned long)rs.vertices);
            break;
        case 6:
            printf("chunks %3lu (lod1 %3lu) of %-4lu tex %3lu  ", (unsigned long)dl.visible_chunks,
                   (unsigned long)dl.lod1_chunks, (unsigned long)s.chunk_count,
                   (unsigned long)r.textures().residentCount());
            break;
        case 7:
            printf("blobs lod0 %3lu lod1 %3lu of %3lu cells ", (unsigned long)ss.loaded_blobs[0],
                   (unsigned long)ss.loaded_blobs[1], (unsigned long)s.cell_count);
            break;
        case 8:
            printf("culled grp %4lu frus %4lu dist %4lu  ", (unsigned long)dl.culled_groups,
                   (unsigned long)dl.culled_frustum, (unsigned long)dl.culled_distance);
            break;
        case 9:
            printf("binds %3lu mtx %3lu buf %3lu        ", (unsigned long)rs.texture_binds,
                   (unsigned long)rs.matrix_uploads, (unsigned long)rs.buffer_setups);
            break;
        case 10: {
            struct mallinfo mi = mallinfo();
            printf("linear free %5.1fM heap used %4.1fM  ", linearSpaceFree() / 1048576.0f, mi.uordblks / 1048576.0f);
            break;
        }
        case 11:
            printf(" geom %4.1fM tex %4.1fM vram %4.1fM  ", r.geometryBytes() / 1048576.0f,
                   r.textures().residentBytes() / 1048576.0f, vramSpaceFree() / 1048576.0f);
            break;
        case 12:
            printf("failed blobs %lu tex %lu skips %lu   ", (unsigned long)ss.failed_blobs,
                   (unsigned long)r.textures().failedCount(), (unsigned long)ss.budget_skips);
            break;
        case 13: printf("pos %7.1f %6.1f %7.1f          ", p.x, p.y, p.z); break;
        case 14:
            if (player)
                printf("HP %3.0f ST %3.0f %s %s %s ", player->health(), player->stamina(),
                       player->guardUp() ? "GUARD" : player->guarding() ? "guard" : "     ", paused ? "PAUSED" : "      ",
                       actors.door_hint >= 0 ? "A:door  " : actors.ladder_hint >= 0 ? "A:ladder" : "        ");
            else printf("yaw %5.0f pitch %4.0f speed %4.1f   ", cam.yaw() * 57.2958f, cam.pitch() * 57.2958f, cam.speed());
            break;
        case 15:
            if (player) printf("GAME st %d %s %-8.8s last %-12.12s", int(player->state()), player->grounded() ? "gnd" : "air",
                               part >= 0 ? cd.parts[part].name : "-",
                               actors.last_hit_shown < 0 ? "-" : hitResultName(HitResult(actors.last_hit_shown)));
            else printf("mode %-4s %s coll %-8s env %d   ", cam.mode() == FreeCamera::Mode::Fly ? "FLY" : "WALK",
                        cam.mode() == FreeCamera::Mode::Walk ? (cam.grounded() ? "gnd" : "air") : "   ",
                        part >= 0 ? cd.parts[part].name : "-", env >= 0 ? int(s.envs[env].env_id) : -1);
            break;
        case 16:
            if (player && cfg.camera_debug) {  // camera mode, lock-on target and its distance, or why the last lock ended
                if (game_frame.target >= 0)
                    printf("CAM LOCK_ON #%-2d %4.1fm %-14.14s ", game_frame.target, game_frame.target_distance,
                           targetName(&actors, game_frame.target));
                else
                    printf("CAM FOLLOW  last lock: %-15.15s ", game_frame.lock_loss);
                break;
            }
            printf("groups %-3s fog %-3s markers %-3s csv %-3s", use_groups ? "ON" : "OFF", fog ? "ON" : "OFF",
                   markers ? "ON" : "OFF", prof.csvEnabled() ? "ON" : "OFF");
            break;
        case 17:
            if (player && cfg.camera_debug) {  // yaw still to turn, eye-to-focus distance, camera time and rays
                printf("dyaw %+5.0f coll %4.2fm %4.2fms r%-2lu  ", game_frame.camera_yaw_diff, game_frame.camera_distance,
                       game_frame.camera_ms, (unsigned long)game_frame.camera_rays);
                break;
            }
            printf("draw %.0fm lod1 %.0fm fps cap %.0f      ", cfg.draw_distance, cfg.lod1_distance, cfg.fps);
            break;
        case 18:
            if (bench.active)
                printf("\x1b[33mBENCH\x1b[0m point %d/%lu %s       ", bench.point + 1, (unsigned long)s.entity_count,
                       bench.phase == 1 ? "settling " : "measuring");
            else if (cfg.game && !avatar_ready)
                printf("GAME: convert gameplay assets first   ");
            else if (player)
                printf("ctrl %.2f cam %.2f coll %.2f ms     ", game_frame.controller_ms, game_frame.camera_ms, game_frame.collision_ms);
            else
                printf("point %-30.30s", point);
            break;
        case 19: {
            if (player && actors.player_anim >= 0) {
                const auto& c = actors.models[actors.player_model].data;
                printf("player a%05lu anim %.2fms ticks %d   ", (unsigned long)c.anims[actors.player_anim].id,
                       anim_ms, game_frame.steps);
                break;
            }
            if (actors.focus < 0) {
                printf("chars %2lu/%-2d visible  anim %4.2f ms        ", (unsigned long)actors.visible, actors.actor_count,
                       anim_ms);
                break;
            }
            CharHandle ch = actors.actors[actors.focus].ch;
            AnimHandle ah = actors.world.animation(ch);
            AnimEvent ev[3];
            uint32_t n = actors.anim.activeEvents(ah, ev, 3);
            AnimClipInfo ci;
            actors.anim.clipInfo(actors.anim.modelOf(ah), actors.anim.clip(ah), &ci);
            printf("%2lu/%-2d %.6s a%05lu L%d %4.1fs ev", (unsigned long)actors.visible, actors.actor_count,
                   actors.world.name(ch), (unsigned long)ci.id, actors.anim.lod(ah), actors.anim.time(ah));
            for (uint32_t k = 0; k < 3; k++) {
                if (k < n) printf(" %lu", (unsigned long)ev[k].type);
                else printf("    ");
            }
            break;
        }
    }
}

void placeAtEntity(FreeCamera* cam, const dsf::Entity& e) {
    // 4 m in front of the entity, eye height, looking back at it.
    Vec3 fwd = forwardFromAngles(e.yaw, 0);
    cam->teleport(vec3(e.pos) + fwd * 4.0f + Vec3(0, 1.6f, 0), e.yaw + float(M_PI), -0.15f);
}

} // namespace ds::runtime
