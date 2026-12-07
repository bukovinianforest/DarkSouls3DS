#pragma once
#include "actor_state.h"
namespace ds::runtime {
struct Benchmark {
    struct PointStats {
        uint32_t frames = 0, over_budget = 0, max_tris = 0, max_draws = 0;
        double frame_ms = 0, work_ms = 0, gpu_ms = 0, tris = 0, draws = 0;
        float max_frame_ms = 0;
    };
    bool active = false;
    int point = -1;            // -1 = start position
    int phase = 1;             // 1 settling, 2 measuring
    float phase_time = 0;
    float settled_time = 0;
    float base_yaw = 0;
    PointStats cur, total;
    FILE* out = nullptr;

    void begin(const char* path) {
        active = true;
        out = fopen(path, "w");
        if (out)
            fputs("point,name,frames,mean_fps,mean_frame_ms,max_frame_ms,frames_over_34ms,mean_cpu_work_ms,"
                  "mean_gpu_ms,mean_tris,max_tris,mean_draws,max_draws\n", out);
    }
    static void writeRow(FILE* f, int point, const char* name, const PointStats& s) {
        if (!f || !s.frames) return;
        double n = s.frames;
        fprintf(f, "%d,%s,%lu,%.2f,%.2f,%.2f,%lu,%.2f,%.2f,%.0f,%lu,%.1f,%lu\n", point, name, (unsigned long)s.frames,
                1000.0 / (s.frame_ms / n), s.frame_ms / n, s.max_frame_ms, (unsigned long)s.over_budget,
                s.work_ms / n, s.gpu_ms / n, s.tris / n, (unsigned long)s.max_tris, s.draws / n,
                (unsigned long)s.max_draws);
        fflush(f);
    }
    void add(PointStats& s, const FrameSample& f) {
        s.frames++;
        s.frame_ms += f.frame_ms;
        s.work_ms += f.update_ms + f.stream_ms + f.cull_ms + f.submit_ms;
        s.gpu_ms += f.gpu_ms;
        s.tris += f.triangles;
        s.draws += f.draw_calls;
        if (f.frame_ms > s.max_frame_ms) s.max_frame_ms = f.frame_ms;
        if (f.frame_ms > 34.0f) s.over_budget++;
        if (f.triangles > s.max_tris) s.max_tris = f.triangles;
        if (f.draw_calls > s.max_draws) s.max_draws = f.draw_calls;
    }
};


constexpr int kOverlayLines = 20;
}
