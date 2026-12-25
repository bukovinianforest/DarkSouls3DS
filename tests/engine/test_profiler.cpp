#include <cstdio>
#include <algorithm>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "engine/platform/async_writer.h"
#include "engine/profiling/profiler.h"

using namespace ds;

namespace {
int checks = 0, failures = 0;
#define PCHECK(cond)                                                                                   \
    do {                                                                                                \
        ++checks;                                                                                      \
        if (!(cond)) {                                                                                  \
            ++failures;                                                                                \
            std::fprintf(stderr, "%s:%d CHECK failed: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                                               \
    } while (0)

uint64_t ticks() {
    static uint64_t value = 0;
    return ++value;
}

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t comma = line.find(',', start);
        out.push_back(line.substr(start, comma == std::string::npos ? comma : comma - start));
        if (comma == std::string::npos) return out;
        start = comma + 1;
    }
}
}  // namespace

void runProfilerTests(int* total_checks, int* total_failures) {
    setDefaultWriter(nullptr);
    char path[128];
    std::snprintf(path, sizeof(path), "/tmp/ds3ds-profiler-%ld.csv", (long)getpid());
    std::remove(path);

    Profiler p;
    PCHECK(p.init(16));
    PCHECK(p.startCsv(path));
    auto record = [&p](uint32_t frame) {
        FrameSample s{};
        s.frame = frame;
        s.frame_ms = 33.3f;
        s.ai_ms = 0.25f;
        s.boss_ms = 0.5f;
        s.combat_ms = 0.75f;
        s.boss_hp = 813.0f;
        s.boss_state = 2;
        s.boss_clip = 3008;
        s.ui_update_ms = 0.125f;
        s.ui_upper_ms = 0.5f;
        s.ui_lower_ms = 0.25f;
        s.ui_lower_drawn = 1;
        s.vram_free_kb = 1536;
        s.brk_broken = 3;
        s.debris_piles = 2;
        s.debris_pieces_awake = 17;
        s.debris_ms = 0.375f;
        s.render_scale = 0.8f;
        s.upscale_mode = 3;
        s.scale_changes = 4;
        s.upscale_cpu_ms = 0.0625f;
        s.drs_sample = 1;
        s.visible_cells = 25;
        s.resident_cells = 4;
        s.coverage_kb = 2227;
        s.budget_kb = 247;
        p.record(s);
    };
    record(0);
    record(1);
    p.maybeFlush(ticks, 1.0);
    p.setCsvEnabled(false);
    PCHECK(p.csvActive() && !p.csvEnabled());
    record(2);
    record(3);
    record(4);
    p.maybeFlush(ticks, 1.0);
    p.setCsvEnabled(true);
    PCHECK(p.csvEnabled());
    record(5);
    record(6);
    p.maybeFlush(ticks, 1.0);
    p.stopCsv();
    p.shutdown();

    std::ifstream in(path);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    PCHECK(lines.size() == 5);  // one header and frames 0, 1, 5, 6; paused rows form an explicit gap
    if (lines.size() == 5) {
        PCHECK(lines[0].find("ai_ms,boss_ms,character_ms,combat_ms,audio_ms,ambience_ms,boss_hp,boss_state,boss_clip") !=
               std::string::npos);
        PCHECK(lines[0].find("ui_update_ms,ui_upper_ms,ui_lower_ms,ui_lower_drawn,vram_free_kb") != std::string::npos);
        PCHECK(split(lines[0]).size() == split(lines[1]).size());
        PCHECK(lines[1].rfind("0,", 0) == 0 && lines[2].rfind("1,", 0) == 0);
        PCHECK(lines[3].rfind("5,", 0) == 0 && lines[4].rfind("6,", 0) == 0);
        const std::vector<std::string> header = split(lines[0]);
        const std::vector<std::string> first_row = split(lines[1]);
        auto boss_clip = std::find(header.begin(), header.end(), "boss_clip");
        PCHECK(boss_clip != header.end());
        if (boss_clip != header.end()) {
            const size_t column = static_cast<size_t>(boss_clip - header.begin());
            PCHECK(column < first_row.size() && first_row[column] == "3008");
        }
        PCHECK(lines[1].rfind(",0.125,0.500,0.250,1,1536") != std::string::npos);
        // Breakable props (appended after vram_free_kb): props broken on the map, active debris piles,
        // pieces of the piles still awake, time of the breakable update. PicaScale columns follow them.
        PCHECK(lines[0].find("vram_free_kb,brk_broken,debris_piles,debris_pieces_awake,debris_ms,") != std::string::npos);
        const std::string tail = "debris_ms,render_scale,upscale_mode,scale_changes,upscale_cpu_ms,drs_sample,"
                                 "visible_cells,resident_cells,coverage_kb,budget_kb";
        PCHECK(lines[0].size() >= tail.size() && lines[0].compare(lines[0].size() - tail.size(), tail.size(), tail) == 0);
        const char* names[] = {"brk_broken", "debris_piles", "debris_pieces_awake", "debris_ms",
                               "render_scale", "upscale_mode", "scale_changes", "upscale_cpu_ms", "drs_sample",
                               "visible_cells", "resident_cells", "coverage_kb", "budget_kb"};
        const char* values[] = {"3", "2", "17", "0.375", "0.800", "3", "4", "0.062", "1", "25", "4", "2227", "247"};
        for (int k = 0; k < 13; ++k) {
            auto at = std::find(header.begin(), header.end(), names[k]);
            PCHECK(at != header.end());
            if (at != header.end()) {
                const size_t column = static_cast<size_t>(at - header.begin());
                PCHECK(column < first_row.size() && first_row[column] == values[k]);
            }
        }
    }
    std::remove(path);
    // Caller-owned (e.g. platform linear) storage must never be freed by Profiler.
    // ASan catches an invalid stack free; the guard detects writes beyond capacity.
    FrameSample borrowed[3]{};borrowed[2].frame=0xdeadbeefu;
    PCHECK(!p.initExternal(nullptr,2));PCHECK(!p.initExternal(borrowed,0));
    PCHECK(p.initExternal(borrowed,2));PCHECK(p.startCsv(path));
    record(70);record(71);record(72);PCHECK(p.rowsDropped()==1);
    PCHECK(borrowed[0].frame==70&&borrowed[1].frame==71&&borrowed[2].frame==0xdeadbeefu);
    p.shutdown();p.shutdown();PCHECK(!p.csvActive());PCHECK(borrowed[0].frame==70);
    PCHECK(p.init(2));p.shutdown(); // borrowed -> owned transition
    PCHECK(p.initExternal(borrowed,2));p.shutdown();
    std::ifstream external(path);unsigned external_rows=0;while(std::getline(external,line))++external_rows;
    PCHECK(external_rows==3);std::remove(path);
    *total_checks += checks;
    *total_failures += failures;
}

#undef PCHECK
