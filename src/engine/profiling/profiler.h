// Per-frame timing/counters, smoothed values for the on-screen overlay and an optional CSV log.
// CSV rows go to a preallocated queue; each frame formats a few of them into a 64 KiB stdio buffer
// (outside the measured part of the frame), so the SD card sees one large write every few hundred
// frames instead of a multi-second stall (formatting + writing 600 rows at once took ~5 s on the
// console). The time spent is logged in the next row's flush_ms. With the app's async writer
// (platform/async_writer.h, openTextOutput) the rows are queued for the writer thread instead and the
// frame loop never writes to the SD card; flush_ms is then the row formatting alone.
#pragma once

#include <cstdint>
#include <cstdio>

namespace ds {

struct FrameSample {
    uint32_t frame;
    float frame_ms;       // start-to-start
    float update_ms;      // input, camera, collision probe
    float stream_ms;      // cell/texture loading
    float cull_ms;        // visibility + sort ("scene preparation")
    float submit_ms;      // CPU time issuing GPU commands (drawScene + C3D_FrameEnd)
    float wait_ms;        // CPU blocked in C3D_FrameBegin (previous GPU frame / vsync / frame limiter)
    float gpu_ms;         // citro3d C3D_GetDrawingTime(): GX submission -> P3D completion (see docs)
    float cmdbuf;         // command buffer usage 0..1
    uint32_t draw_calls, triangles, vertices, visible_chunks;
    uint32_t loaded_cells, textures, linear_free_kb, heap_used_kb, geometry_kb, texture_kb;
    float flush_ms;       // CSV write of the previous frame (0 normally)
    float overlay_ms;     // bottom-screen text overlay printed after the previous frame (0 most frames)
    float anim_ms;        // character animation: advance, cull, pose evaluation (CPU)
    uint32_t chars_visible, char_triangles;
    uint32_t anim_sampled;  // character poses sampled this frame (animation LOD skips the rest)
    float x, y, z;
    uint32_t phase;       // benchmark phase: 0 interactive, 1 settling (streaming), 2 measuring
    uint32_t point;       // benchmark waypoint index
    // SD activity seen from the frame (atomic loads, no waiting): log writer queue, how long its file
    // system call in progress has run, how long the ambience block read in progress has run (0: none)
    float writer_queue_kb, writer_fs_ms, amb_read_ms;
    // Bounded per-frame gameplay breakdown. Appended to the CSV so existing columns retain their meaning.
    float ai_ms, boss_ms, character_ms, combat_ms, audio_ms, ambience_ms;
    float boss_hp;
    uint32_t boss_state, boss_clip;
    // Dual-screen UI instrumentation. Appended to preserve existing CSV column meanings.
    float ui_update_ms, ui_upper_ms, ui_lower_ms;
    uint32_t ui_lower_drawn, vram_free_kb;
    // Breakable props, appended likewise: props broken on the map (saved and this visit), active debris
    // piles, pieces of the piles still awake, time of the breakable update (sources, events, piles, cache).
    uint32_t brk_broken, debris_piles, debris_pieces_awake;
    float debris_ms;
    // PicaScale, appended likewise: world render scale of the frame (1 = native), upscaler mode
    // (picascale::UpscaleMode, 0 when inactive), resolution changes so far, CPU time issuing the
    // reconstruction pass (not its GPU time), 1 when the frame was fed to dynamic resolution.
    float render_scale;
    uint32_t upscale_mode, scale_changes;
    float upscale_cpu_ms;
    uint32_t drs_sample;
    // World coverage, appended likewise: cells in view and those of them drawn in any detail, the bytes their coarse
    // forms take together and the geometry budget. A frame that draws half of its view is no fast frame.
    uint32_t visible_cells, resident_cells, coverage_kb, budget_kb;
};

class Profiler {
public:
    bool init(uint32_t ring_capacity);
    // Caller retains storage until shutdown() returns; CSV/ring semantics are identical.
    bool initExternal(FrameSample* storage,uint32_t ring_capacity);
    void shutdown();

    void record(const FrameSample& s);
    const FrameSample& smoothed() const { return avg_; }
    float fps() const { return fps_; }

    bool startCsv(const char* path);
    void stopCsv();
    bool csvActive() const { return csv_ != nullptr; }
    bool csvEnabled() const { return csv_ != nullptr && csv_enabled_; }
    void setCsvEnabled(bool enabled);
    // Formats up to `max_rows` queued rows. Returns milliseconds spent.
    float maybeFlush(uint64_t (*ticks)(), double ticks_per_ms, uint32_t max_rows = 16);
    uint32_t rowsWritten() const { return rows_written_; }
    uint32_t rowsDropped() const { return rows_dropped_; }

private:
    void writeRows(uint32_t max_rows);

    FrameSample* ring_ = nullptr;
    bool owns_ring_=true;
    uint32_t capacity_ = 0, head_ = 0, count_ = 0, rows_written_ = 0, rows_dropped_ = 0;
    FILE* csv_ = nullptr;
    char* io_buf_ = nullptr;
    bool csv_enabled_ = false;
    FrameSample avg_{};
    float fps_ = 0;
    bool first_ = true;
};

}  // namespace ds
