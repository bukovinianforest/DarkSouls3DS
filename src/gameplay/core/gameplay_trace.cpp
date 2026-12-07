#include "gameplay_trace.h"
#include <cstdlib>
#include "../../engine/platform/async_writer.h"

namespace ds::gameplay {
bool GameplayTrace::start(const char* path) {
    stop();
    failed_ = false;
    queued_ = false;  // rows go to the engine's async writer thread when the app installed one
    file_ = openTextOutput(path, 0, &queued_);
    if (!file_) { failed_ = true; return false; }
    enabled_ = true;
    if (!queued_) {
        buffer_ = static_cast<char*>(malloc(64 * 1024));
        if (buffer_) setvbuf(file_, buffer_, _IOFBF, 64 * 1024);
    }
    if (fputs("frame,frame_ms,steps,dropped_ms,controller_ms,camera_ms,collision_ms,animation_ms,"
              "player_x,player_y,player_z,yaw,state,hp,stamina,paused,"
              "cam_mode,target,target_dist,cam_yaw_diff,cam_dist,cam_rays,guard,hit,attackers,grounded\n", file_) < 0) {
        failed_ = true; stop(); return false;
    }
    return true;
}
void GameplayTrace::stop() {
    if (file_ && fclose(file_) != 0) failed_ = true;
    file_ = nullptr;
    free(buffer_); buffer_ = nullptr;
    enabled_ = false;
}
void GameplayTrace::record(const GameplayFrame& s, const CharacterController& player, bool paused) {
    if (!file_ || !enabled_) return;
    Vec3 p = player.position();
    // guard: 0 down, 1 raising, 2 up (blocks)
    const int guard = player.guardUp() ? 2 : (player.guarding() ? 1 : 0);
    if (fprintf(file_, "%lu,%.3f,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.3f,%d,%.2f,%.2f,%d,%d,%d,%.2f,%.1f,%.2f,%lu,%d,%d,%d,%u\n",
                (unsigned long)s.frame, s.frame_ms, s.steps, s.dropped_ms, s.controller_ms, s.camera_ms,
                s.collision_ms, s.animation_ms, p.x, p.y, p.z, player.yaw(), int(player.state()),
                player.health(), player.stamina(), int(paused), s.camera_mode, s.target, s.target_distance,
                s.camera_yaw_diff, s.camera_distance, (unsigned long)s.camera_rays, guard, s.hit, s.attackers,unsigned(player.grounded())) < 0) {
        // queued: the writer's queue was full, so this row was dropped (counted and reported by the
        // writer in ds3ds.log); the trace goes on. Otherwise a real write error: stop.
        if (queued_) clearerr(file_);
        else { failed_ = true; stop(); }
    }
}
}  // namespace ds::gameplay
