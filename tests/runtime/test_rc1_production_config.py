"""Audit an actual RC1 config through the real loader; only APT title ID is modeled.

Usage: python test_rc1_production_config.py --config CONFIG --out FRESH_DIRECTORY
No emulator, console, user config or user save is accessed.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    (out / "romfs:").mkdir()
    shutil.copy2(args.config, out / "romfs:/config.ini")
    fake = out / "fake"
    fake.mkdir()
    # Reuse all existing service doubles. Explicitly substitute the D500 APT ID.
    (fake / "3ds.h").write_text(
        '#define APT_GetProgramID ExistingD300ProgramID\n#include "'
        + str(root / "tests/engine/fake_3ds/3ds.h")
        + '"\n#undef APT_GetProgramID\n'
        + 'inline Result APT_GetProgramID(u64* out) {'
        + '*out=UINT64_C(0x000400000D53D500);return 0;}\n'
    )
    unit = out / "production-config.cpp"
    unit.write_text(r'''
#include "app/app_config.h"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstring>
namespace fs=std::filesystem;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line%d: %s\n",__LINE__,#x);return 1;}}while(0)
int main() {
    using ds::app::Config;
    fs::create_directories("sdmc:/3ds/DarkSouls3DS");
    {std::ofstream f("sdmc:/3ds/DarkSouls3DS/config.ini");
     f<<"dev_burg_input=43\nstart=1,2,3,0\nautoexit=1\ndata_root=WRONG_SHARED_OVERRIDE\n";}
    Config c;ds::app::loadConfig(&c);
    CHECK(!std::strcmp(c.source,"romfs:/config.ini"));
    CHECK(!std::strcmp(c.data_root,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/assets/44d6cf261e2042b6"));
    CHECK(!std::strcmp(c.save_dir,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/saves/full"));
    CHECK(!std::strcmp(c.log_dir,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/logs/full-rc1"));
    CHECK(!std::strcmp(c.map,"m18_01_00_00"));
    CHECK(!std::strcmp(c.ui_style,"adapted"));
    CHECK(c.game && c.ui && c.title_screen && c.original_ai && c.sound && c.chars);
    CHECK(c.async && c.crc && c.anim_lod && c.chunk_major && c.fps==30);
    CHECK(c.render_style.style==ds::RenderStyle::Standard && !c.render_style.resolve().enabled());
    CHECK(!c.render_style.errors && !c.render_style.resolve().screenDither());
    CHECK(c.return_title==UINT64_C(0x000400000A6E7000));
    CHECK(!c.shutdown_run_id[0] && !c.has_start && !ds::app::allowFreeCameraToggle(c));
    CHECK(!c.camera_debug && !c.combat_log && !c.combat_pressure && !c.csv && !c.csv_capture_lock);
    CHECK(c.autoexit==0 && c.bench==0 && c.screenshot_after==0 && !c.log_bench);
#define OFF(field) CHECK(!c.field)
    OFF(dev_burg_input);OFF(dev_firelink_input);OFF(dev_crow_input);OFF(dev_route_resume);
    OFF(dev_burg_no_npcs);OFF(dev_burg_encounter);OFF(dev_free_camera);OFF(dev_start_cell);
    OFF(dev_cutscene);OFF(dev_cutscene_actor);OFF(dev_opening);OFF(dev_ai_autoplay);
    OFF(dev_recovery_autoplay);OFF(dev_oscar_autoplay);OFF(dev_ball_oscar_autoplay);
    OFF(dev_bonfire_ball_autoplay);OFF(dev_boss_combat_autoplay);OFF(dev_oscar_f2_autoplay);
    OFF(dev_oscar_fog_autoplay);OFF(dev_route_autoplay);OFF(dev_boss_arena);OFF(dev_pressure_npcs);
    OFF(enemy_ai_all);OFF(doors_open);OFF(legacy_player_collision);OFF(demo_char);
    OFF(demo_nav);OFF(demo_api);OFF(bench_spatial);
#undef OFF
    CHECK(c.dev_burg_npc_models==3); // source Hollow model residency, not a driver
    const char* specific="sdmc:/3ds/DarkSouls3DS/titles/000400000D53D500/config.ini";
    fs::create_directories(fs::path(specific).parent_path());
    {std::ofstream f(specific);f<<"log_dir=TITLE_SPECIFIC_OVERRIDE\n";}
    Config present;ds::app::loadConfig(&present);
    CHECK(!std::strcmp(present.source,specific));CHECK(!std::strcmp(present.log_dir,"TITLE_SPECIFIC_OVERRIDE"));
    {std::ofstream f(specific);}
    Config empty,defaults;ds::app::loadConfig(&empty);
    CHECK(!std::strcmp(empty.source,specific));CHECK(!std::strcmp(empty.log_dir,defaults.log_dir));
    fs::remove(specific);Config removed;ds::app::loadConfig(&removed);
    CHECK(!std::strcmp(removed.source,"romfs:/config.ini"));
    CHECK(!std::strcmp(removed.data_root,c.data_root));
    std::puts("D500 actual config loader: normal production options; shared override ignored; title-specific present/empty/removed honored; ASan/UBSan PASS; APT ID modeled");
}
''')
    binary = out / "production-config"
    command = ["g++", "-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
               "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-sanitize-recover=undefined",
               "-I" + str(fake), "-I" + str(root / "src"), str(unit),
               str(root / "src/app/app_config.cpp"), "-pthread", "-o", str(binary)]
    subprocess.run(command, check=True)
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1")
    subprocess.run([str(binary)], cwd=out, env=env, check=True)
    (out / "result.json").write_text(json.dumps({"status": "PASS", "compiler": command,
                                                "config": str(args.config.resolve()),
                                                "APT_title_ID": "MODELED_D500"}, indent=2) + "\n")


if __name__ == "__main__":
    main()
