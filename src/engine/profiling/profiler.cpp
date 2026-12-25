#include "profiler.h"

#include <cstdlib>

#include "../platform/async_writer.h"

namespace ds {

bool Profiler::init(uint32_t ring_capacity) {
    shutdown();
    ring_ = static_cast<FrameSample*>(malloc(sizeof(FrameSample) * ring_capacity));
    owns_ring_=true;
    capacity_ = ring_ ? ring_capacity : 0;
    return ring_ != nullptr;
}

bool Profiler::initExternal(FrameSample* storage,uint32_t ring_capacity) {
    if(!storage || !ring_capacity)return false;
    shutdown();ring_=storage;capacity_=ring_capacity;owns_ring_=false;
    return true;
}

void Profiler::shutdown() {
    stopCsv();
    if(owns_ring_)free(ring_);
    ring_ = nullptr;
    owns_ring_=true;
    capacity_ = 0;
}

void Profiler::record(const FrameSample& s) {
    // Exponential moving average (~0.5 s) for the overlay.
    const float k = first_ ? 1.0f : 0.06f;
    first_ = false;
    auto mix = [k](float a, float b) { return a + (b - a) * k; };
    avg_.frame_ms = mix(avg_.frame_ms, s.frame_ms);
    avg_.update_ms = mix(avg_.update_ms, s.update_ms);
    avg_.stream_ms = mix(avg_.stream_ms, s.stream_ms);
    avg_.cull_ms = mix(avg_.cull_ms, s.cull_ms);
    avg_.submit_ms = mix(avg_.submit_ms, s.submit_ms);
    avg_.wait_ms = mix(avg_.wait_ms, s.wait_ms);
    avg_.gpu_ms = mix(avg_.gpu_ms, s.gpu_ms);
    avg_.cmdbuf = mix(avg_.cmdbuf, s.cmdbuf);
    avg_.ui_update_ms = mix(avg_.ui_update_ms, s.ui_update_ms);
    avg_.ui_upper_ms = mix(avg_.ui_upper_ms, s.ui_upper_ms);
    avg_.ui_lower_ms = mix(avg_.ui_lower_ms, s.ui_lower_ms);
    avg_.draw_calls = s.draw_calls;
    avg_.triangles = s.triangles;
    avg_.vertices = s.vertices;
    avg_.visible_chunks = s.visible_chunks;
    avg_.loaded_cells = s.loaded_cells;
    avg_.textures = s.textures;
    avg_.linear_free_kb = s.linear_free_kb;
    avg_.heap_used_kb = s.heap_used_kb;
    avg_.geometry_kb = s.geometry_kb;
    avg_.texture_kb = s.texture_kb;
    avg_.frame = s.frame;
    fps_ = avg_.frame_ms > 0 ? 1000.0f / avg_.frame_ms : 0;
    if (!csv_ || !csv_enabled_) return;
    if (count_ == capacity_ && head_ > 0) {  // compact the queue
        for (uint32_t i = head_; i < count_; i++) ring_[i - head_] = ring_[i];
        count_ -= head_;
        head_ = 0;
    }
    if (count_ < capacity_) ring_[count_++] = s;
    else rows_dropped_++;
}

bool Profiler::startCsv(const char* path) {
    stopCsv();
    bool queued = false;
    csv_ = openTextOutput(path, 0, &queued);  // rows go to the async writer thread when the app installed one
    if (!csv_) return false;
    csv_enabled_ = true;
    if (!queued) {
        io_buf_ = static_cast<char*>(malloc(64 * 1024));
        if (io_buf_) setvbuf(csv_, io_buf_, _IOFBF, 64 * 1024);
    }
    fputs("frame,fps,frame_ms,update_ms,stream_ms,cull_ms,submit_ms,wait_ms,gpu_ms,cmdbuf,draw_calls,triangles,"
          "vertices,visible_chunks,loaded_cells,textures,linear_free_kb,heap_used_kb,geometry_kb,texture_kb,"
          "flush_ms,x,y,z,phase,point,overlay_ms,anim_ms,chars_visible,char_triangles,anim_sampled,wq_kb,w_fs_ms,"
          "amb_read_ms,ai_ms,boss_ms,character_ms,combat_ms,audio_ms,ambience_ms,boss_hp,boss_state,boss_clip,"
          "ui_update_ms,ui_upper_ms,ui_lower_ms,ui_lower_drawn,vram_free_kb,brk_broken,debris_piles,debris_pieces_awake,"
          "debris_ms,render_scale,upscale_mode,scale_changes,upscale_cpu_ms,drs_sample,"
          "visible_cells,resident_cells,coverage_kb,budget_kb\n",
          csv_);
    head_ = count_ = 0;
    rows_written_ = rows_dropped_ = 0;
    return true;
}

void Profiler::writeRows(uint32_t max_rows) {
    uint32_t end = count_ - head_ > max_rows ? head_ + max_rows : count_;
    for (uint32_t i = head_; i < end; i++) {
        const FrameSample& s = ring_[i];
        fprintf(csv_, "%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.3f,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%.2f,%.2f,%.2f,%.2f,%lu,%lu,%.2f,%.3f,%lu,%lu,%lu,%.1f,%.0f,%.0f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%lu,%lu,%.3f,%.3f,%.3f,%lu,%lu,%lu,%lu,%lu,%.3f,%.3f,%lu,%lu,%.3f,%lu,%lu,%lu,%lu,%lu\n",
                (unsigned long)s.frame, s.frame_ms > 0 ? 1000.0f / s.frame_ms : 0.0f, s.frame_ms, s.update_ms,
                s.stream_ms, s.cull_ms, s.submit_ms, s.wait_ms, s.gpu_ms, s.cmdbuf, (unsigned long)s.draw_calls,
                (unsigned long)s.triangles, (unsigned long)s.vertices, (unsigned long)s.visible_chunks,
                (unsigned long)s.loaded_cells, (unsigned long)s.textures, (unsigned long)s.linear_free_kb,
                (unsigned long)s.heap_used_kb, (unsigned long)s.geometry_kb, (unsigned long)s.texture_kb,
                s.flush_ms, s.x, s.y, s.z, (unsigned long)s.phase, (unsigned long)s.point, s.overlay_ms, s.anim_ms,
                (unsigned long)s.chars_visible, (unsigned long)s.char_triangles, (unsigned long)s.anim_sampled,
                s.writer_queue_kb, s.writer_fs_ms, s.amb_read_ms, s.ai_ms, s.boss_ms, s.character_ms,
                s.combat_ms, s.audio_ms, s.ambience_ms, s.boss_hp, (unsigned long)s.boss_state,
                (unsigned long)s.boss_clip, s.ui_update_ms, s.ui_upper_ms, s.ui_lower_ms,
                (unsigned long)s.ui_lower_drawn, (unsigned long)s.vram_free_kb, (unsigned long)s.brk_broken,
                (unsigned long)s.debris_piles, (unsigned long)s.debris_pieces_awake, s.debris_ms,
                s.render_scale, (unsigned long)s.upscale_mode, (unsigned long)s.scale_changes, s.upscale_cpu_ms,
                (unsigned long)s.drs_sample, (unsigned long)s.visible_cells, (unsigned long)s.resident_cells,
                (unsigned long)s.coverage_kb, (unsigned long)s.budget_kb);
    }
    rows_written_ += end - head_;
    head_ = end;
    if (head_ == count_) head_ = count_ = 0;
}

float Profiler::maybeFlush(uint64_t (*ticks)(), double ticks_per_ms, uint32_t max_rows) {
    if (!csv_ || !csv_enabled_ || count_ == head_) return 0;
    uint64_t t0 = ticks();
    writeRows(max_rows);
    return float(double(ticks() - t0) / ticks_per_ms);
}

void Profiler::stopCsv() {
    if (!csv_) return;
    writeRows(0xFFFFFFFFu);
    fclose(csv_);
    csv_ = nullptr;
    csv_enabled_ = false;
    free(io_buf_);
    io_buf_ = nullptr;
}

void Profiler::setCsvEnabled(bool enabled) {
    if (!csv_ || csv_enabled_ == enabled) return;
    if (!enabled) writeRows(0xFFFFFFFFu);  // preserve earlier samples while pausing capture
    csv_enabled_ = enabled;
}

}  // namespace ds
